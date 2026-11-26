"""Preparing-only cancellation and bounded stop proof; fake processes/transport only."""
from concurrent.futures import ThreadPoolExecutor
from copy import deepcopy
import json
import subprocess
import threading
from unittest.mock import Mock, patch

import pytest

from presence_acore import mcp_control as module
from presence_acore.mcp_server import dispatch_operation, Inspector, Server
from test_mcp_capability import setup, operation
from test_mcp_control import adapter_files
from test_mcp_batch_control import setup as batch_setup, craft


def preparing(setup):
    manager, _, runtime, _ = setup
    runtime.stopped = False
    identity = operation()
    assert manager.take_over('owner', identity)['status'] == 'preparing'
    return identity


def test_original_preparation_close_cancels_nonsecret_original_and_restores_exact_profile_once(setup):
    manager, _, runtime, client = setup
    identity = preparing(setup)
    prior = deepcopy(manager._state()['prior_controllers'])
    runtime.stopped = True
    first = manager.session_closed('owner', takeover_operation_id=identity)
    assert first['status'] == 'preparation_cancelled' and first['available'] is True
    assert manager.status()['state'] == 'released'
    original = manager.action_result(identity)
    assert original['status'] == 'cancelled' and original['restoration_confirmed'] is True
    assert 'control_token' not in json.dumps(original) and 'lease_token' not in json.dumps(first)
    replay = manager.session_closed('owner', takeover_operation_id=identity)
    assert replay['cleanup_operation_id'] == first['cleanup_operation_id']
    assert [call[1] for call in runtime.calls if isinstance(call, tuple) and call[0]=='restore'] == [prior]
    assert manager.take_over('owner', identity)['status'] == 'cancelled'
    assert client.calls == []


@pytest.mark.parametrize('who,target', [('other','same'),('owner','other')])
def test_close_cannot_cancel_foreign_initiator_or_different_operation(setup, who, target):
    manager, _, runtime, client = setup; identity = preparing(setup)
    before=manager.control_path.read_bytes(); calls=list(runtime.calls)
    result=manager.session_closed(who, takeover_operation_id=identity if target=='same' else operation())
    assert result['status']=='lease_retained'
    assert manager.control_path.read_bytes()==before and runtime.calls==calls and client.calls==[]


def test_active_lease_and_newer_generation_are_retained_on_old_close(setup):
    manager, _, runtime, client=setup
    old=preparing(setup);runtime.stopped=True
    manager.recover(resume_previous=True,expected_generation=1)
    current=operation();active=manager.take_over('owner',current)
    before=manager.control_path.read_bytes();calls=list(runtime.calls)
    assert manager.session_closed('owner',takeover_operation_id=old)['status']=='lease_retained'
    assert manager.session_closed('owner',takeover_operation_id=current)['status']=='lease_retained'
    assert manager.require_owner('other-sdk',active['control_token'])['state']=='active'
    assert before==manager.control_path.read_bytes() and runtime.calls==calls and client.calls==[]


@pytest.mark.parametrize('field', ['generation','owner_session_hash','authorization_mode','lease_token'])
def test_corrupt_private_preparation_proof_never_restores(setup, field):
    manager, _, runtime, client=setup; identity=preparing(setup)
    original=manager._record(identity)
    if field=='lease_token': original[field]='0'*64
    else: original['request'][field]=999 if field=='generation' else 'invalid'
    manager._save(original);before=manager.control_path.read_bytes();calls=list(runtime.calls)
    with pytest.raises(module.ControlError,match='lease_receipt_unavailable'):
        manager.session_closed('owner',takeover_operation_id=identity)
    assert before==manager.control_path.read_bytes() and runtime.calls==calls and client.calls==[]


def test_close_waiting_on_activation_rechecks_active_and_never_restores_it(setup):
    manager, _, runtime, client=setup
    entered,release=threading.Event(),threading.Event()
    previous=runtime.stop_gracefully
    def stopping(prior):
        previous(prior);entered.set();assert release.wait(2)
    runtime.stop_gracefully=stopping; identity=operation()
    with ThreadPoolExecutor(max_workers=2) as pool:
        taking=pool.submit(manager.take_over,'owner',identity)
        assert entered.wait(2)
        closing=pool.submit(manager.session_closed,'owner',takeover_operation_id=identity)
        assert not closing.done()
        release.set();active=taking.result(timeout=2)
        assert closing.result(timeout=2)['status']=='lease_retained'
    assert manager.require_owner('new-sdk',active['control_token'])['state']=='active'
    assert not any(isinstance(call,tuple) and call[0]=='restore' for call in runtime.calls)
    assert client.calls==[]


def test_durable_cancel_marker_blocks_activation_after_cleanup_worker_interruption(setup,monkeypatch):
    manager, _, runtime, client=setup;identity=preparing(setup);runtime.stopped=True
    release=manager._release_transition
    def interrupted(*args,**kwargs):raise RuntimeError('simulated worker interruption')
    monkeypatch.setattr(manager,'_release_transition',interrupted)
    with pytest.raises(RuntimeError):manager.session_closed('owner',takeover_operation_id=identity)
    assert manager._record(identity)['preparation_cancel']['generation']==1
    with pytest.raises(module.ControlError,match='takeover_cancellation_pending'):
        manager.take_over('owner',identity)
    monkeypatch.setattr(manager,'_release_transition',release)
    assert manager.session_closed('owner',takeover_operation_id=identity)['status']=='preparation_cancelled'
    assert client.calls==[]


def test_restore_guard_failure_is_reported_and_same_cleanup_can_resume(setup):
    manager, _, runtime, client=setup;identity=preparing(setup);runtime.stopped=True;runtime.restore_error=True
    first=manager.session_closed('owner',takeover_operation_id=identity)
    assert first['available'] is False and first['reason']=='controller_restore_failed'
    assert manager.action_result(identity)['restoration_confirmed'] is False
    assert 'private' not in json.dumps(first)
    runtime.restore_error=False
    final=manager.session_closed('owner',takeover_operation_id=identity)
    assert final['cleanup_operation_id']==first['cleanup_operation_id'] and final['available'] is True
    assert manager.action_result(identity)['restoration_confirmed'] is True and client.calls==[]


def test_unconfirmed_controllers_remain_fenced_then_same_cancellation_finishes(setup):
    manager, _, runtime, client=setup;identity=preparing(setup)
    first=manager.session_closed('owner',takeover_operation_id=identity)
    assert first['status']=='preparation_cancellation_pending' and first['available'] is False
    assert manager.status()['state']=='releasing' and manager.action_result(identity)['status']=='cancelled'
    runtime.stopped=True
    final=manager.session_closed('owner',takeover_operation_id=identity)
    assert final['cleanup_operation_id']==first['cleanup_operation_id'] and final['status']=='preparation_cancelled'
    assert client.calls==[]


def test_cancellation_reuses_original_uncertain_cooking_stop_instead_of_dispatching_again(tmp_path):
    manager,runtime,client,calls=batch_setup(tmp_path)
    client.pending=craft(operation());client.mode='timeout';identity=operation()
    assert manager.take_over('owner',identity)['status']=='preparing'
    original_stop=manager._record(identity)['native_cooking_stop']['stop_request_id']
    assert len(client.executes)==1
    cancelled=manager.session_closed('owner',takeover_operation_id=identity)
    assert cancelled['status']=='preparation_cancelled' and len(client.executes)==1
    assert ('poll',original_stop) in calls
    assert manager._record(identity)['native_cooking_stop']['phase']=='completed'


def test_internal_targeted_cleanup_dispatch_is_not_a_public_tool(tmp_path):
    inspector=Inspector(Mock(),data_dir=tmp_path)
    manager=Mock();manager.session_closed.return_value={'character':'Vesper','status':'not_owned'}
    identity=operation()
    with patch('presence_acore.mcp_control.default_manager',return_value=manager):
        dispatch_operation(inspector,{'operation':'session_closed','owner_session':'sdk',
            'takeover_operation_id':identity})
    manager.session_closed.assert_called_once_with(owner_session='sdk',takeover_operation_id=identity)
    server=Server(inspector);assert 'takeover_operation_id' not in json.dumps(server.tools())


class Clock:
    def __init__(self):self.now=0.
    def monotonic(self):return self.now
    def sleep(self,amount):self.now+=amount


def adapter_with_clock(tmp_path,monkeypatch,inventory):
    adapter,_=adapter_files(tmp_path,inventory=inventory)
    clock=Clock();monkeypatch.setattr(module.time,'monotonic',clock.monotonic)
    adapter.stop_timeout=.4;adapter.sleep=clock.sleep
    prior={'full':{'managed':True},'social':{'managed':False}}
    return adapter,clock,prior


@pytest.mark.parametrize('fault', [module.ControlError('runtime_identity_unavailable'),
    json.JSONDecodeError('bad JSON','x',0),subprocess.TimeoutExpired('CIM',.1),OSError('transient metadata')])
def test_transient_inventory_fault_retries_within_existing_deadline(tmp_path,monkeypatch,fault):
    items=[fault,[]]
    def inventory():
        value=items.pop(0) if items else []
        if isinstance(value,Exception):raise value
        return value
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,inventory)
    adapter.stop_gracefully(prior)
    assert adapter.proves_stopped() is True
    assert 0.<clock.now<.4
    assert json.loads(adapter._paths('full')['control'].read_bytes())['stop'] is True


def test_final_proof_retries_inside_original_not_new_deadline(tmp_path,monkeypatch):
    items=[[],module.ControlError('runtime_identity_unavailable'),[]]
    def inventory():
        value=items.pop(0)
        if isinstance(value,Exception):raise value
        return value
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,inventory)
    adapter.stop_gracefully(prior);deadline=adapter._stop_deadline
    assert adapter.proves_stopped() is True and adapter._stop_deadline is None and clock.now<deadline


@pytest.mark.parametrize('mode',['unknown','running'])
def test_permanent_unknown_or_running_never_becomes_empty_proof(tmp_path,monkeypatch,mode):
    def inventory():
        if mode=='unknown':raise module.ControlError('runtime_identity_unavailable')
        return [{'lane':'full','pid':100}]
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,inventory)
    try:adapter.stop_gracefully(prior)
    except module.ControlError:pass
    try:proof=adapter.proves_stopped()
    except module.ControlError:proof=False
    assert proof is False and clock.now<=.4


def test_unproven_identity_classification_is_not_weakened_by_retry(tmp_path,monkeypatch):
    def inventory():raise module.ControlError('unexpected_runner_python')
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,inventory)
    with pytest.raises(module.ControlError,match='unexpected_runner_python'):adapter.stop_gracefully(prior)
    assert clock.now==0.


def test_final_empty_scan_after_deadline_is_not_proof(tmp_path,monkeypatch):
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,lambda:[])
    adapter.stop_gracefully(prior)
    clock.now=.35
    def delayed_empty():clock.now+=.1;return []
    adapter.inventory=delayed_empty
    with pytest.raises(module.ControlError,match='runtime_stop_deadline_reached'):
        adapter.proves_stopped()
    assert adapter._stop_deadline is None


def test_actual_cim_call_uses_remaining_stop_budget(tmp_path,monkeypatch):
    adapter,clock,_=adapter_with_clock(tmp_path,monkeypatch,lambda:[])
    calls=[]
    def run(*args,**kwargs):calls.append(kwargs);return type('Result',(),{'stdout':'[]'})()
    monkeypatch.setattr(module.subprocess,'run',run)
    adapter._inventory_deadline=.025
    assert adapter._inventory()==[]
    assert calls[0]['timeout']==pytest.approx(.025)
    assert calls[0]['timeout']<5


def test_pending_stop_failure_reports_only_fixed_nonsecret_code(setup):
    manager,_,runtime,_=setup
    def failure(prior):
        error=RuntimeError('private process metadata');error.code='private_secret';raise error
    runtime.stop_gracefully=failure
    pending=manager.take_over('owner',operation())
    assert pending['failure_code']=='runtime_stop_unconfirmed'
    assert 'private' not in json.dumps(pending)


def test_cancelled_original_cannot_become_a_new_session_token_by_uuid(setup):
    manager,_,runtime,client=setup;identity=preparing(setup);runtime.stopped=True
    manager.session_closed('owner',takeover_operation_id=identity)
    with pytest.raises(module.ControlError,match='control_owned'):
        manager.take_over('new-sdk',identity)
    active=manager.take_over('new-sdk',operation())
    assert active['status']=='active' and active['generation']==2 and client.calls==[]


@pytest.mark.parametrize('malformed',[None,{}])
def test_malformed_inventory_is_unknown_never_empty_proof(tmp_path,monkeypatch,malformed):
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,lambda:malformed)
    try:adapter.stop_gracefully(prior)
    except module.ControlError:pass
    try:proof=adapter.proves_stopped()
    except module.ControlError:proof=False
    assert proof is False and clock.now<=.4


def test_ungranted_false_resume_flag_still_restores_exact_prior_profile(setup):
    manager,_,runtime,client=setup;runtime.stopped=False;identity=operation()
    assert manager.take_over('owner',identity,resume_previous=False)['status']=='preparing'
    prior=deepcopy(manager._state()['prior_controllers']);runtime.stopped=True
    cleanup=manager.session_closed('owner',takeover_operation_id=identity)
    assert cleanup['status']=='preparation_cancelled' and cleanup['available'] is True
    assert manager._record(cleanup['cleanup_operation_id'])['request']['resume_previous'] is True
    restores=[call for call in runtime.calls if isinstance(call,tuple) and call[0]=='restore']
    assert len(restores)==1 and restores[0][1]==prior and client.calls==[]


def test_successful_pair_deadline_does_not_expire_later_independent_stopped_proof(tmp_path,monkeypatch):
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,lambda:[])
    adapter.stop_gracefully(prior);assert adapter.proves_stopped() is True
    assert adapter._stop_deadline is None
    clock.now=46.
    assert adapter.proves_stopped() is True


def test_long_manual_visit_keeps_active_lease_and_allows_later_fake_action(setup,tmp_path,monkeypatch):
    manager,_,_,client=setup
    adapter,clock,_=adapter_with_clock(tmp_path/'runtime',monkeypatch,lambda:[])
    manager.runtime=adapter
    lease=manager.take_over('owner',operation())
    assert lease['status']=='active' and adapter._stop_deadline is None
    clock.now=46.
    result=manager.act('new-sdk',lease['control_token'],operation(),{'type':'stop'})
    assert result['status']=='completed' and len(client.calls)==1
    assert manager.status()['state']=='active'


def test_targeted_terminal_noops_echo_trusted_original_uuid(setup):
    manager,_,runtime,_=setup
    identity=operation()
    absent=manager.session_closed('owner',takeover_operation_id=identity)
    assert absent['status']=='not_owned' and absent['takeover_operation_id']==identity
    lease=manager.take_over('owner',identity)
    retained=manager.session_closed('owner',takeover_operation_id=identity)
    assert retained['status']=='lease_retained' and retained['takeover_operation_id']==identity
    assert 'control_token' not in retained and manager.require_owner('new-sdk',lease['control_token'])['state']=='active'


def test_failed_paired_proof_is_consumed_before_later_fresh_independent_proof(tmp_path,monkeypatch):
    adapter,clock,prior=adapter_with_clock(tmp_path,monkeypatch,lambda:[{'lane':'full','pid':100}])
    adapter.stop_gracefully(prior)
    assert adapter.proves_stopped() is False and adapter._stop_deadline is None
    clock.now=46.;adapter.inventory=lambda:[]
    assert adapter.proves_stopped() is True

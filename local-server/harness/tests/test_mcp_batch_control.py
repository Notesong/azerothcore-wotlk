"""Offline native-batch ownership barriers and exact partial craft receipts."""
from contextlib import contextmanager
from copy import deepcopy
import json
import uuid

import pytest

from presence_acore import mcp_control as module


def operation():
    return str(uuid.uuid4())


def craft(identity, *, requested=5, completed=0, status='accepted', spell=37836):
    terminal = status in {'completed', 'failed'}
    result = {'scope': 'known_cooking_recipe_v1', 'request_id': identity, 'action_type': 'craft_recipe',
        'spell_id': spell, 'attempted_action': {'type': 'craft_recipe', 'spell_id': spell},
        'output_item_id': 30816, 'expected_output_count': 1, 'batch_requested': requested,
        'batch_completed': completed, 'batch_remaining': requested - completed,
        'batch_confirmed_output_count': completed, 'expected_output_count_total': requested,
        'batch_stop_requested': status in {'unknown', 'failed'}, 'batch_stopped': status in {'unknown', 'failed'},
        'status': status, 'pending': not terminal, 'fenced': not terminal,
        'outcome_uncertain': status == 'unknown', 'crafted': True if status == 'completed' else
            False if status == 'failed' else None,
        'current_cast': {'pending': not terminal}}
    if requested != 1:
        result['attempted_action']['count'] = requested
    return result


def envelope(identity, result, *, ok=True):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': ok, 'result': deepcopy(result), 'error': {'code': 'normal_cast_rejected'}}}


class Runtime:
    def __init__(self, calls):
        self.calls, self.stopped = calls, True
    def snapshot(self):
        self.calls.append('snapshot')
        return {'full': {'running': True}}
    def stop_gracefully(self, prior): self.calls.append('controllers_stop')
    def proves_stopped(self):
        self.calls.append('controllers_proof')
        return self.stopped
    def restore(self, prior, **kwargs):
        self.calls.append('restore')
        return {'resumed': True}


class Client:
    def __init__(self, calls):
        self.calls, self.pending, self.manager = calls, None, None
        self.mode, self.cached, self.executes = 'ack', {}, []
        self.craft_result = None
    def observe(self, character):
        self.calls.append('observe')
        assert character == 'Vesper'
        assert self.calls[-2] == 'controllers_proof'
        return {'self': {'name': 'Vesper', 'guid': '102'},
            'cooking': {'scope': 'known_cooking_recipe_v1', 'pending': deepcopy(self.pending)}}
    def execute(self, character, action, **kwargs):
        identity = kwargs['request_id']
        self.calls.append(('execute', identity))
        self.executes.append((deepcopy(action), kwargs))
        if action['type'] == 'craft_recipe':
            return {**deepcopy(self.craft_result), 'request_id': identity}
        assert action == {'type': 'stop'} and character == 'Vesper'
        state = self.manager._state()
        assert state['state'] in {'preparing', 'releasing'}
        transition = next(self.manager._record(path.stem) for path in self.manager.receipt_root.glob('*.json')
            if self.manager._record(path.stem).get('native_cooking_stop', {}).get('stop_request_id') == identity)
        hook = transition['native_cooking_stop']
        assert hook['phase'] == 'dispatching'
        result = {'status': 'completed', 'request_id': identity, 'cooking_batch_stop': {
            'request_id': hook['request_id'], 'spell_id': hook['spell_id'],
            'batch_requested': hook['batch_requested'], 'further_casts_blocked': True, 'stop_requested': True}}
        self.cached[identity] = envelope(identity, result)
        if self.mode == 'timeout':
            error = RuntimeError('private diagnostics must not leak')
            error.code = 'timeout'
            raise error
        if self.mode == 'missing': return {'status': 'completed', 'request_id': identity}
        if self.mode == 'wrong': result['cooking_batch_stop']['request_id'] = operation()
        return result
    def action_result(self, character, identity):
        self.calls.append(('poll', identity))
        if identity not in self.cached:
            raise RuntimeError('not in fake cache')
        return deepcopy(self.cached[identity])


def setup(tmp_path, *, enabled=True):
    calls = []
    runtime, client = Runtime(calls), Client(calls)
    private = tmp_path / 'private'
    private.mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    manager = module.McpControlManager(runtime, client, control_path=tmp_path / 'control.json',
        receipt_root=private / 'receipts', lock_factory=locked, authorization_mode='lease_token',
        stop_crafting_on_transition=enabled)
    client.manager = manager
    return manager, runtime, client, calls


def test_native_stop_is_after_controller_proof_before_active_and_durable_before_dispatch(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending = craft(operation(), completed=2)
    identity = operation()
    lease = manager.take_over('owner', identity)
    assert lease['status'] == 'active'
    assert calls[:4] == ['snapshot', 'controllers_stop', 'controllers_proof', 'observe']
    hook = manager._record(identity)['native_cooking_stop']
    assert hook['phase'] == 'completed' and hook['proof'] == 'bound_stop_acknowledgement'
    assert len(client.executes) == 1
    assert client.executes[0] == ({'type': 'stop'}, {'request_id': hook['stop_request_id']})
    manager.take_over('owner', identity)
    assert len(client.executes) == 1


def test_handback_stops_queue_before_restore_and_transport_disconnect_retains_lease(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    lease = manager.take_over('owner', operation())
    client.pending = craft(operation(), completed=1)
    before = list(calls)
    assert manager.session_closed('owner')['status'] == 'lease_retained'
    assert calls == before
    identity = operation()
    returned = manager.hand_back('other-transport', lease['control_token'], identity)
    assert returned['status'] == 'released'
    assert calls.index('restore') > next(i for i, value in enumerate(calls) if isinstance(value, tuple)
        and value[0] == 'execute')
    assert manager._record(identity)['native_cooking_stop']['phase'] == 'completed'


def test_unproved_controllers_never_read_or_stop_native_batch(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    runtime.stopped = False
    assert manager.take_over('owner', operation())['status'] == 'preparing'
    assert calls == ['snapshot', 'controllers_stop', 'controllers_proof']


def test_timeout_keeps_preparing_then_restart_polls_original_child_without_redispatch(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending, client.mode = craft(operation()), 'timeout'
    identity = operation()
    first = manager.take_over('owner', identity)
    assert first['status'] == 'preparing' and 'control_token' not in first
    hook = manager._record(identity)['native_cooking_stop']
    assert hook['phase'] == 'unknown'
    assert 'private' not in json.dumps(first)
    restarted = module.McpControlManager(runtime, client, control_path=manager.control_path,
        receipt_root=manager.receipt_root, lock_factory=manager.lock_factory,
        authorization_mode='lease_token', stop_crafting_on_transition=True)
    client.manager = restarted
    final = restarted.take_over('owner', identity)
    assert final['status'] == 'active'
    assert ('poll', hook['stop_request_id']) in calls
    assert len(client.executes) == 1


def test_handback_unknown_does_not_restore_or_publish_released(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    lease = manager.take_over('owner', operation())
    client.pending, client.mode = craft(operation()), 'missing'
    identity = operation()
    result = manager.hand_back('owner', lease['control_token'], identity)
    assert result['status'] == manager.status()['state'] == 'releasing'
    assert result['available'] is False and 'restore' not in calls
    assert len(client.executes) == 1


def test_missing_stop_cache_still_allows_later_original_terminal_proof_without_resend(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending, client.mode = craft(operation()), 'timeout'
    original, identity = client.pending['request_id'], operation()
    assert manager.take_over('owner', identity)['status'] == 'preparing'
    client.cached.clear()
    client.cached[original] = envelope(original, craft(original, status='completed', completed=5))
    assert manager.take_over('owner', identity)['status'] == 'active'
    assert len(client.executes) == 1


@pytest.mark.parametrize('field,bad', [('spell_id', 66038), ('spell_id', True),
    ('batch_requested', 4), ('batch_requested', True), ('request_id', 'wrong'),
    ('further_casts_blocked', False), ('stop_requested', False)])
def test_invalid_stop_ack_cannot_authorize_transition(tmp_path, field, bad):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending = craft(operation())
    execute = client.execute
    def tampered(*args, **kwargs):
        result = execute(*args, **kwargs)
        result['cooking_batch_stop'][field] = bad
        return result
    client.execute = tampered
    assert manager.take_over('owner', operation())['status'] == 'preparing'


def test_foreign_stop_receipt_envelope_cannot_authorize_retry(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending, client.mode = craft(operation()), 'timeout'
    identity = operation()
    assert manager.take_over('owner', identity)['status'] == 'preparing'
    hook = manager._record(identity)['native_cooking_stop']
    client.cached[hook['stop_request_id']]['response']['id'] = operation()
    assert manager.take_over('owner', identity)['status'] == 'preparing'
    assert len(client.executes) == 1


@pytest.mark.parametrize('status,completed', [('completed', 5), ('failed', 2)])
def test_race_original_exact_terminal_batch_proves_no_queue(tmp_path, status, completed):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending, client.mode = craft(operation(), completed=1), 'missing'
    original = client.pending['request_id']
    client.cached[original] = envelope(original, craft(original, status=status, completed=completed),
        ok=status != 'failed')
    identity = operation()
    assert manager.take_over('owner', identity)['status'] == 'active'
    assert manager._record(identity)['native_cooking_stop']['proof'] == 'bound_terminal_batch_receipt'


@pytest.mark.parametrize('field,bad', [('request_id', 'other'), ('spell_id', 66038),
    ('batch_requested', 6), ('batch_completed', True), ('batch_remaining', 0),
    ('batch_confirmed_output_count', 0), ('outcome_uncertain', True), ('pending', True),
    ('current_cast', {'pending': True}), ('crafted', True)])
def test_wrong_or_uncertain_terminal_proof_never_releases_queue(tmp_path, field, bad):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending, client.mode = craft(operation()), 'missing'
    original = client.pending['request_id']
    result = craft(original, status='failed', completed=2)
    result[field] = bad
    client.cached[original] = envelope(original, result, ok=False)
    assert manager.take_over('owner', operation())['status'] == 'preparing'


@pytest.mark.parametrize('pending', [None, craft(str(uuid.uuid4()), requested=1)])
def test_no_batch_or_one_cast_needs_no_native_stop(tmp_path, pending):
    manager, runtime, client, calls = setup(tmp_path)
    client.pending = pending
    assert manager.take_over('owner', operation())['status'] == 'active'
    assert not client.executes


def test_status_does_not_observe_even_when_production_policy_enabled(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    manager.status()
    assert calls == []


def test_missing_native_cooking_snapshot_keeps_transition_held(tmp_path):
    manager, runtime, client, calls = setup(tmp_path)
    client.observe = lambda character: {'self': {'name': 'Vesper'}}
    assert manager.take_over('owner', operation())['status'] == 'preparing'
    assert not client.executes


def test_factory_enables_hook_and_constructs_inert_default_client(monkeypatch):
    captured = {}
    def factory(**kwargs):
        captured.update(kwargs)
        return captured
    monkeypatch.setattr(module, 'McpControlManager', factory)
    result = module.default_manager(None)
    assert result['stop_crafting_on_transition'] is True
    assert result['client'].__class__.__name__ == 'Client'
    explicit = object()
    assert module.default_manager(explicit)['client'] is explicit


def test_failed_partial_native_result_keeps_bound_counts_instead_of_error_blob(tmp_path):
    manager, runtime, client, calls = setup(tmp_path, enabled=False)
    lease = manager.take_over('owner', operation())
    identity = operation()
    client.craft_result = craft(identity)
    action = {'type': 'craft_recipe', 'spell_id': 37836, 'count': 5}
    assert manager.act('owner', lease['control_token'], identity, action)['status'] == 'accepted'
    final = craft(identity, status='failed', completed=2)
    client.cached[identity] = envelope(identity, final, ok=False)
    result = manager.action_result(identity)
    assert result['status'] == 'failed' and result['outcome_uncertain'] is False
    assert result['result']['batch_completed'] == 2 and result['result']['batch_confirmed_output_count'] == 2
    assert result['result']['crafted'] is False
    manager.action_result(identity)
    assert len([row for row in calls if isinstance(row, tuple) and row[0] == 'poll']) == 1


@pytest.mark.parametrize('field,bad', [('spell_id', True), ('batch_requested', True),
    ('batch_requested', 6), ('batch_completed', -1), ('batch_completed', 6), ('batch_remaining', 4),
    ('batch_confirmed_output_count', True), ('batch_confirmed_output_count', 99),
    ('expected_output_count_total', 4), ('pending', False), ('fenced', False),
    ('outcome_uncertain', True), ('crafted', True), ('action_type', 'cast'),
    ('request_id', 'other'), ('scope', 'fake'), ('output_item_id', True)])
def test_craft_receipt_rejects_unbound_or_invalid_counter_types(field, bad):
    identity = operation()
    record = {'operation_id': identity, 'request': {'action': {'type': 'craft_recipe', 'spell_id': 37836, 'count': 5}}}
    result = craft(identity)
    result[field] = bad
    assert not module.McpControlManager._craft_valid_result(record, result)


def test_default_one_cast_legacy_receipt_remains_valid():
    identity = operation()
    record = {'operation_id': identity, 'request': {'action': {'type': 'craft_recipe', 'spell_id': 37836}}}
    result = {'scope': 'known_cooking_recipe_v1', 'request_id': identity, 'action_type': 'craft_recipe',
        'spell_id': 37836, 'output_item_id': 30816, 'expected_output_count': 1,
        'status': 'completed', 'crafted': True, 'output_count_delta': 1}
    assert module.McpControlManager._craft_valid_result(record, result)

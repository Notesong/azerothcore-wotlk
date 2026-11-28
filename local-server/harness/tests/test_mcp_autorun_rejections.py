"""Exact early autorun rejections never masquerade as paid travel or crafting."""
from contextlib import contextmanager
from copy import deepcopy
import uuid

import pytest

from presence_acore.client import BridgeError
from presence_acore.mcp_control import ControlError, McpControlManager


CODE = 'autorun_execution_reserved'
TAXI = {'type': 'taxi_start', 'target_guid': '99', 'taxi_menu_id': 'a'*32, 'destination_node_id': 82}
REZ = {'type': 'resurrection_respond', 'resurrection_offer_id': 'b'*32, 'caster_guid': '77', 'choice': 'accept'}
CRAFT = {'type': 'craft_recipe', 'spell_id': 37836, 'count': 2}


def operation():
    return str(uuid.uuid4())


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self):
        self.calls, self.queries = [], []
        self.failure = 'timeout'
        self.cached = None
        self.error_id = None
        self.error_code = CODE

    def execute(self, character, action, **kwargs):
        identity = kwargs['request_id']
        self.calls.append((character, deepcopy(action), dict(kwargs)))
        if self.failure == 'timeout':
            raise BridgeError('timeout', 'offline timeout', request_id=identity)
        if self.failure == 'rejected':
            raise BridgeError(self.error_code, 'offline rejection',
                request_id=identity if self.error_id is None else self.error_id)
        if self.failure == 'unbound':
            raise ControlError(self.error_code)
        return {'status': 'completed'}

    def action_result(self, character, identity):
        self.queries.append(identity)
        if self.cached is None:
            raise BridgeError('timeout', 'offline unavailable', request_id=identity)
        return deepcopy(self.cached)


def manager(tmp_path, client):
    (tmp_path/'private').mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    return McpControlManager(Runtime(), client, control_path=tmp_path/'control.json',
        receipt_root=tmp_path/'private/receipts', lock_factory=locked, authorization_mode='lease_token')


def rejected(identity, action, result=None):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': False, 'error': {'code': CODE, 'message': 'Stop first.'},
        'result': {} if result is None else result}}


def typed_rejection(identity, action):
    base = {'operation': action['type'], 'request_id': identity,
        **{key: value for key, value in action.items() if key != 'type'},
        'status': 'failed', 'phase': 'rejected', 'reason': CODE, 'pending': False, 'terminal': True}
    if action['type'] == 'taxi_start':
        return {**base, 'arrived': False, 'persistent': False}
    return {**base, 'recovered': False, 'declined': False, 'response_dispatched': False,
        'alive_after': False, 'is_ghost_after': True}


def test_bound_immediate_taxi_rejection_is_terminal_durable_and_never_resent(tmp_path):
    client = Client(); client.failure = 'rejected'
    control = manager(tmp_path, client)
    lease = control.take_over('first', operation())
    identity = operation()
    first = control.act('second', lease['control_token'], identity, TAXI)
    assert first['status'] == 'failed' and first['outcome_uncertain'] is False
    assert first['resolution'] == 'original_request_rejected'
    assert 'result' not in first  # no fabricated arrival/flight
    restarted = manager(tmp_path, client)
    assert restarted.status().get('pending_taxi_operation_id') is None
    assert restarted.act('third', lease['control_token'], identity, TAXI) == first
    assert restarted.action_result(identity) == first and client.queries == []
    client.failure = None
    restarted.act('third', lease['control_token'], operation(), {'type': 'stop'})
    assert len(client.calls) == 2 and client.calls[0][2]['request_id'] == identity


@pytest.mark.parametrize('failure,error_id,error_code', [
    ('rejected', '', CODE), ('rejected', 'different', CODE),
    ('unbound', None, CODE), ('rejected', None, 'action_failed'),
])
def test_unbound_or_other_immediate_taxi_failure_cannot_clear_global_fence(tmp_path, failure, error_id, error_code):
    client = Client(); client.failure, client.error_id, client.error_code = failure, error_id, error_code
    control = manager(tmp_path, client); lease = control.take_over('owner', operation()); identity = operation()
    control.act('owner', lease['control_token'], identity, TAXI)
    assert control.status()['pending_taxi_operation_id'] == identity
    with pytest.raises(ControlError, match='taxi_start_unresolved'):
        control.act('owner', lease['control_token'], operation(), {'type': 'stop'})
    assert len(client.calls) == 1


@pytest.mark.parametrize('key,value', [
    ('character', 'Other'), ('operation_id', 'different'), ('request_id', 'different'),
    ('action_type', 'stop'), ('status', 'unknown'), ('outcome_uncertain', True),
    ('error', 'timeout'), ('resolution', 'unverified'),
])
def test_durable_taxi_rejection_proof_checks_each_original_binding(tmp_path, key, value):
    client = Client(); client.failure = 'rejected'
    control = manager(tmp_path, client); lease = control.take_over('owner', operation()); identity = operation()
    control.act('owner', lease['control_token'], identity, TAXI)
    record = control._record(identity)
    assert control._taxi_terminal(record)
    record['response'][key] = value
    assert not control._taxi_terminal(record)


@pytest.mark.parametrize('action', [TAXI, REZ])
def test_timeout_then_actual_typed_wrapper_rejection_resolves_only_original_uuid(tmp_path, action):
    client = Client(); control = manager(tmp_path, client)
    lease = control.take_over('owner', operation()); identity = operation()
    assert control.act('owner', lease['control_token'], identity, action)['outcome_uncertain'] is True
    client.cached = rejected(identity, action, typed_rejection(identity, action))
    resolved = control.action_result(identity)
    assert resolved['status'] == 'failed' and resolved['outcome_uncertain'] is False
    assert resolved['result']['request_id'] == identity
    if action == TAXI:
        assert resolved['result']['arrived'] is False
        assert control.status().get('pending_taxi_operation_id') is None
    else:
        assert resolved['result']['recovered'] is False
    assert control.act('other', lease['control_token'], identity, action) == resolved
    assert len(client.calls) == 1 and client.queries == [identity]


@pytest.mark.parametrize('mutation', ['id', 'character', 'request_id', 'empty_result'])
def test_taxi_timeout_mismatched_or_untyped_rejection_stays_globally_fenced(tmp_path, mutation):
    client = Client(); control = manager(tmp_path, client)
    lease = control.take_over('owner', operation()); identity = operation()
    control.act('owner', lease['control_token'], identity, TAXI)
    client.cached = rejected(identity, TAXI, typed_rejection(identity, TAXI))
    if mutation == 'request_id':
        client.cached['request_id'] = operation()
    elif mutation == 'empty_result':
        client.cached['response']['result'] = {}
    else:
        client.cached['response'][mutation] = 'Other'
    assert control.action_result(identity)['outcome_uncertain'] is True
    assert control.status()['pending_taxi_operation_id'] == identity
    with pytest.raises(ControlError, match='taxi_start_unresolved'):
        control.act('owner', lease['control_token'], operation(), {'type': 'stop'})
    assert len(client.calls) == 1


def test_craft_timeout_then_exact_predispatch_rejection_is_failed_without_product_claim(tmp_path):
    client = Client(); control = manager(tmp_path, client)
    lease = control.take_over('owner', operation()); identity = operation()
    control.act('owner', lease['control_token'], identity, CRAFT)
    client.cached = rejected(identity, CRAFT)
    resolved = manager(tmp_path, client).action_result(identity)
    assert resolved['status'] == 'failed' and resolved['outcome_uncertain'] is False
    assert resolved['resolution'] == 'original_request_rejected' and resolved['result'] == {}
    assert 'crafted' not in resolved and 'output_count_delta' not in resolved
    assert control.act('other', lease['control_token'], identity, CRAFT) == resolved
    assert len(client.calls) == 1 and client.queries == [identity]


@pytest.mark.parametrize('change', [
    lambda value: value.update(request_id='wrong'),
    lambda value: value['response'].update(id='wrong'),
    lambda value: value['response'].update(character='Other'),
    lambda value: value['response'].update(ok=True),
    lambda value: value['response'].update(pending=True),
    lambda value: value['response'].update(fenced=True),
    lambda value: value['response'].update(outcome_uncertain=True),
    lambda value: value['response'].update(result={'status': 'accepted'}),
    lambda value: value['response']['error'].update(code='unknown_request'),
    lambda value: value['response']['error'].update(code='action_failed'),
    lambda value: value['response']['error'].update(pending=True),
    lambda value: value['response']['error'].update(fenced=True),
    lambda value: value['response']['error'].update(outcome_uncertain=True),
    lambda value: value['response']['error'].update(outcome_uncertain='false'),
    lambda value: value['response']['error'].update(status='accepted'),
    lambda value: value['response']['error'].update(request_id='wrong'),
    lambda value: value['response']['error'].update(action_type='stop'),
])
def test_craft_unknown_or_contradictory_rejection_never_becomes_terminal(tmp_path, change):
    client = Client(); control = manager(tmp_path, client)
    lease = control.take_over('owner', operation()); identity = operation()
    control.act('owner', lease['control_token'], identity, CRAFT)
    client.cached = rejected(identity, CRAFT); change(client.cached)
    resolved = control.action_result(identity)
    assert resolved['outcome_uncertain'] is True and resolved['status'] == 'unknown'
    assert 'crafted' not in resolved and len(client.calls) == 1

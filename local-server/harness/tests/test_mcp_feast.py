"""Closed feast-chair requests and original UUID receipts; no realm/model calls."""
from contextlib import contextmanager
from copy import deepcopy
import json
import uuid

import pytest

from presence_acore.mcp_actions import ACTION_SCHEMA, normalize_action
from presence_acore.mcp_control import ControlError, McpControlManager
from presence_acore.mcp_server import _additional_tools


CHAIR = '17379391544393472000'
ACTIONS = ({'type': 'vehicle_board', 'target_guid': CHAIR},
    {'type': 'vehicle_action', 'vehicle_guid': CHAIR, 'action_slot': 2},
    {'type': 'vehicle_exit', 'vehicle_guid': CHAIR})


@pytest.mark.parametrize('action', ACTIONS)
def test_vehicle_choices_are_closed_and_keep_only_the_observed_chair_and_slot(action):
    assert normalize_action(action) == action
    schema = next(row for row in ACTION_SCHEMA['oneOf'] if row['properties']['type']['const'] == action['type'])
    assert set(schema['properties']) == set(action) and set(schema['required']) == set(action)
    assert schema['additionalProperties'] is False
    for field in set(action) - {'type'}:
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action({key: value for key, value in action.items() if key != field})
    for field in ('spell_id', 'caster_guid', 'count', 'x', 'y', 'z', 'map_id', 'seat', 'force', 'character', 'pass_food'):
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action({**action, field: 1})


@pytest.mark.parametrize('action', ACTIONS)
@pytest.mark.parametrize('value', [None, True, 42, '', '0', '01', '-1', '+1', ' 42', '42 ',
    '١٢٣', '18446744073709551616'])
def test_vehicle_guid_is_one_exact_nonzero_uint64_decimal_string(action, value):
    key = 'target_guid' if action['type'] == 'vehicle_board' else 'vehicle_guid'
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**action, key: value})


@pytest.mark.parametrize('slot', [None, True, False, -1, 0, 1, 7, 2.0, 2.5, '2', 4294967296])
def test_pass_food_and_noninteger_or_out_of_bar_slots_are_not_transport_actions(slot):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTIONS[1], 'action_slot': slot})


@pytest.mark.parametrize('slot', range(2, 7))
def test_only_the_five_native_food_bar_slots_are_representable(slot):
    assert normalize_action({**ACTIONS[1], 'action_slot': slot})['action_slot'] == slot


def test_discovery_grounds_seats_and_progress_without_equating_call_count_to_eating():
    description = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for phrase in ('vehicle_board(target_guid)', 'vehicle_action(vehicle_guid, action_slot)',
        'vehicle_exit(vehicle_guid)', 'pilgrims_feast_v1', 'feast.nearby_chairs/current_chair',
        'food_progress', 'spirit_of_sharing', 'quest_objectives', 'action_slot 2..6',
        'slot 1 PassFood is excluded', 'normal ownership', 'cooldown', 'original operation_id',
        '25 requests do not prove 25 servings', 'eaten:null', 'food_stack_delta',
        'never retry uncertain crafting', 'destroy_item'):
        assert phrase in description, phrase


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self):
        self.calls, self.queries, self.error, self.cached = [], [], None, None
        self.result = {'status': 'accepted', 'scope': 'pilgrims_feast_v1', 'pending': True,
            'boarded': None, 'eaten': None, 'exited': None, 'food_stack_delta': 0}
    def execute(self, character, action, **kwargs):
        self.calls.append((character, deepcopy(action), dict(kwargs)))
        if self.error:
            raise self.error
        return {**deepcopy(self.result), 'action_type': action['type'], 'request_id': kwargs['request_id']}
    def action_result(self, character, identity):
        self.queries.append((character, identity))
        if self.cached is None:
            raise RuntimeError('offline unavailable result')
        return deepcopy(self.cached)


def manager(tmp_path, client=None):
    private = tmp_path / 'private'; private.mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    client = client or Client()
    return McpControlManager(Runtime(), client, control_path=tmp_path / 'control.json',
        receipt_root=private / 'receipts', lock_factory=locked, authorization_mode='lease_token'), client


def operation(): return str(uuid.uuid4())


def native_result(identity, action, **state):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': True, 'result': {'request_id': identity,
            'scope': 'pilgrims_feast_v1', 'action_type': action['type'], **state}}}


@pytest.mark.parametrize('action', ACTIONS)
def test_three_transports_reuse_one_exact_vehicle_request_and_pending_is_not_success(tmp_path, action):
    control, client = manager(tmp_path); lease = control.take_over('transport-one', operation())
    identity = operation()
    first = control.act('transport-two', lease['control_token'], identity, action, observed_sequence=57)
    assert first['status'] == 'accepted' and first['result']['pending'] is True
    assert all(first['result'][key] is None for key in ('boarded', 'eaten', 'exited'))
    assert control.act('transport-three', lease['control_token'], identity, action, observed_sequence=57) == first
    assert client.calls == [('Vesper', action, {'request_id': identity, 'observed_sequence': 57})]
    conflicting = {**action, ('target_guid' if action['type'] == 'vehicle_board' else 'vehicle_guid'): '42'}
    with pytest.raises(ControlError, match='operation_id_conflict'):
        control.act('transport-three', lease['control_token'], identity, conflicting, observed_sequence=57)
    with pytest.raises(ControlError, match='control_not_owned'):
        control.act('other', 'f' * 64, operation(), action)
    client.cached = native_result(identity, action, status='completed', pending=False,
        boarded=action['type'] == 'vehicle_board', exited=action['type'] == 'vehicle_exit',
        eaten=True if action['type'] == 'vehicle_action' else None, food_stack_delta=1 if action['type'] == 'vehicle_action' else 0)
    completed = control.action_result(identity)
    assert completed['status'] == 'completed'
    assert control.act('transport-three', lease['control_token'], identity, action, observed_sequence=57) == completed
    assert len(client.calls) == 1


@pytest.mark.parametrize('action', ACTIONS)
def test_uncertain_vehicle_action_survives_restart_without_replay_or_synthetic_servings(tmp_path, action):
    control, client = manager(tmp_path); lease = control.take_over('transport-one', operation())
    client.error = RuntimeError('private fake connection detail'); client.error.code = 'timeout'
    identity = operation()
    first = control.act('transport-two', lease['control_token'], identity, action)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    assert 'private fake' not in json.dumps(first)
    restarted, _ = manager(tmp_path, client)
    assert restarted.act('transport-three', lease['control_token'], identity, action) == first
    assert restarted.action_result(identity)['outcome_uncertain'] is True
    client.cached = native_result(identity, action, status='completed', phase='cast_completed', pending=False,
        cast_emitted=True, eaten=None, food_stack_before=5, food_stack_after=5, food_stack_delta=0)
    resolved = restarted.action_result(identity)
    assert resolved['result']['eaten'] is None and resolved['result']['food_stack_delta'] == 0
    assert restarted.act('transport-four', lease['control_token'], identity, action) == resolved
    assert len(client.calls) == 1

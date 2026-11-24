"""Exact direct-control discard requests and durable receipts; offline fakes only."""
from contextlib import contextmanager
from copy import deepcopy
import json
import uuid

import pytest

from presence_acore.mcp_actions import ACTION_SCHEMA, normalize_action
from presence_acore.mcp_control import ControlError, McpControlManager
from presence_acore.mcp_server import _additional_tools


ACTION = {'type': 'destroy_item', 'item_guid': '4611686018429209808', 'count': 1000}


@pytest.mark.parametrize('guid', [None, True, 42, '', '0', '01', '-1', '+1', ' 42', '42 ',
    '4.2', '4e2', '١٢٣', '18446744073709551616'])
def test_destroy_requires_exact_canonical_item_instance(guid):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, 'item_guid': guid})


@pytest.mark.parametrize('count', [None, True, False, 0, -1, 1.0, '1000', 4294967296])
def test_count_must_be_an_explicit_positive_uint32(count):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, 'count': count})


@pytest.mark.parametrize('extra', [{'target_guid': '102'}, {'item_id': 2512}, {'bag': 0},
    {'slot': 23}, {'character': 'Other'}, {'confirm': True}, {'force': True}])
def test_destroy_does_not_accept_alternate_item_addressing_or_extra_controls(extra):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, **extra})


@pytest.mark.parametrize('value', [{'type': 'destroy_item'},
    {'type': 'destroy_item', 'item_guid': ACTION['item_guid']},
    {'type': 'destroy_item', 'count': 1}, {**ACTION, 'type': 'drop_item'},
    {**ACTION, 'type': 'discard_item'}])
def test_closed_action_requires_both_item_guid_and_count(value):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action(value)


@pytest.mark.parametrize('count', [1, 255, 256, 1000, 4294967295])
def test_schema_preserves_large_exact_counts_for_native_whole_stack_validation(count):
    # Whole stacks can exceed the packet's partial-count byte. Native handles that distinction.
    assert normalize_action({**ACTION, 'count': count}) == {**ACTION, 'count': count}


def test_schema_and_discovery_preserve_potions_and_explain_irreversibility_receipts():
    row = next(row for row in ACTION_SCHEMA['oneOf']
        if row['properties']['type']['const'] == 'destroy_item')
    assert row['required'] == ['type', 'item_guid', 'count']
    assert set(row['properties']) == {'type', 'item_guid', 'count'}
    assert row['properties']['count'] == {'type': 'integer', 'minimum': 1, 'maximum': 4294967295}
    assert row['additionalProperties'] is False
    description = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for text in ('destroy_item(item_guid,count)', 'irreversibly', 'explicitly chosen', 'observed count',
        'original receipt', 'new operation_id', 'direct MCP', 'utility potion/elixir/flask'):
        assert text in description


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self):
        self.calls, self.queries = [], []
        self.error, self.cached = None, None

    def execute(self, character, action, **kwargs):
        self.calls.append((character, deepcopy(action), dict(kwargs)))
        if self.error:
            raise self.error
        return {'status': 'completed', 'request_id': kwargs['request_id'],
            'action_type': 'destroy_item', 'item_guid': action['item_guid'],
            'requested_count': action['count'], 'destroyed_count': action['count'], 'remaining_count': 0}

    def action_result(self, character, request_id):
        self.queries.append((character, request_id))
        if self.cached is None:
            raise RuntimeError('fake original result unavailable')
        return deepcopy(self.cached)


def manager(tmp_path, client=None):
    private = tmp_path / 'private'
    private.mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    client = client or Client()
    return McpControlManager(Runtime(), client, control_path=tmp_path / 'control.json',
        receipt_root=private / 'receipts', lock_factory=locked, authorization_mode='lease_token'), client


def operation():
    return str(uuid.uuid4())


def test_three_transports_share_one_lease_and_replay_exact_receipt_without_destroying_twice(tmp_path):
    control, client = manager(tmp_path)
    lease = control.take_over('transport-one', operation())
    identity = operation()
    first = control.act('transport-two', lease['control_token'], identity, ACTION, observed_sequence=19)
    assert first['status'] == 'completed'
    assert first['result']['destroyed_count'] == 1000
    assert control.act('transport-three', lease['control_token'], identity, ACTION, observed_sequence=19) == first
    assert len(client.calls) == 1
    assert client.calls[0] == ('Vesper', ACTION, {'request_id': identity, 'observed_sequence': 19})
    assert control.action_result(identity) == first
    assert client.queries == []


@pytest.mark.parametrize('changed', [{**ACTION, 'count': 999}, {**ACTION, 'item_guid': '500'},
    {'type': 'inspect_item', 'item_guid': ACTION['item_guid']}])
def test_same_operation_cannot_change_item_count_or_action(tmp_path, changed):
    control, client = manager(tmp_path)
    lease = control.take_over('transport-one', operation())
    identity = operation()
    control.act('transport-two', lease['control_token'], identity, ACTION)
    with pytest.raises(ControlError, match='operation_id_conflict'):
        control.act('transport-three', lease['control_token'], identity, changed)
    assert len(client.calls) == 1


def test_timed_out_discard_is_durable_and_only_original_receipt_can_resolve_it(tmp_path):
    control, client = manager(tmp_path)
    lease = control.take_over('transport-one', operation())
    error = RuntimeError('fake private transport detail must not leak')
    error.code = 'timeout'
    client.error = error
    identity = operation()
    first = control.act('transport-two', lease['control_token'], identity, ACTION, observed_sequence=19)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    assert 'private transport detail' not in json.dumps(first)
    restarted, _ = manager(tmp_path, client)
    assert restarted.act('transport-three', lease['control_token'], identity, ACTION, observed_sequence=19) == first
    missing = restarted.action_result(identity)
    assert missing['outcome_uncertain'] is True and missing['resolution_error'] == 'original_result_unavailable'
    assert len(client.calls) == 1
    result = {'status': 'completed', 'request_id': identity, 'action_type': 'destroy_item',
        'item_guid': ACTION['item_guid'], 'requested_count': 1000, 'destroyed_count': 1000, 'remaining_count': 0}
    client.cached = {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': True, 'result': result}}
    resolved = restarted.action_result(identity)
    assert resolved['status'] == 'completed' and resolved['outcome_uncertain'] is False
    assert resolved['result'] == result
    assert restarted.act('transport-four', lease['control_token'], identity, ACTION, observed_sequence=19) == resolved
    assert len(client.calls) == 1

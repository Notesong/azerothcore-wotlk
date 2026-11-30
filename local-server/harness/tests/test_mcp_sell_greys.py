"""Offline schema and original-operation tests for the native grey-sale batch."""
from copy import deepcopy
import json

import pytest

from presence_acore import mcp_control as module
from presence_acore.mcp_actions import JSON_SCHEMA, normalize_action
from test_mcp_control import operation, setup, take


ACTION = {'type': 'sell_greys', 'target_guid': '17379391248929936559'}


@pytest.mark.parametrize('identity', ['1', '42', '18446744073709551615'])
def test_closed_batch_action_uses_only_exact_vendor_guid(identity):
    action = {**ACTION, 'target_guid': identity}
    assert normalize_action(action) == action
    schema = next(row for row in JSON_SCHEMA['oneOf'] if row['properties']['type']['const'] == 'sell_greys')
    assert set(schema['properties']) == {'type', 'target_guid'}
    assert set(schema['required']) == {'type', 'target_guid'}
    assert schema['additionalProperties'] is False


@pytest.mark.parametrize('identity', [None, True, 42, '', '0', '00', '01', '-1', '+1', ' 42', '42 ',
    '42\n', '١٢٣', '4.2', '4e2', '0x2a', '18446744073709551616'])
def test_batch_rejects_missing_or_unobserved_vendor_identity(identity):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, 'target_guid': identity})


@pytest.mark.parametrize('field', ['item_guid', 'item_id', 'count', 'quality', 'include_green', 'force',
    'bag', 'slot', 'character', 'operation_id', 'owner_session', 'authorization_mode'])
def test_batch_has_no_quality_item_or_privilege_overrides(field):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, field: 1})


@pytest.mark.parametrize('action', [{'type': 'sell_greys'}, {'type': 'sell_grays', 'target_guid': '42'},
    {'type': 'sell_all', 'target_guid': '42'}])
def test_batch_rejects_unimplemented_aliases(action):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action(action)


@pytest.mark.parametrize('status', ['completed', 'unknown'])
def test_bulk_sale_preserves_one_operation_and_actual_partial_receipt(setup, status):
    manager, _, client = setup
    lease = take(setup)
    op = operation()
    result = {'request_id': op, 'action_type': 'sell_greys', 'status': status, 'partial': True,
        'scope': 'native_sell_greys_v1', 'actor_guid': '1060', 'character': 'Vesper',
        'target_guid': ACTION['target_guid'], 'sold_stacks': 2, 'sold_items': 601, 'received': 17,
        'bag_capacity_before': {'general_free_slots': 0}, 'bag_capacity_after': {'general_free_slots': 1},
        'results': [{'item_guid': '91', 'requested_count': 600, 'sold_count': 600, 'status': 'completed'},
                  {'item_guid': '92', 'requested_count': 1, 'sold_count': 1, 'status': 'completed'},
                  {'item_guid': '93', 'requested_count': 1, 'sold_count': 0, 'status': 'failed'}]}
    captured = []
    client.execute = lambda *args, **kwargs: captured.append((args, kwargs)) or deepcopy(result)
    first = manager.act('sdk-owner', lease['control_token'], op, ACTION, 31)
    assert first['result'] == result and first['status'] == status
    assert first['outcome_uncertain'] is (status == 'unknown')
    assert first['result']['bag_capacity_after']['general_free_slots'] == 1
    assert manager.act('sdk-owner', lease['control_token'], op, ACTION, 31) == first
    assert len(captured) == 1
    assert captured[0] == (('Vesper', ACTION), {'request_id': op, 'observed_sequence': 31})
    with pytest.raises(module.ControlError, match='operation_id_conflict'):
        manager.act('sdk-owner', lease['control_token'], op, {**ACTION, 'target_guid': '42'}, 31)


def test_unknown_bulk_sale_survives_manager_reopen_and_only_queries_original_uuid(setup):
    manager, runtime, client = setup
    lease = take(setup)
    op = operation()
    error = RuntimeError('private-message-must-not-leak')
    error.code = 'timeout'
    client.error = error
    first = manager.act('sdk-owner', lease['control_token'], op, ACTION)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    assert 'private-message' not in json.dumps(first)
    reopened = module.McpControlManager(runtime, client, control_path=manager.control_path,
        receipt_root=manager.receipt_root, lock_factory=manager.lock_factory)
    assert reopened.act('sdk-owner', lease['control_token'], op, ACTION) == first
    assert len(client.calls) == 1
    client.error = None
    native = {'request_id': op, 'action_type': 'sell_greys', 'status': 'completed',
        'target_guid': ACTION['target_guid'], 'partial': True, 'sold_stacks': 1, 'received': 11}
    client.cached = {'request_id': op, 'response': {'v': 1, 'id': op, 'op': 'action',
        'character': 'Vesper', 'ok': True, 'result': native}}
    final = reopened.action_result(op)
    assert final['status'] == 'completed' and final['result'] == native
    assert final['outcome_uncertain'] is False
    assert len([row for row in client.calls if row[0] == 'execute']) == 1
    assert client.calls[-1] == ('result', 'Vesper', op)


def test_bulk_sale_still_requires_current_control_owner(setup):
    manager, _, client = setup
    lease = take(setup)
    with pytest.raises(module.ControlError, match='control_not_owned'):
        manager.act('other-session', lease['control_token'], operation(), ACTION)
    assert client.calls == []

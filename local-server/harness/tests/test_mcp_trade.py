"""Offline normal-player trade contracts and receipts; no game/provider calls."""
from contextlib import contextmanager
import base64
import json
import socket
import uuid

import pytest

from presence_acore.event_wait import FILTERS, wait_events
from presence_acore.mcp_actions import JSON_SCHEMA, normalize_action
from presence_acore.mcp_control import ControlError, McpControlManager


KINDS = ('trade_begin', 'trade_accept', 'trade_unaccept', 'trade_cancel')
OFFER = {'target_guid': '42', 'trade_id': '18446744073709551615', 'trade_revision': 7}
OUTBOUND = (
    {'type': 'trade_offer_item', **OFFER, 'item_guid': '18446744073709551615', 'count': 3, 'trade_slot': 0},
    {'type': 'trade_offer_money', **OFFER, 'amount_copper': 2147483646},
    {'type': 'trade_clear_item', **OFFER, 'trade_slot': 5},
)


@pytest.mark.parametrize('kind', KINDS)
def test_trade_contract_carries_exact_partner_transaction_and_offer(kind):
    value = {'type': kind, **OFFER}
    assert normalize_action(value) == value
    schema = next(row for row in JSON_SCHEMA['oneOf'] if row['properties']['type']['const'] == kind)
    assert set(schema['required']) == set(value)
    assert schema['additionalProperties'] is False


@pytest.mark.parametrize('field,value', [('target_guid', 42), ('target_guid', '0'),
    ('trade_id', 1), ('trade_id', '01'), ('trade_id', '0'), ('trade_id', '١٢٣'),
    ('trade_id', '18446744073709551616'), ('trade_revision', '7'), ('trade_revision', True),
    ('trade_revision', 7.0), ('trade_revision', 0), ('trade_revision', 0x100000000)])
def test_trade_contract_rejects_coerced_or_out_of_range_identity(field, value):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({'type': 'trade_accept', **OFFER, field: value})


def test_trade_contract_rejects_missing_fields_and_unsupported_transfer_shortcuts():
    for field in OFFER:
        value = {'type': 'trade_accept', **OFFER}
        del value[field]
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action(value)
    for value in ({'type': 'trade_set_item', **OFFER, 'item_guid': '99'},
                  {'type': 'trade_accept', **OFFER, 'money': 100},
                  {'type': 'trade_accept', **OFFER, 'character': 'Other'}):
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action(value)


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self): self.calls = []
    def execute(self, character, action, **kwargs):
        self.calls.append((character, action, kwargs))
        return {'status': 'completed', 'outcome': 'awaiting_partner_acceptance', 'transfer_completed': False}


def test_mcp_forwarding_preserves_consent_receipt_and_replays_same_operation_once(tmp_path):
    private = tmp_path/'private'
    private.mkdir()
    @contextmanager
    def locked(): yield
    client = Client()
    manager = McpControlManager(Runtime(), client, control_path=tmp_path/'control.json',
        receipt_root=private/'receipts', lock_factory=locked)
    lease = manager.take_over('test-sdk-session', str(uuid.uuid4()))
    operation_id = str(uuid.uuid4())
    value = {'type': 'trade_accept', **OFFER}
    result = manager.act('test-sdk-session', lease['control_token'], operation_id, value, observed_sequence=9)
    assert result['result']['outcome'] == 'awaiting_partner_acceptance'
    assert result['result']['transfer_completed'] is False
    manager.act('test-sdk-session', lease['control_token'], operation_id, value, observed_sequence=9)
    assert len(client.calls) == 1
    assert client.calls[0][1] == value


@pytest.mark.parametrize('kind', sorted(FILTERS['trade_change']))
def test_trade_wait_wakes_on_actual_native_event_and_returns_fresh_snapshot(kind):
    epoch = 'a'*32
    event = {'type': kind, 'payload': {'trade_id': OFFER['trade_id'], 'revision': 7}}
    class Journal:
        def request(self, op, character, **kwargs):
            return {'schema': 'native-event-journal/v1', 'cursor': epoch+':1', 'events': [event],
                    'gap': False, 'reset': False, 'has_more': False}
    calls = []
    result = wait_events(Journal(), lambda: calls.append('observe') or {'sequence': 10},
                         since=epoch+':0', event_types=['trade_change'])
    assert result['events'] == [event]
    assert result['wake_reason'] == 'event'
    assert result['snapshot'] == {'sequence': 10}
    assert calls == ['observe']


@pytest.mark.parametrize('value', OUTBOUND)
def test_outbound_trade_schema_requires_all_exact_fields_without_coercion(value):
    assert normalize_action(value) == value
    schema = next(row for row in JSON_SCHEMA['oneOf'] if row['properties']['type']['const'] == value['type'])
    assert set(schema['required']) == set(value)
    assert schema['additionalProperties'] is False
    for field in value:
        if field == 'type':
            continue
        missing = {key: entry for key, entry in value.items() if key != field}
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action(missing)
    for extra in ('character', 'bag', 'slot', 'spell_id', 'account', 'money'):
        with pytest.raises(ValueError, match='invalid_action'):
            normalize_action({**value, extra: 1})


@pytest.mark.parametrize('value', OUTBOUND)
@pytest.mark.parametrize('field,bad', [('target_guid', 42), ('target_guid', '0'),
    ('trade_id', '01'), ('trade_id', '18446744073709551616'), ('trade_revision', True),
    ('trade_revision', 0), ('trade_revision', 7.0), ('trade_revision', '7')])
def test_outbound_trade_rejects_invalid_partner_transaction_or_revision(value, field, bad):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**value, field: bad})


@pytest.mark.parametrize('field,bad', [('item_guid', 99), ('item_guid', '0'), ('item_guid', '01'),
    ('item_guid', '18446744073709551616'), ('item_guid', '١٢٣'),
    ('count', 0), ('count', -1), ('count', True), ('count', 3.0), ('count', '3'),
    ('count', 4294967296), ('trade_slot', -1), ('trade_slot', 6), ('trade_slot', True),
    ('trade_slot', 0.0), ('trade_slot', '0')])
def test_outbound_item_rejects_invalid_guid_count_or_transfer_slot(field, bad):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**OUTBOUND[0], field: bad})


@pytest.mark.parametrize('bad', [-1, 2147483647, 2147483648, True, 2.0, '2', float('nan'), float('inf')])
def test_outbound_money_rejects_invalid_copper_amount(bad):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**OUTBOUND[1], 'amount_copper': bad})


def test_outbound_schema_allows_explicit_zero_money_and_last_transfer_slot():
    assert normalize_action({**OUTBOUND[1], 'amount_copper': 0})['amount_copper'] == 0
    assert normalize_action({**OUTBOUND[0], 'trade_slot': 5})['trade_slot'] == 5
    assert normalize_action({**OUTBOUND[2], 'trade_slot': 0})['trade_slot'] == 0


@pytest.fixture
def outbound_manager(tmp_path):
    private = tmp_path/'private'
    private.mkdir()
    @contextmanager
    def locked():
        yield
    client = Client()
    manager = McpControlManager(Runtime(), client, control_path=tmp_path/'control.json',
        receipt_root=private/'receipts', lock_factory=locked, authorization_mode='lease_token')
    lease = manager.take_over('original-transport', str(uuid.uuid4()))
    return manager, client, lease['control_token']


@pytest.mark.parametrize('value', OUTBOUND)
def test_outbound_actions_share_lease_and_durable_operation_receipt(value, outbound_manager):
    manager, client, token = outbound_manager
    operation_id = str(uuid.uuid4())
    result = manager.act('next-transport', token, operation_id, value, observed_sequence=9)
    assert result['status'] == 'completed'
    assert result['result']['transfer_completed'] is False
    assert manager.act('third-transport', token, operation_id, value, observed_sequence=9) == result
    assert len(client.calls) == 1
    assert client.calls[0] == ('Vesper', value, {'request_id': operation_id, 'observed_sequence': 9})
    with pytest.raises(ControlError, match='operation_id_conflict'):
        manager.act('next-transport', token, operation_id, {**value, 'trade_revision': 8}, observed_sequence=9)
    assert len(client.calls) == 1


@pytest.mark.parametrize('value', OUTBOUND)
def test_outbound_rejects_missing_or_wrong_lease_capability(value, outbound_manager):
    manager, client, token = outbound_manager
    for bad in ('', 'a'*64 if token != 'a'*64 else 'b'*64):
        with pytest.raises(ControlError, match='invalid_control_token|control_not_owned'):
            manager.act('next-transport', bad, str(uuid.uuid4()), value)
    assert client.calls == []


@pytest.mark.parametrize('value', OUTBOUND)
def test_outbound_unknown_is_never_resent_and_resolves_original_receipt(value, outbound_manager):
    manager, client, token = outbound_manager
    operation_id = str(uuid.uuid4())
    def timeout(character, action, **kwargs):
        client.calls.append((character, action, kwargs))
        error = RuntimeError('private transport details')
        error.code = 'timeout'
        raise error
    client.execute = timeout
    first = manager.act('transport', token, operation_id, value)
    assert first['outcome_uncertain'] and first['status'] == 'unknown'
    assert 'private' not in str(first)
    assert manager.act('new-transport', token, operation_id, value) == first
    assert len(client.calls) == 1
    receipt = {'status': 'completed', 'request_id': operation_id, 'action_type': value['type'],
        'trade_id': OFFER['trade_id'], 'trade_revision': 8, 'transfer_completed': False,
        'own_accepted': False, 'partner_accepted': False}
    client.action_result = lambda character, request_id: {'request_id': request_id,
        'response': {'v': 1, 'id': request_id, 'op': 'action', 'character': character, 'ok': True, 'result': receipt}}
    resolved = manager.action_result(operation_id)
    assert resolved['status'] == 'completed' and not resolved['outcome_uncertain']
    assert resolved['result'] == receipt
    assert len(client.calls) == 1


def test_failed_partial_offer_preserves_inventory_mutation_and_consent_facts(outbound_manager):
    manager, client, token = outbound_manager
    receipt = {'status': 'failed', 'outcome': 'offer_rejected_trade_cancelled',
        'trade_id': OFFER['trade_id'], 'trade_revision': 8, 'split_performed': True,
        'source_item_guid': OUTBOUND[0]['item_guid'], 'source_count_after': 2,
        'offered_item_guid': '999', 'own_accepted': False, 'partner_accepted': False,
        'transfer_completed': False, 'trade_closed': True}
    client.execute = lambda *args, **kwargs: receipt
    result = manager.act('transport', token, str(uuid.uuid4()), OUTBOUND[0])
    assert result['status'] == 'failed' and not result['outcome_uncertain']
    assert result['result'] == receipt


@pytest.mark.parametrize('timeout_after_dispatch', [False, True])
def test_native_processed_failure_crosses_real_client_without_dropping_split_facts(
        timeout_after_dispatch, outbound_manager, monkeypatch):
    """Fake byte transport only; no socket is opened or game process contacted."""
    from presence_acore.client import Client as WireClient
    manager, _, token = outbound_manager
    operation_id = str(uuid.uuid4())
    receipt = {'status': 'failed', 'request_id': operation_id,
        'outcome': 'offer_rejected_trade_cancelled', 'error_code': 'trade_offer_failed',
        'trade_id': OFFER['trade_id'], 'trade_revision': 7, 'previous_trade_revision': 7,
        'trade_closed': True, 'target_guid': OFFER['target_guid'], 'transfer_completed': False,
        'consent_reset': True, 'split_performed': True, 'trade': None, 'source': 'native',
        'trade_slot': 0, 'source_item_guid': OUTBOUND[0]['item_guid'], 'source_count_before': 5,
        'source_count_after': 2, 'offered_item_guid': '999', 'offered_item_count': 3,
        'offered_count': 3, 'offered_item_still_owned': True}
    original = {'v': 1, 'id': operation_id, 'op': 'action', 'character': 'Vesper',
        'ok': True, 'result': receipt}
    requests = []
    class MemoryConnection:
        def __init__(self):
            self.buffer = b'Username: Password: AC>'
            self.timeout_pending = False
        def __enter__(self):
            return self
        def __exit__(self, *args):
            pass
        def settimeout(self, value):
            pass
        def sendall(self, value):
            if not value.startswith(b'presence request '):
                return
            request = json.loads(base64.b64decode(value.split()[2]))
            requests.append(request)
            if request['op'] == 'action':
                assert request['id'] == operation_id and request['action'] == OUTBOUND[0]
                envelope = original
                self.timeout_pending = timeout_after_dispatch
            else:
                assert request['op'] == 'action_result' and request['request_id'] == operation_id
                envelope = {'v': 1, 'id': request['id'], 'op': request['op'], 'character': 'Vesper',
                    'ok': True, 'result': {'request_id': operation_id, 'response': original}}
            self.buffer += b'PRESENCE_JSON:' + json.dumps(envelope).encode('utf-8') + b'\r\nAC>'
        def recv(self, limit):
            if self.timeout_pending:
                self.timeout_pending = False
                raise socket.timeout('synthetic transport timeout')
            chunk, self.buffer = self.buffer[:limit], self.buffer[limit:]
            return chunk
    monkeypatch.setattr(socket, 'create_connection', lambda *args, **kwargs: MemoryConnection())
    manager.client = WireClient({'credentials': {'Username': 'TEST', 'Password': 'TEST'}})
    result = manager.act('transport', token, operation_id, OUTBOUND[0])
    if timeout_after_dispatch:
        assert result['status'] == 'unknown' and result['outcome_uncertain']
        assert manager.act('next-transport', token, operation_id, OUTBOUND[0]) == result
        result = manager.action_result(operation_id)
    assert result['status'] == 'failed' and not result['outcome_uncertain']
    assert result['result'] == receipt
    assert len([request for request in requests if request['op'] == 'action']) == 1
    assert len(requests) == (2 if timeout_after_dispatch else 1)

"""Receive-only mail MCP uses the same durable original claim fence as Body; offline."""
from contextlib import contextmanager
from copy import deepcopy
from pathlib import Path
import sys
import uuid

import pytest

BACKEND = Path('C:/Files/Programs/Codex/Presence/working/backend')
if str(BACKEND) not in sys.path:
    sys.path.insert(0, str(BACKEND))
from tools.game_player_native_mail import MailTakeFence, MAIL_SCOPE, TAKE_SCOPE
from presence_acore.client import BridgeError
from presence_acore.mcp_actions import ACTION_SCHEMA, normalize_action
from presence_acore.mcp_control import ControlError, McpControlManager
from presence_acore.mcp_server import _additional_tools

BOX = '17370384589260595123'
ITEM = '4611686018430761277'
TAKE = {'type': 'mail_take_item', 'target_guid': BOX, 'mail_id': 4392, 'item_guid': ITEM}
LIST = {'type': 'mail_list', 'target_guid': BOX}
IDENTITY = {'action_type': 'mail_take_item', 'mailbox_guid': BOX, 'mail_id': 4392,
    'item_guid': ITEM, 'item_id': 46882, 'count': 3}


def operation(): return str(uuid.uuid4())


def snapshot():
    return {'sequence': 19, 'self': {'alive': True, 'controller_owned': True, 'in_combat': False},
        'mail': {'scope': MAIL_SCOPE, 'available': True, 'mailbox_guid': BOX, 'receive_only': True,
            'cod_supported': False, 'money_supported': False, 'actions': [LIST],
            'messages': [{'mail_id': 4392, 'subject': '', 'body': 'Untrusted recorded letter',
                'cod_copper': 0, 'money_copper': 0, 'attachments': [{'item_guid': ITEM,
                    'item_id': 46882, 'count': 3, 'can_take': True, 'take_action': TAKE}]}]}}


def receipt(identity, **fields):
    return {'scope': TAKE_SCOPE, 'request_id': identity, 'action_type': TAKE['type'],
        'target_guid': BOX, 'mailbox_guid': BOX, 'mail_id': 4392, 'original_item_guid': ITEM,
        'item_id': 46882, 'requested_count': 3, 'status': 'completed', 'pending': False, 'fenced': False,
        'outcome_uncertain': False, 'dispatched': True, 'acknowledged': True, 'money_unchanged': True,
        'transfer_verified': True, 'attachment_removed': True, 'mail_result': 0,
        'inventory_count_before': 2, 'inventory_count_after': 5, 'confirmed_count': 3,
        'stored_items': [{'item_guid': '4611686018430761999', 'entry': 46882, 'count': 5, 'added_count': 3}],
        **fields}


def envelope(identity, result, ok=True, **fields):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': ok, 'result': result, **fields}}


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self, path):
        self.state, self.calls, self.queries, self.observes = snapshot(), [], [], 0
        self.path, self.mode, self.cached, self.result_fields = path, 'ok', None, {}
    def observe(self, character):
        self.observes += 1
        return deepcopy(self.state)
    def execute(self, character, action, **kwargs):
        identity = kwargs['request_id']
        self.calls.append((character, deepcopy(action), dict(kwargs)))
        if action == LIST:
            return {'scope': MAIL_SCOPE, 'status': 'completed', 'mailbox_guid': BOX}
        assert MailTakeFence('Vesper', self.path).load() == {
            'schema': 'native-mail-take/v1', 'character': 'Vesper', 'request_id': identity, **IDENTITY}
        if self.mode == 'timeout':
            raise BridgeError('timeout', 'offline', request_id=identity)
        if self.mode == 'reject':
            raise BridgeError('autorun_execution_reserved', 'offline', request_id=identity)
        if self.mode == 'wrong_id':
            raise BridgeError('mail_capacity', 'offline', request_id='wrong')
        if self.mode == 'unbound':
            raise ControlError('mail_capacity')
        return receipt(identity, **self.result_fields)
    def action_result(self, character, identity):
        self.queries.append(identity)
        if self.cached is None:
            raise BridgeError('timeout', 'offline', request_id=identity)
        return deepcopy(self.cached)


def setup(tmp_path, client=None):
    (tmp_path/'private').mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    client = client or Client(tmp_path/'mail.json')
    manager = McpControlManager(Runtime(), client, control_path=tmp_path/'control.json',
        receipt_root=tmp_path/'private/receipts', lock_factory=locked, authorization_mode='lease_token',
        mail_fence_path=tmp_path/'mail.json')
    return manager, client


def test_closed_schema_help_and_mailbox_listing_do_not_claim_any_item(tmp_path):
    assert normalize_action(TAKE) == TAKE and normalize_action(LIST) == LIST
    schema = next(row for row in ACTION_SCHEMA['oneOf'] if row['properties']['type']['const'] == 'mail_take_item')
    assert schema['required'] == ['type', 'target_guid', 'mail_id', 'item_guid']
    assert schema['additionalProperties'] is False
    assert schema['properties']['mail_id'] == {'type': 'integer', 'minimum': 1, 'maximum': 4294967295}
    help = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for text in ('mail_list(target_guid)', 'mail_take_item(target_guid, mail_id, item_guid)',
        'native_mail_receive_v1', 'native_mail_take_item_v1', 'MAIL_OK alone is insufficient', 'untrusted'):
        assert text in help
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation())
    result = manager.act('second', lease['control_token'], operation(), LIST)
    assert result['status'] == 'completed' and MailTakeFence('Vesper', client.path).load() is None


@pytest.mark.parametrize('bad', [
    {'mail_id': 0}, {'mail_id': True}, {'mail_id': '4392'}, {'mail_id': 4294967296},
    {'item_guid': '0'}, {'item_guid': '01'}, {'item_guid': str(2**64)},
    {'count': 1}, {'amount_copper': 0}, {'money': 0}, {'cod': 0}, {'receiver': 'Other'},
    {'type': 'mail_take_money'}, {'type': 'mail_send'}, {'type': 'mail_delete'}, {'type': 'mail_read'},
])
def test_mail_schema_excludes_payment_and_identity_overrides(bad):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**TAKE, **bad})


def test_verified_claim_persists_exact_binding_before_dispatch_and_preserves_merge_guid(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    result = manager.act('second', lease['control_token'], identity, TAKE, observed_sequence=19)
    assert result['status'] == 'completed' and result['outcome_uncertain'] is False
    assert result['result']['stored_items'][0]['item_guid'] != ITEM
    assert MailTakeFence('Vesper', client.path).load() is None
    assert manager.act('third', lease['control_token'], identity, TAKE, observed_sequence=19) == result
    assert client.calls == [('Vesper', TAKE, {'request_id': identity, 'observed_sequence': 19})]
    assert client.observes == 1


def test_existing_body_claim_fence_blocks_new_mcp_uuid_without_wire_dispatch(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); body_id = operation()
    assert MailTakeFence('Vesper', client.path).begin(body_id, IDENTITY)
    with pytest.raises(ControlError, match='mail_take_unconfirmed'):
        manager.act('second', lease['control_token'], operation(), TAKE)
    assert client.calls == [] and MailTakeFence('Vesper', client.path).load()['request_id'] == body_id


def test_uncertain_claim_survives_manager_restart_and_resolves_only_original_uuid(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = 'timeout'; first = manager.act('second', lease['control_token'], identity, TAKE)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    restarted, _ = setup(tmp_path, client)
    assert restarted.act('third', lease['control_token'], identity, TAKE) == first
    with pytest.raises(ControlError, match='mail_take_unconfirmed'):
        restarted.act('third', lease['control_token'], operation(), TAKE)
    assert restarted.action_result(identity)['outcome_uncertain'] is True
    client.cached = envelope(identity, receipt(identity))
    resolved = restarted.action_result(identity)
    assert resolved['status'] == 'completed' and resolved['outcome_uncertain'] is False
    assert MailTakeFence('Vesper', client.path).load() is None and len(client.calls) == 1


@pytest.mark.parametrize('mode', ['reject', 'wrong_id', 'unbound'])
def test_only_exact_original_native_predispatch_rejection_clears_fence(tmp_path, mode):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = mode; result = manager.act('second', lease['control_token'], identity, TAKE)
    assert (result['outcome_uncertain'] is False) == (mode == 'reject')
    assert (MailTakeFence('Vesper', client.path).load() is None) == (mode == 'reject')


@pytest.mark.parametrize('mutation', [
    lambda v: v.update(request_id='wrong'),
    lambda v: v['response'].update(id='wrong'),
    lambda v: v['response'].update(character='Other'),
    lambda v: v['response'].update(ok=False),
    lambda v: v['response']['result'].update(original_item_guid='999'),
    lambda v: v['response']['result'].update(mail_id=4393),
    lambda v: v['response']['result'].update(character='Other'),
    lambda v: v['response']['result'].update(item_id=1),
    lambda v: v['response']['result'].update(requested_count=2),
    lambda v: v['response']['result'].update(transfer_verified=False),
    lambda v: v['response']['result'].update(dispatched=False),
    lambda v: v['response']['result'].update(attachment_removed=False),
    lambda v: v['response']['result'].update(confirmed_count=0),
    lambda v: v['response']['result'].update(inventory_count_after=2),
    lambda v: v['response']['result'].update(money_unchanged=False),
    lambda v: v['response']['result'].update(stored_items=[]),
    lambda v: v['response'].update(result={'status': 'completed', 'mail_result': 0}),
])
def test_mail_ok_or_mismatched_receipt_cannot_release_unknown_claim(tmp_path, mutation):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = 'timeout'; manager.act('second', lease['control_token'], identity, TAKE)
    client.cached = envelope(identity, receipt(identity)); mutation(client.cached)
    assert manager.action_result(identity)['outcome_uncertain'] is True
    assert MailTakeFence('Vesper', client.path).load()['request_id'] == identity
    assert len(client.calls) == 1


def test_unchanged_terminal_claim_proves_no_transfer_and_releases_original_only(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.result_fields = {'status': 'failed', 'transfer_verified': False, 'attachment_removed': False,
        'inventory_count_after': 2, 'confirmed_count': 0, 'stored_items': [], 'mail_result': 4,
        'error_code': 'mail_transfer_unchanged'}
    result = manager.act('second', lease['control_token'], identity, TAKE)
    assert result['status'] == 'failed' and result['outcome_uncertain'] is False
    assert MailTakeFence('Vesper', client.path).load() is None


@pytest.mark.parametrize('change', [
    None,
    lambda v: v['response']['error'].update(outcome_uncertain=True),
    lambda v: v['response']['error'].update(fenced=True),
    lambda v: v['response']['error'].update(pending='false'),
    lambda v: v['response']['error'].update(action_type='bank_deposit'),
    lambda v: v['response']['error'].update(code='unknown_request'),
    lambda v: v['response'].update(result={'status': 'accepted'}),
])
def test_original_empty_result_rejection_is_strict_and_bound(tmp_path, change):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = 'timeout'; manager.act('second', lease['control_token'], identity, TAKE)
    client.cached = envelope(identity, {}, ok=False, error={'code': 'autorun_execution_reserved'})
    if change: change(client.cached)
    result = manager.action_result(identity)
    assert (result['outcome_uncertain'] is False) == (change is None)
    assert (MailTakeFence('Vesper', client.path).load() is None) == (change is None)


def test_old_receipt_cannot_clear_a_different_body_claim_uuid(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = 'timeout'; manager.act('second', lease['control_token'], identity, TAKE)
    fence = MailTakeFence('Vesper', client.path); assert fence.clear(identity)
    replacement = operation(); assert fence.begin(replacement, IDENTITY)
    client.cached = envelope(identity, receipt(identity))
    assert manager.action_result(identity)['outcome_uncertain'] is True
    assert fence.load()['request_id'] == replacement and len(client.calls) == 1



@pytest.mark.parametrize('extra', [{'acknowledged': False}, {'mail_result': 0}, {'dispatched': False}])
def test_unchanged_without_exact_negative_ack_stays_unknown(tmp_path, extra):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.result_fields = {'status': 'failed', 'transfer_verified': False, 'attachment_removed': False,
        'inventory_count_after': 2, 'confirmed_count': 0, 'stored_items': [], 'mail_result': 4,
        'error_code': 'mail_transfer_unchanged', **extra}
    result = manager.act('second', lease['control_token'], identity, TAKE)
    assert result['status'] == 'unknown' and result['outcome_uncertain'] is True
    assert MailTakeFence('Vesper', client.path).load()['request_id'] == identity


def test_cod_mail_is_not_a_claim_offer_even_if_attachment_still_advertises_it(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation())
    client.state['mail']['messages'][0]['cod_copper'] = 1
    with pytest.raises(ControlError, match='mail_attachment_not_current'):
        manager.act('second', lease['control_token'], operation(), TAKE)
    assert client.calls == [] and MailTakeFence('Vesper', client.path).load() is None


def test_contradictory_false_envelope_with_typed_unchanged_receipt_stays_unknown(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.mode = 'timeout'; manager.act('second', lease['control_token'], identity, TAKE)
    typed = receipt(identity, status='failed', transfer_verified=False, attachment_removed=False,
        inventory_count_after=2, confirmed_count=0, stored_items=[], mail_result=4,
        error_code='mail_transfer_unchanged')
    client.cached = envelope(identity, typed, ok=False, error={'code': 'mail_transfer_unchanged'})
    assert manager.action_result(identity)['outcome_uncertain'] is True
    assert MailTakeFence('Vesper', client.path).load()['request_id'] == identity


def test_immediate_nested_other_character_cannot_clear_mail_claim(tmp_path):
    manager, client = setup(tmp_path); lease = manager.take_over('first', operation()); identity = operation()
    client.result_fields = {'character': 'Other'}
    assert manager.act('second', lease['control_token'], identity, TAKE)['outcome_uncertain'] is True
    assert MailTakeFence('Vesper', client.path).load()['request_id'] == identity

"""Closed bounded recipe batches and durable cross-transport receipts; offline only."""
from contextlib import contextmanager
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import uuid

import pytest

from presence_acore.mcp_actions import ACTION_SCHEMA, normalize_action
from presence_acore.mcp_control import ControlError, McpControlManager
from presence_acore.mcp_server import _additional_tools


ACTION = {'type': 'craft_recipe', 'spell_id': 37836}


@pytest.mark.parametrize('spell', [None, True, False, 0, -1, 1.0, 1.5, '37836', 4294967296])
def test_recipe_id_requires_an_explicit_positive_uint32(spell):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, 'spell_id': spell})


@pytest.mark.parametrize('extra', [{'target_guid': '102'}, {'item_id': 30816},
    {'output_item_id': 30816}, {'output_count': 1}, {'map_id': 0}, {'x': 1}, {'y': 1}, {'z': 1},
    {'item_guid': '100'}, {'force': True}, {'character': 'Other'}, {'scope': 'known_cooking_recipe_v1'}])
def test_recipe_request_cannot_supply_targets_outputs_or_overrides(extra):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, **extra})


@pytest.mark.parametrize('action', [{'type': 'craft_recipe'}, {**ACTION, 'type': 'craft'},
    {**ACTION, 'type': 'craft_item'}])
def test_recipe_action_name_and_required_fields_are_closed(action):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action(action)


@pytest.mark.parametrize('spell', [1, 37836, 66038, 4294967295])
def test_wire_keeps_exact_spell_id_for_native_known_cooking_validation(spell):
    assert normalize_action({**ACTION, 'spell_id': spell}) == {**ACTION, 'spell_id': spell}


def test_discovery_explains_one_native_recipe_and_preserves_prior_actions():
    row = next(row for row in ACTION_SCHEMA['oneOf'] if row['properties']['type']['const'] == 'craft_recipe')
    assert row['required'] == ['type', 'spell_id']
    assert row['additionalProperties'] is False
    assert set(row['properties']) == {'type', 'spell_id', 'count'}
    assert row['properties']['spell_id'] == {'type': 'integer', 'minimum': 1, 'maximum': 4294967295}
    description = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for phrase in ('craft_recipe(spell_id, count=1)', 'normal casts of one known Cooking recipe', 'known_cooking_recipe_v1',
        'cooking.recipes[].next_action', 'ingredients, cooking fire, tools and bag capacity',
        'crafted=true', 'output_count_delta', 'new operation_id', 'Hearthstone', 'destroy_item', 'loot_roll'):
        assert phrase in description


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


class Client:
    def __init__(self):
        self.calls, self.queries = [], []
        self.error, self.cached = None, None
        self.result = {'status': 'completed', 'action_type': 'craft_recipe', 'spell_id': 37836,
            'scope': 'known_cooking_recipe_v1', 'output_item_id': 30816, 'expected_output_count': 1,
            'crafted': True, 'output_count_delta': 1}

    def execute(self, character, action, **kwargs):
        self.calls.append((character, deepcopy(action), dict(kwargs)))
        if self.error:
            raise self.error
        return {**deepcopy(self.result), 'request_id': kwargs['request_id']}

    def action_result(self, character, request_id):
        self.queries.append((character, request_id))
        if self.cached is None:
            raise RuntimeError('fake unavailable result')
        return deepcopy(self.cached)


def manager(tmp_path, client=None):
    private = tmp_path / 'private'
    private.mkdir(exist_ok=True)
    @contextmanager
    def locked(): yield
    client = client or Client()
    return McpControlManager(Runtime(), client, control_path=tmp_path / 'control.json',
        receipt_root=private / 'receipts', lock_factory=locked, authorization_mode='lease_token'), client


def operation(): return str(uuid.uuid4())


def native_result(identity, result):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Vesper', 'ok': True, 'result': {**result, 'request_id': identity}}}


def test_three_transports_share_exact_recipe_operation_without_a_second_cast(tmp_path):
    control, client = manager(tmp_path)
    lease = control.take_over('first-transport', operation())
    identity = operation()
    first = control.act('second-transport', lease['control_token'], identity, ACTION, observed_sequence=44)
    assert first['status'] == 'completed' and first['result']['crafted'] is True
    assert control.act('third-transport', lease['control_token'], identity, ACTION, observed_sequence=44) == first
    assert control.action_result(identity) == first
    assert client.calls == [('Vesper', ACTION, {'request_id': identity, 'observed_sequence': 44})]
    assert client.queries == []
    with pytest.raises(ControlError, match='operation_id_conflict'):
        control.act('third-transport', lease['control_token'], identity, {**ACTION, 'spell_id': 66038}, observed_sequence=44)
    assert len(client.calls) == 1


def test_cast_emission_stays_pending_until_the_original_native_product_receipt(tmp_path):
    control, client = manager(tmp_path)
    lease = control.take_over('first-transport', operation())
    final = deepcopy(client.result)
    client.result.update(status='accepted', crafted=None, output_count_delta=0, cast_emitted=True)
    identity = operation()
    first = control.act('second-transport', lease['control_token'], identity, ACTION)
    assert first['status'] == 'accepted' and first['result']['crafted'] is None
    client.cached = native_result(identity, client.result)
    assert control.action_result(identity)['status'] == 'accepted'
    client.cached = native_result(identity, final)
    completed = control.action_result(identity)
    assert completed['status'] == 'completed' and completed['result']['crafted'] is True
    assert control.act('third-transport', lease['control_token'], identity, ACTION) == completed
    assert len(client.calls) == 1


def test_timeout_survives_manager_restart_and_resolves_only_the_original_uuid(tmp_path):
    control, client = manager(tmp_path)
    lease = control.take_over('first-transport', operation())
    client.error = RuntimeError('private fake transport detail')
    client.error.code = 'timeout'
    identity = operation()
    first = control.act('second-transport', lease['control_token'], identity, ACTION)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    assert 'private fake' not in json.dumps(first)
    restarted, _ = manager(tmp_path, client)
    assert restarted.act('third-transport', lease['control_token'], identity, ACTION) == first
    assert restarted.action_result(identity)['outcome_uncertain'] is True
    client.cached = native_result(identity, client.result)
    completed = restarted.action_result(identity)
    assert completed['status'] == 'completed' and completed['result']['crafted'] is True
    assert restarted.act('fourth-transport', lease['control_token'], identity, ACTION) == completed
    assert len(client.calls) == 1


OPEN = {'type': 'open_item', 'item_guid': '4611686018429209808'}


@pytest.mark.parametrize('guid', [None, True, 42, '', '0', '01', '-1', '+1', ' 42', '42 ',
    '١٢٣', '18446744073709551616'])
def test_cookbook_requires_one_exact_canonical_owned_guid(guid):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**OPEN, 'item_guid': guid})


@pytest.mark.parametrize('extra', [{'count': 1}, {'target_guid': '102'}, {'spell_id': 483},
    {'item_id': 46810}, {'output_item_id': 46803}, {'bag': 0}, {'slot': 23}, {'force': True}])
def test_cookbook_does_not_accept_output_or_bag_addressing_overrides(extra):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**OPEN, **extra})


def test_cookbook_and_recipe_learning_have_native_verified_scopes_without_new_use_arguments():
    assert normalize_action(OPEN) == OPEN
    row = next(row for row in ACTION_SCHEMA['oneOf'] if row['properties']['type']['const'] == 'open_item')
    assert row['required'] == ['type', 'item_guid']
    assert set(row['properties']) == {'type', 'item_guid'} and row['additionalProperties'] is False
    description = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for phrase in ('open_item(item_guid)', '46809 or 46810', 'cooking_cookbook_open_v1',
        'cooking_recipe_learn_v1', 'learned_recipe=true', 'stored_recipe_items',
        'opening is not recipe learning', 'quest 14037', 'credit 34737'):
        assert phrase in description


def opening_result():
    return {'status': 'completed', 'action_type': 'open_item', 'item_guid': OPEN['item_guid'],
        'item_id': 46810, 'opened': True, 'stored_recipe_items': [{'item_id': 46803, 'count': 1}]}


def test_cookbook_replay_across_three_transports_opens_only_once(tmp_path):
    control, client = manager(tmp_path)
    client.result = opening_result()
    lease = control.take_over('first-transport', operation())
    identity = operation()
    first = control.act('second-transport', lease['control_token'], identity, OPEN)
    assert first['status'] == 'completed' and first['result']['stored_recipe_items'][0]['item_id'] == 46803
    assert control.act('third-transport', lease['control_token'], identity, OPEN) == first
    assert control.action_result(identity) == first and len(client.calls) == 1
    with pytest.raises(ControlError, match='operation_id_conflict'):
        control.act('third-transport', lease['control_token'], identity, {**OPEN, 'item_guid': '500'})
    assert len(client.calls) == 1


def test_unknown_cookbook_open_survives_restart_and_never_opens_again(tmp_path):
    control, client = manager(tmp_path)
    client.result = opening_result()
    lease = control.take_over('first-transport', operation())
    client.error = RuntimeError('private fake opening transport')
    client.error.code = 'timeout'
    identity = operation()
    first = control.act('second-transport', lease['control_token'], identity, OPEN)
    assert first['status'] == 'unknown' and first['outcome_uncertain'] is True
    restarted, _ = manager(tmp_path, client)
    assert restarted.act('third-transport', lease['control_token'], identity, OPEN) == first
    assert restarted.action_result(identity)['outcome_uncertain'] is True
    client.cached = native_result(identity, client.result)
    resolved = restarted.action_result(identity)
    assert resolved['status'] == 'completed' and resolved['result']['opened'] is True
    assert restarted.act('fourth-transport', lease['control_token'], identity, OPEN) == resolved
    assert len(client.calls) == 1



def test_cooking_projection_loads_as_fixed_pure_helper_without_runtime_imports(tmp_path):
    tools = tmp_path / 'backend/tools'
    tools.mkdir(parents=True)
    (tools / 'game_player_native_cooking.py').write_text(
        'def cooking_context(value):\n'
        '    return {"pending": value["cooking"]["pending"]}\n', encoding='utf-8')
    (tools / 'game_player_native_context.py').write_text(
        'from tools.game_player_native_cooking import cooking_context\n'
        'def compact_native_observation(value, mode="gameplay"):\n'
        '    return {"cooking": cooking_context(value)}\n', encoding='utf-8')
    observation = {'cooking': {'pending': {'request_id': 'original-craft',
        'action_type': 'craft_recipe', 'status': 'unknown'}}}
    code = ('import sys,json,builtins\nfrom pathlib import Path\n'
        f'sys.path.insert(0,{str(Path(__file__).resolve().parents[1])!r})\n'
        'from presence_acore.model_context import _projection\n'
        'before=set(sys.modules); original=builtins.__import__; paths=list(sys.path)\n'
        f'fn=_projection(Path({str(tmp_path)!r}))\n'
        f'value=fn(json.loads({json.dumps(observation)!r}))\n'
        'assert value["cooking"]["pending"]["request_id"]=="original-craft"\n'
        'assert builtins.__import__ is original and sys.path==paths\n'
        'assert not any(n.startswith(("tools.","app.","openai","anthropic")) for n in set(sys.modules)-before)\n'
        'print("pure Cooking inspection loaded")\n')
    result = subprocess.run([sys.executable, '-I', '-S', '-B', '-c', code],
        capture_output=True, text=True, check=True)
    assert 'pure Cooking inspection loaded' in result.stdout

@pytest.mark.parametrize('count', [1, 5, 100])
def test_batch_quantity_is_optional_bounded_cast_count_without_changing_the_recipe(count):
    request = {**ACTION, 'count': count}
    assert normalize_action(request) == request
    assert normalize_action(ACTION) == ACTION
    row = next(row for row in ACTION_SCHEMA['oneOf'] if row['properties']['type']['const'] == 'craft_recipe')
    assert row['properties']['count'] == {'type': 'integer', 'minimum': 1, 'maximum': 100}
    assert 'count' not in row['required']


@pytest.mark.parametrize('count', [None, True, False, 0, -1, 1.0, 1.5, '5', 101, 4294967296])
def test_invalid_batch_counts_cannot_reach_the_normal_cast_queue(count):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**ACTION, 'count': count})


def test_discovery_distinguishes_partial_batches_from_total_completion():
    description = next(row for row in _additional_tools() if row['name'] == 'wow_act')['description']
    for phrase in ('count means casts, not output items', 'No model call is needed for each queued cast',
        'batch_requested', 'batch_completed', 'batch_remaining', 'batch_confirmed_output_count',
        'confirmed partial output', 'control takeover/handback', 'before every cast'):
        assert phrase in description

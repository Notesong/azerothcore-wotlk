"""Pure weapon metrics and full MCP pagination with fake reads only."""
from copy import deepcopy
import math

import pytest

from presence_acore.item_metrics import BASE_COMPONENT_DPS_LEGEND, base_component_dps, enrich_item_metrics
from presence_acore.mcp_server import Inspector


def weapon(**changes):
    return {'guid': '4611686018429800001', 'entry': 100, 'item_id': 100, 'name': 'Observed Weapon',
        'class': 2, 'subclass': 8, 'damage_min': 10, 'damage_max': 20, 'delay_ms': 2500,
        'stats_source': 'item_template', **changes}


@pytest.mark.parametrize('values,expected', [({}, 6.0),
    ({'damage_min': 11, 'damage_max': 16, 'delay_ms': 1800}, 7.5),
    ({'damage_min': 0, 'damage_max': 1, 'delay_ms': 3000}, 0.167),
    ({'damage_min': 1e308, 'damage_max': 1e308, 'delay_ms': 1000}, 1e308)])
def test_derived_dps_is_average_first_component_damage_per_second(values, expected):
    assert base_component_dps(weapon(**values)) == expected


@pytest.mark.parametrize('changes', [
    {'class': 4}, {'class': 2.0}, {'class': True}, {'class': '2'},
    {'damage_min': -1}, {'damage_max': 9}, {'damage_min': 0, 'damage_max': 0},
    {'damage_min': True}, {'damage_max': False}, {'delay_ms': True},
    {'damage_min': None}, {'damage_max': '20'}, {'delay_ms': '2500'},
    {'damage_min': float('nan')}, {'damage_max': float('inf')}, {'delay_ms': float('-inf')},
    {'delay_ms': 0}, {'delay_ms': -1}, {'delay_ms': 5e-324},
    {'damage_min': 10**1000}, {'damage_max': 10**1000}, {'delay_ms': 10**1000},
    {'damage_min': 1e308, 'damage_max': 1e308, 'delay_ms': 1e-300},
])
def test_missing_invalid_nonfinite_or_nonweapon_facts_do_not_invent_dps(changes):
    assert base_component_dps(weapon(**changes)) is None


@pytest.mark.parametrize('value', [None, [], 'weapon', 2, {}, {'class': 2},
    {'class': 2, 'damage_min': 10, 'damage_max': 20}])
def test_incomplete_rows_remain_unknown(value):
    assert base_component_dps(value) is None


def snapshot():
    return {'sequence': 17, 'events': [], 'event_cursor': 0,
        'inventory': [weapon(), {'guid': '2', 'name': 'Armor', 'class': 4}],
        'equipment': [weapon(guid='3'), {'equipment_slot': 18, 'empty': True}],
        'buyback': [weapon(guid='4')], 'inspected_item': weapon(guid='5'),
        'vendor': {'items': [weapon(guid='6')]},
        'quest_dialog': {'choice_rewards': [weapon(guid='7')], 'fixed_rewards': [weapon(guid='8')]},
        'loot_rolls': [{'roll_id': 'opaque', 'item': weapon(guid='9')}],
        'trade': {'self_offer': {'items': [weapon(guid='10')], 'nontraded_item': weapon(guid='11')},
            'partner_offer': {'items': [weapon(guid='12')]}, 'outgoing_items': [weapon(guid='13')]},
        'trade_receipt': {'request_id': 'original', 'status': 'completed', 'transfer_completed': True,
            'approved_offer': {'self_offer': {'items': [weapon(guid='14')]},
                'partner_offer': {'items': [weapon(guid='15')]}}},
        'inventory_index': [{'guid': '16', 'name': 'Index identity only'}],
        'arbitrary_context': weapon(guid='17'),
        'controller': {'last_action_result': {'request_id': 'keep-exact', 'details': weapon(guid='18')}},
        'long_unknown_text': 'full context ♥ ' * 10000}


def test_only_known_item_views_gain_additive_scalar_and_raw_full_context_is_preserved():
    original = snapshot()
    saved = deepcopy(original)
    view = enrich_item_metrics(original)
    rows = [view['inventory'][0], view['equipment'][0], view['buyback'][0], view['inspected_item'],
        view['vendor']['items'][0], view['quest_dialog']['choice_rewards'][0],
        view['quest_dialog']['fixed_rewards'][0], view['loot_rolls'][0]['item'],
        view['trade']['self_offer']['items'][0], view['trade']['self_offer']['nontraded_item'],
        view['trade']['partner_offer']['items'][0], view['trade']['outgoing_items'][0],
        view['trade_receipt']['approved_offer']['self_offer']['items'][0],
        view['trade_receipt']['approved_offer']['partner_offer']['items'][0]]
    assert all(row['base_component_dps'] == 6.0 for row in rows)
    for row in rows:
        assert (row['damage_min'], row['damage_max'], row['delay_ms']) == (10, 20, 2500)
    assert 'base_component_dps' not in view['inventory'][1]
    assert view['equipment'][1] == {'equipment_slot': 18, 'empty': True}
    assert view['controller'] == saved['controller'] and view['arbitrary_context'] == saved['arbitrary_context']
    assert view['inventory_index'] == saved['inventory_index']
    assert view['trade_receipt']['request_id'] == 'original'
    assert view['trade_receipt']['status'] == 'completed'
    assert view['trade_receipt']['transfer_completed'] is True
    assert view['long_unknown_text'] == saved['long_unknown_text']
    assert original == saved
    assert view['item_fact_formats']['base_component_dps'] == BASE_COMPONENT_DPS_LEGEND
    assert enrich_item_metrics(view) == view


def test_existing_fields_and_malformed_unknown_collections_are_retained():
    original = {'inventory': [weapon(base_component_dps=123)], 'equipment': None,
        'inspected_item': [], 'vendor': {'items': {'unexpected': 'dictionary'}},
        'quest_dialog': {'fixed_rewards': 'not rows'}, 'loot_rolls': [None, 2],
        'trade': {'outgoing_items': None}, 'trade_receipt': {'approved_offer': []},
        'item_fact_formats': {'existing': 'kept'}}
    assert enrich_item_metrics(original) == original


def test_legend_explicitly_labels_first_component_and_omitted_combat_effects():
    assert 'Damage[0]' in BASE_COMPONENT_DPS_LEGEND
    assert 'not total weapon' in BASE_COMPONENT_DPS_LEGEND
    for value in ('attack power', 'ammunition', 'buffs', 'enchants', 'procs', 'hit/crit', 'mitigation'):
        assert value in BASE_COMPONENT_DPS_LEGEND


class FakeClient:
    timeout = 1
    def __init__(self, pages):
        self.pages, self.calls = pages, []
    def request(self, operation, character, **kwargs):
        self.calls.append((operation, kwargs))
        assert operation == 'events'
        return {'schema': 'native-event-journal/v1', 'cursor': 'a'*32+':9', 'events': []}
    def observe(self, character, after_event_id=0):
        self.calls.append(('observe', after_event_id))
        return self.pages.pop(0)


def test_mcp_enriches_only_final_paginated_snapshot_without_extra_world_reads_or_history_changes():
    first = {'sequence': 1, 'events': [{'id': i, 'type': 'chat', 'text': 'kept'} for i in range(1, 65)],
        'event_cursor': 64, 'inventory': [weapon()], 'equipment': [], 'untouched': {'large': 'x'*100000}}
    final = deepcopy(first)
    final.update(sequence=2, event_cursor=65, events=[{'id': 65, 'type': 'chat', 'text': 'latest ♥'}],
        inventory=[weapon(damage_min=20, damage_max=30)])
    before = deepcopy([first, final])
    client = FakeClient([first, final])
    result = Inspector(client).live()
    view = result['observation']
    assert view['sequence'] == 2 and view['inventory'][0]['base_component_dps'] == 10.0
    assert [event['id'] for event in view['events']] == list(range(1, 66))
    assert view['events'][-1]['text'] == 'latest ♥' and view['event_cursor'] == 65
    assert view['untouched'] == first['untouched']
    assert result['event_history']['pages_read'] == 2 and result['event_history']['drained'] is True
    assert result['wait_cursor'] == 'a'*32+':9'
    assert client.calls == [('events', {'max_events': 512}), ('observe', 0), ('observe', 64),
                            ('events', {'max_events': 512, 'since': 'a'*32+':0'})]
    assert [first, final] == before


def test_mcp_keeps_existing_privacy_filter_and_leaves_recorded_context_paths_out_of_scope():
    value = {'sequence': 2, 'events': [], 'event_cursor': 0, 'inventory': [weapon()],
        'secret': 'must be filtered', 'unknown_context': {'text': 'complete text'}}
    result = Inspector(FakeClient([value])).live()
    assert result['observation']['inventory'][0]['base_component_dps'] == 6.0
    assert 'secret' not in result['observation']
    assert result['observation']['unknown_context'] == value['unknown_context']



def test_python_aliases_cannot_leak_derived_fields_into_unapproved_context_or_action_receipts():
    row = weapon()
    collection = [row]
    vendor = {'items': collection}
    source = {'inventory': collection, 'vendor': vendor, 'arbitrary_context': row,
        'arbitrary_collection': collection, 'arbitrary_vendor': vendor,
        'controller': {'last_action_result': {'details': row}}}
    view = enrich_item_metrics(source)
    assert view['inventory'][0]['base_component_dps'] == 6.0
    assert view['vendor']['items'][0]['base_component_dps'] == 6.0
    assert view['arbitrary_context'] == row
    assert view['arbitrary_collection'] == collection
    assert view['arbitrary_vendor'] == vendor
    assert view['controller']['last_action_result']['details'] == row
    assert 'base_component_dps' not in row

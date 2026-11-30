"""Offline inventory postconditions and exact, bounded loot evidence."""
from copy import deepcopy
import json

import pytest

from presence_acore.inventory_facts import compact_loot_outcome, inventory_status


REQUEST = '11111111-1111-4111-8111-111111111111'
OTHER = '22222222-2222-4222-8222-222222222222'
TARGET = '17379391233830421978'


def observation(**changes):
    return {'_fresh': True, 'self': {'guid': '1060'}, 'sequence': 42,
        'timestamp': '2026-11-29T04:00:00Z',
        'bag_capacity': {'total_slots': 16, 'used_slots': 16, 'free_slots': 0,
            'general_free_slots': 0}, **changes}


def receipt(**changes):
    return {'request_id': REQUEST, 'requested_action': 'loot', 'target_guid': TARGET,
        'status': 'completed', 'executed': True, 'submitted': True, 'outcome_uncertain': False,
        'details': {'request_id': REQUEST, 'status': 'completed', 'items': [{'item_id': 123, 'count': 2}],
            'copper': 9, 'skipped_slots': 1, 'partial': True}, **changes}


def test_completed_partial_loot_preserves_only_actual_gains_and_original_identity():
    raw = receipt()
    before = deepcopy(raw)
    result = compact_loot_outcome(raw, request_id=REQUEST, target_guid=TARGET)
    assert result == {'request_id': REQUEST, 'requested_action': 'loot', 'target_guid': TARGET,
        'status': 'completed', 'executed': True, 'submitted': True, 'outcome_uncertain': False,
        'details': {'items': [{'item_id': 123, 'count': 2}], 'copper': 9, 'skipped_slots': 1, 'partial': True}}
    assert raw == before
    assert compact_loot_outcome(result) == result


@pytest.mark.parametrize('mutation', [
    lambda raw: raw.update(request_id=OTHER),
    lambda raw: raw['details'].update(request_id=OTHER),
    lambda raw: raw.update(operation_id=OTHER),
    lambda raw: raw.update(target_guid='1061'),
    lambda raw: raw['details'].update(target_guid='1061'),
    lambda raw: raw.update(requested_action='vendor_sell'),
    lambda raw: raw['details'].update(action_type='vendor_sell'),
])
def test_mismatched_identity_target_or_nonloot_details_never_attach(mutation):
    raw = receipt()
    mutation(raw)
    assert compact_loot_outcome(raw, request_id=REQUEST, target_guid=TARGET) == {}


def test_expected_uuid_does_not_invent_an_unobserved_receipt_identity():
    assert compact_loot_outcome({'status': 'completed', 'items': []},
        request_id=REQUEST, target_guid=TARGET) == {}
    raw = {'operation_id': REQUEST, 'request_id': REQUEST, 'action_type': 'loot', 'status': 'failed',
        'error': 'loot_not_stored', 'result': {'request_id': REQUEST, 'partial': True, 'skipped_slots': 2}}
    result = compact_loot_outcome(raw, request_id=REQUEST, target_guid=TARGET)
    assert result['error_code'] == 'loot_not_stored'
    assert result['details'] == {'partial': True, 'skipped_slots': 2}


def test_source_sequence_and_actor_are_bounded_metadata_not_capacity_proof():
    result = compact_loot_outcome(receipt(actor_guid='1060', source_observation_sequence=41))
    assert result['actor_guid'] == '1060' and result['source_observation_sequence'] == 41
    result = compact_loot_outcome(receipt(actor_guid='1060', source_observation_sequence=True))
    assert 'source_observation_sequence' not in result
    assert compact_loot_outcome(receipt(actor_guid='0')) == {}


@pytest.mark.parametrize('identity', ['58ff905da40d4e50806795d90a29b663', 'loot-1', REQUEST])
def test_native_hex_mcp_uuid_and_safe_fixture_tokens_preserve_exact_identity(identity):
    raw = receipt(request_id=identity)
    raw['details']['request_id'] = identity
    result = compact_loot_outcome(raw, request_id=identity, target_guid=TARGET)
    assert result['request_id'] == identity
    assert result['details']['items'] == [{'item_id': 123, 'count': 2}]


def test_nested_uncertainty_wins_and_conflicting_status_is_not_certified():
    raw = receipt()
    raw['details']['outcome_uncertain'] = True
    assert compact_loot_outcome(raw)['outcome_uncertain'] is True
    raw['details']['status'] = 'failed'
    result = compact_loot_outcome(raw)
    assert result['status'] == 'unknown' and result['outcome_uncertain'] is True
    raw['details']['executed'] = False
    assert 'executed' not in compact_loot_outcome(raw)


def test_conflicting_actor_or_source_sequence_cannot_certify_identity_or_order():
    raw = receipt(actor_guid='1060', source_observation_sequence=42)
    raw['details']['actor_guid'] = '1061'
    assert compact_loot_outcome(raw) == {}
    raw['details']['actor_guid'] = '1060'
    raw['details']['source_observation_sequence'] = 41
    assert 'source_observation_sequence' not in compact_loot_outcome(raw)


def test_foreign_actor_loot_does_not_attach_to_current_actor_inventory():
    raw = observation()
    raw['controller'] = {'last_loot_result': receipt(actor_guid='1061')}
    assert 'last_loot_result' not in inventory_status(raw)
    raw['controller']['last_loot_result']['actor_guid'] = '1060'
    assert inventory_status(raw)['last_loot_result']['actor_guid'] == '1060'


def test_existing_status_retains_only_valid_same_actor_loot_and_never_old_capacity():
    previous = inventory_status(observation(), loot_result=receipt(actor_guid='1060'))
    raw = observation(inventory_status=previous)
    raw.pop('bag_capacity')
    result = inventory_status(raw)
    assert result['space_state'] == 'unknown' and result['capacity'] is None
    assert result['last_loot_result'] == previous['last_loot_result']
    raw['controller'] = {'last_loot_result': {}}
    assert 'last_loot_result' not in inventory_status(raw)


def test_current_loot_action_falls_back_before_previous_status_but_never_overrides_independent_receipt():
    current = receipt(actor_guid='1060', request_id=OTHER)
    current['details']['request_id'] = OTHER
    previous = inventory_status(observation(), loot_result=receipt(actor_guid='1060'))
    raw = observation(controller={'last_action_result': current}, inventory_status=previous)
    assert inventory_status(raw)['last_loot_result']['request_id'] == OTHER
    raw['controller']['last_loot_result'] = receipt(actor_guid='1060')
    assert inventory_status(raw)['last_loot_result']['request_id'] == REQUEST
    raw['controller']['last_loot_result'] = {}
    assert 'last_loot_result' not in inventory_status(raw)
    raw.pop('controller')
    raw['inventory_status']['actor_guid'] = '1061'
    assert 'last_loot_result' not in inventory_status(raw)


@pytest.mark.parametrize('identity', ['', 'a' * 129, 'unsafe token', 'é', 'bad\nidentity'])
def test_invalid_request_tokens_are_rejected(identity):
    assert compact_loot_outcome(receipt(request_id=identity)) == {}


def test_malformed_or_large_item_details_are_bounded_without_claiming_absence():
    raw = receipt()
    raw['details']['items'] = [{'item_id': n + 1, 'count': 1, 'name': 'x' * 1000} for n in range(50)]
    result = compact_loot_outcome(raw)
    assert len(result['details']['items']) == 4
    assert result['details']['items_coverage'] == {'reported_rows': 50, 'included': 4, 'omitted': 46}
    assert compact_loot_outcome(result) == result
    assert len(json.dumps(result)) < 900
    raw['details']['items'][0]['count'] = True
    result = compact_loot_outcome(raw)
    assert 'items' not in result['details']
    assert result['details']['items_details_omitted'] is True
    assert compact_loot_outcome(result) == result


@pytest.mark.parametrize('capacity', [None, {},
    {'total_slots': 16, 'used_slots': 15, 'free_slots': 0, 'general_free_slots': 0},
    {'total_slots': 16, 'used_slots': 16, 'free_slots': False, 'general_free_slots': 0},
    {'total_slots': 16, 'used_slots': 16, 'free_slots': 0, 'general_free_slots': 1},
    {'total_slots': -1, 'used_slots': 16, 'free_slots': 0, 'general_free_slots': 0},
])
def test_missing_invalid_or_inconsistent_capacity_remains_unknown(capacity):
    result = inventory_status(observation(bag_capacity=capacity))
    assert result['space_state'] == 'unknown' and result['capacity'] is None


@pytest.mark.parametrize('fresh', [False, None, 1, 'true'])
def test_stale_or_unknown_freshness_never_reports_full(fresh):
    result = inventory_status(observation(_fresh=fresh))
    assert result['observation_fresh'] is False and result['space_state'] == 'unknown'


@pytest.mark.parametrize('source_fresh', [False, None, 'true', 1])
def test_explicit_unknown_or_false_source_freshness_overrides_internal_fresh_flag(source_fresh):
    result = inventory_status(observation(observation_fresh=source_fresh))
    assert result['observation_fresh'] is False and result['space_state'] == 'unknown'
    assert result['capacity'] is None


def test_full_means_zero_general_space_even_with_specialty_bag_space():
    raw = observation()
    raw['bag_capacity'].update(total_slots=24, used_slots=16, free_slots=8)
    raw['controller'] = {'last_loot_result': receipt()}
    before = deepcopy(raw)
    result = inventory_status(raw)
    assert result['scope'] == 'native_inventory_status_v1'
    assert result['actor_guid'] == '1060' and result['snapshot_sequence'] == 42
    assert result['space_state'] == 'full'
    assert result['capacity']['free_slots'] == 8
    assert result['last_loot_result']['details']['partial'] is True
    assert 'sale alone does not resolve capacity' in result['meaning']
    assert 'existing stacks' in result['meaning']
    assert 'Completed partial loot' in result['meaning']
    assert 'missing_items' not in result and 'owned_items' not in result
    assert raw == before
    raw['bag_capacity'].update(used_slots=15, free_slots=9, general_free_slots=1)
    assert inventory_status(raw)['space_state'] == 'available'


def test_empty_observation_and_unbound_or_nonloot_receipt_stay_unknown():
    assert inventory_status(None)['space_state'] == 'unknown'
    assert 'last_loot_result' not in inventory_status(observation(), loot_result={'request_id': REQUEST})
    assert 'last_loot_result' not in inventory_status(observation(),
        loot_result=receipt(requested_action='vendor_sell'))

"""Bound geometry reaches the native authority intact; no realm or model calls."""
from copy import deepcopy
import pytest
from presence_acore.mcp_actions import ACTION_SCHEMA, normalize_action
from presence_acore.mcp_server import _additional_tools
from test_mcp_feast import manager, operation

POINT = {'type': 'move_to', 'x': 1825.88, 'y': 244.285, 'z': 60.2492, 'map_id': 0}
GUID = '17379391543420398706'

@pytest.mark.parametrize('bound', [False, True])
def test_raw_waypoints_and_exact_bound_approaches_are_distinct_normal_requests(bound):
    action = {**POINT, **({'target_guid': GUID} if bound else {})}
    assert normalize_action(action) == action
    schema = next(s for s in ACTION_SCHEMA['oneOf'] if s['properties']['type']['const'] == 'move_to')
    assert set(schema['required']) == {'type', 'x', 'y', 'z'}
    assert set(schema['properties']) == {'type', 'x', 'y', 'z', 'map_id', 'target_guid'}
    assert schema['additionalProperties'] is False

@pytest.mark.parametrize('value', [None, True, 42, '', '0', '01', '-1', '+1', ' 42', '42 ',
    '١٢٣', '18446744073709551616'])
def test_optional_binding_still_requires_a_canonical_visible_entity_identity(value):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**POINT, 'target_guid': value})

@pytest.mark.parametrize('extra', ['stop_distance', 'clearance', 'unsafe', 'force', 'character', 'spell_id'])
def test_approach_cannot_override_server_clearance_or_other_mechanics(extra):
    with pytest.raises(ValueError, match='invalid_action'):
        normalize_action({**POINT, 'target_guid': GUID, extra: 1})

def test_closed_request_keeps_all_requested_coordinates_and_the_same_original_operation(tmp_path):
    m, client = manager(tmp_path)
    lease = m.take_over('first-session', operation())
    action = {**POINT, 'target_guid': GUID}
    client.result = {'status': 'accepted', 'request_id': '',
        'requested_destination': {k: POINT[k] for k in ('x', 'y', 'z')},
        'destination': {'x': 1823.0, 'y': 244.0, 'z': 60.2}, 'arrived': None}
    identity = operation()
    accepted = m.act('different-session', lease['control_token'], identity, action, observed_sequence=17)
    assert client.calls == [('Vesper', action, {'request_id': identity, 'observed_sequence': 17})]
    assert accepted['status'] == 'accepted'
    assert accepted['result']['destination'] != accepted['result']['requested_destination']
    assert accepted['result']['arrived'] is None
    assert m.act('third-session', lease['control_token'], identity, deepcopy(action), observed_sequence=17) == accepted
    assert len(client.calls) == 1

def test_help_names_native_geometry_and_actual_arrival_without_hiding_raw_centers():
    help_text = next(t for t in _additional_tools() if t['name'] == 'wow_act')['description']
    for phrase in ('target_guid?', 'approach_action', 'approach_geometry', 'factual object center',
        'receipt.destination', 'stopped-arrival receipt', 'Raw unbound waypoints', 'combat chase'):
        assert phrase in help_text

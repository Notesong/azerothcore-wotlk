"""Existing Body taxi/rez fences resolve only their original native rejection; offline."""
from copy import deepcopy
from pathlib import Path
import sys
import uuid

import pytest

BACKEND = Path('C:/Files/Programs/Codex/Presence/working/backend')
if str(BACKEND) not in sys.path:
    sys.path.insert(0, str(BACKEND))
from tools.game_player_native import NativeGameSession
from tools.game_player_native_taxi import TaxiStartFence
from tools.game_player_native_resurrection import ResurrectionFence

CODE = 'autorun_execution_reserved'
TAXI = {'type': 'taxi_start', 'target_guid': '99', 'taxi_menu_id': 'a'*32, 'destination_node_id': 82}
REZ = {'type': 'resurrection_respond', 'resurrection_offer_id': 'b'*32, 'caster_guid': '77', 'choice': 'accept'}


class Client:
    def __init__(self, response):
        self.response, self.queries = response, []
    def action_result(self, character, identity):
        self.queries.append((character, identity))
        return deepcopy(self.response)
    def execute(self, *args, **kwargs):
        raise AssertionError('rejection resolution must never dispatch')


def native(tmp_path, action, response):
    # Construct only the existing receipt/fence resolver surface: no default
    # Presence paths, database, credentials, providers or live transports.
    session = NativeGameSession.__new__(NativeGameSession)
    session.character, session.client = 'Offline', Client(response)
    session._last_action_result = {}
    identity = response['request_id']
    if action == TAXI:
        session._taxi_fence = TaxiStartFence('Offline', tmp_path/'taxi.json')
        assert session._taxi_fence.begin(identity, action)
        session._pending_taxi_start = session._taxi_fence.load()
        session._last_taxi_result = {}
    else:
        session._resurrection_fence = ResurrectionFence('Offline', tmp_path/'res.json')
        assert session._resurrection_fence.begin(action, identity)
        session._pending_resurrection = session._resurrection_fence.load()
        session._resurrection_poll_offset, session._last_resurrection_result = 0, {}
    return session


def response(identity):
    return {'request_id': identity, 'response': {'v': 1, 'id': identity, 'op': 'action',
        'character': 'Offline', 'ok': False, 'error': {'code': CODE}, 'result': {}}}


@pytest.mark.parametrize('action', [TAXI, REZ])
def test_body_existing_original_false_rejection_clears_only_exact_durable_fence(tmp_path, action):
    identity = str(uuid.uuid4()); session = native(tmp_path, action, response(identity))
    receipt = session.action_receipt(identity, action['type'])
    assert receipt['status'] == 'failed' and receipt['outcome_uncertain'] is False
    assert receipt['resolution'] == 'original_request_rejected'
    if action == TAXI:
        session._resolve_pending_taxi({})
        assert session._taxi_fence.load() is None
        assert session._last_taxi_result['arrived'] is False
    else:
        session._resolve_pending_resurrection({})
        assert session._resurrection_fence.load() == {}
        assert session._last_resurrection_result['recovered'] is False
    assert session.client.queries == [('Offline', identity), ('Offline', identity)]


@pytest.mark.parametrize('action', [TAXI, REZ])
@pytest.mark.parametrize('change', [
    lambda envelope: envelope.update(id='wrong'),
    lambda envelope: envelope.update(op='observe'),
    lambda envelope: envelope.update(character='Other'),
    lambda envelope: envelope['error'].update(code='unknown_request'),
    lambda envelope: envelope['error'].update(code='timeout'),
])
def test_body_existing_unknown_or_unbound_reply_preserves_original_fence(tmp_path, action, change):
    identity = str(uuid.uuid4()); value = response(identity); change(value['response'])
    session = native(tmp_path, action, value)
    if action == TAXI:
        session._resolve_pending_taxi({})
        assert session._taxi_fence.load()['request_id'] == identity
    else:
        session._resolve_pending_resurrection({})
        assert session._resurrection_fence.load()[REZ['resurrection_offer_id']]['request_id'] == identity
    assert session.client.queries == [('Offline', identity)]

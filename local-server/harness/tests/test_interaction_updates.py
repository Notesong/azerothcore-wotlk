"""Offline MCP chat/trade delivery, including immutable receipts and failed attention reads."""
from contextlib import contextmanager
from copy import deepcopy
from pathlib import Path
import uuid
from unittest.mock import patch

import pytest

from presence_acore.client import BridgeError
from presence_acore.interaction_updates import collect_interaction_updates
from presence_acore.mcp_control import McpControlManager
from presence_acore.mcp_server import Inspector, dispatch_operation


EPOCH = "a" * 32
TEXT = "Trade. XP \u2665"


def event(n, **payload):
    return {"type": "chat", "cursor": EPOCH + ":" + str(n), "timestamp": "2026-11-24T16:44:56Z",
            "actor_guid": "103", "payload": {"direction": "incoming", "actor_is_player": True,
                "speaker": "Aurenne", "sender_guid": "103", "chat_type": 51, "language": 1,
                "text": TEXT, **payload}}


class Client:
    timeout = 5.0

    def __init__(self):
        self.calls = []
        self.events = [event(1)]
        self.failing = set()
        self.snapshot = {"sequence": 50, "timestamp": "2026-11-24T16:44:58Z",
            "party": {"leader_guid": "103", "members": [
                {"guid": "102", "name": "Vesper"}, {"guid": "103", "name": "Aurenne"}]},
            "trade": {"trade_id": "99", "revision": 1, "target_guid": "103", "phase": "requested",
                "partner": {"guid": "103", "name": "Aurenne", "distance": 1}, "can_accept": False},
            # The legacy queue can be overrun by addon packets; the journal is independent.
            "events": [{"type": "chat", "language": -1, "text": "addon"}] * 64,
            "event_cursor": 128, "unknown_world_field": "entire observation retained"}

    def request(self, op, character, **args):
        self.calls.append((op, deepcopy(args), self.timeout))
        assert op == "events" and character == "Vesper"
        if op in self.failing:
            raise BridgeError("timeout", "never copy this transport detail")
        return {"schema": "native-event-journal/v1", "cursor": EPOCH + ":100", "epoch": EPOCH,
                "events": deepcopy(self.events) if "since" in args else [],
                "gap": "since" in args, "reset": False, "has_more": False,
                "oldest": EPOCH + ":1", "newest": EPOCH + ":100", "lost_events": "0",
                "excluded_addon_total": "1000"}

    def observe(self, character, after_event_id=0):
        self.calls.append(("observe", {"after_event_id": after_event_id}, self.timeout))
        assert character == "Vesper"
        if "observe" in self.failing:
            raise ValueError("never copy this transport detail")
        return deepcopy(self.snapshot)

    def execute(self, character, action, **args):
        self.calls.append(("execute", deepcopy(action), self.timeout))
        return {"status": "completed", "request_id": args["request_id"], "action_type": action["type"]}


def test_retained_party_leader_message_and_current_trade_survive_addon_flood():
    client = Client()
    value = collect_interaction_updates(client)
    assert value["available"] is True and value["partial"] is False
    assert value["recent_player_messages"][0]["payload"]["text"] == TEXT
    assert value["recent_player_messages"][0]["channel"] == "party_leader"
    assert value["recent_player_messages"][0]["sender_relation"] == "current_party_leader"
    assert value["recent_player_messages"][0]["cursor"] == EPOCH + ":1"
    assert value["trade"]["current"]["phase"] == "requested"
    assert value["trade"]["snapshot_sequence"] == 50
    assert value["journal"]["excluded_addon_total"] == "1000"
    assert value["journal"]["requested_since"] == EPOCH + ":0"
    assert [call[0] for call in client.calls] == ["events", "events", "observe"]
    assert all(0 < call[2] <= 1.5 for call in client.calls)
    assert client.timeout == 5


def test_projection_does_not_promote_npcs_addons_outgoing_or_undirected_stranger_chat():
    client = Client()
    client.events = [event(1), event(2, actor_is_player=False), event(3, language=-1),
                     event(4, language=4294967295), event(5, direction="outgoing"),
                     event(6, decode_error=True)]
    stranger = event(7, chat_type=1)
    stranger["actor_guid"] = "789"
    client.events += [stranger]
    assert [e["cursor"] for e in collect_interaction_updates(client)["recent_player_messages"]] == [EPOCH + ":1"]


def test_incoming_directed_emote_has_exact_target_and_semantics():
    client = Client()
    gesture = event(2, emote="hug", target_guid="102", directed_at_self=True)
    gesture["type"] = "text_emote"
    gesture["payload"].pop("text")
    client.events = [gesture]
    assert collect_interaction_updates(client)["recent_player_messages"][0]["payload"]["emote"] == "hug"


def test_tail_has_explicit_omission_and_age_without_claiming_unread_or_pending():
    client = Client()
    client.events = [event(n) for n in range(1, 21)]
    first = collect_interaction_updates(client)
    second = collect_interaction_updates(client)
    assert first["retained_matching_messages"] == 20
    assert first["earlier_matching_messages_omitted"] == 8
    assert len(first["recent_player_messages"]) == 12
    assert first["recent_player_messages"][0]["cursor"] == EPOCH + ":9"
    assert first["recent_player_messages"][0]["age_sec"] is not None
    assert [x["cursor"] for x in first["recent_player_messages"]] == [
        x["cursor"] for x in second["recent_player_messages"]]
    assert "unread" not in first and "pending_request" not in first


@pytest.mark.parametrize("failing", [{"events"}, {"observe"}, {"events", "observe"}])
def test_partial_or_failed_reads_never_copy_exception_text(failing):
    client = Client()
    client.failing = failing
    value = collect_interaction_updates(client)
    assert value["partial"] is True
    assert value["available"] is (failing != {"events", "observe"})
    assert "transport detail" not in str(value)
    if "events" not in failing:
        assert value["recent_player_messages"][0]["payload"]["text"] == TEXT


def test_known_observation_reuses_world_and_only_reads_retained_journal_tail():
    client = Client()
    value = collect_interaction_updates(client, observation=client.snapshot, baseline=EPOCH + ":100")
    assert value["trade"]["current"]["trade_id"] == "99"
    assert [call[0] for call in client.calls] == ["events"]
    assert client.snapshot["unknown_world_field"] == "entire observation retained"


def test_inventory_reuses_same_snapshot_and_cleanup_requires_current_capacity():
    client = Client()
    client.snapshot.update(self={"guid": "1060"}, bag_capacity={"total_slots": 16,
        "used_slots": 16, "free_slots": 0, "general_free_slots": 0})
    before = deepcopy(client.snapshot)
    value = collect_interaction_updates(client, observation=client.snapshot, baseline=EPOCH + ":100")
    assert value["inventory"]["space_state"] == "full"
    assert value["inventory"]["actor_guid"] == "1060"
    assert value["inventory"]["snapshot_sequence"] == value["trade"]["snapshot_sequence"] == 50
    assert [call[0] for call in client.calls] == ["events"]
    assert client.snapshot == before
    client.snapshot["bag_capacity"].update(used_slots=15, free_slots=1, general_free_slots=1)
    value = collect_interaction_updates(client, baseline=EPOCH + ":100")
    assert value["inventory"]["space_state"] == "available"
    assert [call[0] for call in client.calls] == ["events", "events", "observe"]


def test_failed_observation_has_unknown_inventory_without_extra_reads():
    client = Client()
    client.failing = {"observe"}
    value = collect_interaction_updates(client, baseline=EPOCH + ":100")
    assert value["inventory"]["space_state"] == "unknown"
    assert value["inventory"]["capacity"] is None
    assert [call[0] for call in client.calls] == ["events", "observe"]


def test_explicit_stale_capacity_is_not_relabelled_fresh():
    client = Client()
    client.snapshot.update(_fresh=False, bag_capacity={"total_slots": 16,
        "used_slots": 16, "free_slots": 0, "general_free_slots": 0})
    value = collect_interaction_updates(client, observation=client.snapshot, baseline=EPOCH + ":100")
    assert value["inventory"]["space_state"] == "unknown"
    assert value["inventory"]["observation_fresh"] is False


def test_shared_deadline_skips_reads_and_preserves_already_collected_trade_state():
    client = Client()
    with patch("presence_acore.interaction_updates.time.monotonic", return_value=12.0):
        value = collect_interaction_updates(client, observation=client.snapshot, deadline=12.0)
    assert client.calls == []
    assert value["trade"]["current"]["phase"] == "requested"
    assert value["partial"] is True
    assert value["journal"]["error"] == "attention_read_timeout"


def test_delayed_action_does_not_start_attention_reads_past_shared_deadline():
    from unittest.mock import Mock
    client = Client()
    manager = Mock()
    manager.act.return_value = {"available": True, "status": "completed"}
    clock = [0.0]
    def delayed(*args, **kwargs):
        clock[0] = 12.0
        return manager.act.return_value
    manager.act.side_effect = delayed
    with patch("presence_acore.mcp_control.default_manager", return_value=manager), \
            patch("presence_acore.interaction_updates.time.monotonic", side_effect=lambda: clock[0]):
        value = dispatch_operation(Inspector(client), {"operation": "act", "action": {"type": "stop"}})
    assert value["status"] == "completed"
    assert client.calls == []
    assert value["interaction_updates"]["available"] is False


def test_native_epoch_reset_is_explicit_without_advancing_any_delivery_cursor():
    client = Client()
    original = client.request
    new_epoch = "b" * 32
    def resetting(op, character, **args):
        value = original(op, character, **args)
        if "since" in args:
            value.update(cursor=new_epoch + ":1", epoch=new_epoch, reset=True, previous_epoch_loss_unknown=True)
            value["events"][0]["cursor"] = new_epoch + ":1"
        return value
    client.request = resetting
    value = collect_interaction_updates(client, baseline=EPOCH + ":200")
    assert value["journal"]["reset"] is True
    assert value["journal"]["previous_epoch_loss_unknown"] is True
    assert value["recent_player_messages"][0]["cursor"] == new_epoch + ":1"


@pytest.mark.parametrize("mutation", ["wrong_epoch", "duplicate_cursor", "ahead_cursor"])
def test_malformed_journal_window_is_unavailable_without_undermining_trade(mutation):
    client = Client()
    if mutation == "wrong_epoch":
        client.events[0]["cursor"] = "b" * 32 + ":1"
    elif mutation == "duplicate_cursor":
        client.events.append(deepcopy(client.events[0]))
    else:
        client.events[0]["cursor"] = EPOCH + ":101"
    value = collect_interaction_updates(client)
    assert value["journal"]["available"] is False
    assert value["recent_player_messages"] == []
    assert value["trade"]["current"]["phase"] == "requested"


def test_other_character_observation_never_attaches_vesper_conversation():
    from unittest.mock import Mock
    client = Client()
    client.snapshot["events"] = []
    client.snapshot["event_cursor"] = 0
    client.observe = Mock(return_value=client.snapshot)
    value = Inspector(client, character="Other").live()
    assert value["character"] == "Other" and value["available"] is True
    assert "interaction_updates" not in value
    client.observe.assert_called_once_with("Other", after_event_id=0)


class Runtime:
    def snapshot(self): return {}
    def stop_gracefully(self, prior): pass
    def proves_stopped(self): return True
    def restore(self, prior, **kwargs): return {}


def test_replayed_action_and_cached_receipt_get_fresh_chat_without_changing_receipt(tmp_path):
    @contextmanager
    def locked():
        yield
    private = tmp_path / "private"
    private.mkdir()
    client = Client()
    manager = McpControlManager(Runtime(), client, control_path=tmp_path / "control.json",
        receipt_root=private / "receipts", lock_factory=locked)
    takeover = manager.take_over("test-sdk-session", str(uuid.uuid4()))
    inspector = Inspector(client)
    op_id = str(uuid.uuid4())
    args = {"operation": "act", "owner_session": "test-sdk-session", "control_token": takeover["control_token"],
            "operation_id": op_id, "action": {"type": "stop"}}
    with patch("presence_acore.mcp_control.default_manager", return_value=manager):
        first = dispatch_operation(inspector, args)
        saved = manager.action_result(op_id)
        client.events.append(event(2, text="Please trade now."))
        replayed = dispatch_operation(inspector, args)
        polled = dispatch_operation(inspector, {"operation": "action_result", "operation_id": op_id})
        assert manager.action_result(op_id) == saved
    assert list(first)[0] == "interaction_updates"
    assert replayed["interaction_updates"]["recent_player_messages"][-1]["payload"]["text"] == "Please trade now."
    assert polled["interaction_updates"]["recent_player_messages"][-1]["payload"]["text"] == "Please trade now."
    assert {k: v for k, v in first.items() if k != "interaction_updates"} == saved
    assert {k: v for k, v in replayed.items() if k != "interaction_updates"} == saved
    assert len([call for call in client.calls if call[0] == "execute"]) == 1
    assert "interaction_updates" not in saved


def test_sidecar_failure_leaves_completed_receipt_valid_and_no_automatic_action():
    from unittest.mock import Mock
    manager = Mock()
    receipt = {"available": True, "operation_id": str(uuid.uuid4()), "status": "completed", "result": {"ok": True}}
    manager.act.return_value = deepcopy(receipt)
    client = Client()
    client.failing = {"events", "observe"}
    with patch("presence_acore.mcp_control.default_manager", return_value=manager):
        value = dispatch_operation(Inspector(client), {"operation": "act", "owner_session": "session",
            "operation_id": receipt["operation_id"], "control_token": "a" * 64, "action": {"type": "stop"}})
    assert value["status"] == "completed" and value["available"] is True
    assert value["interaction_updates"]["available"] is False
    assert {k: v for k, v in value.items() if k != "interaction_updates"} == receipt
    assert all(call[0] in {"events", "observe"} for call in client.calls)

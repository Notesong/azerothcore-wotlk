from __future__ import annotations

from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from presence_acore.client import BridgeError
from presence_acore.event_wait import wait_events
from presence_acore.mcp_server import Inspector


class Clock:
    value = 0.0

    def now(self):
        return self.value


class FakeClient:
    timeout = 5.0

    def __init__(self, pages, *, clock=None, costs=None, journal_cost=0, journal_error=None):
        self.pages = list(pages)
        self.calls = []
        self.clock = clock or Clock()
        self.costs = list(costs or [])
        self.journal_cost = journal_cost
        self.journal_error = journal_error

    def request(self, op, character, **args):
        self.calls.append((op, character, args))
        if op != "events":
            raise AssertionError("Unexpected bridge mutation or model call")
        self.clock.value += self.journal_cost
        if self.journal_error:
            raise self.journal_error
        return {"schema": "native-event-journal/v1", "cursor": "a" * 32 + ":42", "events": []}

    def observe(self, character, after_event_id=0):
        self.calls.append(("observe", character, after_event_id))
        self.clock.value += self.costs.pop(0) if self.costs else 0
        if not self.pages:
            raise AssertionError("Read beyond the supplied fake pages")
        value = self.pages.pop(0)
        if isinstance(value, Exception):
            raise value
        return deepcopy(value)


def page(start, count=64, *, sequence=1, since=0):
    events = [{"id": identity, "type": "chat", "text": "recorded text"}
              for identity in range(start, start + count)]
    return {"sequence": sequence, "self": {"name": "Vesper", "x": sequence},
            "events": events, "event_cursor": events[-1]["id"] if events else since,
            "unknown_native_field": {"keep": ["full", "context"]}}


class ChatFreshnessTests(unittest.TestCase):
    def inspect(self, client, since=0):
        with patch("presence_acore.mcp_server.time.monotonic", client.clock.now):
            return Inspector(client).live(since)

    def test_default_drains_retained_128_events_and_uses_final_world_snapshot(self):
        first, second = page(944), page(1008, sequence=2)
        second["events"][-2].update(text="Come lets go to AH", actor_guid="77")
        second["events"][-1].update(text="Vesper, East", actor_guid="77")
        client = FakeClient([first, second, page(0, 0, sequence=3, since=1071)])
        value = self.inspect(client)
        observation = value["observation"]
        self.assertTrue(value["available"])
        self.assertEqual([event["id"] for event in observation["events"]], list(range(944, 1072)))
        self.assertEqual(observation["events"][-1]["text"], "Vesper, East")
        self.assertEqual((observation["event_cursor"], observation["sequence"]), (1071, 3))
        self.assertEqual(client.calls[0][0], "events")
        self.assertEqual([call[2] for call in client.calls if call[0] == "observe"], [0, 1007, 1071])
        self.assertEqual(value["wait_cursor"], "a" * 32 + ":42")
        self.assertEqual(value["event_history"]["has_more"], False)
        self.assertEqual(value["event_history"]["history_before_retained_window"], "unknown")

    def test_explicit_cursor_drains_only_subsequent_events(self):
        client = FakeClient([page(1008), page(1072, 2, sequence=2)])
        value = self.inspect(client, 1007)
        self.assertEqual([e["id"] for e in value["observation"]["events"]], list(range(1008, 1074)))
        self.assertEqual([call[2] for call in client.calls if call[0] == "observe"], [1007, 1071])

    def test_short_page_is_one_read_and_preserves_unicode(self):
        source = page(9, 1)
        source["events"][0]["text"] = "Greetings, traveller. \u2665"
        client = FakeClient([source])
        value = self.inspect(client, 7)
        self.assertEqual(value["observation"], source)
        self.assertEqual([call[0] for call in client.calls], ["events", "observe", "events"])
        self.assertEqual(client.calls[-1][2]["since"], "a" * 32 + ":0")
        self.assertTrue(value["event_history"]["drained"])

    def test_existing_large_explicit_cursor_range_remains_supported(self):
        since = 2**63 - 2
        source = page(since + 1, 1)
        value = self.inspect(FakeClient([source]), since)
        self.assertTrue(value["available"])
        self.assertEqual(value["observation"], source)
        self.assertEqual(value["event_history"]["requested_since"], since)

    def test_empty_page_preserves_requested_cursor_and_full_world(self):
        source = page(0, 0, sequence=5, since=7)
        value = self.inspect(FakeClient([source]), 7)
        self.assertEqual(value["observation"], source)
        self.assertEqual(value["event_history"]["returned_events"], 0)

    def test_four_full_pages_are_bounded_and_coverage_remains_unknown(self):
        client = FakeClient([page(1 + 64 * i, sequence=i + 1) for i in range(4)])
        value = self.inspect(client)
        self.assertEqual(value["observation"]["event_cursor"], 256)
        self.assertEqual(len(value["observation"]["events"]), 256)
        self.assertEqual(value["event_history"]["stop_reason"], "page_limit")
        self.assertFalse(value["event_history"]["drained"])
        self.assertIsNone(value["event_history"]["has_more"])
        self.assertTrue(value["event_history"]["may_have_more"])
        self.assertNotIn("lost_events", value["event_history"])

    def test_budget_includes_journal_and_never_mutates_client_timeout(self):
        client = FakeClient([page(1), page(65, sequence=2)], costs=[5, 5], journal_cost=1)
        value = self.inspect(client)
        self.assertEqual(value["event_history"]["stop_reason"], "time_budget")
        self.assertEqual(value["event_history"]["pages_read"], 2)
        self.assertEqual(value["observation"]["event_cursor"], 128)
        self.assertEqual(client.timeout, 5.0)
        self.assertNotIn("timeout", client.__dict__)

    def test_partial_read_failure_keeps_confirmed_events_and_cursor(self):
        client = FakeClient([page(1), BridgeError("not_online", "PRIVATE ERROR TEXT")])
        value = self.inspect(client)
        self.assertTrue(value["available"])
        self.assertEqual(value["observation"]["event_cursor"], 64)
        self.assertEqual(value["observation"]["sequence"], 1)
        self.assertEqual(value["event_history"]["stop_reason"], "partial_read_failed")
        self.assertEqual(value["event_history"]["read_error"], "not_online")
        self.assertNotIn("PRIVATE ERROR TEXT", json.dumps(value))

    def test_partial_error_code_is_sanitized(self):
        value = self.inspect(FakeClient([page(1), BridgeError("PRIVATE ERROR TEXT", "secret")]))
        self.assertEqual(value["event_history"]["read_error"], "observation_failed")
        self.assertNotIn("PRIVATE", json.dumps(value))

    def test_initial_bridge_failure_retains_existing_unavailable_contract(self):
        value = self.inspect(FakeClient([BridgeError("not_online", "secret")]))
        self.assertFalse(value["available"])
        self.assertEqual(value["error"]["code"], "not_online")
        self.assertNotIn("secret", json.dumps(value))

    def test_repeated_page_stops_without_duplicating_events(self):
        source = page(1)
        value = self.inspect(FakeClient([source, source]))
        self.assertEqual(value["event_history"]["stop_reason"], "nonadvancing_cursor")
        self.assertEqual(len(value["observation"]["events"]), 64)
        self.assertEqual(value["observation"]["event_cursor"], 64)

    def test_identical_overlap_is_deduplicated_and_newer_world_preserved(self):
        client = FakeClient([page(1), page(64, sequence=2), page(0, 0, sequence=3, since=127)])
        value = self.inspect(client)
        self.assertEqual([e["id"] for e in value["observation"]["events"]], list(range(1, 128)))
        self.assertEqual(value["observation"]["sequence"], 3)

    def test_malformed_later_pages_never_advance_validated_cursor(self):
        malformed = []
        conflicting = page(64)
        conflicting["events"][0]["text"] = "conflicting duplicate"
        malformed.append(conflicting)
        for field, invalid in (("event_cursor", 9999), ("event_cursor", None), ("event_cursor", True),
                               ("events", ["malformed event"]), ("events", [{"id": []}])):
            candidate = page(65)
            candidate[field] = invalid
            malformed.append(candidate)
        malformed.extend([[], {"sequence": 2}, page(65, 65)])
        for candidate in malformed:
            with self.subTest(candidate=type(candidate).__name__):
                value = self.inspect(FakeClient([page(1), candidate]))
                self.assertTrue(value["available"])
                self.assertEqual(value["observation"], page(1))
                self.assertEqual(value["event_history"]["stop_reason"], "invalid_event_window")
                self.assertIsNone(value["event_history"]["has_more"])

    def test_invalid_first_window_is_unavailable_without_untrusted_cursor(self):
        for candidate in ([], {**page(1), "event_cursor": 9999}):
            with self.subTest(candidate=type(candidate).__name__):
                value = self.inspect(FakeClient([candidate]))
                self.assertFalse(value["available"])
                self.assertNotIn("observation", value)
                self.assertEqual(value["error"]["code"], "observation_failed")

    def test_missing_legacy_metadata_keeps_full_world_without_inventing_cursor(self):
        source = {"sequence": 9, "unknown_native_field": {"keep": True}}
        value = self.inspect(FakeClient([source]))
        self.assertTrue(value["available"])
        self.assertEqual(value["observation"], source)
        self.assertEqual(value["event_history"]["stop_reason"], "event_window_unavailable")
        self.assertEqual(value["event_history"]["validated_events"], 0)
        self.assertIsNone(value["event_history"]["has_more"])
        self.assertNotIn("event_cursor", value["observation"])

    def test_native_context_is_unclipped_and_existing_secret_filter_remains(self):
        source = page(1, 1)
        source["long_text"] = "\u2665" * 100000
        source["nearby_units"] = [{"guid": str(i), "native_unknown": {"unchanged": True}} for i in range(1000)]
        source["api_key"] = "PRIVATE"
        value = self.inspect(FakeClient([source]))
        self.assertEqual(value["observation"]["long_text"], source["long_text"])
        self.assertEqual(value["observation"]["nearby_units"], source["nearby_units"])
        self.assertEqual(value["observation"]["unknown_native_field"], source["unknown_native_field"])
        self.assertNotIn("PRIVATE", json.dumps(value))

    def test_journal_failure_does_not_prevent_snapshot(self):
        client = FakeClient([page(1, 1)], journal_error=BridgeError("unsupported", "private"))
        value = self.inspect(client)
        self.assertTrue(value["available"])
        self.assertFalse(value["event_journal_available"])
        self.assertNotIn("wait_cursor", value)

    def test_status_uses_same_drain_without_real_control_manager(self):
        client = FakeClient([page(1), page(65, 1, sequence=2)])
        with tempfile.TemporaryDirectory() as directory, \
                patch("presence_acore.mcp_server.time.monotonic", client.clock.now), \
                patch("presence_acore.mcp_control.default_manager", return_value=Mock(status=lambda: {"state": "fixture"})):
            value = Inspector(client, presence_root=Path(directory)).status(0)
        self.assertEqual(value["live"]["observation"]["event_cursor"], 65)
        self.assertEqual(value["manual_control"], {"state": "fixture"})

    def test_wait_nested_snapshot_uses_same_drain(self):
        client = FakeClient([page(1), page(65, 1, sequence=2)])
        inspector = Inspector(client)
        with patch("presence_acore.mcp_server.time.monotonic", client.clock.now):
            value = wait_events(client, inspector.live, timeout_sec=0,
                                monotonic=client.clock.now, sleep=lambda seconds: None)
        self.assertTrue(value["available"])
        self.assertEqual(value["snapshot"]["observation"]["event_cursor"], 65)
        self.assertEqual(value["snapshot"]["wait_cursor"], "a" * 32 + ":42")


if __name__ == "__main__":
    unittest.main()

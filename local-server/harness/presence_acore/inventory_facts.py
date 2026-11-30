"""Small observed inventory facts and exact loot receipts; never a cleanup policy."""
from __future__ import annotations

import re
from typing import Any


_UINT32 = 0xFFFFFFFF
_CAPACITY_KEYS = ('total_slots', 'used_slots', 'free_slots', 'general_free_slots')
_LOOT_KEYS = ('items', 'copper', 'skipped_slots', 'partial', 'details_omitted')
_STATES = {'accepted', 'completed', 'failed', 'unknown', 'pending', 'in_progress'}
_MEANING = (
    'Current general bag space, not proof of owning any particular item. A sale alone does not resolve '
    'capacity; inspect this fresh capacity after cleanup. Full bags may still accept coins or existing stacks. '
    'Completed partial loot does not mean every offered item was stored; only receipt items are verified gains.'
)


def _uint(value: Any, maximum: int = _UINT32) -> bool:
    return type(value) is int and 0 <= value <= maximum


def _guid(value: Any) -> bool:
    return (isinstance(value, str) and value.isascii() and 0 < len(value) <= 20
        and value[0] != '0' and value.isdecimal() and int(value) <= 0xFFFFFFFFFFFFFFFF)


def _request_token(value: Any) -> bool:
    # Body uses uuid4().hex, MCP uses canonical UUIDs, and offline callers can
    # provide their own stable request tokens. Preserve the exact original.
    return isinstance(value, str) and re.fullmatch(r'[A-Za-z0-9_-]{1,128}', value) is not None


def _code(value: Any) -> bool:
    return isinstance(value, str) and re.fullmatch(r'[a-z][a-z0-9_]{0,63}', value) is not None


def compact_loot_outcome(value: Any, *, request_id: str | None = None,
                         target_guid: str | None = None) -> dict[str, Any]:
    """Copy a bounded loot outcome only when all supplied identities agree.

    Supports a native receipt, an execution's ``details``, or an MCP ``result``.
    The expected identity checks observed identity; it never fills a missing request token.
    """
    if (not isinstance(value, dict) or request_id is not None and not _request_token(request_id)
            or target_guid is not None and not _guid(target_guid)):
        return {}
    layers = [value]
    for key in ('result', 'details'):
        if key in value:
            if not isinstance(value[key], dict):
                return {}
            layers.append(value[key])
    # An MCP result may contain an execution wrapper; stop at this fixed depth.
    if len(layers) == 2 and isinstance(layers[1].get('details'), dict):
        layers.append(layers[1]['details'])
    identities = [row[key] for row in layers for key in ('request_id', 'operation_id') if key in row]
    if (not identities or any(not _request_token(identity) for identity in identities)
            or len(set(identities)) != 1 or request_id is not None and identities[0] != request_id):
        return {}
    actions = [row[key] for row in layers for key in ('requested_action', 'action_type') if key in row]
    if any(action != 'loot' for action in actions):
        return {}
    targets = [row['target_guid'] for row in layers if 'target_guid' in row]
    if (any(not _guid(target) for target in targets) or len(set(targets)) > 1
            or targets and target_guid is not None and targets[0] != target_guid):
        return {}
    if not actions and not any(key in row for row in layers for key in _LOOT_KEYS) \
            and not (request_id is not None and target_guid is not None):
        return {}
    result: dict[str, Any] = {'request_id': identities[0], 'requested_action': 'loot'}
    if targets or target_guid is not None:
        result['target_guid'] = targets[0] if targets else target_guid
    actors = [row['actor_guid'] for row in layers if 'actor_guid' in row]
    if any(not _guid(actor) for actor in actors) or len(set(actors)) > 1:
        return {}
    if actors:
        result['actor_guid'] = actors[0]
    for key, valid in (
            ('source_observation_sequence', lambda number: _uint(number, 0xFFFFFFFFFFFFFFFF)),):
        entries = [row[key] for row in layers if key in row]
        if entries and all(valid(entry) for entry in entries) and len(set(entries)) == 1:
            result[key] = entries[0]
    status_conflict = False
    for key in ('status', 'executed', 'submitted', 'outcome_uncertain', 'error_code', 'reason'):
        entries = [row[key] for row in layers if key in row]
        if not entries:
            continue
        entry = entries[0]
        if key == 'status':
            if all(isinstance(item, str) and item in _STATES for item in entries) and len(set(entries)) == 1:
                result[key] = entry
            else:
                result[key] = 'unknown'
                status_conflict = True
        elif key == 'outcome_uncertain':
            result[key] = any(item is not False for item in entries)
        elif key in {'executed', 'submitted'}:
            if all(type(item) is bool for item in entries) and len(set(entries)) == 1:
                result[key] = entry
        elif key in {'error_code', 'reason'} and _code(entry):
            result[key] = entry
    if status_conflict:
        result['outcome_uncertain'] = True
    if 'error_code' not in result:
        error = value.get('error')
        error = error.get('code') if isinstance(error, dict) else error
        if _code(error):
            result['error_code'] = error
    details: dict[str, Any] = {}
    for row in layers:
        for key in ('copper', 'skipped_slots'):
            if key in row and _uint(row[key]):
                details[key] = row[key]
        for key in ('partial', 'details_omitted', 'items_details_omitted'):
            if type(row.get(key)) is bool:
                details[key] = details.get(key) is True or row[key]
        if 'items' in row:
            items = row['items']
            if (isinstance(items, list) and all(isinstance(item, dict)
                    and _uint(item.get('item_id')) and item['item_id'] > 0
                    and _uint(item.get('count')) and item['count'] > 0 for item in items)):
                details['items'] = [{key: item[key] for key in ('item_id', 'count')} for item in items[:4]]
                if len(items) > 4:
                    details['items_coverage'] = {'reported_rows': len(items), 'included': 4,
                        'omitted': len(items) - 4}
                elif isinstance(row.get('items_coverage'), dict):
                    coverage = row['items_coverage']
                    if (all(_uint(coverage.get(key)) for key in ('reported_rows', 'included', 'omitted'))
                            and coverage['included'] == len(items)
                            and coverage['reported_rows'] == coverage['included'] + coverage['omitted']):
                        details['items_coverage'] = {key: coverage[key]
                            for key in ('reported_rows', 'included', 'omitted')}
            else:
                details['items_details_omitted'] = True
    if details:
        result['details'] = details
    return result


def inventory_status(observation: Any, *, loot_result: Any = None) -> dict[str, Any]:
    """Report space only from an explicitly fresh, internally consistent native snapshot."""
    observation = observation if isinstance(observation, dict) else {}
    actor = observation.get('self')
    actor = actor if isinstance(actor, dict) else {}
    fresh = observation.get('_fresh') is True and observation.get('observation_fresh', True) is True
    result: dict[str, Any] = {'scope': 'native_inventory_status_v1', 'observation_fresh': fresh,
        'capacity': None, 'space_state': 'unknown', 'meaning': _MEANING}
    if _guid(actor.get('guid')):
        result['actor_guid'] = actor['guid']
    if _uint(observation.get('sequence'), 0xFFFFFFFFFFFFFFFF):
        result['snapshot_sequence'] = observation['sequence']
    timestamp = observation.get('timestamp')
    if isinstance(timestamp, str) and 0 < len(timestamp) <= 64:
        result['snapshot_timestamp'] = timestamp
    capacity = observation.get('bag_capacity')
    if (fresh and isinstance(capacity, dict) and all(_uint(capacity.get(key)) for key in _CAPACITY_KEYS)
            and capacity['total_slots'] > 0
            and capacity['used_slots'] + capacity['free_slots'] == capacity['total_slots']
            and capacity['general_free_slots'] <= capacity['free_slots']):
        result['capacity'] = {key: capacity[key] for key in _CAPACITY_KEYS}
        result['space_state'] = 'full' if capacity['general_free_slots'] == 0 else 'available'
    if loot_result is None:
        controller = observation.get('controller')
        if isinstance(controller, dict) and 'last_loot_result' in controller:
            loot_result = controller.get('last_loot_result')
        elif (isinstance(controller, dict) and isinstance(controller.get('last_action_result'), dict)
                and controller['last_action_result'].get('requested_action') == 'loot'):
            loot_result = controller['last_action_result']
        else:
            previous = observation.get('inventory_status')
            if (isinstance(previous, dict) and previous.get('scope') == 'native_inventory_status_v1'
                    and ('actor_guid' not in previous or previous['actor_guid'] == actor.get('guid'))):
                # A historical receipt can persist independently of the newest
                # action; prior capacity is never reused as current evidence.
                loot_result = previous.get('last_loot_result')
    compact = compact_loot_outcome(loot_result)
    if (compact and _guid(actor.get('guid'))
            and ('actor_guid' not in compact or compact['actor_guid'] == actor['guid'])):
        result['last_loot_result'] = compact
    return result

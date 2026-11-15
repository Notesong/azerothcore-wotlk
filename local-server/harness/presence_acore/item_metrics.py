"""Pure, additive item metrics from explicitly observed template facts only.

This is not a damage simulator or equipment policy. The installed bridge exposes
only ItemTemplate::Damage[0], so the derived number must never be called total
weapon DPS or character/combat-meter DPS.
"""
from __future__ import annotations

from copy import deepcopy
import math
from typing import Any

BASE_COMPONENT_DPS_LEGEND = (
    "Base component weapon DPS = ((damage_min + damage_max) / 2) / (delay_ms / 1000). "
    "Derived from the first item-template damage component (Damage[0]) only; not total weapon, "
    "character or combat-meter DPS. Excludes other damage components, attack power, ammunition, "
    "buffs, enchants, procs, hit/crit and target mitigation. Missing/invalid inputs remain unknown."
)


def base_component_dps(item: Any) -> float | None:
    """Average first-component template damage per second for observed weapons."""
    if not isinstance(item, dict) or type(item.get('class')) is not int or item['class'] != 2:
        return None
    values = [item.get(key) for key in ('damage_min', 'damage_max', 'delay_ms')]
    try:
        finite = all(type(value) in (int, float) and math.isfinite(value) for value in values)
    except OverflowError:
        finite = False
    if not finite:
        return None
    low, high, delay = values
    if low < 0 or high < low or high <= 0 or delay <= 0:
        return None
    seconds = delay / 1000
    if seconds <= 0:
        return None
    value = (low / 2 + high / 2) / seconds
    return round(value, 3) if math.isfinite(value) else None


def enrich_item_metrics(snapshot: dict[str, Any]) -> dict[str, Any]:
    """Copy a full snapshot and annotate only known ItemFacts collections.

    Unrelated fields, array lengths, order, raw item inputs and caller-owned
    objects are preserved. The sole historical exception is ItemFacts under
    trade_receipt.approved_offer; its IDs, outcomes and transition facts remain
    untouched. Recorded requests, other receipt payloads, arbitrary context and
    the identity-only inventory index are never traversed. Existing keys are
    retained; calling this twice is idempotent.
    """
    result = deepcopy(snapshot)
    added = False

    def item(value):
        nonlocal added
        if not isinstance(value, dict) or 'base_component_dps' in value:
            return value
        dps = base_component_dps(value)
        if dps is None:
            return value
        added = True
        return {**deepcopy(value), 'base_component_dps': dps}

    def items(value):
        return [item(row) for row in value] if isinstance(value, list) else value

    def offer(value):
        if not isinstance(value, dict):
            return value
        selected = dict(value)
        if 'items' in selected:
            selected['items'] = items(selected['items'])
        if 'nontraded_item' in selected:
            selected['nontraded_item'] = item(selected['nontraded_item'])
        return selected

    for key in ('inventory', 'equipment', 'buyback'):
        if key in result:
            result[key] = items(result[key])
    if 'inspected_item' in result:
        result['inspected_item'] = item(result['inspected_item'])
    vendor = result.get('vendor')
    if isinstance(vendor, dict) and 'items' in vendor:
        result['vendor'] = {**vendor, 'items': items(vendor['items'])}
    dialog = result.get('quest_dialog')
    if isinstance(dialog, dict):
        result['quest_dialog'] = dict(dialog)
        for key in ('choice_rewards', 'fixed_rewards'):
            if key in dialog:
                result['quest_dialog'][key] = items(dialog[key])
    rolls = result.get('loot_rolls')
    if isinstance(rolls, list):
        result['loot_rolls'] = [{**roll, 'item': item(roll['item'])}
            if isinstance(roll, dict) and 'item' in roll else roll for roll in rolls]
    trade = result.get('trade')
    if isinstance(trade, dict):
        result['trade'] = dict(trade)
        for key in ('self_offer', 'partner_offer'):
            if key in trade:
                result['trade'][key] = offer(trade[key])
        if 'outgoing_items' in trade:
            result['trade']['outgoing_items'] = items(trade['outgoing_items'])
    # The approved offer is a historical item view, not proof of current ownership.
    receipt = result.get('trade_receipt')
    approved = receipt.get('approved_offer') if isinstance(receipt, dict) else None
    if isinstance(approved, dict):
        result['trade_receipt'] = {**receipt, 'approved_offer': dict(approved)}
        for key in ('self_offer', 'partner_offer'):
            if key in approved:
                result['trade_receipt']['approved_offer'][key] = offer(approved[key])
    if added:
        if 'item_fact_formats' not in result:
            result['item_fact_formats'] = {'base_component_dps': BASE_COMPONENT_DPS_LEGEND}
        elif isinstance(result['item_fact_formats'], dict):
            result['item_fact_formats'] = dict(result['item_fact_formats'])
            result['item_fact_formats'].setdefault('base_component_dps', BASE_COMPONENT_DPS_LEGEND)
    return result

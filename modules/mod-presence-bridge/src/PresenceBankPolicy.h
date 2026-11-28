/* Local whole-stack bank protocol, GPL v2 or later. */
#ifndef PRESENCE_BANK_POLICY_H
#define PRESENCE_BANK_POLICY_H

#include <cstdint>
#include <limits>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

namespace Presence
{
enum class BankRegion : std::uint8_t
{
    Other, Inventory, Bank
};

inline BankRegion BankContentRegion(std::uint8_t bag, std::uint8_t slot,
    std::uint32_t containerSlots, std::uint8_t unlockedBankBags)
{
    // 3.3.5 positions: equipment/equipped bags, keyring, currency and buyback
    // are deliberately absent. Equipped bag objects are never contents transfers.
    if (bag == 255 && slot >= 23 && slot < 39)
        return BankRegion::Inventory;
    if (bag >= 19 && bag < 23 && slot < containerSlots)
        return BankRegion::Inventory;
    if (bag == 255 && slot >= 39 && slot < 67)
        return BankRegion::Bank;
    if (bag >= 67 && bag < 74 && std::uint32_t(bag - 67) < unlockedBankBags && slot < containerSlots)
        return BankRegion::Bank;
    return BankRegion::Other;
}

inline bool BankCanonicalGuid(std::string_view text, std::uint64_t& value)
{
    value = 0;
    if (text.empty() || text.size() > 20 || text.front() == '0')
        return false;
    std::uint64_t parsed = 0;
    for (char digit : text)
    {
        if (digit < '0' || digit > '9'
            || parsed > (std::numeric_limits<std::uint64_t>::max() - std::uint64_t(digit - '0')) / 10)
            return false;
        parsed = parsed * 10 + std::uint64_t(digit - '0');
    }
    value = parsed;
    return true;
}

inline bool BankWholeStackCount(bool specified, std::uint32_t requested, std::uint32_t current)
{
    return current && (!specified || requested == current);
}

inline bool BankSourceSafe(bool owned, BankRegion actual, BankRegion required,
    bool inTrade, bool wrapped, bool nonemptyBag)
{
    return owned && required != BankRegion::Other && actual == required && !inTrade && !wrapped && !nonemptyBag;
}

struct BankAccessFacts
{
    bool owned = false;
    bool alive = false;
    bool combat = false;
    bool ready = false;
    bool busy = false;
    bool frame = false;
    bool banker = false;
};

struct BankFrame
{
    std::uintptr_t session = 0;
    std::uint64_t actor = 0;
    std::uint64_t banker = 0;
    std::uint32_t map = 0;
    std::uint32_t instance = 0;
    std::uint64_t revision = 0;
};

inline bool BankFrameCurrent(BankFrame const& frame, std::uintptr_t session, std::uint64_t actor,
    std::uint32_t map, std::uint32_t instance, bool owned, bool alive, bool combat, bool ready, bool banker)
{
    return frame.session && frame.session == session && frame.actor && frame.actor == actor && frame.banker
        && frame.map == map && frame.instance == instance && owned && alive && !combat && ready && banker;
}

inline bool RetainBankFrame(BankFrame& frame, std::uintptr_t session, std::uint64_t actor,
    std::uint32_t map, std::uint32_t instance, bool owned, bool alive, bool combat, bool ready, bool banker)
{
    bool current = BankFrameCurrent(frame, session, actor, map, instance, owned, alive, combat, ready, banker);
    if (!current)
        frame = {};
    return current;
}

inline std::string_view BankUnavailableReason(BankAccessFacts const& facts)
{
    if (!facts.owned)
        return "not_attached";
    if (!facts.alive)
        return "dead";
    if (facts.combat)
        return "in_combat";
    if (!facts.ready)
        return "character_not_ready";
    if (facts.busy)
        return "busy";
    if (!facts.frame)
        return "bank_not_open";
    if (!facts.banker)
        return "banker_unavailable";
    return {};
}

struct BankStack
{
    std::uint64_t guid = 0;
    std::uint32_t entry = 0;
    std::uint32_t count = 0;
    std::uint8_t bag = 0;
    std::uint8_t slot = 0;
    bool operator==(BankStack const&) const = default;
};

enum class BankTransferOutcome
{
    Unknown, Unchanged, Completed
};

struct BankAddition
{
    BankStack item;
    std::uint32_t added = 0;
};

struct BankTransferProof
{
    BankTransferOutcome outcome = BankTransferOutcome::Unknown;
    std::vector<BankAddition> stored;
};

inline bool BankStackMap(std::vector<BankStack> const& rows, std::map<std::uint64_t, BankStack>& output)
{
    if (rows.size() > 512)
        return false;
    for (auto const& row : rows)
        if (!row.guid || !row.entry || !row.count || !output.emplace(row.guid, row).second)
            return false;
    return true;
}

inline BankTransferProof VerifyBankTransfer(std::vector<BankStack> const& beforeSource,
    std::vector<BankStack> const& beforeDestination, std::vector<BankStack> const& afterSource,
    std::vector<BankStack> const& afterDestination, std::uint64_t original, std::uint32_t entry,
    std::uint32_t count)
{
    BankTransferProof proof;
    std::map<std::uint64_t, BankStack> source, destination, currentSource, currentDestination;
    if (!BankStackMap(beforeSource, source) || !BankStackMap(beforeDestination, destination)
        || !BankStackMap(afterSource, currentSource) || !BankStackMap(afterDestination, currentDestination))
        return proof;
    auto previous = source.find(original);
    if (!count || previous == source.end() || previous->second.entry != entry || previous->second.count != count)
        return proof;
    for (auto const& [guid, unused] : source)
        if (destination.contains(guid))
            return proof;
    for (auto const& [guid, unused] : currentSource)
        if (currentDestination.contains(guid))
            return proof;
    if (source == currentSource && destination == currentDestination)
    {
        proof.outcome = BankTransferOutcome::Unchanged;
        return proof;
    }
    source.erase(original);
    if (source != currentSource)
        return proof; // Partial removal or another source item changed.
    std::uint64_t added = 0;
    std::vector<BankAddition> stored;
    for (auto const& [guid, old] : destination)
    {
        auto current = currentDestination.find(guid);
        if (current == currentDestination.end() || current->second.entry != old.entry
            || current->second.bag != old.bag || current->second.slot != old.slot
            || current->second.count < old.count)
            return proof;
    }
    for (auto const& [guid, current] : currentDestination)
    {
        auto old = destination.find(guid);
        std::uint32_t increase = current.count - (old == destination.end() ? 0 : old->second.count);
        if (increase && current.entry != entry)
            return proof;
        if (increase)
        {
            added += increase;
            stored.push_back({current, increase});
        }
    }
    if (added != count)
    {
        return proof;
    }
    proof.outcome = BankTransferOutcome::Completed;
    proof.stored = std::move(stored);
    return proof;
}
}

#endif

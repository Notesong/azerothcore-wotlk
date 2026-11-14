/* Normal quest area-trigger notifications, released under the GNU GPL v2 or later. */
#ifndef PRESENCE_QUEST_EXPLORATION_POLICY_H
#define PRESENCE_QUEST_EXPLORATION_POLICY_H

#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>

namespace Presence
{
struct QuestAreaTriggerFacts
{
    bool ownedReady = false;
    bool triggerKnown = false;
    bool linkedQuestKnown = false;
    bool questStatusKnown = false;
    bool questIncomplete = false;
    bool explorationRequired = false;
    bool explorationRecorded = false;
};

inline bool QuestAreaTriggerEligible(QuestAreaTriggerFacts const& facts)
{
    return facts.ownedReady && facts.triggerKnown && facts.linkedQuestKnown && facts.questStatusKnown
        && facts.questIncomplete && facts.explorationRequired && !facts.explorationRecorded;
}

inline std::optional<bool> QuestAcceptMenuEligibility(bool basicEligible, bool freeLogSlot, bool sourceItem)
{
    if (!basicEligible || !freeLogSlot)
        return false;
    // Normal CanAddQuest can emit inventory errors even with msg=false.
    // Storage eligibility stays unknown until the actual acceptance attempt.
    if (sourceItem)
        return std::nullopt;
    return true;
}

inline bool QuestTurnInDialogReady(bool accessible, bool involved, bool templateKnown,
    bool completionReady, bool held, bool unheldAutoCompleteVisible)
{
    return accessible && involved && templateKnown && completionReady
        && (held || unheldAutoCompleteVisible);
}

class QuestAreaTriggerEpisodes
{
public:
    bool BeginSample(std::uint64_t now, std::uint32_t map, std::uint32_t instance)
    {
        if (!_contextKnown || _map != map || _instance != instance)
        {
            Reset();
            _contextKnown = true;
            _map = map;
            _instance = instance;
        }
        if (now < _nextSample)
            return false;
        constexpr std::uint64_t period = 500;
        _nextSample = now > std::numeric_limits<std::uint64_t>::max() - period
            ? std::numeric_limits<std::uint64_t>::max() : now + period;
        return true;
    }

    bool Observe(std::uint32_t trigger, std::uint32_t quest, bool eligible, bool inside)
    {
        if (!trigger || !quest || !eligible)
        {
            _entries.erase(trigger);
            return false;
        }
        auto& entry = _entries[trigger];
        bool entered = inside && (entry.quest != quest || !entry.inside);
        entry = {quest, inside};
        // A declined/script-handled notification is not evidence that retrying
        // it unchanged is safe. Only a real exit/re-entry rearms this episode.
        return entered;
    }

    void Retain(std::set<std::uint32_t> const& observed)
    {
        for (auto entry = _entries.begin(); entry != _entries.end();)
            if (!observed.contains(entry->first))
                entry = _entries.erase(entry);
            else
                ++entry;
    }

    void Reset()
    {
        _entries.clear();
        _contextKnown = false;
        _nextSample = 0;
    }

private:
    struct Entry
    {
        std::uint32_t quest = 0;
        bool inside = false;
    };

    std::map<std::uint32_t, Entry> _entries;
    bool _contextKnown = false;
    std::uint32_t _map = 0;
    std::uint32_t _instance = 0;
    std::uint64_t _nextSample = 0;
};
}

#endif

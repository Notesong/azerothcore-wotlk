/* Headless normal portal-entry notifications, released under the GNU GPL v2 or later. */
#ifndef PRESENCE_AREA_TRIGGER_POLICY_H
#define PRESENCE_AREA_TRIGGER_POLICY_H

#include <cstdint>
#include <limits>
#include <set>

namespace Presence
{
class AreaTriggerEntryEpisodes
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

    bool Observe(std::uint32_t trigger, bool inside)
    {
        if (!trigger)
            return false;
        if (!inside)
        {
            _inside.erase(trigger);
            return false;
        }
        // A refusal or script-handled packet is not permission to retry unchanged.
        return _inside.insert(trigger).second;
    }

    void Retain(std::set<std::uint32_t> const& observed)
    {
        for (auto entry = _inside.begin(); entry != _inside.end();)
            if (!observed.contains(*entry))
                entry = _inside.erase(entry);
            else
                ++entry;
    }

    void Reset()
    {
        _inside.clear();
        _contextKnown = false;
        _nextSample = 0;
    }

private:
    std::set<std::uint32_t> _inside;
    bool _contextKnown = false;
    std::uint32_t _map = 0;
    std::uint32_t _instance = 0;
    std::uint64_t _nextSample = 0;
};
}

#endif

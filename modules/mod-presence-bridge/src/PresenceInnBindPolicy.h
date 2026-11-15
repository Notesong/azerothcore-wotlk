/* Ordinary selected innkeeper bind protocol, released under the GNU GPL v2 or later. */
#ifndef PRESENCE_INN_BIND_POLICY_H
#define PRESENCE_INN_BIND_POLICY_H

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace Presence
{
struct InnBindPoint
{
    std::uint32_t map;
    std::uint32_t area;
    float x;
    float y;
    float z;
};

inline bool InnBindPointMatches(InnBindPoint const& observed, InnBindPoint const& current)
{
    return observed.map == current.map && observed.area == current.area
        && std::isfinite(observed.x) && std::isfinite(observed.y) && std::isfinite(observed.z)
        && observed.x == current.x && observed.y == current.y && observed.z == current.z;
}

struct InnBindProtocol
{
    std::uint64_t owner;
    std::uint64_t target;
    std::string request;
    bool confirmed = false;
    bool activated = false;
    bool updated = false;
    InnBindPoint updatePoint{};

    bool Matches(std::uint64_t observedOwner, std::string_view observedRequest) const
    {
        return owner && target && !request.empty() && owner == observedOwner && request == observedRequest;
    }

    bool Confirm(std::uint64_t observedOwner, std::string_view observedRequest, std::uint64_t observedTarget)
    {
        if (activated || !Matches(observedOwner, observedRequest) || target != observedTarget)
            return false;
        confirmed = true;
        return true;
    }

    bool ReserveActivation(bool eligible)
    {
        if (!eligible || !confirmed || activated)
            return false;
        activated = true;
        return true;
    }

    bool ObserveUpdate(std::uint64_t observedOwner, std::string_view observedRequest,
        InnBindPoint const& observed, InnBindPoint const& current)
    {
        if (!activated || !Matches(observedOwner, observedRequest) || !InnBindPointMatches(observed, current))
            return false;
        updated = true;
        updatePoint = observed;
        return true;
    }
};
}

#endif

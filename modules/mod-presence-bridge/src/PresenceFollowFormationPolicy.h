#ifndef PRESENCE_FOLLOW_FORMATION_POLICY_H
#define PRESENCE_FOLLOW_FORMATION_POLICY_H

#include "PresenceQuestCommand.h"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Presence
{
enum class FollowFormation : std::uint8_t
{
    Beside,
    Behind
};

constexpr std::string_view FollowFormationName(FollowFormation mode)
{
    return mode == FollowFormation::Behind ? "behind" : "beside";
}

constexpr float FollowFormationAngle(FollowFormation mode)
{
    return float(mode == FollowFormation::Behind ? 3.14159265358979323846 : 1.57079632679489661923);
}

struct FollowFormationInput
{
    bool addressed = false;
    bool valid = false;
    bool status = false;
    FollowFormation mode = FollowFormation::Beside;
};

constexpr FollowFormationInput ParseFollowFormationCommand(std::string_view text, std::string_view character)
{
    if (!CommandEqual(CommandWord(text), character) || !CommandEqual(CommandWord(text), "formation"))
        return {};
    FollowFormationInput result;
    std::string_view argument = CommandWord(text);
    if (CommandEqual(argument, "status"))
        result.status = true;
    else if (CommandEqual(argument, "behind"))
        result.mode = FollowFormation::Behind;
    else if (!CommandEqual(argument, "beside"))
        return result;
    if (!TrimCommand(text).empty())
        return {};
    result.addressed = result.valid = true;
    return result;
}

constexpr bool FollowFormationAuthorized(bool owned, bool sameParty, bool leader, bool sameCharacter, bool fresh)
{
    return owned && sameParty && leader && sameCharacter && fresh;
}

inline bool FollowFormationAngleMatches(float actual, FollowFormation mode)
{
    return std::isfinite(actual) && std::abs(actual - FollowFormationAngle(mode)) <= 0.0001f;
}

inline constexpr std::size_t FollowFormationMaxActors = 64;
inline constexpr std::size_t FollowFormationMaxBytes = 16384;
}

#endif

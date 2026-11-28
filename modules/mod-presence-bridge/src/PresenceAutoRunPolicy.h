/* Local bounded forward-input policy, GPL v2 or later. */
#ifndef PRESENCE_AUTO_RUN_POLICY_H
#define PRESENCE_AUTO_RUN_POLICY_H

#include "PresenceQuestCommand.h"
#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

namespace Presence
{
inline constexpr double AutoRunDefaultSeconds = 30.0;
inline constexpr double AutoRunMaximumSeconds = 120.0;
inline constexpr double AutoRunMinimumSeconds = 0.1;
inline constexpr double AutoRunTwoPi = 6.28318530717958647692;

inline bool AutoRunValidDuration(double value)
{
    return std::isfinite(value) && value >= AutoRunMinimumSeconds && value <= AutoRunMaximumSeconds;
}

inline bool AutoRunValidHeading(double value)
{
    return std::isfinite(value) && value >= 0.0 && value < AutoRunTwoPi;
}

inline double AutoRunCanonicalHeading(double value)
{
    if (!std::isfinite(value))
        return 0.0;
    value = std::fmod(value, AutoRunTwoPi);
    return value < 0.0 ? value + AutoRunTwoPi : value;
}

struct AutoRunPoint
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline bool AutoRunValidPoint(AutoRunPoint const& point)
{
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z)
        && std::abs(point.x) <= 17066.0 && std::abs(point.y) <= 17066.0 && std::abs(point.z) <= 17066.0;
}

inline AutoRunPoint AutoRunForwardPoint(AutoRunPoint const& start, double heading, double distance)
{
    return {start.x + std::cos(heading) * distance, start.y + std::sin(heading) * distance, start.z};
}

inline bool AutoRunSupportedStep(AutoRunPoint const& previous, AutoRunPoint const& next)
{
    return AutoRunValidPoint(previous) && AutoRunValidPoint(next)
        && std::hypot(next.x - previous.x, next.y - previous.y) <= 0.126
        && std::abs(next.z - previous.z) <= 0.5;
}

struct AutoRunStepPlan
{
    std::vector<AutoRunPoint> points;
    std::string_view blockedReason;
};

template<class FloorAt, class CorridorClear>
AutoRunStepPlan PlanAutoRunStep(AutoRunPoint const& start, double heading, double distance,
    FloorAt&& floorAt, CorridorClear&& corridorClear)
{
    AutoRunStepPlan result{{start}, {}};
    if (!AutoRunValidPoint(start) || !AutoRunValidHeading(heading) || !std::isfinite(distance)
        || distance <= 0.0 || distance > 0.75)
    {
        result.blockedReason = "invalid_step";
        return result;
    }
    unsigned samples = std::max(1u, unsigned(std::ceil(distance / 0.125)));
    for (unsigned index = 1; index <= samples; ++index)
    {
        auto point = AutoRunForwardPoint(start, heading, distance * double(index) / double(samples));
        if (!AutoRunValidPoint(point))
        {
            result.blockedReason = "unsupported_step";
            break;
        }
        auto floor = floorAt(point.x, point.y, result.points.back().z);
        if (!floor)
        {
            result.blockedReason = "floor_unavailable";
            break;
        }
        point.z = *floor;
        if (!AutoRunSupportedStep(result.points.back(), point))
        {
            result.blockedReason = "unsupported_step";
            break;
        }
        if (!corridorClear(result.points.back(), point))
        {
            result.blockedReason = "collision";
            break;
        }
        result.points.push_back(point);
    }
    return result;
}

struct AutoRunInput
{
    bool addressed = false;
    bool valid = false;
    bool stop = false;
    double seconds = AutoRunDefaultSeconds;
};

inline AutoRunInput ParseAutoRunCommand(std::string_view text, std::string_view character)
{
    if (!CommandEqual(CommandWord(text), character))
        return {};
    auto verb = CommandWord(text);
    if (!CommandEqual(verb, "autorun") && !CommandEqual(verb, "stop"))
        return {};
    AutoRunInput result;
    result.addressed = true;
    result.stop = CommandEqual(verb, "stop");
    auto duration = CommandWord(text);
    if (!duration.empty())
    {
        if (result.stop || duration.size() > 8)
            return result;
        double number = 0.0, scale = 0.1;
        bool decimal = false, digit = false;
        for (char digitValue : duration)
        {
            if (digitValue == '.' && !decimal)
                decimal = true;
            else if (digitValue >= '0' && digitValue <= '9')
            {
                digit = true;
                if (decimal)
                {
                    number += (digitValue - '0') * scale;
                    scale *= 0.1;
                }
                else
                    number = number * 10.0 + (digitValue - '0');
            }
            else
                return result;
        }
        if (!digit || !AutoRunValidDuration(number))
            return result;
        result.seconds = number;
    }
    result.valid = TrimCommand(text).empty();
    return result;
}

inline bool AutoRunMechanicalAllowed(std::string_view type)
{
    return type == "autorun" || type == "stop" || type == "say" || type == "emote"
        || type == "inspect_item" || type == "loot_roll";
}
}

#endif

/* Isolated bounded forward-input policy checks, GPL v2 or later. */
#include "../src/PresenceAutoRunPolicy.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <optional>

using namespace Presence;

unsigned checks = 0;
void Check(bool condition)
{
    ++checks;
    if (!condition)
    {
        std::cerr << "Autorun policy check failed: " << checks << '\n';
        std::exit(1);
    }
}

int main()
{
    for (double duration : {0.1, 1.0, 30.0, 120.0})
        Check(AutoRunValidDuration(duration));
    for (double duration : {-1.0, 0.0, 0.099, 120.001, 1000.0,
        std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        Check(!AutoRunValidDuration(duration));
    for (double heading : {0.0, 1.5707963267948966, 3.1415926535897932, 6.28318})
        Check(AutoRunValidHeading(heading));
    for (double heading : {-0.1, AutoRunTwoPi, 100.0,
        std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
        Check(!AutoRunValidHeading(heading));
    Check(std::abs(AutoRunCanonicalHeading(-1.0) - (AutoRunTwoPi - 1.0)) < 0.000001);
    Check(std::abs(AutoRunCanonicalHeading(AutoRunTwoPi + 1.0) - 1.0) < 0.000001);
    for (auto text : {"Vesper autorun", "vesper AUTORUN", "Vesper autorun 30", "Vesper autorun 0.1",
        "Vesper autorun 120", "Vesper stop"})
    {
        auto input = ParseAutoRunCommand(text, "Vesper");
        Check(input.addressed && input.valid);
    }
    Check(ParseAutoRunCommand("Vesper autorun", "Vesper").seconds == 30.0);
    Check(ParseAutoRunCommand("Vesper stop", "Vesper").stop);
    for (auto text : {"Vesper autorun 0", "Vesper autorun 121", "Vesper autorun NaN", "Vesper autorun inf",
        "Vesper autorun -1", "Vesper autorun 1e2", "Vesper autorun .", "Vesper autorun 1.2.3",
        "Vesper autorun 30 extra", "Vesper stop 30"})
    {
        auto input = ParseAutoRunCommand(text, "Vesper");
        Check(input.addressed && !input.valid);
    }
    for (auto text : {"Someone autorun", "Vesper follow", "autorun Vesper"})
        Check(!ParseAutoRunCommand(text, "Vesper").addressed);
    for (auto type : {"autorun", "stop", "say", "emote", "inspect_item", "loot_roll"})
        Check(AutoRunMechanicalAllowed(type));
    for (auto type : {"follow", "move_to", "attack", "cast", "bank_deposit", "trade_accept"})
        Check(!AutoRunMechanicalAllowed(type));

    AutoRunPoint start{0, 0, 55.167};
    auto flatFloor = [](double, double, double previous) { return std::optional<double>(previous); };
    auto clear = [](AutoRunPoint const&, AutoRunPoint const&) { return true; };
    auto straight = PlanAutoRunStep(start, 0.0, 0.7, flatFloor, clear);
    Check(straight.blockedReason.empty() && straight.points.size() == 7);
    Check(std::abs(straight.points.back().x - 0.7) < 0.00001 && straight.points.back().y == 0.0);
    auto north = PlanAutoRunStep(start, AutoRunTwoPi / 4.0, 0.7, flatFloor, clear);
    Check(std::abs(north.points.back().y - 0.7) < 0.00001 && std::abs(north.points.back().x) < 0.00001);

    // The same held direction rechecks actual door collision instead of caching an unavailable path.
    bool doorOpen = false;
    auto door = [&](AutoRunPoint const& from, AutoRunPoint const& to)
    { return doorOpen || !(from.x <= 0.35 && to.x >= 0.35); };
    auto closed = PlanAutoRunStep(start, 0.0, 0.7, flatFloor, door);
    Check(closed.blockedReason == "collision" && closed.points.size() > 1);
    Check(closed.points.back().x < 0.35);
    start = closed.points.back();
    for (unsigned tick = 0; tick < 4; ++tick)
    {
        auto waiting = PlanAutoRunStep(start, 0.0, 0.7, flatFloor, door);
        Check(waiting.blockedReason == "collision" && waiting.points.size() == 1);
        Check(waiting.points[0].x == start.x);
    }
    doorOpen = true;
    auto opened = PlanAutoRunStep(start, 0.0, 0.7, flatFloor, door);
    Check(opened.blockedReason.empty() && opened.points.back().x > 0.35);

    // A parked lift floor joins the shore at its actual surface, not the model origin above it.
    auto platformFloor = [](double x, double, double) -> std::optional<double>
    { return x < 0.3 ? 55.167 : 55.242; };
    auto boarding = PlanAutoRunStep({0, 0, 55.167}, 0.0, 0.7, platformFloor, clear);
    Check(boarding.blockedReason.empty() && std::abs(boarding.points.back().z - 55.242) < 0.00001);
    auto leaving = PlanAutoRunStep({0.7, 0, 55.242}, AutoRunTwoPi / 2.0, 0.7, platformFloor, clear);
    Check(leaving.blockedReason.empty() && std::abs(leaving.points.back().z - 55.167) < 0.00001);
    auto absentPlatform = [](double x, double, double z) -> std::optional<double>
    { return x < 0.3 ? std::optional<double>(z) : std::nullopt; };
    auto shaft = PlanAutoRunStep({0, 0, 55.167}, 0.0, 0.7, absentPlatform, clear);
    Check(shaft.blockedReason == "floor_unavailable" && shaft.points.back().x < 0.3);

    auto smallStep = [](double x, double, double) -> std::optional<double> { return x < 0.3 ? 0.0 : 0.4; };
    unsigned raisedChecks = 0;
    auto raisedHeadroom = [&](AutoRunPoint const& from, AutoRunPoint const& to)
    { if (to.z > from.z) ++raisedChecks; return true; };
    auto stairs = PlanAutoRunStep({0, 0, 0}, 0.0, 0.7, smallStep, raisedHeadroom);
    Check(stairs.blockedReason.empty() && stairs.points.back().z == 0.4 && raisedChecks == 1);
    auto lowCeiling = [](AutoRunPoint const& from, AutoRunPoint const& to) { return to.z <= from.z; };
    auto ceiling = PlanAutoRunStep({0, 0, 0}, 0.0, 0.7, smallStep, lowCeiling);
    Check(ceiling.blockedReason == "collision" && ceiling.points.back().x < 0.3);
    auto highStep = [](double, double, double previous) -> std::optional<double> { return previous + 0.51; };
    auto steep = PlanAutoRunStep({0, 0, 0}, 0.0, 0.7, highStep, clear);
    Check(steep.blockedReason == "unsupported_step" && steep.points.size() == 1);
    auto invalidFloor = [](double, double, double) -> std::optional<double>
    { return std::numeric_limits<double>::quiet_NaN(); };
    Check(PlanAutoRunStep({0, 0, 0}, 0.0, 0.7, invalidFloor, clear).blockedReason == "unsupported_step");
    for (double distance : {0.0, -0.1, 0.751, 100.0})
        Check(PlanAutoRunStep(start, 0.0, distance, flatFloor, clear).blockedReason == "invalid_step");
    Check(PlanAutoRunStep({17066.0, 0, 0}, 0.0, 0.7, flatFloor, clear).blockedReason == "unsupported_step");
    Check(PlanAutoRunStep(start, std::numeric_limits<double>::quiet_NaN(), 0.5,
        flatFloor, clear).blockedReason == "invalid_step");
    std::cout << checks << " autorun policy checks passed.\n";
}

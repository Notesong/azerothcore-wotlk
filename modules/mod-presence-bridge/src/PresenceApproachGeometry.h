/*
 * Geometry for grounded approach offers and known stationary hazard footprints.
 * Released under the GNU GPL v2, or (at your option) any later version.
 */
#ifndef PRESENCE_APPROACH_GEOMETRY_H
#define PRESENCE_APPROACH_GEOMETRY_H

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace Presence
{
struct ApproachPoint
{
    double x = 0;
    double y = 0;
    double z = 0;
};

struct ApproachBox
{
    ApproachPoint center;
    double orientation = 0;
    double scale = 1;
    double minX = 0;
    double minY = 0;
    double minZ = 0;
    double maxX = 0;
    double maxY = 0;
    double maxZ = 0;
    double padding = 0;
};

inline bool ApproachPointValid(ApproachPoint const& point)
{
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

inline bool ApproachBoxValid(ApproachBox const& box)
{
    return ApproachPointValid(box.center) && std::isfinite(box.orientation) && std::isfinite(box.scale)
        && box.scale > 0 && std::isfinite(box.padding) && box.padding >= 0
        && std::isfinite(box.minX) && std::isfinite(box.minY) && std::isfinite(box.minZ)
        && std::isfinite(box.maxX) && std::isfinite(box.maxY) && std::isfinite(box.maxZ)
        && box.minX <= box.maxX && box.minY <= box.maxY && box.minZ <= box.maxZ
        && std::isfinite(box.minX * box.scale - box.padding)
        && std::isfinite(box.minY * box.scale - box.padding)
        && std::isfinite(box.minZ * box.scale - box.padding)
        && std::isfinite(box.maxX * box.scale + box.padding)
        && std::isfinite(box.maxY * box.scale + box.padding)
        && std::isfinite(box.maxZ * box.scale + box.padding);
}

inline ApproachPoint ApproachBoxLocal(ApproachBox const& box, ApproachPoint const& point)
{
    double dx = point.x - box.center.x;
    double dy = point.y - box.center.y;
    double sine = std::sin(box.orientation);
    double cosine = std::cos(box.orientation);
    // Match this core's GameObject::IsInRange3d XY transform, including its X/Y convention.
    return {sine * dx + cosine * dy, cosine * dx - sine * dy, point.z - box.center.z};
}

inline bool ApproachBoxContains(ApproachBox const& box, ApproachPoint const& point)
{
    if (!ApproachBoxValid(box) || !ApproachPointValid(point))
        return true;
    ApproachPoint local = ApproachBoxLocal(box, point);
    if (!ApproachPointValid(local))
        return true;
    // Include the boundary conservatively. The native caller separately checks the live GO predicate.
    return local.x >= box.minX * box.scale - box.padding && local.x <= box.maxX * box.scale + box.padding
        && local.y >= box.minY * box.scale - box.padding && local.y <= box.maxY * box.scale + box.padding
        && local.z >= box.minZ * box.scale - box.padding && local.z <= box.maxZ * box.scale + box.padding;
}

inline bool ApproachSegmentIntersectsBox(ApproachBox const& box, ApproachPoint const& from, ApproachPoint const& to)
{
    if (!ApproachBoxValid(box) || !ApproachPointValid(from) || !ApproachPointValid(to))
        return true;
    ApproachPoint start = ApproachBoxLocal(box, from);
    ApproachPoint end = ApproachBoxLocal(box, to);
    if (!ApproachPointValid(start) || !ApproachPointValid(end))
        return true;
    std::array<double, 3> a{start.x, start.y, start.z};
    std::array<double, 3> b{end.x, end.y, end.z};
    std::array<double, 3> lower{box.minX * box.scale - box.padding,
        box.minY * box.scale - box.padding, box.minZ * box.scale - box.padding};
    std::array<double, 3> upper{box.maxX * box.scale + box.padding,
        box.maxY * box.scale + box.padding, box.maxZ * box.scale + box.padding};
    double enter = 0;
    double leave = 1;
    for (std::size_t axis = 0; axis < a.size(); ++axis)
    {
        double delta = b[axis] - a[axis];
        if (!std::isfinite(delta))
            return true;
        if (delta == 0)
        {
            if (a[axis] < lower[axis] || a[axis] > upper[axis])
                return false;
            continue;
        }
        double first = (lower[axis] - a[axis]) / delta;
        double last = (upper[axis] - a[axis]) / delta;
        if (first > last)
            std::swap(first, last);
        enter = std::max(enter, first);
        leave = std::min(leave, last);
        if (enter > leave)
            return false;
    }
    return true;
}

inline bool ApproachPathAvoidsBoxes(std::vector<ApproachPoint> const& path, std::vector<ApproachBox> const& boxes)
{
    if (path.empty() || !std::all_of(path.begin(), path.end(), ApproachPointValid))
        return false;
    for (auto const& box : boxes)
    {
        if (!ApproachBoxValid(box) || ApproachBoxContains(box, path.back()))
            return false;
        bool escaped = !ApproachBoxContains(box, path.front());
        for (std::size_t index = 1; index < path.size(); ++index)
        {
            if (escaped && ApproachSegmentIntersectsBox(box, path[index - 1], path[index]))
                return false;
            // A convex box can only be exited once per segment. Permit the initial inside prefix,
            // then reject every touch or reentry after reaching an outside waypoint.
            if (!escaped && !ApproachBoxContains(box, path[index]))
                escaped = true;
        }
    }
    return true;
}

inline double CollisionStandOff(double targetRadius, double selfRadius, double gap = 0.5)
{
    double distance = targetRadius + selfRadius + gap;
    return std::isfinite(targetRadius) && std::isfinite(selfRadius) && std::isfinite(gap)
        && targetRadius >= 0 && selfRadius >= 0 && gap >= 0 && std::isfinite(distance)
        ? distance : std::numeric_limits<double>::quiet_NaN();
}

inline double ApproachRayStandOff(ApproachBox const& box, ApproachPoint const& from,
    double selfRadius, double gap = 0.5)
{
    double clearance = CollisionStandOff(0, selfRadius, gap);
    if (!ApproachBoxValid(box) || !ApproachPointValid(from) || !std::isfinite(clearance))
        return std::numeric_limits<double>::quiet_NaN();
    ApproachBox expanded = box;
    expanded.padding += clearance;
    if (!ApproachBoxValid(expanded))
        return std::numeric_limits<double>::quiet_NaN();
    double dx = from.x - box.center.x;
    double dy = from.y - box.center.y;
    double length = std::hypot(dx, dy);
    if (!std::isfinite(length))
        return std::numeric_limits<double>::quiet_NaN();
    double worldX = length > 0 ? dx / length : 1;
    double worldY = length > 0 ? dy / length : 0;
    double sine = std::sin(box.orientation);
    double cosine = std::cos(box.orientation);
    std::array<double, 2> direction{sine * worldX + cosine * worldY, cosine * worldX - sine * worldY};
    std::array<double, 2> lower{box.minX * box.scale - expanded.padding,
        box.minY * box.scale - expanded.padding};
    std::array<double, 2> upper{box.maxX * box.scale + expanded.padding,
        box.maxY * box.scale + expanded.padding};
    double enter = 0;
    double leave = std::numeric_limits<double>::infinity();
    for (std::size_t axis = 0; axis < direction.size(); ++axis)
    {
        if (direction[axis] == 0)
        {
            if (lower[axis] > 0 || upper[axis] < 0)
                return clearance + 0.01;
            continue;
        }
        double first = lower[axis] / direction[axis];
        double last = upper[axis] / direction[axis];
        if (first > last)
            std::swap(first, last);
        enter = std::max(enter, first);
        leave = std::min(leave, last);
        if (enter > leave)
            return clearance + 0.01;
    }
    // Use the XY footprint even on sloped ground; the caller validates the actual standing height.
    double distance = leave + 0.01;
    return std::isfinite(distance) ? distance : std::numeric_limits<double>::quiet_NaN();
}
}

#endif

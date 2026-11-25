#include "PresenceApproachGeometry.h"
#include <cassert>
#include <iostream>
#include <numbers>
using namespace Presence;

int main()
{
    unsigned checks = 0;
    auto check = [&checks](bool condition) { assert(condition); ++checks; };
    ApproachBox box{{10, 20, 30}, 0, 1, -2, -1, -1, 2, 1, 1, 0};
    check(ApproachBoxContains(box, {10.75, 21.75, 30}));
    check(!ApproachBoxContains(box, {11.75, 20.75, 30}));
    check(ApproachBoxContains(box, {10, 20, 31}));
    check(!ApproachBoxContains(box, {10, 20, 31.01}));
    box.orientation = std::numbers::pi / 2;
    check(ApproachBoxContains(box, {11.75, 20.75, 30}));
    check(!ApproachBoxContains(box, {10.75, 21.75, 30}));
    box.orientation = 0;
    box.scale = 2;
    box.padding = 0.3;
    check(ApproachBoxContains(box, {12.29, 24.29, 32.29}));
    check(!ApproachBoxContains(box, {12.31, 24.29, 32.29}));
    check(!ApproachBoxContains(box, {12.29, 24.31, 32.29}));
    check(!ApproachBoxContains(box, {12.29, 24.29, 32.31}));
    check(ApproachSegmentIntersectsBox(box, {5, 20, 30}, {15, 20, 30}));
    check(!ApproachSegmentIntersectsBox(box, {5, 20, 33}, {15, 20, 33}));
    check(ApproachSegmentIntersectsBox(box, {10, 20, 30}, {10, 20, 30}));
    check(!ApproachSegmentIntersectsBox(box, {15, 20, 30}, {15, 20, 30}));
    ApproachBox cube{{}, 0, 1, -1, -1, -1, 1, 1, 1, 0};
    std::vector<ApproachBox> cubes{cube};
    check(!ApproachPathAvoidsBoxes({}, cubes));
    check(ApproachPathAvoidsBoxes({{-2, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{0, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{0, 0, 0}, {0.5, 0, 0}}, cubes));
    check(ApproachPathAvoidsBoxes({{0, 0, 0}, {2, 0, 0}}, cubes));
    check(ApproachPathAvoidsBoxes({{0, 0, 0}, {0.5, 0, 0}, {1, 0, 0}, {2, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{-2, 0, 0}, {2, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{0, 0, 0}, {2, 0, 0}, {-2, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{0, 0, 0}, {2, 0, 0}, {0, 0, 0}, {2, 0, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{-2, 1, 0}, {2, 1, 0}}, cubes));
    check(ApproachPathAvoidsBoxes({{-2, 1.001, 0}, {2, 1.001, 0}}, cubes));
    check(ApproachPathAvoidsBoxes({{0, 0, 0}, {2, 0, 0}, {2, 2, 0}}, cubes));
    check(!ApproachPathAvoidsBoxes({{-2, 0, 0}, {-1, 0, 0}}, cubes));
    check(ApproachPathAvoidsBoxes({{-2, 0, 2}, {2, 0, 2}}, cubes));
    ApproachBox second = cube;
    second.center.x = 0.5;
    check(ApproachPathAvoidsBoxes({{0.5, 0, 0}, {3, 0, 0}}, {cube, second}));
    second.center.x = 3;
    check(!ApproachPathAvoidsBoxes({{0, 0, 0}, {5, 0, 0}}, {cube, second}));
    check(ApproachSegmentIntersectsBox(cube, {-2, 0, 0}, {2, 0, 0}));
    check(ApproachSegmentIntersectsBox(cube, {2, 0, 0}, {-2, 0, 0}));
    check(!ApproachSegmentIntersectsBox(cube, {-2, 2, 0}, {2, 2, 0}));
    check(ApproachPathAvoidsBoxes({{0, 0, 0}}, {}));
    double nan = std::numeric_limits<double>::quiet_NaN();
    double infinity = std::numeric_limits<double>::infinity();
    for (double invalid : {nan, infinity, -infinity})
    {
        check(!ApproachPathAvoidsBoxes({{0, 0, 0}, {invalid, 0, 0}}, {}));
        check(ApproachBoxContains(cube, {invalid, 0, 0}));
        check(ApproachSegmentIntersectsBox(cube, {invalid, 0, 0}, {2, 0, 0}));
        check(std::isnan(CollisionStandOff(invalid, 0.75)));
    }
    for (unsigned invalid = 0; invalid < 5; ++invalid)
    {
        ApproachBox broken = cube;
        switch (invalid)
        {
            case 0: broken.scale = 0; break;
            case 1: broken.orientation = nan; break;
            case 2: broken.minX = 2; break;
            case 3: broken.padding = -0.3; break;
            case 4: broken.maxX = infinity; break;
        }
        check(!ApproachBoxValid(broken));
        check(ApproachBoxContains(broken, {10, 10, 10}));
        check(ApproachSegmentIntersectsBox(broken, {10, 10, 10}, {11, 11, 11}));
        check(!ApproachPathAvoidsBoxes({{10, 10, 10}, {11, 11, 11}}, {broken}));
    }
    check(CollisionStandOff(0.75, 0.75) == 2.0);
    check(CollisionStandOff(2, 1, 0.5) == 3.5);
    check(std::isnan(CollisionStandOff(-1, 1)));
    check(std::isnan(CollisionStandOff(1, -1)));
    check(std::isnan(CollisionStandOff(1, 1, -0.1)));
    check(std::isnan(CollisionStandOff(std::numeric_limits<double>::max(),
        std::numeric_limits<double>::max())));
    ApproachBox rayBox{{}, 0, 1, -2, -1, -1, 2, 1, 1, 0.3};
    auto close = [](double actual, double expected) { return std::abs(actual - expected) < 0.00001; };
    check(close(ApproachRayStandOff(rayBox, {5, 0, 0}, 0.75), 2.56));
    check(close(ApproachRayStandOff(rayBox, {0, 5, 0}, 0.75), 3.56));
    check(close(ApproachRayStandOff(rayBox, {0, -5, 0}, 0.75), 3.56));
    check(close(ApproachRayStandOff(rayBox, {}, 0.75), 2.56));
    check(close(ApproachRayStandOff(rayBox, {5, 0, 100}, 0.75), 2.56));
    double diagonal = ApproachRayStandOff(rayBox, {5, 5, 0}, 0.75);
    check(close(diagonal, 2.55 * std::sqrt(2.0) + 0.01));
    ApproachBox clearanceBox = rayBox;
    clearanceBox.padding += 1.25;
    check(!ApproachBoxContains(clearanceBox, {diagonal / std::sqrt(2.0), diagonal / std::sqrt(2.0), 0}));
    rayBox.orientation = std::numbers::pi / 2;
    check(close(ApproachRayStandOff(rayBox, {5, 0, 0}, 0.75), 3.56));
    rayBox.scale = 2;
    check(close(ApproachRayStandOff(rayBox, {5, 0, 0}, 0.75), 5.56));
    check(std::isnan(ApproachRayStandOff(rayBox, {nan, 0, 0}, 0.75)));
    check(std::isnan(ApproachRayStandOff(rayBox, {5, 0, 0}, -1)));
    check(std::isnan(ApproachRayStandOff(rayBox, {5, 0, 0}, 1, nan)));
    rayBox = {{}, 0, 1, 10, -1, -1, 20, 1, 1, 0};
    check(close(ApproachRayStandOff(rayBox, {0, -5, 0}, 0.75), 1.26));
    check(close(ApproachRayStandOff(rayBox, {0, 5, 0}, 0.75), 21.26));
    rayBox.maxX = infinity;
    check(std::isnan(ApproachRayStandOff(rayBox, {0, 5, 0}, 0.75)));
    std::cout << checks << " isolated approach geometry checks passed\n";
}

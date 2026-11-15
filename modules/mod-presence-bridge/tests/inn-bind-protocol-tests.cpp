/* Pure selected innkeeper protocol checks; no running game or model calls. */
#include "PresenceInnBindPolicy.h"
#include <cassert>
#include <iostream>
#include <limits>

using namespace Presence;

int main()
{
    unsigned checks = 0;
    auto check = [&checks](bool value) { assert(value); ++checks; };
    InnBindPoint point{0, 1519, -8833.25f, 628.5f, 94.f};
    InnBindProtocol selected{101, 202, "original-request"};
    check(!selected.ReserveActivation(true));
    check(!selected.Confirm(0, "original-request", 202));
    check(!selected.Confirm(999, "original-request", 202));
    check(!selected.Confirm(101, "different-request", 202));
    check(!selected.Confirm(101, "", 202));
    check(!selected.Confirm(101, "original-request", 999));
    check(!selected.ObserveUpdate(101, "original-request", point, point));
    check(selected.Confirm(101, "original-request", 202));
    check(!selected.ReserveActivation(false));
    check(!selected.activated);
    check(selected.ReserveActivation(true));
    check(!selected.ReserveActivation(true));
    check(!selected.Confirm(101, "original-request", 202));
    check(!selected.ObserveUpdate(999, "original-request", point, point));
    check(!selected.ObserveUpdate(101, "different-request", point, point));
    auto wrong = point;
    wrong.map = 530;
    check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    wrong = point;
    wrong.area = 3430;
    check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    wrong = point;
    wrong.x += 1.f;
    check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    wrong = point;
    wrong.y += 1.f;
    check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    wrong = point;
    wrong.z += 1.f;
    check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    for (float invalid : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity()})
    {
        wrong = point;
        wrong.x = invalid;
        check(!InnBindPointMatches(wrong, wrong));
        check(!selected.ObserveUpdate(101, "original-request", wrong, point));
    }
    check(!selected.updated);
    check(selected.ObserveUpdate(101, "original-request", point, point));
    check(selected.updated && InnBindPointMatches(selected.updatePoint, point));
    check(!selected.ReserveActivation(true));
    InnBindProtocol unsolicited{101, 202, "next-request"};
    check(!unsolicited.ObserveUpdate(101, "next-request", point, point));
    check(!unsolicited.ReserveActivation(true));
    InnBindProtocol empty{101, 202, ""};
    check(!empty.Confirm(101, "", 202));
    InnBindProtocol missingOwner{0, 202, "request"};
    check(!missingOwner.Confirm(0, "request", 202));
    InnBindProtocol missingTarget{101, 0, "request"};
    check(!missingTarget.Confirm(101, "request", 0));
    std::cout << checks << " selected innkeeper protocol checks passed\n";
}

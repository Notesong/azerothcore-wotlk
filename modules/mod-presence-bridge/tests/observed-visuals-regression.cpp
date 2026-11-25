#include "PresenceObservedVisuals.h"
#include <cassert>
#include <iostream>
using namespace Presence;

static_assert(ObservedItemVisualKit({}) == 0);
static_assert(ObservedItemVisualKit({true, true, true, false, true, true, true, false}) == 406);
static_assert(ObservedItemVisualKit({true, true, true, false, true, true, false, true}) == 438);

int main()
{
    unsigned checks = 0;
    for (unsigned mask = 0; mask < 256; ++mask)
    {
        ObservedItemVisualFacts facts{bool(mask & 1), bool(mask & 2), bool(mask & 4), bool(mask & 8),
            bool(mask & 16), bool(mask & 32), bool(mask & 64), bool(mask & 128)};
        // The complete eight-fact truth table has only these three permitted observations:
        // verified newly applied seated food, drink, or combined food+drink. All others stay silent.
        std::uint32_t expected = mask == 119 || mask == 247 ? 406 : mask == 183 ? 438 : 0;
        assert(ObservedItemVisualKit(facts) == expected);
        ++checks;
    }
    std::cout << checks << " isolated observed food/drink visual checks passed\n";
}

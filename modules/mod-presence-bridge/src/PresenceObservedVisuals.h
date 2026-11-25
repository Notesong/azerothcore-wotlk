/*
 * Cosmetic feedback only for an observed normal food or drink effect.
 * Released under the GNU GPL v2, or (at your option) any later version.
 */
#ifndef PRESENCE_OBSERVED_VISUALS_H
#define PRESENCE_OBSERVED_VISUALS_H

#include <cstdint>

namespace Presence
{
struct ObservedItemVisualFacts
{
    bool foodItem = false;
    bool castEmitted = false;
    bool applied = false;
    bool uncertain = false;
    bool newMatchingAura = false;
    bool notSeatedAura = false;
    bool healthRegen = false;
    bool manaRegen = false;
};

constexpr std::uint32_t ObservedItemVisualKit(ObservedItemVisualFacts const& facts)
{
    if (!facts.foodItem || !facts.castEmitted || !facts.applied || facts.uncertain
        || !facts.newMatchingAura || !facts.notSeatedAura)
        return 0;
    // Match Player::RegenerateAll: food takes precedence over drink for a combined effect.
    return facts.healthRegen ? 406 : facts.manaRegen ? 438 : 0;
}
}

#endif

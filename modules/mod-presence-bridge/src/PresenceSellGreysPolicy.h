/* Local bulk-sale bounds, released under the GNU GPL v2 or later. */
#ifndef PRESENCE_SELL_GREYS_POLICY_H
#define PRESENCE_SELL_GREYS_POLICY_H

#include <cstdint>
#include <limits>

namespace Presence
{
constexpr std::uint32_t SellGreysMaxStacks = 160;

struct GreySaleFacts
{
    std::uint32_t quality;
    std::uint32_t count;
    std::uint32_t unitPrice;
    bool carried;
    bool equipped;
    bool bag;
    bool quest;
    bool starter;
    bool protectedRequirement;
    bool traded;
    bool wrapped;
    bool looted;
    bool refundable;
};

constexpr bool GreySaleEligible(GreySaleFacts const& facts)
{
    return facts.quality == 0 && facts.count && facts.unitPrice && facts.carried
        && !facts.equipped && !facts.bag && !facts.quest && !facts.starter && !facts.protectedRequirement
        && !facts.traded && !facts.wrapped && !facts.looted && !facts.refundable
        && std::uint64_t(facts.count) * facts.unitPrice
            <= std::uint64_t(std::numeric_limits<std::int32_t>::max());
}

enum class GreySaleOutcome { Sold, Unchanged, Unknown };

constexpr GreySaleOutcome ClassifyGreySale(std::uint32_t requested, std::uint32_t sourceBefore,
    std::uint32_t sourceAfter, std::uint32_t entryBefore, std::uint32_t entryAfter,
    std::uint32_t moneyBefore, std::uint32_t moneyAfter, bool sourceCarried, bool matchingBuyback,
    std::uint32_t buybackPrice)
{
    if (requested && requested == sourceBefore && !sourceCarried && !sourceAfter
        && entryBefore >= requested && entryAfter == entryBefore - requested
        && matchingBuyback && moneyAfter >= moneyBefore
        && moneyAfter - moneyBefore == buybackPrice)
        return GreySaleOutcome::Sold;
    if (requested && requested == sourceBefore && sourceCarried && sourceAfter == sourceBefore
        && entryAfter == entryBefore && moneyAfter == moneyBefore && !matchingBuyback)
        return GreySaleOutcome::Unchanged;
    return GreySaleOutcome::Unknown;
}
}

#endif

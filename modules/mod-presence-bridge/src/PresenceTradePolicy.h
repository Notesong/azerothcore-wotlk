/*
 * Local trade offer protocol bounds, released under the GNU GPL v2 or later.
 */
#ifndef PRESENCE_TRADE_POLICY_H
#define PRESENCE_TRADE_POLICY_H

#include <cstdint>

namespace Presence
{
inline bool TradeExchangeSlot(std::uint64_t slot)
{
    return slot < 6;
}

inline bool TradeOfferQuantity(std::uint32_t available, std::uint32_t requested)
{
    return requested && requested <= available;
}

inline bool TradeMoneyOffer(std::uint64_t requested, std::uint32_t available, std::uint32_t maximum)
{
    return requested <= maximum && requested <= available;
}

inline bool TradeSplitCountsMatch(std::uint32_t before, std::uint32_t requested,
    std::uint32_t remaining, std::uint32_t split)
{
    return requested && requested < before && split == requested && remaining == before - requested;
}
}

#endif

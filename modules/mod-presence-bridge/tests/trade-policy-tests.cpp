#include "../src/PresenceTradePolicy.h"
#include <cstdlib>
#include <iostream>
#include <limits>

namespace
{
unsigned checks = 0;

void Check(bool condition)
{
    ++checks;
    if (!condition)
        std::exit(1);
}
}

int main()
{
    for (unsigned slot = 0; slot < 6; ++slot)
        Check(Presence::TradeExchangeSlot(slot));
    Check(!Presence::TradeExchangeSlot(6));
    Check(!Presence::TradeExchangeSlot(7));
    Check(!Presence::TradeExchangeSlot(std::numeric_limits<std::uint64_t>::max()));
    Check(Presence::TradeOfferQuantity(1, 1));
    Check(Presence::TradeOfferQuantity(20, 7));
    Check(!Presence::TradeOfferQuantity(20, 21));
    Check(!Presence::TradeOfferQuantity(20, 0));
    Check(!Presence::TradeOfferQuantity(0, 1));
    Check(Presence::TradeOfferQuantity(0xFFFFFFFF, 0xFFFFFFFF));
    Check(Presence::TradeMoneyOffer(0, 0, 0x7FFFFFFF));
    Check(Presence::TradeMoneyOffer(499, 500, 0x7FFFFFFF));
    Check(Presence::TradeMoneyOffer(500, 500, 0x7FFFFFFF));
    Check(!Presence::TradeMoneyOffer(501, 500, 0x7FFFFFFF));
    Check(Presence::TradeMoneyOffer(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF));
    Check(Presence::TradeMoneyOffer(0x7FFFFFFE, 0x7FFFFFFE, 0x7FFFFFFE));
    Check(!Presence::TradeMoneyOffer(0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFE));
    Check(!Presence::TradeMoneyOffer(0x80000000, 0xFFFFFFFF, 0x7FFFFFFF));
    Check(!Presence::TradeMoneyOffer(std::numeric_limits<std::uint64_t>::max(), 0xFFFFFFFF, 0x7FFFFFFF));
    Check(Presence::TradeSplitCountsMatch(20, 7, 13, 7));
    Check(Presence::TradeSplitCountsMatch(0xFFFFFFFF, 1, 0xFFFFFFFE, 1));
    Check(Presence::TradeSplitCountsMatch(0xFFFFFFFF, 0xFFFFFFFE, 1, 0xFFFFFFFE));
    Check(!Presence::TradeSplitCountsMatch(20, 20, 0, 20));
    Check(!Presence::TradeSplitCountsMatch(20, 21, 0xFFFFFFFF, 21));
    Check(!Presence::TradeSplitCountsMatch(20, 0, 20, 0));
    Check(!Presence::TradeSplitCountsMatch(20, 7, 13, 6));
    Check(!Presence::TradeSplitCountsMatch(20, 7, 20, 7));
    Check(!Presence::TradeSplitCountsMatch(20, 7, 12, 7));
    std::cout << checks << " trade policy checks passed.\n";
}

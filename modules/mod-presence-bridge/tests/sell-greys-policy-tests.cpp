#include "../src/PresenceSellGreysPolicy.h"
#include <cassert>
#include <iostream>
#include <initializer_list>

int main()
{
    using namespace Presence;
    unsigned checks = 0;
    auto check = [&checks](bool condition)
    {
        assert(condition);
        ++checks;
    };
    GreySaleFacts grey{0, 12, 7, true, false, false, false, false, false, false, false, false, false};
    check(GreySaleEligible(grey));
    // The same poor-quality eligibility covers unequipped weapons and armor;
    // equipped gear, containers, quest requirements and currencies are excluded.
    for (auto member : {&GreySaleFacts::carried, &GreySaleFacts::equipped, &GreySaleFacts::bag,
        &GreySaleFacts::quest, &GreySaleFacts::starter, &GreySaleFacts::protectedRequirement,
        &GreySaleFacts::traded, &GreySaleFacts::wrapped, &GreySaleFacts::looted, &GreySaleFacts::refundable})
    {
        auto changed = grey;
        changed.*member = !(changed.*member);
        check(!GreySaleEligible(changed));
    }
    for (std::uint32_t quality = 1; quality <= 7; ++quality)
    {
        auto changed = grey;
        changed.quality = quality;
        check(!GreySaleEligible(changed));
    }
    for (auto member : {&GreySaleFacts::count, &GreySaleFacts::unitPrice})
    {
        auto changed = grey;
        changed.*member = 0;
        check(!GreySaleEligible(changed));
    }
    auto large = grey;
    large.count = 1000;
    check(GreySaleEligible(large));
    large.count = 0xFFFFFFFF;
    large.unitPrice = 2;
    check(!GreySaleEligible(large));
    large.unitPrice = 1;
    check(!GreySaleEligible(large));
    large.count = 0x7FFFFFFF;
    check(GreySaleEligible(large));
    check(SellGreysMaxStacks >= 16 + 4 * 36);

    // Multiple same-entry stacks are distinguished by an exact source GUID in
    // native code. Other stacks remain in the entry total after this full sale.
    for (std::uint32_t count : {1u, 255u, 256u, 1000u})
    {
        check(ClassifyGreySale(count, count, 0, count + 7, 7, 50, 83, false, true, 33)
            == GreySaleOutcome::Sold);
        check(ClassifyGreySale(count, count, count, count + 7, count + 7, 50, 50, true, false, 0)
            == GreySaleOutcome::Unchanged);
        check(ClassifyGreySale(count, count, 0, count + 7, 7, 50, 83, false, false, 33)
            == GreySaleOutcome::Unknown);
        check(ClassifyGreySale(count, count, 0, count + 7, 7, 50, 82, false, true, 33)
            == GreySaleOutcome::Unknown);
        check(ClassifyGreySale(count, count, 0, count + 7, 6, 50, 83, false, true, 33)
            == GreySaleOutcome::Unknown);
        check(ClassifyGreySale(count, count, count, count + 7, count + 7, 50, 50, true, true, 33)
            == GreySaleOutcome::Unknown);
    }
    // Actual buyback payment, including durability deductions, is used instead
    // of multiplying the template price and inventing copper received.
    check(ClassifyGreySale(12, 12, 0, 12, 0, 100, 137, false, true, 37) == GreySaleOutcome::Sold);
    check(ClassifyGreySale(12, 12, 0, 12, 0, 100, 100, false, true, 0) == GreySaleOutcome::Sold);
    check(ClassifyGreySale(12, 12, 0, 12, 0, 100, 100, false, true, 37) == GreySaleOutcome::Unknown);
    check(ClassifyGreySale(12, 12, 0, 12, 0, 100, 99, false, true, 37) == GreySaleOutcome::Unknown);
    check(ClassifyGreySale(0, 0, 0, 12, 12, 100, 100, true, false, 0) == GreySaleOutcome::Unknown);
    check(ClassifyGreySale(12, 13, 0, 13, 1, 100, 137, false, true, 37) == GreySaleOutcome::Unknown);
    check(ClassifyGreySale(12, 12, 1, 12, 0, 100, 137, false, true, 37) == GreySaleOutcome::Unknown);
    std::cout << checks << " sell-greys policy checks passed\n";
}

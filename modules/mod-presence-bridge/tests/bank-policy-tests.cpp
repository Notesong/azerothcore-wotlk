#include "../src/PresenceBankPolicy.h"
#include <cstdlib>
#include <iostream>
#include <string>

using namespace Presence;
unsigned checks = 0;

void Check(bool value)
{
    ++checks;
    if (!value)
    {
        std::cerr << "Bank check failed: " << checks << '\n';
        std::exit(1);
    }
}

int main()
{
    Check(BankContentRegion(255, 23, 0, 0) == BankRegion::Inventory);
    Check(BankContentRegion(255, 38, 0, 0) == BankRegion::Inventory);
    Check(BankContentRegion(255, 18, 0, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 19, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 22, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(19, 0, 20, 0) == BankRegion::Inventory);
    Check(BankContentRegion(22, 19, 20, 0) == BankRegion::Inventory);
    Check(BankContentRegion(22, 20, 20, 0) == BankRegion::Other);
    Check(BankContentRegion(19, 0, 0, 0) == BankRegion::Other);
    Check(BankContentRegion(255, 39, 0, 0) == BankRegion::Bank);
    Check(BankContentRegion(255, 66, 0, 0) == BankRegion::Bank);
    Check(BankContentRegion(255, 67, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 73, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 74, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 86, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(255, 118, 36, 7) == BankRegion::Other);
    Check(BankContentRegion(67, 0, 20, 0) == BankRegion::Other);
    Check(BankContentRegion(67, 0, 20, 1) == BankRegion::Bank);
    Check(BankContentRegion(68, 0, 20, 1) == BankRegion::Other);
    Check(BankContentRegion(73, 19, 20, 7) == BankRegion::Bank);
    Check(BankContentRegion(73, 20, 20, 7) == BankRegion::Other);
    Check(BankContentRegion(74, 0, 20, 7) == BankRegion::Other);
    Check(BankSourceSafe(true, BankRegion::Inventory, BankRegion::Inventory, false, false, false));
    Check(BankSourceSafe(true, BankRegion::Bank, BankRegion::Bank, false, false, false));
    Check(!BankSourceSafe(false, BankRegion::Bank, BankRegion::Bank, false, false, false));
    Check(!BankSourceSafe(true, BankRegion::Other, BankRegion::Inventory, false, false, false));
    Check(!BankSourceSafe(true, BankRegion::Inventory, BankRegion::Bank, false, false, false));
    Check(!BankSourceSafe(true, BankRegion::Inventory, BankRegion::Inventory, true, false, false));
    Check(!BankSourceSafe(true, BankRegion::Inventory, BankRegion::Inventory, false, true, false));
    Check(!BankSourceSafe(true, BankRegion::Inventory, BankRegion::Inventory, false, false, true));
    Check(!BankSourceSafe(true, BankRegion::Other, BankRegion::Other, false, false, false));
    std::uint64_t guid = 0;
    Check(BankCanonicalGuid("102", guid) && guid == 102);
    Check(BankCanonicalGuid("18446744073709551615", guid) && guid == UINT64_MAX);
    for (auto text : {"", "0", "0102", "+102", "-102", " 102", "102 ", "1.0", "1e3",
        "18446744073709551616", "100000000000000000000", "abc"})
        Check(!BankCanonicalGuid(text, guid) && guid == 0);
    Check(BankWholeStackCount(false, 0, 5));
    Check(BankWholeStackCount(true, 5, 5));
    Check(BankWholeStackCount(true, UINT32_MAX, UINT32_MAX));
    Check(!BankWholeStackCount(true, 0, 5));
    Check(!BankWholeStackCount(true, 4, 5));
    Check(!BankWholeStackCount(true, 6, 5));
    Check(!BankWholeStackCount(false, 0, 0));
    BankAccessFacts access{true, true, false, true, false, true, true};
    Check(BankUnavailableReason(access).empty());
    access.frame = false;
    Check(BankUnavailableReason(access) == "bank_not_open");
    access.frame = true;
    access.banker = false;
    Check(BankUnavailableReason(access) == "banker_unavailable");
    access.banker = true;
    access.busy = true;
    Check(BankUnavailableReason(access) == "busy");
    access.busy = false;
    access.combat = true;
    Check(BankUnavailableReason(access) == "in_combat");
    access.combat = false;
    access.alive = false;
    Check(BankUnavailableReason(access) == "dead");
    access.alive = true;
    access.owned = false;
    Check(BankUnavailableReason(access) == "not_attached");
    access.owned = true;
    access.ready = false;
    Check(BankUnavailableReason(access) == "character_not_ready");
    BankFrame opened{17, 102, 500, 530, 0, 1};
    Check(BankFrameCurrent(opened, 17, 102, 530, 0, true, true, false, true, true));
    Check(!BankFrameCurrent(opened, 18, 102, 530, 0, true, true, false, true, true));
    Check(!BankFrameCurrent(opened, 17, 103, 530, 0, true, true, false, true, true));
    Check(!BankFrameCurrent(opened, 17, 102, 389, 0, true, true, false, true, true));
    Check(!BankFrameCurrent(opened, 17, 102, 530, 9, true, true, false, true, true));
    for (unsigned reason = 0; reason < 5; ++reason)
    {
        BankFrame frame = opened;
        Check(!RetainBankFrame(frame, 17, 102, 530, 0, reason != 0, reason != 1,
            reason == 2, reason != 3, reason != 4));
        Check(!frame.actor && !frame.banker && !frame.session);
        // Coming back in range/alive/noncombat does not silently reopen it.
        Check(!RetainBankFrame(frame, 17, 102, 530, 0, true, true, false, true, true));
    }
    BankStack original{100, 10, 5, 255, 23};
    BankStack deposited{100, 10, 5, 255, 39};
    BankStack existing{200, 10, 7, 255, 40};
    auto proof = VerifyBankTransfer({original}, {}, {}, {deposited}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Completed && proof.stored.size() == 1);
    Check(proof.stored[0].item == deposited && proof.stored[0].added == 5);
    BankStack merged = existing;
    merged.count = 12;
    proof = VerifyBankTransfer({original}, {existing}, {}, {merged}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Completed && proof.stored.size() == 1);
    Check(proof.stored[0].item.guid == 200 && proof.stored[0].item.count == 12 && proof.stored[0].added == 5);
    BankStack partialMerge = existing;
    partialMerge.count = 10;
    BankStack remainder = deposited;
    remainder.count = 2;
    proof = VerifyBankTransfer({original}, {existing}, {}, {partialMerge, remainder}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Completed && proof.stored.size() == 2);
    proof = VerifyBankTransfer({deposited}, {}, {}, {original}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Completed); // Withdrawal, with same normal proof.
    proof = VerifyBankTransfer({original}, {existing}, {original}, {existing}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Unchanged && proof.stored.empty());
    BankStack leftover = original;
    leftover.count = 2;
    proof = VerifyBankTransfer({original}, {existing}, {leftover}, {partialMerge}, 100, 10, 5);
    Check(proof.outcome == BankTransferOutcome::Unknown && proof.stored.empty());
    merged.count = 11;
    Check(VerifyBankTransfer({original}, {existing}, {}, {merged}, 100, 10, 5).outcome == BankTransferOutcome::Unknown);
    merged.count = 6;
    Check(VerifyBankTransfer({original}, {existing}, {}, {merged}, 100, 10, 5).outcome == BankTransferOutcome::Unknown);
    merged.count = 12;
    merged.entry = 99;
    Check(VerifyBankTransfer({original}, {existing}, {}, {merged}, 100, 10, 5).outcome == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original}, {}, {}, {deposited}, 100, 10, 4).outcome == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original}, {}, {}, {deposited}, 999, 10, 5).outcome == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original}, {}, {}, {deposited}, 100, 10, 0).outcome == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original, original}, {}, {}, {deposited}, 100, 10, 5).outcome
        == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original}, {original}, {}, {deposited}, 100, 10, 5).outcome
        == BankTransferOutcome::Unknown);
    BankStack other{300, 20, 1, 255, 24};
    Check(VerifyBankTransfer({original, other}, {}, {}, {deposited}, 100, 10, 5).outcome
        == BankTransferOutcome::Unknown);
    Check(VerifyBankTransfer({original, other}, {}, {other}, {deposited, other}, 100, 10, 5).outcome
        == BankTransferOutcome::Unknown);
    BankStack changed = existing;
    changed.bag = 67;
    changed.slot = 1;
    changed.count = 12;
    Check(VerifyBankTransfer({original}, {existing}, {}, {changed}, 100, 10, 5).outcome
        == BankTransferOutcome::Unknown);
    std::vector<BankStack> oversized(513, original);
    Check(VerifyBankTransfer(oversized, {}, {}, {deposited}, 100, 10, 5).outcome == BankTransferOutcome::Unknown);
    std::cout << checks << " banking policy checks passed.\n";
}

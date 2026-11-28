#include "../src/PresenceMailPolicy.h"
#include <cassert>
#include <iostream>

int main()
{
    using namespace Presence;
    unsigned checks = 0;
    auto check = [&checks](bool condition)
    {
        assert(condition);
        ++checks;
    };
    MailFrame frame{1, 2, 3, 4, 5, 6, 7};
    check(MailFrameCurrent(frame, 1, 2, 4, 5, 6, true, true));
    check(!MailFrameCurrent(frame, 9, 2, 4, 5, 6, true, true));
    check(!MailFrameCurrent(frame, 1, 9, 4, 5, 6, true, true));
    check(!MailFrameCurrent(frame, 1, 2, 9, 5, 6, true, true));
    check(!MailFrameCurrent(frame, 1, 2, 4, 9, 6, true, true));
    check(!MailFrameCurrent(frame, 1, 2, 4, 5, 9, true, true));
    check(!MailFrameCurrent(frame, 1, 2, 4, 5, 6, false, true));
    check(!MailFrameCurrent(frame, 1, 2, 4, 5, 6, true, false));
    check(!MailFrameCurrent({}, 1, 2, 4, 5, 6, true, true));
    check(MailAttachmentUnavailable(true, false, 100, 200, 100, 0, true).empty());
    check(MailAttachmentUnavailable(true, false, 100, 200, 200, 0, true).empty());
    check(MailAttachmentUnavailable(false, false, 100, 200, 150, 0, true) == "mail_wrong_receiver");
    check(MailAttachmentUnavailable(true, true, 100, 200, 150, 0, true) == "mail_deleted");
    check(MailAttachmentUnavailable(true, false, 100, 200, 99, 0, true) == "mail_not_delivered");
    check(MailAttachmentUnavailable(true, false, 100, 200, 201, 0, true) == "mail_expired");
    check(MailAttachmentUnavailable(true, false, 100, 200, 150, 1, true) == "mail_cod_unsupported");
    check(MailAttachmentUnavailable(true, false, 100, 200, 150, 0, false) == "mail_attachment_unavailable");

    BankStack attachment{10, 46882, 1, 0, 0};
    BankStack stored{10, 46882, 1, 255, 23};
    auto verify = [&](std::vector<BankStack> const& beforeMail, std::vector<BankStack> const& beforeInventory,
        std::vector<BankStack> const& afterMail, std::vector<BankStack> const& afterInventory,
        bool absent = true, bool acknowledged = true, std::uint32_t result = 0, std::uint32_t count = 1,
        bool sameMoney = true, bool exception = false)
    {
        return VerifyMailTake(beforeMail, beforeInventory, afterMail, afterInventory, 10, 46882, 1,
            absent, acknowledged, result, count, sameMoney, exception);
    };
    auto direct = verify({attachment}, {}, {}, {stored});
    check(direct.outcome == BankTransferOutcome::Completed);
    check(direct.stored.size() == 1 && direct.stored[0].item.guid == 10 && direct.stored[0].added == 1);
    // Inventory can be full: the attachment may merge entirely and lose its original item GUID.
    BankStack prior{20, 46882, 4, 255, 23}, merged{20, 46882, 5, 255, 23};
    auto merge = verify({attachment}, {prior}, {}, {merged});
    check(merge.outcome == BankTransferOutcome::Completed);
    check(merge.stored.size() == 1 && merge.stored[0].item.guid == 20 && merge.stored[0].added == 1);
    // Erasing the middle mail attachment compacts vector order; stable source placeholders preserve identity.
    BankStack first{30, 1, 1, 0, 0}, last{40, 2, 1, 0, 0};
    check(verify({first, attachment, last}, {}, {first, last}, {stored}).outcome == BankTransferOutcome::Completed);
    check(verify({attachment, first, last}, {}, {last, first}, {stored}).outcome == BankTransferOutcome::Completed);
    check(verify({attachment, first}, {}, {}, {stored}).outcome == BankTransferOutcome::Unknown);
    // A normal acknowledgement alone, wrong count or missing source-item removal is never claimed as success.
    check(verify({attachment}, {}, {attachment}, {}, false).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, false).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, true, false).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, true, true, 1).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, true, true, 0, 2).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, true, true, 0, 1, false).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {}, {stored}, true, true, 0, 1, true, true).outcome == BankTransferOutcome::Unknown);
    check(verify({attachment}, {}, {attachment}, {}, false, true, 1).outcome == BankTransferOutcome::Unchanged);
    check(verify({attachment}, {}, {attachment}, {}, false, false).outcome == BankTransferOutcome::Unknown);
    // Unexpected simultaneous inventory changes must stay uncertain, even when the expected item also appears.
    check(verify({attachment}, {}, {}, {stored, first}).outcome == BankTransferOutcome::Unknown);
    BankStack changed = merged;
    changed.entry = 7;
    check(verify({attachment}, {prior}, {}, {changed}).outcome == BankTransferOutcome::Unknown);
    changed = stored;
    changed.count = 2;
    check(verify({attachment}, {}, {}, {changed}).outcome == BankTransferOutcome::Unknown);
    check(verify({}, {}, {}, {stored}).outcome == BankTransferOutcome::Unknown);
    check(VerifyMailTake({attachment}, {}, {}, {stored}, 10, 46882, 0,
        true, true, 0, 0, true, false).outcome == BankTransferOutcome::Unknown);
    std::cout << checks << " mailbox policy checks passed\n";
}

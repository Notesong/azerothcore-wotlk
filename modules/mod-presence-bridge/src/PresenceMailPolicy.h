/* Local receive-only mailbox protocol, GPL v2 or later. */
#ifndef PRESENCE_MAIL_POLICY_H
#define PRESENCE_MAIL_POLICY_H

#include "PresenceBankPolicy.h"

namespace Presence
{
struct MailFrame
{
    std::uintptr_t session = 0;
    std::uint64_t actor = 0;
    std::uint64_t mailbox = 0;
    std::uint32_t map = 0;
    std::uint32_t instance = 0;
    std::uint32_t phase = 0;
    std::uint64_t revision = 0;
};

inline bool MailFrameCurrent(MailFrame const& frame, std::uintptr_t session, std::uint64_t actor,
    std::uint32_t map, std::uint32_t instance, std::uint32_t phase, bool ready, bool mailbox)
{
    return frame.session && frame.session == session && frame.actor && frame.actor == actor && frame.mailbox
        && frame.map == map && frame.instance == instance && frame.phase == phase && ready && mailbox;
}

inline std::string_view MailAttachmentUnavailable(bool owned, bool deleted, std::int64_t deliver,
    std::int64_t expire, std::int64_t now, std::uint32_t cod, bool attached)
{
    if (!owned)
        return "mail_wrong_receiver";
    if (deleted)
        return "mail_deleted";
    if (deliver > now)
        return "mail_not_delivered";
    if (expire < now)
        return "mail_expired";
    if (cod)
        return "mail_cod_unsupported";
    if (!attached)
        return "mail_attachment_unavailable";
    return {};
}

inline BankTransferProof VerifyMailTake(std::vector<BankStack> const& beforeMail,
    std::vector<BankStack> const& beforeInventory, std::vector<BankStack> const& afterMail,
    std::vector<BankStack> const& afterInventory, std::uint64_t original, std::uint32_t entry,
    std::uint32_t count, bool sourceItemAbsent, bool acknowledged, std::uint32_t mailResult,
    std::uint32_t acknowledgedCount, bool moneyUnchanged, bool exception)
{
    if (exception || !moneyUnchanged)
        return {};
    auto proof = VerifyBankTransfer(beforeMail, beforeInventory, afterMail, afterInventory, original, entry, count);
    if (proof.outcome == BankTransferOutcome::Completed)
    {
        if (!sourceItemAbsent || !acknowledged || mailResult != 0 || acknowledgedCount != count)
            return {};
    }
    else if (proof.outcome == BankTransferOutcome::Unchanged && (!acknowledged || mailResult == 0))
        return {}; // Only an explicit normal negative acknowledgement proves a known failed claim.
    return proof;
}
}

#endif

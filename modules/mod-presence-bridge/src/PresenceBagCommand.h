#ifndef PRESENCE_BAG_COMMAND_H
#define PRESENCE_BAG_COMMAND_H

#include "PresenceQuestCommand.h"
#include <array>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace Presence
{
struct BagReportInput
{
    bool addressed = false;
    bool valid = false;
    bool questOnly = false;
    std::uint32_t page = 1;
};

constexpr BagReportInput ParseBagReportCommand(std::string_view text, std::string_view character)
{
    if (!CommandEqual(CommandWord(text), character) || !CommandEqual(CommandWord(text), "bags"))
        return {};
    BagReportInput result{true};
    std::string_view argument = CommandWord(text);
    if (CommandEqual(argument, "quest"))
    {
        result.questOnly = true;
        argument = CommandWord(text);
    }
    if (!TrimCommand(text).empty())
        return result;
    if (!argument.empty())
    {
        result.page = CommandQuestId(argument);
        if (!result.page)
            return result;
    }
    result.valid = true;
    return result;
}

constexpr bool BagReportAuthorized(bool owned, bool sameParty, bool leader, bool sameCharacter, bool fresh)
{
    return owned && sameParty && leader && sameCharacter && fresh;
}

constexpr bool BagReportQuestItem(bool questClass, bool startsQuest, bool requiredByHeldQuest)
{
    return questClass || startsQuest || requiredByHeldQuest;
}

struct BagReportItem
{
    std::uint32_t id = 0;
    std::uint32_t count = 0;
    std::uint32_t bag = 0;
    std::uint32_t slot = 0;
    std::string name;
    std::uint32_t color = 0xFFFFFFFF;
    std::uint32_t enchantment = 0;
    std::array<std::uint32_t, 3> gemEnchantments{};
    std::int32_t property = 0;
    std::uint32_t suffix = 0;
    std::uint32_t level = 0;
    bool questItem = false;
    bool linkAvailable = false;
};

struct BagReportCapacity
{
    std::uint32_t total = 0;
    std::uint32_t used = 0;
    std::uint32_t free = 0;
    std::uint32_t generalFree = 0;
};

struct BagReportPage
{
    bool valid = false;
    std::uint32_t pages = 1;
    std::uint32_t matchingStacks = 0;
    std::uint32_t listedStacks = 0;
    std::vector<std::string> lines;
};

inline constexpr std::size_t BagReportPageSize = 4;
inline constexpr std::size_t BagReportMessageBytes = 240;

inline std::string BagReportSafeName(std::string_view name)
{
    std::string result;
    for (unsigned char byte : name)
        if (byte >= 32 && byte != 127 && byte != '|' && byte != '[' && byte != ']')
            result.push_back(char(byte));
    return result;
}

inline std::string BagReportShortName(std::string const& name, std::size_t limit)
{
    if (name.size() <= limit)
        return name;
    if (limit < 3)
        return std::string(limit, '.');
    std::size_t length = limit - 3;
    while (length && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80)
        --length;
    return name.substr(0, length) + "...";
}

inline std::string BagReportPrefix(std::string const& character)
{
    return '[' + BagReportShortName(BagReportSafeName(character), 48) + " bags]";
}

inline std::string BagReportItemLine(BagReportItem const& item, std::string const& character = "Vesper")
{
    std::string prefix = BagReportPrefix(character) + " B" + std::to_string(item.bag)
        + ":" + std::to_string(item.slot) + " ";
    std::string suffix = " x" + std::to_string(item.count) + " (item " + std::to_string(item.id) + ")";
    if (item.questItem)
        suffix += " quest";
    std::string name = BagReportSafeName(item.name);
    if (name.empty())
        name = "Item " + std::to_string(item.id);
    std::ostringstream link;
    link << "|c" << std::hex << std::setfill('0') << std::setw(8) << item.color << std::dec
        << "|Hitem:" << item.id << ':' << item.enchantment;
    for (std::uint32_t gem : item.gemEnchantments)
        link << ':' << gem;
    link << ":0:" << item.property << ':' << item.suffix << ':' << item.level << "|h[" << name << "]|h|r";
    std::string linked = prefix + link.str() + suffix;
    if (item.linkAvailable && item.id && name == item.name && linked.size() <= BagReportMessageBytes)
        return linked;
    // Never shorten hyperlink labels: strict chat validation requires the real item name.
    // Unavailable/unsafe/oversize names use a bounded plain-text label and the exact item ID/count instead.
    std::size_t available = BagReportMessageBytes - prefix.size() - suffix.size() - 2;
    return prefix + '[' + BagReportShortName(name, available) + ']' + suffix;
}

inline BagReportPage FormatBagReportPage(std::vector<BagReportItem> const& items, BagReportCapacity capacity,
    BagReportInput input, std::string const& character)
{
    BagReportPage result;
    std::string prefix = BagReportPrefix(character);
    std::string command = "/p " + BagReportShortName(BagReportSafeName(character), 48) + " bags";
    std::string selectedCommand = command + (input.questOnly ? " quest" : "");
    if (!input.valid)
    {
        result.lines.push_back(prefix + " Use: " + command + " [page], or " + command + " quest [page].");
        return result;
    }
    std::vector<BagReportItem const*> matching;
    for (BagReportItem const& item : items)
        if (!input.questOnly || item.questItem)
            matching.push_back(&item);
    result.matchingStacks = std::uint32_t(matching.size());
    result.pages = std::uint32_t((matching.size() + BagReportPageSize - 1) / BagReportPageSize);
    if (!result.pages)
        result.pages = 1;
    if (!input.page || input.page > result.pages)
    {
        result.lines.push_back(prefix + " No page " + std::to_string(input.page) + ". Use: "
            + selectedCommand + " 1 (" + std::to_string(result.pages) + " pages).");
        return result;
    }
    result.valid = true;
    result.lines.push_back(prefix + " "
        + std::string(input.questOnly ? "Quest/quest-starting items" : "All carried items")
        + "; page " + std::to_string(input.page) + '/' + std::to_string(result.pages) + "; "
        + std::to_string(matching.size()) + " stacks; " + std::to_string(capacity.used) + '/'
        + std::to_string(capacity.total) + " slots used; " + std::to_string(capacity.free) + " free ("
        + std::to_string(capacity.generalFree) + " general).");
    std::size_t start = std::size_t(input.page - 1) * BagReportPageSize;
    for (std::size_t index = start; index < matching.size() && index < start + BagReportPageSize; ++index)
    {
        result.lines.push_back(BagReportItemLine(*matching[index], character));
        ++result.listedStacks;
    }
    if (input.page < result.pages)
        result.lines.push_back(prefix + " Next: " + selectedCommand + ' ' + std::to_string(input.page + 1));
    else
        result.lines.push_back(prefix + " End. " + command
            + (input.questOnly ? " lists all carried items." : " quest lists quest/quest-starting items."));
    return result;
}
}

#endif

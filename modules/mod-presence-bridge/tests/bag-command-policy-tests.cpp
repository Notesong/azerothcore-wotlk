#include "../src/PresenceBagCommand.h"
#include <cstdlib>
#include <iostream>
#include <limits>

namespace
{
unsigned checks = 0;
void Check(bool condition, char const* label)
{
    ++checks;
    if (!condition)
    {
        std::cerr << label << '\n';
        std::exit(1);
    }
}
void Bounded(Presence::BagReportPage const& page)
{
    Check(page.lines.size() <= 6, "a page has at most header, four stacks and footer");
    for (std::string const& line : page.lines)
    {
        Check(line.size() <= Presence::BagReportMessageBytes, "every chat message fits the byte budget");
        Check(line.starts_with("[") && line.find(" bags]") != std::string::npos,
            "server diagnostic prefix is explicit");
    }
}
}

int main()
{
    using namespace Presence;
    for (char const* text : {"Vesper bags", "  vEsPeR\tBAGS  ", "Vesper bags 1", "Vesper bags 01"})
    {
        auto parsed = ParseBagReportCommand(text, "Vesper");
        Check(parsed.addressed && parsed.valid && !parsed.questOnly && parsed.page == 1, "all-items command parses");
    }
    for (char const* text : {"Vesper bags quest", "Vesper BAGS QUEST 1", "Vesper bags quest 0001"})
    {
        auto parsed = ParseBagReportCommand(text, "Vesper");
        Check(parsed.addressed && parsed.valid && parsed.questOnly && parsed.page == 1, "quest filter parses");
    }
    for (char const* text : {"Vesper bags 0", "Vesper bags -1", "Vesper bags 1 2", "Vesper bags quest 0",
        "Vesper bags quest -1", "Vesper bags quest x", "Vesper bags quest 1 more", "Vesper bags 4294967296"})
    {
        auto parsed = ParseBagReportCommand(text, "Vesper");
        Check(parsed.addressed && !parsed.valid, "malformed addressed command yields usage");
    }
    for (char const* text : {"Other bags", "Vesper drop quest 9157", "Vesper bagsful", "Hello Vesper bags"})
        Check(!ParseBagReportCommand(text, "Vesper").addressed, "unrelated chat is not intercepted");
    Check(ParseBagReportCommand("Vesper bags quest 7", "Vesper").page == 7, "quest page identity retained");
    Check(ParseBagReportCommand("Vesper bags 4294967295", "Vesper").valid,
        "largest valid page parses without overflow");
    for (unsigned mask = 0; mask < 32; ++mask)
        Check(BagReportAuthorized(mask & 1, mask & 2, mask & 4, mask & 8, mask & 16) == (mask == 31),
            "every ownership/party/leader/character/freshness condition is required");
    Check(BagReportQuestItem(false, false, true), "completed held quest requirements remain included");
    Check(BagReportQuestItem(true, false, false), "orphan quest-class items remain included");
    Check(BagReportQuestItem(false, true, false), "quest starters remain included");
    Check(!BagReportQuestItem(false, false, false), "unrelated regular items are excluded by quest filter");

    std::vector<BagReportItem> items;
    for (std::uint32_t index = 0; index < 37; ++index)
    {
        BagReportItem item;
        item.id = 1000 + index; item.count = index + 1; item.bag = index / 16; item.slot = index % 16 + 1;
        item.name = "Item " + std::to_string(index);
        item.linkAvailable = true;
        item.questItem = index == 2 || index == 35;
        items.push_back(item);
    }
    items[2].id = 22674; items[2].name = "Wavefront Medallion"; items[2].count = 8;
    items[35].id = 22674; items[35].name = "Wavefront Medallion"; items[35].count = 3;
    BagReportCapacity capacity{40, 37, 3, 2};
    auto all = ParseBagReportCommand("Vesper bags", "Vesper");
    std::uint32_t listed = 0;
    for (std::uint32_t page = 1; page <= 10; ++page)
    {
        all.page = page;
        auto report = FormatBagReportPage(items, capacity, all, "Vesper");
        Bounded(report);
        Check(report.valid && report.pages == 10 && report.matchingStacks == 37,
            "all 37 stacks paginate without truncation");
        listed += report.listedStacks;
    }
    Check(listed == 37, "every carried stack is listed exactly once across all pages");
    auto quest = FormatBagReportPage(items, capacity, ParseBagReportCommand("Vesper bags quest", "Vesper"), "Vesper");
    Bounded(quest);
    Check(quest.valid && quest.pages == 1 && quest.matchingStacks == 2 && quest.listedStacks == 2,
        "quest filter includes matching stacks beyond first 32 entries");
    Check(quest.lines[1].find("x8 (item 22674)") != std::string::npos, "actual eight-medallion count is printed");
    Check(quest.lines[2].find("x3 (item 22674)") != std::string::npos, "split stacks remain separately identifiable");
    Check(quest.lines[0].find("3 free (2 general)") != std::string::npos,
        "specialized free slots are not general space");
    auto empty = FormatBagReportPage({}, {}, ParseBagReportCommand("Vesper bags quest", "Vesper"), "Vesper");
    Bounded(empty);
    Check(empty.valid && empty.pages == 1 && empty.matchingStacks == 0, "empty inventory remains explicit");
    auto outside = FormatBagReportPage(items, capacity,
        ParseBagReportCommand("Vesper bags 4294967295", "Vesper"), "Vesper");
    Bounded(outside); Check(!outside.valid && outside.listedStacks == 0, "out-of-range page never overflows indices");
    auto invalid = FormatBagReportPage(items, capacity,
        ParseBagReportCommand("Vesper bags 0", "Vesper"), std::string(300, 'A'));
    Bounded(invalid); Check(!invalid.valid, "usage is bounded even with unexpected character length");

    BagReportItem variant = items[2];
    variant.property = -123; variant.suffix = 987654; variant.enchantment = 2673;
    variant.gemEnchantments = {3747, 3748, 0}; variant.level = 13; variant.color = 0xFF1EFF00;
    variant.name = "Beaded Wraps of Arcane Wrath";
    std::string line = BagReportItemLine(variant);
    Check(line.find("|cff1eff00|Hitem:22674:2673:3747:3748:0:0:-123:987654:13|h[") != std::string::npos,
        "link preserves exact item/enchantment/gems/random property/seed/level");
    Check(line.find(variant.name + "]|h|r") != std::string::npos, "complete genuine label remains intact");
    variant.linkAvailable = false;
    Check(BagReportItemLine(variant).find("|Hitem:") == std::string::npos,
        "unresolved template or variant data cannot generate a misleading hyperlink");
    variant.linkAvailable = true;
    variant.name = std::string(400, 'X');
    line = BagReportItemLine(variant);
    Check(line.size() <= BagReportMessageBytes && line.find("|Hitem:") == std::string::npos,
        "overlong labels use bounded plain text rather than malformed shortened hyperlinks");
    Check(line.find("x8 (item 22674)") != std::string::npos, "fallback preserves exact count and identity");
    variant.name = "Bad|Hitem:1|h[Injected]\nName";
    line = BagReportItemLine(variant);
    Check(line.find('|') == std::string::npos && line.find('\n') == std::string::npos,
        "untrusted label controls cannot inject hyperlink/chat syntax");
    variant.name = std::string(90, 'A') + "\xE2\x99\xA5";
    Check(BagReportShortName(variant.name, 94) == variant.name, "UTF8 complete name remains unchanged");
    auto clipped = BagReportShortName(variant.name, 94 - 2);
    Check(clipped.ends_with("...") && clipped.find("\xE2") == std::string::npos,
        "UTF8 truncation does not retain a split multibyte character");
    variant.id = std::numeric_limits<std::uint32_t>::max(); variant.count = variant.id;
    variant.bag = variant.id; variant.slot = variant.id; variant.name = std::string(400, 'X');
    line = BagReportItemLine(variant);
    Check(line.size() <= BagReportMessageBytes && line.find("x4294967295") != std::string::npos,
        "maximum integer identities/counts fit the fallback byte budget");
    Check(BagReportItemLine(variant, std::string(400, 'X')).size() <= BagReportMessageBytes,
        "unexpected actor labels cannot overflow item-line budget");
    auto named = FormatBagReportPage({}, {}, ParseBagReportCommand("Other bags", "Other"), "Other");
    Bounded(named); Check(named.lines[0].starts_with("[Other bags]"), "diagnostic source names the actual owned actor");
    std::cout << "Passed " << checks << " isolated bag-command checks\n";
}

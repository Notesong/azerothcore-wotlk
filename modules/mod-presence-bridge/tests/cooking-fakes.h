#define BOOST_JSON_NO_LIB
#define BOOST_CONTAINER_NO_LIB
#include "PresenceItemUsePolicy.h"
#include "PresencePickupPolicy.h"
#include <algorithm>
#include <array>
#include <boost/json/src.hpp>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
namespace Json = boost::json;
using uint8 = std::uint8_t;
using uint16 = std::uint16_t;
using uint32 = std::uint32_t;
using uint64 = std::uint64_t;
using int32 = std::int32_t;
using int64 = std::int64_t;
using EnchantmentSlot = uint8;
using namespace Presence;
constexpr uint8 EFFECT_0 = 0, EFFECT_1 = 1, EFFECT_2 = 2;
constexpr uint8 MAX_ITEM_PROTO_SPELLS = 5, MAX_ENCHANTMENT_SLOT = 3, MAX_SPELL_ITEM_ENCHANTMENT_EFFECTS = 3;
constexpr uint8 INVENTORY_SLOT_BAG_0 = 255, INVENTORY_SLOT_ITEM_END = 39;
constexpr uint8 INVENTORY_SLOT_BAG_START = 19, INVENTORY_SLOT_BAG_END = 23;
constexpr uint8 MAX_SPELL_REAGENTS = 8, MAX_QUEST_LOG_SIZE = 25, QUEST_OBJECTIVES_COUNT = 4;
constexpr uint32 SKILL_COOKING = 185, SPELL_LINK_HIT = 1000000, SPELL_LINK_AURA = 2000000;
enum
{
    ITEM_CLASS_QUEST = 12, QUEST_STATUS_INCOMPLETE = 3,
    ITEM_CLASS_CONSUMABLE = 0, ITEM_CLASS_RECIPE = 9, ITEM_CLASS_MISC = 15,
    ITEM_SUBCLASS_JUNK = 0, ITEM_SUBCLASS_POTION = 1, ITEM_SUBCLASS_ELIXIR = 2,
    ITEM_SUBCLASS_FLASK = 3, ITEM_SUBCLASS_FOOD = 5, ITEM_SUBCLASS_COOKING_RECIPE = 5,
    INVTYPE_NON_EQUIP = 0, ITEM_FLAG_HAS_LOOT = 4, EQUIP_ERR_OK = 0,
    ITEM_SPELLTRIGGER_ON_USE = 0, ITEM_SPELLTRIGGER_LEARN_SPELL_ID = 6,
    ITEM_ENCHANTMENT_TYPE_USE_SPELL = 7, SPELLFAMILY_GENERIC = 0, TARGET_UNIT_CASTER = 1,
    TARGET_DEST_HOME = 9, POWER_MANA = 0, PLAYERSPELL_REMOVED = 2,
    SPELL_EFFECT_TELEPORT_UNITS = 5, SPELL_EFFECT_APPLY_AURA = 6, SPELL_EFFECT_HEAL = 10,
    SPELL_EFFECT_CREATE_ITEM = 24, SPELL_EFFECT_ENERGIZE = 30, SPELL_EFFECT_DUMMY = 3,
    SPELL_EFFECT_ACTIVATE_OBJECT = 86, TARGET_GAMEOBJECT_NEARBY_ENTRY = 40,
    SPELL_EFFECT_LEARN_SPELL = 36,
    SPELL_EFFECT_SCRIPT_EFFECT = 77, SPELL_EFFECT_KILL_CREDIT = 90, SPELL_EFFECT_HEAL_PCT = 136,
    SPELL_EFFECT_ENERGIZE_PCT = 137, SPELL_EFFECT_CREATE_ITEM_2 = 157,
    SPELL_AURA_PERIODIC_HEAL = 8, SPELL_AURA_MOD_INVISIBILITY = 18, SPELL_AURA_MOD_INVISIBILITY_DETECT = 19,
    SPELL_AURA_OBS_MOD_HEALTH = 20, SPELL_AURA_OBS_MOD_POWER = 21, SPELL_AURA_MOD_RESISTANCE = 22,
    SPELL_AURA_PERIODIC_ENERGIZE = 24, SPELL_AURA_MOD_STAT = 29, SPELL_AURA_MOD_INCREASE_SPEED = 31,
    SPELL_AURA_MOD_INCREASE_SWIM_SPEED = 58, SPELL_AURA_WATER_BREATHING = 82,
    SPELL_AURA_MOD_REGEN = 84, SPELL_AURA_MOD_POWER_REGEN = 85, SPELL_AURA_MOD_ATTACK_POWER = 99,
    SPELL_AURA_WATER_WALK = 104, SPELL_AURA_FEATHER_FALL = 105, SPELL_AURA_MOD_RANGED_ATTACK_POWER = 124,
    SPELL_AURA_MOD_MELEE_HASTE = 138, SPELL_AURA_MOD_RANGED_HASTE = 140, SPELL_AURA_PERIODIC_DUMMY = 226,
    GAMEOBJECT_TYPE_SPELL_FOCUS = 8, CURRENT_GENERIC_SPELL = 1,
    CMSG_CAST_SPELL = 1, CMSG_OPEN_ITEM = 2, CMSG_LOOT_RELEASE = 3, CMSG_AUTOSTORE_LOOT_ITEM = 4,
    CMSG_LOOT_MONEY = 5, CMSG_USE_ITEM = 6, SMSG_SPELL_GO = 7, SMSG_CAST_FAILED = 8,
    SMSG_SPELL_FAILURE = 9, SMSG_ITEM_PUSH_RESULT = 10, LOOT_SLOT_TYPE_ALLOW_LOOT = 0, LOOT_SLOT_TYPE_OWNER = 4
};
constexpr uint8 NULL_BAG = 0, NULL_SLOT = 255;
struct ObjectGuid
{
    uint64 value = 0;
    ObjectGuid() = default;
    explicit ObjectGuid(uint64 raw) : value(raw) {}
    uint64 GetRawValue() const { return value; }
    ObjectGuid& ReadAsPacked() { return *this; }
    explicit operator bool() const { return value != 0; }
    auto operator<=>(ObjectGuid const&) const = default;
};
struct WorldPacket
{
    uint32 opcode = 0;
    std::vector<uint8> bytes;
    std::size_t offset = 0;
    WorldPacket() = default;
    WorldPacket(uint32 code, uint32 = 0) : opcode(code) {}
    uint32 GetOpcode() const { return opcode; }
    template<class T> WorldPacket& operator<<(T const& value)
    {
        auto ptr = reinterpret_cast<uint8 const*>(&value);
        bytes.insert(bytes.end(), ptr, ptr+sizeof(T));
        return *this;
    }
    template<class T> WorldPacket& operator>>(T& value)
    {
        if (offset+sizeof(T) > bytes.size())
            throw std::runtime_error("incomplete fake packet");
        std::memcpy(&value, bytes.data()+offset, sizeof(T));
        offset += sizeof(T);
        return *this;
    }
};
struct Target { uint32 value = TARGET_UNIT_CASTER; uint32 GetTarget() const { return value; } };
struct SpellEffectInfo
{
    uint32 Effect = 0, ApplyAuraName = 0, TriggerSpell = 0, ChainTarget = 0, Mechanic = 0;
    uint32 Amplitude = 0, ItemType = 0;
    uint8 EffectIndex = 0;
    int32 BasePoints = 0, DieSides = 1, MiscValue = 0, MiscValueB = 0;
    float RealPointsPerLevel = 0, PointsPerComboPoint = 0;
    Target TargetA{}, TargetB{0};
    bool area = false, areaAura = false, radius = false;
    bool IsEffect() const { return Effect != 0; }
    bool IsEffect(uint32 kind) const { return Effect == kind; }
    bool IsAura(uint32 kind) const { return Effect == SPELL_EFFECT_APPLY_AURA && ApplyAuraName == kind; }
    bool IsTargetingArea() const { return area; }
    bool IsAreaAuraEffect() const { return areaAura; }
    bool HasRadius() const { return radius; }
    int32 CalcValue() const { return BasePoints + DieSides; }
};
struct FakeCastTime { int32 CastTime = 3000; };
struct SpellInfo
{
    uint32 Id = 0, ProcFlags = 0, Mechanic = 0, SpellFamilyName = 0, RequiresSpellFocus = 4;
    std::array<uint32, 3> SpellFamilyFlags{};
    std::array<SpellEffectInfo, 3> Effects{};
    std::array<int32, 8> Reagent{};
    std::array<uint32, 8> ReagentCount{};
    std::array<uint32, 2> Totem{}, TotemCategory{};
    std::array<char const*, 1> SpellName{{"Recipe"}};
    FakeCastTime const* CastTimeEntry = nullptr;
    bool cooking = true, passive = false, channel = false, area = false, positive = true, combat = false;
    uint32 explicitMask = 0;
    bool IsAbilityOfSkillType(uint32 skill) const { return cooking && skill == SKILL_COOKING; }
    bool IsPassive() const { return passive; }
    bool IsChanneled() const { return channel; }
    bool IsTargetingArea() const { return area; }
    bool IsPositive() const { return positive; }
    bool CanBeUsedInCombat() const { return combat; }
    uint32 GetExplicitTargetMask() const { return explicitMask; }
    int32 GetDuration() const { return 1000; }
    auto const& GetEffects() const { return Effects; }
    bool HasEffect(uint32 kind) const
    {
        return std::any_of(Effects.begin(), Effects.end(), [kind](auto const& effect) { return effect.Effect == kind; });
    }
};
struct ProtoSpell { int32 SpellId = 0; uint32 SpellTrigger = 0; int32 SpellCharges = 0; };
struct ItemTemplate
{
    uint32 ItemId = 0, Class = ITEM_CLASS_RECIPE, SubClass = ITEM_SUBCLASS_COOKING_RECIPE;
    uint32 InventoryType = 0, ScriptId = 0, LockID = 0, flags = 0, maxStack = 20;
    std::string Name1 = "Ingredient";
    std::array<ProtoSpell, 5> Spells{};
    uint32 GetMaxStackSize() const { return maxStack; }
    bool HasFlag(uint32 flag) const { return (flags & flag) != 0; }
};
struct Quest
{
    uint32 id = 14037;
    std::array<int32, 4> RequiredNpcOrGo{{34737,0,0,0}};
    std::array<uint32, 4> RequiredNpcOrGoCount{{5,0,0,0}};
    std::string title = "Spice Bread Stuffing";
    std::string const& GetTitle() const { return title; }
    uint32 GetSrcItemId() const { return 0; }
};
struct ObjectMgr
{
    std::map<uint32, ItemTemplate> items;
    std::map<uint32, Quest> quests;
    std::map<uint32, std::vector<std::pair<uint32, uint32>>> scripts;
    auto GetSpellScriptsBounds(uint32 id) { auto& v = scripts[id]; return std::make_pair(v.begin(), v.end()); }
    std::string const& GetScriptName(uint32) const { static std::string name = "unreviewed"; return name; }
    ItemTemplate const* GetItemTemplate(uint32 id) const { auto i = items.find(id); return i == items.end() ? nullptr : &i->second; }
    Quest const* GetQuestTemplate(uint32 id) const { auto i = quests.find(id); return i == quests.end() ? nullptr : &i->second; }
} objectMgr;
struct SkillLineAbilityEntry
{
    uint32 ID = 0, SkillLine = SKILL_COOKING, Spell = 0, RaceMask = 0, ClassMask = 0;
    uint32 MinSkillLineRank = 1, TrivialSkillLineRankHigh = 40, TrivialSkillLineRankLow = 30;
};
struct SpellMgr
{
    std::map<uint32, SpellInfo> spells;
    std::set<int32> links;
    std::multimap<uint32, SkillLineAbilityEntry const*> abilities;
    auto GetSkillLineAbilityMapBounds(uint32 id) const { return abilities.equal_range(id); }
    SpellInfo const* GetSpellInfo(uint32 id) const { auto i = spells.find(id); return i == spells.end() ? nullptr : &i->second; }
    bool GetSpellLinked(int32 id) const { return links.contains(id); }
} spellMgr;
auto sObjectMgr = &objectMgr;
auto sSpellMgr = &spellMgr;
struct Enchant { uint32 type[3]{}; };
struct EnchantStore { Enchant const* LookupEntry(uint32) const { return nullptr; } } sSpellItemEnchantmentStore;
struct Item
{
    ObjectGuid guid{801}, owner{102};
    uint32 entry = 46810, count = 1;
    uint8 bag = 255, slot = 23;
    bool trade = false, wrapped = false;
    ItemTemplate const* GetTemplate() const { return sObjectMgr->GetItemTemplate(entry); }
    ObjectGuid GetGUID() const { return guid; }
    ObjectGuid GetOwnerGUID() const { return owner; }
    uint8 GetBagSlot() const { return bag; }
    uint8 GetSlot() const { return slot; }
    uint32 GetEntry() const { return entry; }
    uint32 GetCount() const { return count; }
    bool IsInTrade() const { return trade; }
    bool IsWrapped() const { return wrapped; }
    uint32 GetEnchantmentId(uint8) const { return 0; }
    int32 GetSpellCharges(uint8) const { return -1; }
};
struct GameObjectInfo { uint32 type = 8; struct { uint32 focusId = 4; float dist = 5; } spellFocus; };
struct GameObject
{
    GameObjectInfo info;
    bool spawned = true;
    float distance = 4;
    uint32 GetGoType() const { return info.type; }
    bool isSpawned() const { return spawned; }
    GameObjectInfo const* GetGOInfo() const { return &info; }
    uint32 GetRespawnTime() const { return 0; }
    template<class T> bool IsInMap(T const*) const { return true; }
    template<class T> bool InSamePhase(T const*) const { return true; }
    ObjectGuid GetGUID() const { return ObjectGuid(600); }
    std::string GetName() const { return "Cooking Fire"; }
};
std::vector<GameObject*> focusObjects;
struct Motion { unsigned clears = 0; bool following = true; void Clear() { ++clears; following = false; } };
struct Spell;
struct Session;
struct FakeSpellHistory
{
    uint32 OwnCooldown = 0, CategoryCooldown = 0, CategoryItemId = 0, GlobalCooldown = 0;
    bool HasCooldown(SpellInfo const*, uint32 itemId = 0) const
    {
        return OwnCooldown || (itemId == CategoryItemId && CategoryCooldown);
    }
    uint32 GetRemainingCooldown(SpellInfo const*, uint32 itemId = 0) const
    {
        return OwnCooldown ? OwnCooldown : itemId == CategoryItemId ? CategoryCooldown : 0;
    }
    bool HasCooldown(uint32) const
    {
        return OwnCooldown || (CategoryItemId == 0 && CategoryCooldown);
    }
    uint32 GetRemainingCooldown(uint32) const { return OwnCooldown; }
    bool HasGlobalCooldown(SpellInfo const*) const { return GlobalCooldown != 0; }
    uint32 GetRemainingGlobalCooldown(SpellInfo const*) const { return GlobalCooldown; }
};
struct Player
{
    Player* m_mover = this;
    Session* session = nullptr;
    std::map<uint64, Item> items;
    std::map<uint32, uint32> inventory;
    struct Learned { int State = 0; bool Active = true; };
    std::map<uint32, std::unique_ptr<Learned>> learned;
    uint32 skill = 1, maxSkill = 75, money = 1000, questCredit = 0, skillBonus = 0;
    uint32 raceMask = 1, classMask = 2;
    uint32 getRaceMask() const { return raceMask; }
    uint32 getClassMask() const { return classMask; }
    bool alive = true, moving = false, combat = false, trade = false, busy = false, ready = true;
    bool teleport = false, capacity = true, eligible = true, noReagent = false, categories = true;
    std::vector<int> SpellQueue;
    Motion motion;
    FakeSpellHistory History;
    ObjectGuid lootGuid;
    ObjectGuid GetGUID() const { return ObjectGuid(102); }
    std::string GetName() const { return "Vesper"; }
    Session* GetSession() const { return session; }
    Motion* GetMotionMaster() { return &motion; }
    void StopMoving() { moving = false; }
    bool IsAlive() const { return alive; }
    bool IsBeingTeleported() const { return teleport; }
    bool IsInCombat() const { return combat; }
    bool isMoving() const { return moving; }
    bool IsNonMeleeSpellCast(bool) const { return busy; }
    unsigned interrupts = 0;
    std::function<void(uint32)> onInterrupt;
    void InterruptNonMeleeSpells(bool, uint32 spell = 0)
    {
        ++interrupts;
        busy = false;
        if (onInterrupt)
            onInterrupt(spell);
    }
    void* GetTradeData() const { return trade ? reinterpret_cast<void*>(1) : nullptr; }
    FakeSpellHistory const* GetSpellHistory() const { return &History; }
    bool CanExecutePendingSpellCastRequest(SpellInfo const*) const { return ready; }
    bool HasSkill(uint32) const { return skill > 0; }
    uint32 GetSkillValue(uint32) const { return skill + skillBonus; }
    uint32 GetPureSkillValue(uint32) const { return skill; }
    uint32 GetPureMaxSkillValue(uint32) const { return maxSkill; }
    bool HasActiveSpell(uint32 id) const { return learned.contains(id); }
    bool HasSpell(uint32 id) const { return learned.contains(id); }
    auto const& GetSpellMap() const { return learned; }
    void Learn(uint32 id) { learned[id] = std::make_unique<Learned>(); }
    bool CanNoReagentCast(SpellInfo const*) const { return noReagent; }
    bool HasItemTotemCategory(uint32) const { return categories; }
    uint32 GetItemCount(uint32 id, bool = false) const { auto i = inventory.find(id); return i == inventory.end() ? 0 : i->second; }
    uint32 CanStoreNewItem(uint8, uint8, std::vector<int>&, uint32, uint32) const { return capacity ? 0 : 1; }
    uint32 GetQuestSlotQuestId(uint16 slot) const { return slot == 0 ? 14037 : 0; }
    uint32 GetQuestSlotCounter(uint16, uint8 index) const { return index == 0 ? questCredit : 0; }
    float GetVisibilityRange() const { return 90; }
    float GetDistance(GameObject const* go) const { return go->distance; }
    GameObject* FindNearestGameObject(uint32, float) const { return nullptr; }
    bool CanSeeOrDetect(GameObject const*) const { return true; }
    uint32 GetQuestStatus(uint32) const { return 0; }
    Item* GetItemByGuid(ObjectGuid id) { auto i = items.find(id.value); return i == items.end() ? nullptr : &i->second; }
    struct Bag { uint32 GetBagSize() const { return 16; } };
    Bag const* GetBagByPos(uint8) const { return nullptr; }
    uint32 CanUseItem(Item const*) const { return eligible ? 0 : 1; }
    ObjectGuid GetLootGUID() const { return lootGuid; }
    uint32 GetMoney() const { return money; }
    bool HasAura(uint32) const { return false; }
    uint32 GetHealth() const { return 100; }
    uint32 GetMaxHealth() const { return 100; }
    uint32 GetPower(uint32) const { return 100; }
    uint32 GetMaxPower(uint32) const { return 100; }
    void* GetAura(uint32, ObjectGuid, ObjectGuid) const { return nullptr; }
    uint32 GetMapId() const { return 530; }
    float GetExactDist(float, float, float) const { return 0; }
    Spell* GetCurrentSpell(uint32) const { return nullptr; }
};
using ItemPosCountVec = std::vector<int>;
namespace Acore
{
template<class Check> struct GameObjectListSearcher
{
    std::list<GameObject*>& objects;
    Check& check;
    GameObjectListSearcher(Player*, std::list<GameObject*>& out, Check& test) : objects(out), check(test) {}
};
struct GameObjectFocusCheck
{
    Player* player;
    uint32 required;
    GameObjectFocusCheck(Player* actor, uint32 id) : player(actor), required(id) {}
    bool operator()(GameObject* go) const
    {
        return go->GetGoType() == 8 && go->isSpawned() && go->info.spellFocus.focusId == required
            && player->GetDistance(go) <= go->info.spellFocus.dist;
    }
};
}
namespace Cell
{
template<class Searcher> void VisitObjects(Player*, Searcher& searcher, float)
{
    for (auto object : focusObjects)
        if (searcher.check(object))
            searcher.objects.push_back(object);
}
}
struct LootSlot { uint8 slot; uint32 item, count; };
struct LootWindow
{
    ObjectGuid guid;
    uint32 gold = 0;
    uint8 visibleSlots = 0;
    bool valid = false;
    std::vector<LootSlot> allowed;
    std::string openingRequest;
};
struct OpeningLoot { std::string request; ObjectGuid target; uint32 spell = 0; uint8 count = 0; };
struct SpellCastTargets
{
    void SetUnitTarget(Player*) {}
    void Write(WorldPacket&) const {}
    ObjectGuid GetGOTargetGUID() const { return {}; }
};
struct Spell
{
    SpellCastTargets m_targets;
    uint8 m_cast_count = 0;
    SpellInfo const* GetSpellInfo() const { return nullptr; }
};
struct Session
{
    Player* player = nullptr;
    unsigned castCalls = 0, openCalls = 0, takeCalls = 0;
    std::function<void(WorldPacket&)> onCast, onOpen, onUse;
    std::map<uint8, LootSlot> loot;
    Player* GetPlayer() const { return player; }
    void HandleCastSpellOpcode(WorldPacket& p) { ++castCalls; if (onCast) onCast(p); }
    void HandleOpenItemOpcode(WorldPacket& p) { ++openCalls; if (onOpen) onOpen(p); }
    void HandleUseItemOpcode(WorldPacket& p) { if (onUse) onUse(p); }
    void HandleLootMoneyOpcode(WorldPacket&) {}
    void HandleAutostoreLootItemOpcode(WorldPacket& p)
    {
        uint8 index;
        p >> index;
        auto found = loot.find(index);
        if (found != loot.end() && player->capacity)
        {
            ++takeCalls;
            player->inventory[found->second.item] += found->second.count;
            loot.erase(found);
        }
    }
    void HandleLootReleaseOpcode(WorldPacket&)
    {
        if (loot.empty()) player->items.erase(player->lootGuid.value);
        player->lootGuid = {};
    }
};
struct Actor
{
    std::string protectionMode;
    std::unique_ptr<Session> session = std::make_unique<Session>();
    std::string motionId, lootId;
    uint8 nextCookingCastCount = 0;
    uint8 nextItemUseCastCount = 0;
    uint64 teleportAckSerial = 0;
};
using WorldSession = Session;
struct Guard { ObjectGuid owner; std::string request, action; };
Guard* CurrentGuardAction = nullptr;
std::string Timestamp() { return "2026-11-24T00:00:00Z"; }
Json::object HomeBindSnapshot(Player*) { return {{"available", true}}; }
Json::object PositionOf(Player*) { return {{"x", 0}, {"y", 0}, {"z", 0}}; }

void AddApproachFacts(Player*, GameObject*, Json::object&) {}

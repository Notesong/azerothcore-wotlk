#define BOOST_JSON_NO_LIB
#define BOOST_CONTAINER_NO_LIB
#include <boost/json/src.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Json = boost::json;
using uint8 = std::uint8_t;
using int8 = std::int8_t;
using uint16 = std::uint16_t;
using uint32 = std::uint32_t;
using int32 = std::int32_t;
using uint64 = std::uint64_t;
using int64 = std::int64_t;
constexpr uint8 MAX_QUEST_LOG_SIZE = 25, QUEST_OBJECTIVES_COUNT = 4, EFFECT_0 = 0;
constexpr uint32 TARGET_UNIT_CASTER = 1;
constexpr uint32 EMOTE_ONESHOT_EAT = 7;
constexpr float INTERACTION_DISTANCE = 5;
enum { CMSG_SPELLCLICK = 1, CMSG_CAST_SPELL, CMSG_REQUEST_VEHICLE_EXIT,
    SMSG_SPELL_GO, SMSG_CAST_FAILED, SMSG_SPELL_FAILURE };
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
    uint32 opcode;
    std::vector<uint8> data;
    std::size_t cursor = 0;
    explicit WorldPacket(uint32 value, uint32 = 0) : opcode(value) {}
    uint32 GetOpcode() const { return opcode; }
    template<typename T> WorldPacket& operator<<(T const& value)
    {
        auto first = reinterpret_cast<uint8 const*>(&value);
        data.insert(data.end(), first, first + sizeof(T));
        return *this;
    }
    template<typename T> WorldPacket& operator>>(T& value)
    {
        if (cursor + sizeof(T) > data.size())
            throw std::runtime_error("fake truncated packet");
        std::memcpy(&value, data.data() + cursor, sizeof(T));
        cursor += sizeof(T);
        return *this;
    }
};
struct Aura
{
    uint8 stacks = 1;
    int32 duration = 300000;
    uint8 GetStackAmount() const { return stacks; }
    int32 GetDuration() const { return duration; }
    int32 GetMaxDuration() const { return 300000; }
};
struct Unit
{
    ObjectGuid guid;
    std::map<uint32, Aura> auras;
    bool alive = true, inWorld = true;
    virtual ~Unit() = default;
    ObjectGuid GetGUID() const { return guid; }
    Aura* GetAura(uint32 spell)
    {
        auto found = auras.find(spell);
        return found == auras.end() ? nullptr : &found->second;
    }
    bool HasAura(uint32 spell) { return GetAura(spell) != nullptr; }
    bool IsAlive() const { return alive; }
    bool IsInWorld() const { return inWorld; }
};
struct Target { uint32 value = 1; uint32 GetTarget() const { return value; } };
struct Effect { Target TargetA, TargetB{0}; };
struct SpellInfo
{
    uint32 Id = 0, CasterAuraSpell = 0;
    uint32 RecoveryTime = 3000, CategoryRecoveryTime = 1000;
    bool passive = false, channeled = false;
    std::array<Effect, 3> Effects;
    std::array<char const*, 1> SpellName{{"Feast food"}};
    bool IsPassive() const { return passive; }
    bool IsChanneled() const { return channeled; }
};
struct SpellMgr
{
    std::map<uint32, SpellInfo> spells;
    SpellInfo const* GetSpellInfo(uint32 id)
    {
        auto found = spells.find(id);
        return found == spells.end() ? nullptr : &found->second;
    }
} spellMgr;
auto sSpellMgr = &spellMgr;
struct Quest
{
    std::array<int32, 4> RequiredNpcOrGo{{34806, 0, 0, 0}};
    std::array<uint32, 4> RequiredNpcOrGoCount{{1, 0, 0, 0}};
    std::string GetTitle() const { return "Sharing a Bountiful Feast"; }
};
struct ObjectMgr
{
    Quest quest;
    Quest const* GetQuestTemplate(uint32 id) const { return id == 14065 ? &quest : nullptr; }
} objectMgr;
auto sObjectMgr = &objectMgr;
struct Cooldown
{
    uint32 remaining = 0;
    uint32 GetGlobalCooldown(SpellInfo const*) const { return remaining; }
};
struct Charm
{
    Cooldown cooldown;
    Cooldown& GetGlobalCooldownMgr() { return cooldown; }
};
struct SeatInfo
{
    uint32 m_ID = 2824;
    bool enter = true, overrideUsable = false;
    bool CanEnterOrExit() const { return enter; }
    bool IsUsableByOverride() const { return overrideUsable; }
};
struct Seat
{
    struct { ObjectGuid Guid; } Passenger;
    ::SeatInfo const* SeatInfo = nullptr;
    bool IsEmpty() const { return !Passenger.Guid; }
};
struct Player;
struct Vehicle
{
    struct Info { uint32 m_ID = 321; } info;
    std::map<int8, Seat> Seats;
    Info const* GetVehicleInfo() const { return &info; }
    auto GetSeatIteratorForPassenger(Player* player);
    SeatInfo const* GetSeatForPassenger(Player* player);
};
struct Creature : Unit
{
    uint32 entry = 34812;
    Vehicle* vehicle = nullptr;
    ObjectGuid charmer;
    Charm charm;
    std::array<uint32, 8> m_spells{{66250, 61784, 61785, 61788, 61786, 61787, 0, 0}};
    std::map<uint32, uint32> cooldowns;
    unsigned cooldownApplications = 0;
    void AddSpellCooldown(uint32 spell, uint32 item, uint32 duration)
    {
        assert(item == 0 && duration == 0);
        ++cooldownApplications;
        auto info = sSpellMgr->GetSpellInfo(spell);
        assert(info);
        for (uint32 known : m_spells)
            if (FeastFoodSpellForFixture(known))
                cooldowns[known] = std::max(cooldowns[known], info->CategoryRecoveryTime);
        cooldowns[spell] = std::max(cooldowns[spell], info->RecoveryTime);
    }
    static bool FeastFoodSpellForFixture(uint32 spell)
    {
        return spell == 61784 || spell == 61785 || spell == 61786 || spell == 61787 || spell == 61788;
    }
    float distance = 2;
    bool casting = false;
    uint32 GetEntry() const { return entry; }
    Vehicle* GetVehicleKit() const { return vehicle; }
    ObjectGuid GetCharmerGUID() const { return charmer; }
    std::string GetName() const { return "Feast Chair"; }
    bool HasSpellCooldown(uint32 spell) const { return GetSpellCooldown(spell) != 0; }
    uint32 GetSpellCooldown(uint32 spell) const
    {
        auto found = cooldowns.find(spell);
        return found == cooldowns.end() ? 0 : found->second;
    }
    Charm* GetCharmInfo() { return &charm; }
    bool IsNonMeleeSpellCast(bool) const { return casting; }
};
struct Motion
{
    bool following = true;
    unsigned clears = 0;
    void Clear() { following = false; ++clears; }
};
struct Session;
struct Player : Unit
{
    Unit* m_mover = this;
    Creature* current = nullptr;
    ObjectGuid charm;
    Session* session = nullptr;
    bool teleport = false, visible = true, range = true, sight = true, clickable = true, queueReady = true;
    uint32 quest = 14065, credit = 0;
    std::vector<int> SpellQueue;
    Motion motion;
    unsigned eatenGestures = 0;
    void HandleEmoteCommand(uint32 emote) { assert(emote == EMOTE_ONESHOT_EAT); ++eatenGestures; }
    bool IsBeingTeleported() const { return teleport; }
    Unit* GetVehicleBase() const { return current; }
    Creature* GetVehicleCreatureBase() const { return current; }
    Vehicle* GetVehicle() const { return current ? current->vehicle : nullptr; }
    ObjectGuid GetCharmGUID() const { return charm; }
    uint32 GetQuestSlotQuestId(uint16 slot) const { return slot == 0 ? quest : 0; }
    uint32 GetQuestSlotCounter(uint16, uint8) const { return credit; }
    bool CanExecutePendingSpellCastRequest(SpellInfo const*) const { return queueReady; }
    bool CanSeeOrDetect(Creature*) const { return visible; }
    bool IsWithinDistInMap(Creature*, float) const { return range; }
    bool IsWithinLOSInMap(Creature*) const { return sight; }
    bool CanSeeSpellClickOn(Creature*) const { return clickable; }
    float GetDistance(Creature* other) const { return other->distance; }
    float GetVisibilityRange() const { return 90; }
    Motion* GetMotionMaster() { return &motion; }
    void StopMoving() {}
    std::string GetName() const { return "OfflineUser"; }
    Session* GetSession() const { return session; }
};
auto Vehicle::GetSeatIteratorForPassenger(Player* player)
{
    return std::find_if(Seats.begin(), Seats.end(), [player](auto const& row)
    {
        return row.second.Passenger.Guid == player->GetGUID();
    });
}
SeatInfo const* Vehicle::GetSeatForPassenger(Player* player)
{
    auto found = GetSeatIteratorForPassenger(player);
    return found == Seats.end() ? nullptr : found->second.SeatInfo;
}
struct ConditionMgr
{
    bool met = true;
    int GetConditionsForVehicleSpell(uint32, uint32) const { return 0; }
    bool IsObjectMeetToConditions(Player*, Creature*, int) const { return met; }
} conditionMgr;
auto sConditionMgr = &conditionMgr;
std::vector<Creature*> visibleChairs;
namespace Acore
{
template<typename Check> struct CreatureListSearcher
{
    std::list<Creature*>& result;
    Check check;
    CreatureListSearcher(Player*, std::list<Creature*>& rows, Check value) : result(rows), check(value) {}
    void Visit()
    {
        for (auto chair : visibleChairs)
            if (check(chair))
                result.push_back(chair);
    }
};
}
namespace Cell
{
template<typename Searcher> void VisitObjects(Player*, Searcher& searcher, float) { searcher.Visit(); }
}
namespace ObjectAccessor
{
Creature* GetCreatureOrPetOrVehicle(Player&, ObjectGuid guid)
{
    for (auto chair : visibleChairs)
        if (chair->GetGUID() == guid)
            return chair;
    return nullptr;
}
}
struct SpellCastTargets
{
    Unit* target = nullptr;
    void SetUnitTarget(Unit* value) { target = value; }
    void Write(WorldPacket& packet) const { packet << target->GetGUID(); }
};
struct Session
{
    Player* player = nullptr;
    unsigned boardCalls = 0, castCalls = 0, exitCalls = 0;
    Player* GetPlayer() const { return player; }
    std::function<void(WorldPacket&)> board, cast, exit;
    void HandleSpellClick(WorldPacket& packet) { ++boardCalls; if (board) board(packet); }
    void HandleCastSpellOpcode(WorldPacket& packet) { ++castCalls; if (cast) cast(packet); }
    void HandleRequestVehicleExit(WorldPacket& packet) { ++exitCalls; if (exit) exit(packet); }
};
using WorldSession = Session;
struct Actor
{
    std::unique_ptr<Session> session = std::make_unique<Session>();
    uint8 nextFeastCastCount = 0;
    std::string lootId, motionId;
};
std::string Timestamp() { return "2026-11-24T00:00:00Z"; }

#ifndef PRESENCE_AREA_TRIGGER_FAKES_H
#define PRESENCE_AREA_TRIGGER_FAKES_H

#include "PresenceAreaTriggerPolicy.h"
#include "PresenceQuestExplorationPolicy.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

using uint32 = std::uint32_t;
using uint64 = std::uint64_t;
using namespace Presence;
constexpr uint32 UNIT_FLAG_TAXI_FLIGHT = 1;
constexpr uint32 PLAYER_FLAGS_GHOST = 2;
constexpr uint32 QUEST_STATUS_INCOMPLETE = 1;
constexpr uint32 QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT = 1;
constexpr uint32 CMSG_AREATRIGGER = 0x0B4;
constexpr double M_PI = 3.14159265358979323846;

struct ObjectGuid
{
    uint64 value = 0;
    bool operator==(ObjectGuid const&) const = default;
};

struct Position
{
    float x = 0, y = 0, z = 0, orientation = 0;
    Position() = default;
    Position(float px, float py, float pz, float po) : x(px), y(py), z(pz), orientation(po) { }
    float GetPositionX() const
    {
        return x;
    }
    float GetPositionY() const
    {
        return y;
    }
    float GetPositionZ() const
    {
        return z;
    }
    float GetOrientation() const
    {
        return orientation;
    }
    bool IsWithinBox(Position const& center, float xradius, float yradius, float zradius) const;
};

struct AreaTrigger
{
    uint32 entry = 0, map = 1;
    float x = 0, y = 0, z = 0, radius = 0, length = 0, width = 0, height = 0, orientation = 0;
};
struct AreaTriggerTeleport
{
    uint32 target_mapId = 389;
};
struct Quest
{
    bool exploration = true;
    bool HasSpecialFlag(uint32) const
    {
        return exploration;
    }
};
struct QuestStatus
{
    bool Explored = false;
};
struct WorldPacket
{
    uint32 opcode, trigger = 0;
    WorldPacket(uint32 op, unsigned) : opcode(op) { }
    WorldPacket& operator<<(uint32 id)
    {
        trigger = id;
        return *this;
    }
};
struct WorldSession;
struct Player : Position
{
    ObjectGuid guid{102};
    std::string name = "Vesper";
    WorldSession* session = nullptr;
    Player* m_mover = this;
    uint32 map = 1, instance = 0;
    bool alive = true, ghost = false, world = true, removing = false;
    bool flight = false, taxi = false, far = false, near = false, transport = false, vehicle = false;
    uint32 questStatus = QUEST_STATUS_INCOMPLETE;
    std::map<uint32, QuestStatus> statuses;
    WorldSession* GetSession() const
    {
        return session;
    }
    std::string const& GetName() const
    {
        return name;
    }
    ObjectGuid GetGUID() const
    {
        return guid;
    }
    bool IsInWorld() const
    {
        return world;
    }
    bool IsDuringRemoveFromWorld() const
    {
        return removing;
    }
    bool IsAlive() const
    {
        return alive;
    }
    bool isDead() const
    {
        return !alive;
    }
    bool HasPlayerFlag(uint32) const
    {
        return ghost;
    }
    bool IsInFlight() const
    {
        return flight;
    }
    bool HasUnitFlag(uint32) const
    {
        return taxi;
    }
    bool IsBeingTeleportedFar() const
    {
        return far;
    }
    bool IsBeingTeleportedNear() const
    {
        return near;
    }
    bool GetTransport() const
    {
        return transport;
    }
    bool GetVehicle() const
    {
        return vehicle;
    }
    uint32 GetMapId() const
    {
        return map;
    }
    uint32 GetInstanceId() const
    {
        return instance;
    }
    uint32 GetQuestStatus(uint32) const
    {
        return questStatus;
    }
    auto const& getQuestStatusMap() const
    {
        return statuses;
    }
    float GetDistance(float px, float py, float pz) const
    {
        return std::max(0.f, std::sqrt((x - px) * (x - px) + (y - py) * (y - py)
            + (z - pz) * (z - pz)) - 0.75f);
    }
    bool IsInAreaTriggerRadius(AreaTrigger const* trigger, float delta = 0.f) const;
};
struct WorldSession
{
    Player* player = nullptr;
    bool headless = true;
    std::vector<uint32> notified;
    std::function<void(uint32)> onTrigger;
    bool IsHeadless() const
    {
        return headless;
    }
    Player* GetPlayer() const
    {
        return player;
    }
    void HandleAreaTriggerOpcode(WorldPacket& packet)
    {
        if (packet.opcode != CMSG_AREATRIGGER)
            std::abort();
        notified.push_back(packet.trigger);
        if (onTrigger)
            onTrigger(packet.trigger);
    }
};
struct Actor
{
    std::string phase = "ready";
    std::shared_ptr<WorldSession> session = std::make_shared<WorldSession>();
    QuestAreaTriggerEpisodes questAreaTriggers;
    AreaTriggerEntryEpisodes portalAreaTriggers;
};
struct ObjectMgr
{
    std::map<uint32, AreaTrigger> areas;
    std::map<uint32, AreaTriggerTeleport> teleports;
    std::map<uint32, uint32> questTriggers;
    std::map<uint32, Quest> quests;
    auto const& GetAllAreaTriggerTeleports() const
    {
        return teleports;
    }
    auto const& GetQuestAreaTriggerStore() const
    {
        return questTriggers;
    }
    AreaTrigger const* GetAreaTrigger(uint32 id) const
    {
        auto found = areas.find(id);
        return found == areas.end() ? nullptr : &found->second;
    }
    AreaTriggerTeleport const* GetAreaTriggerTeleport(uint32 id) const
    {
        auto found = teleports.find(id);
        return found == teleports.end() ? nullptr : &found->second;
    }
    uint32 GetQuestForAreaTrigger(uint32 id) const
    {
        auto found = questTriggers.find(id);
        return found == questTriggers.end() ? 0 : found->second;
    }
    Quest const* GetQuestTemplate(uint32 id) const
    {
        auto found = quests.find(id);
        return found == quests.end() ? nullptr : &found->second;
    }
};
inline ObjectMgr objectMgr;
inline ObjectMgr* sObjectMgr = &objectMgr;
inline uint64 milliseconds = 1000;
uint64 EmoteMilliseconds() { return milliseconds; }
@@PRODUCTION_GHOST@@
@@PRODUCTION_BOX@@
@@PRODUCTION_GEOMETRY@@

struct Bridge
{
    std::map<std::string, std::shared_ptr<Actor>> _actors;
    std::mutex _eventMutex;
    std::map<WorldSession*, ObjectGuid> _ownedCharacters;
@@PRODUCTION_METHODS@@
};

struct Fixture
{
    Bridge bridge;
    std::shared_ptr<Actor> actor = std::make_shared<Actor>();
    Player own, replacement;
    Player* player = &own;
    Fixture()
    {
        objectMgr = {};
        milliseconds = 1000;
        own.session = actor->session.get();
        actor->session->player = &own;
        bridge._actors[own.name] = actor;
        bridge._ownedCharacters[actor->session.get()] = own.guid;
        objectMgr.areas[2230] = {2230, 1, 1818.4f, -4427.26f, -10.4478f,
            0, 21.69f, 11.83f, 21.22f, .576f};
        objectMgr.teleports[2230] = {389};
        own.x = 1818.4f;
        own.y = -4427.26f;
        own.z = -10.4478f;
    }
    bool Process()
    {
        return bridge.ProcessPortalAreaTriggers(*actor, player);
    }
    void Advance()
    {
        milliseconds += 500;
    }
};

#endif

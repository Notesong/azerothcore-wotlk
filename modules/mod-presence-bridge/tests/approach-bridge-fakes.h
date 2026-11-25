#define BOOST_JSON_NO_LIB
#define BOOST_CONTAINER_NO_LIB
#include <boost/json/src.hpp>
#include "PresenceApproachGeometry.h"
#include <cassert>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Json = boost::json;
using uint32 = std::uint32_t;
using uint64 = std::uint64_t;
using int64 = std::int64_t;
using namespace Presence;
constexpr float INTERACTION_DISTANCE = 5;
enum { GAMEOBJECT_TYPE_QUESTGIVER = 2, GAMEOBJECT_TYPE_CHEST = 3, GAMEOBJECT_TYPE_GOOBER = 10,
    GAMEOBJECT_TYPE_MAILBOX = 19, GAMEOBJECT_TYPE_SPELL_FOCUS = 8, GAMEOBJECT_TYPE_TRANSPORT = 11,
    GAMEOBJECT_TYPE_MO_TRANSPORT = 15,
    GO_FLAG_NOT_SELECTABLE = 1, PATHFIND_NORMAL = 1, FORCED_MOVEMENT_NONE = 0,
    UNIT_STATE_ROOT = 1, UNIT_STATE_STUNNED = 2, ESCORT_MOTION_TYPE = 1,
    POINT_MOTION_TYPE = 2, FOLLOW_MOTION_TYPE = 3 };
struct ObjectGuid
{
    uint64 value = 0;
    explicit ObjectGuid(uint64 raw = 0) : value(raw) {}
    uint64 GetRawValue() const { return value; }
    explicit operator bool() const { return value != 0; }
    auto operator<=>(ObjectGuid const&) const = default;
    static ObjectGuid const Empty;
};
ObjectGuid const ObjectGuid::Empty;
struct Position
{
    float x = 0, y = 0, z = 0, orientation = 0;
    float GetPositionX() const { return x; }
    float GetPositionY() const { return y; }
    float GetPositionZ() const { return z; }
    float GetOrientation() const { return orientation; }
    void Relocate(float a, float b, float c) { x = a; y = b; z = c; }
    float GetExactDist(float a, float b, float c) const { return std::hypot(std::hypot(x - a, y - b), z - c); }
    float GetExactDist(Position const* other) const { return GetExactDist(other->x, other->y, other->z); }
};
struct Unit;
struct GameObject;
struct WorldObject : Position
{
    ObjectGuid guid;
    bool visible = true, world = true, sight = true;
    float radius = 0.5, height = 2, objectSize = 0.5;
    mutable float lastLOSEndpointZ = 0;
    std::function<bool(float)> prospectiveSight;
    virtual ~WorldObject() = default;
    virtual GameObject* ToGameObject() { return nullptr; }
    virtual bool IsUnit() const { return false; }
    virtual bool IsGameObject() const { return false; }
    bool sameMap = true, samePhase = true;
    bool IsInMap(WorldObject const* other) const { return world && other->world && sameMap && other->sameMap; }
    bool InSamePhase(WorldObject const* other) const { return samePhase && other->samePhase; }
    bool IsCorpse() const { return false; }
    bool IsInWorld() const { return world; }
    ObjectGuid GetGUID() const { return guid; }
    float GetCollisionRadius() const { return radius; }
    float GetObjectSize() const { return objectSize; }
    float GetCollisionHeight() const { return height; }
    bool IsWithinLOS(float, float, float suppliedZ) const
    {
        lastLOSEndpointZ = suppliedZ + GetCollisionHeight();
        return sight && (!prospectiveSight || prospectiveSight(lastLOSEndpointZ));
    }
};
struct Unit : WorldObject
{
    bool alive = true, moving = false, creature = true, hostile = false;
    bool IsUnit() const override { return true; }
    bool IsCreature() const { return creature; }
    bool IsAlive() const { return alive; }
    bool isMoving() const { return moving; }
};
struct Model { double minX = -1, minY = -1, minZ = -1, maxX = 1, maxY = 1, maxZ = 2; };
struct ModelStore
{
    Model model;
    Model const* LookupEntry(uint32 id) const { return id == 1 ? &model : nullptr; }
} sGameObjectDisplayInfoStore;
struct GameObject : WorldObject
{
    struct Info
    {
        uint32 displayId = 1;
        bool usableMounted = false;
        bool IsUsableMounted() const { return usableMounted; }
        struct Focus { uint32 focusId = 4, dist = 10; } spellFocus;
    } info;
    uint32 type = GAMEOBJECT_TYPE_GOOBER, script = 0, entry = 195200;
    float scale = 1, interactionDistance = INTERACTION_DISTANCE;
    bool spawned = true, selectable = true;
    GameObject* ToGameObject() override { return this; }
    bool IsGameObject() const override { return true; }
    float GetInteractionDistance() const { return interactionDistance; }
    bool IsWithinDistInMap(WorldObject const* other, float distance) const
    {
        return IsInMap(other) && InSamePhase(other)
            && IsInRange3d(other->x, other->y, other->z, distance + other->GetObjectSize());
    }
    uint32 GetGoType() const { return type; }
    bool isSpawned() const { return spawned; }
    bool HasGameObjectFlag(uint32) const { return !selectable; }
    Info const* GetGOInfo() const { return &info; }
    float GetObjectScale() const { return scale; }
    uint32 GetScriptId() const { return script; }
    uint32 GetEntry() const { return entry; }
    bool IsInRange3d(float a, float b, float c, float padding) const
    {
        // Mirror GameObject::IsInRange3d, including strict bounds and the zero-XY early return.
        auto const& m = sGameObjectDisplayInfoStore.model;
        float dx = a - x, dy = b - y, dz = c - z;
        float distance = std::hypot(dx, dy);
        if (distance == 0)
            return true;
        float localX = std::sin(orientation) * dx + std::cos(orientation) * dy;
        float localY = std::cos(orientation) * dx - std::sin(orientation) * dy;
        return localX < m.maxX * scale + padding && localX > m.minX * scale - padding
            && localY < m.maxY * scale + padding && localY > m.minY * scale - padding
            && dz < m.maxZ * scale + padding && dz > m.minZ * scale - padding;
    }
};
struct ObjectMgr
{
    std::array<std::string, 4> names{{"", "go_flames", "go_heat", "beneficial_fire"}};
    std::string const& GetScriptName(uint32 id) const { return names.at(id); }
} objectMgr;
auto sObjectMgr = &objectMgr;
std::vector<WorldObject*> scene;
struct Map
{
    GameObject* GetGameObject(ObjectGuid guid)
    {
        for (auto object : scene)
            if (object->guid == guid)
                return object->ToGameObject();
        return nullptr;
    }
} map;
namespace G3D
{
struct Vector3
{
    float x, y, z;
    Vector3 operator+(Vector3 const& other) const { return {x + other.x, y + other.y, z + other.z}; }
    Vector3 operator*(float value) const { return {x * value, y * value, z * value}; }
};
}
namespace Movement { using PointsArray = std::vector<G3D::Vector3>; }
struct Spline { bool finalized = false; uint32 id = 1;
    bool Finalized() const { return finalized; } uint32 GetId() const { return id; } };
struct Player;
struct Motion
{
    Player* owner = nullptr;
    int type = POINT_MOTION_TYPE;
    unsigned clears = 0, starts = 0;
    Movement::PointsArray executed;
    void Clear() { ++clears; }
    int GetCurrentMovementGeneratorType() const { return type; }
    void MoveSplinePath(Movement::PointsArray* points, int);
};
struct Player : Unit
{
    Player* m_mover = this;
    Spline spline;
    Spline* movespline = &spline;
    Motion motion;
    bool rooted = false, flight = false, teleporting = false, mounted = false, onMoverVehicle = false;
    bool IsBeingTeleported() const { return teleporting; }
    bool IsMounted() const { return mounted; }
    bool IsOnVehicle(Player*) const { return onMoverVehicle; }
    unsigned stops = 0;
    Player() { creature = false; guid = ObjectGuid(102); motion.owner = this; }
    uint32 GetMapId() const { return 530; }
    bool CanSeeOrDetect(WorldObject* other) const { return other->visible; }
    bool IsWithinDistInMap(WorldObject* other, float distance) const { return GetExactDist(other) <= distance; }
    bool IsWithinLOSInMap(WorldObject* other) const { return other->sight; }
    bool IsHostileTo(Unit* other) const { return other->hostile; }
    bool IsFriendlyTo(Unit* other) const { return !other->hostile; }
    bool HasUnitState(int) const { return rooted; }
    bool IsInFlight() const { return flight; }
    void* GetVehicle() const { return nullptr; }
    Map* GetMap() const { return &map; }
    Motion* GetMotionMaster() { return &motion; }
    void StopMoving() { ++stops; spline.finalized = true; }
};
void Motion::MoveSplinePath(Movement::PointsArray* points, int)
{
    executed = *points; ++starts; type = ESCORT_MOTION_TYPE;
    ++owner->spline.id; owner->spline.finalized = false;
}
struct PathGenerator
{
    Player* player;
    Movement::PointsArray points;
    static inline bool enabled = true;
    static inline float projectZ = 0;
    static inline std::function<Movement::PointsArray(Player*, float, float, float)> policy;
    explicit PathGenerator(Player* value) : player(value) {}
    bool CalculatePath(float x, float y, float z, bool)
    {
        if (!enabled)
            return false;
        points = policy ? policy(player, x, y, z) : Movement::PointsArray{
            {player->x, player->y, player->z}, {x, y, z + projectZ}};
        return true;
    }
    int GetPathType() const { return PATHFIND_NORMAL; }
    Movement::PointsArray const& GetPath() const { return points; }
};
namespace Acore
{
inline bool IsValidMapCoord(float x, float y, float z)
{
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z)
        && std::abs(x) < 17067 && std::abs(y) < 17067 && std::abs(z) < 17067;
}
template<typename Check> struct UnitListSearcher
{
    std::list<Unit*>& rows; Check check;
    UnitListSearcher(Player*, std::list<Unit*>& result, Check value) : rows(result), check(value) {}
    void Visit()
    {
        for (auto object : scene)
            if (object->IsUnit() && check(static_cast<Unit*>(object)))
                rows.push_back(static_cast<Unit*>(object));
    }
};
template<typename Check> struct GameObjectListSearcher
{
    std::list<GameObject*>& rows; Check check;
    GameObjectListSearcher(Player*, std::list<GameObject*>& result, Check value) : rows(result), check(value) {}
    void Visit()
    {
        for (auto object : scene)
            if (auto go = object->ToGameObject(); go && check(go))
                rows.push_back(go);
    }
};
}
namespace Cell { template<typename Searcher> void VisitObjects(Player*, Searcher& search, float) { search.Visit(); } }
namespace ObjectAccessor
{
WorldObject* GetWorldObject(Player&, ObjectGuid guid)
{
    for (auto object : scene)
        if (object->guid == guid)
            return object;
    return nullptr;
}
}
bool IsReleasedGhost(Player*) { return false; }
constexpr int CMSG_GAMEOBJ_USE = 7;
struct WorldPacket
{
    ObjectGuid guid;
    WorldPacket(int, int) {}
    WorldPacket& operator<<(ObjectGuid value) { guid = value; return *this; }
};
struct InteractionSession
{
    unsigned dispatched = 0;
    ObjectGuid used;
    std::function<void()> onUse;
    void HandleGameObjectUseOpcode(WorldPacket& packet)
    {
        ++dispatched; used = packet.guid;
        if (onUse)
            onUse();
    }
};
struct Actor
{
    std::shared_ptr<InteractionSession> session = std::make_shared<InteractionSession>();
    std::string motionId;
    bool motionAsGhost = false;
    ObjectGuid motionTarget;
    uint32 motionSplineId = 0;
    Json::object motionRequested, motionApproach;
    Position destination;
    std::chrono::steady_clock::time_point motionDeadline;
};
Json::object PositionOf(WorldObject const* object) { return {{"x", object->x}, {"y", object->y}, {"z", object->z}}; }

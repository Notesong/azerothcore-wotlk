#define BOOST_JSON_NO_LIB
#define BOOST_CONTAINER_NO_LIB
#include <boost/json/src.hpp>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace Json = boost::json;
using uint32 = std::uint32_t;
using uint64 = std::uint64_t;
constexpr uint32 GAMEOBJECT_TYPE_GENERIC = 5, GAMEOBJECT_TYPE_TRANSPORT = 11, GAMEOBJECT_TYPE_MO_TRANSPORT = 15;
constexpr uint32 MOVEMENTFLAG_ONTRANSPORT = 1;
struct ObjectGuid
{
    uint64 value = 0;
    explicit ObjectGuid(uint64 raw = 0) : value(raw) {}
    uint64 GetRawValue() const { return value; }
    explicit operator bool() const { return value != 0; }
    auto operator<=>(ObjectGuid const&) const = default;
};
struct Position
{
    float x = 0, y = 0, z = 0, o = 0;
    float GetPositionX() const { return x; }
    float GetPositionY() const { return y; }
    float GetPositionZ() const { return z; }
    float GetOrientation() const { return o; }
};
struct Map;
struct Transport;
struct MotionTransport;
struct StaticTransport;
struct WorldObject : Position
{
    ObjectGuid guid;
    uint32 entry = 0;
    Map* map = nullptr;
    bool world = true, visible = true, phase = true;
    virtual ~WorldObject() = default;
    bool IsInWorld() const { return world; }
    Map* GetMap() const { return map; }
    uint32 GetMapId() const { return 0; }
    ObjectGuid GetGUID() const { return guid; }
    uint32 GetEntry() const { return entry; }
    std::string name;
    std::string const& GetName() const { return name; }
};
struct Model { char const* filename = nullptr; };
struct DisplayStore
{
    std::map<uint32, Model> rows;
    Model const* LookupEntry(uint32 id) const
    {
        auto found = rows.find(id);
        return found == rows.end() ? nullptr : &found->second;
    }
} sGameObjectDisplayInfoStore;
struct GameObject : WorldObject
{
    struct Info { uint32 displayId = 0; } info;
    uint32 type = GAMEOBJECT_TYPE_GENERIC;
    uint32 GetGoType() const { return type; }
    Info const* GetGOInfo() const { return &info; }
};
struct Transport : GameObject
{
    std::set<WorldObject*> passengers;
    uint32 progress = 0;
    auto const& GetPassengers() const { return passengers; }
    uint32 GetPathProgress() const { return progress; }
    virtual MotionTransport const* ToMotionTransport() const { return nullptr; }
    virtual StaticTransport const* ToStaticTransport() const { return nullptr; }
};
struct MotionTransport : Transport
{
    uint32 period = 300000;
    std::set<WorldObject*> staticPassengers;
    auto const& GetStaticPassengers() const { return staticPassengers; }
    MotionTransport() { type = GAMEOBJECT_TYPE_MO_TRANSPORT; }
    MotionTransport const* ToMotionTransport() const override { return this; }
    uint32 GetPeriod() const { return period; }
};
struct StaticTransport : Transport
{
    uint32 period = 12000;
    StaticTransport() { type = GAMEOBJECT_TYPE_TRANSPORT; }
    StaticTransport const* ToStaticTransport() const override { return this; }
    uint32 GetPeriod() const { return period; }
};
struct Unit : WorldObject
{
    Transport* transport = nullptr;
    bool flag = false, vehicle = false;
    struct MovementInfo
    {
        struct Attachment { ObjectGuid guid; Position pos; } transport;
    } m_movementInfo;
    Transport* GetTransport() const { return transport; }
    bool HasUnitMovementFlag(uint32) const { return flag; }
    ObjectGuid GetTransGUID() const
    {
        return vehicle ? ObjectGuid(999) : transport ? transport->GetGUID() : ObjectGuid();
    }
    void* GetVehicle() const { return vehicle ? reinterpret_cast<void*>(1) : nullptr; }
    float GetTransOffsetX() const { return m_movementInfo.transport.pos.x; }
    float GetTransOffsetY() const { return m_movementInfo.transport.pos.y; }
    float GetTransOffsetZ() const { return m_movementInfo.transport.pos.z; }
    float GetTransOffsetO() const { return m_movementInfo.transport.pos.o; }
};
struct Map
{
    std::set<Transport*> transports;
    auto const& GetAllTransports() const { return transports; }
};
struct Player : Unit
{
    float GetDistance(WorldObject const* other) const
    {
        return std::hypot(std::hypot(x - other->x, y - other->y), z - other->z);
    }
    bool IsWithinDistInMap(WorldObject const* other, float radius) const
    {
        return other->map == map && other->phase && GetDistance(other) < radius;
    }
    bool CanSeeOrDetect(WorldObject const* other) const { return other->visible && other->phase; }
};

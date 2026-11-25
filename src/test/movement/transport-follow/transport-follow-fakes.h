#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <functional>
#include <memory>
#include <limits>
#include <map>
#include <tuple>
#include <optional>
#include <set>
#include <vector>
using uint32 = std::uint32_t;
constexpr double M_PI = 3.14159265358979323846;
template <class T> using Optional = std::optional<T>;
struct ObjectGuid
{
    uint32 value = 0;
    static ObjectGuid const Empty;
    void Clear()
    {
        value = 0;
    }
    explicit operator bool() const
    {
        return value != 0;
    }
    friend bool operator==(ObjectGuid const &, ObjectGuid const &) = default;
};
ObjectGuid const ObjectGuid::Empty{};
struct Position
{
    float x = 0, y = 0, z = 0, o = 0;
    Position() = default;
    Position(float a, float b, float c, float d = 0) : x(a), y(b), z(c), o(d)
    {
    }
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
        return o;
    }
    float GetExactDistSq(Position const *p) const
    {
        return (x - p->x) * (x - p->x) + (y - p->y) * (y - p->y) + (z - p->z) * (z - p->z);
    }
};
namespace G3D
{
    struct Vector3
    {
        float x = 0, y = 0, z = 0;
        Vector3() = default;
        Vector3(float a, float b, float c) : x(a), y(b), z(c)
        {
        }
        float length() const
        {
            return std::sqrt(x * x + y * y + z * z);
        }
        Vector3 operator+(Vector3 const &b) const
        {
            return {x + b.x, y + b.y, z + b.z};
        }
        Vector3 operator-(Vector3 const &b) const
        {
            return {x - b.x, y - b.y, z - b.z};
        }
        Vector3 operator*(float b) const
        {
            return {x * b, y * b, z * b};
        }
        Vector3 operator/(float b) const
        {
            return {x / b, y / b, z / b};
        }
        Vector3 &operator*=(float b)
        {
            x *= b;
            y *= b;
            z *= b;
            return *this;
        }
    };
    struct Ray
    {
        Vector3 from, dir;
        Ray(Vector3 a, Vector3 b) : from(a), dir(b)
        {
        }
    };
} // namespace G3D
namespace VMAP
{
    enum class ModelIgnoreFlags
    {
        Nothing
    };
}
namespace Movement
{
    using PointsArray = std::vector<G3D::Vector3>;
}
constexpr uint32 MOVEMENTFLAG_ONTRANSPORT = 1;
constexpr uint32 UNIT_STATE_FOLLOW_MOVE = 1;
constexpr uint32 UNIT_STATE_NOT_MOVE = 2;
struct MovementInfo
{
    struct
    {
        ObjectGuid guid;
        Position pos;
    } transport;
};
struct FakeSpline
{
    bool done = true;
    bool Finalized() const
    {
        return done;
    }
};
constexpr uint32 LINEOFSIGHT_ALL_CHECKS = 7;
struct Player;
struct FakePlayerReference
{
    Player* source = nullptr;
    Player* GetSource() const
    {
        return source;
    }
};
struct FakeMap
{
    std::vector<FakePlayerReference> players;
    mutable uint32 playerLookups = 0;
    auto const& GetPlayers() const
    {
        ++playerLookups;
        return players;
    }
    bool ground = false, door = false, headBlock = false;
    float edgeX = 0, floor = 0;
    float bodyWallX = std::numeric_limits<float>::infinity();
    mutable uint32 bodyWallHits = 0;
    std::function<float(float, float, float)> staticHeight;
    mutable uint32 staticHeightQueries = 0;
    float GetHeight(float x, float y, float z, bool, float) const
    {
        ++staticHeightQueries;
        return staticHeight ? staticHeight(x, y, z) : ground && x <= edgeX ? floor : -10000.f;
    }
    float GetHeight(uint32, float x, float y, float z, bool vmap, float range) const
    {
        return GetHeight(x, y, z, vmap, range);
    }
    bool isInLineOfSight(float fromX, float, float fromZ, float toX, float, float toZ, uint32, uint32,
                         VMAP::ModelIgnoreFlags) const
    {
        if (std::min(fromX, toX) < bodyWallX && std::max(fromX, toX) > bodyWallX)
        {
            ++bodyWallHits;
            return false;
        }
        return !door && (!headBlock || (fromZ < floor + 1.8f && toZ < floor + 1.8f));
    }
    bool isInLineOfSight(float, float, float, float, float, float, uint32, VMAP::ModelIgnoreFlags) const
    {
        return !door;
    }
    FakeMap const &GetDynamicMapTree() const
    {
        return *this;
    }
};
struct Transport;
struct Creature;
struct Player;
struct Unit
{
    virtual ~Unit() = default;
    inline static uint32 nextGuid = 100;
    ObjectGuid guid{nextGuid++};
    ObjectGuid GetGUID() const
    {
        return guid;
    }
    uint32 GetMapId() const
    {
        return map;
    }
    MovementInfo m_movementInfo;
    Transport *transport = nullptr;
    Unit *vehicleBase = nullptr;
    bool vehicle = false, flag = false, world = true, walking = false, guardian = false, alive = true;
    bool visible = true;
    uint32 phase = 1, map = 0, state = 0;
    float radius = .5f, height = 2, reach = 0, hover = 0;
    Position worldPosition;
    FakeMap worldMap;
    FakeSpline spline;
    FakeSpline *movespline = &spline;
    unsigned launches = 0, stops = 0, disables = 0, informs = 0;
    bool transformed = false;
    float facing = 0;
    Movement::PointsArray launched;
    Transport *GetTransport() const
    {
        return transport;
    }
    FakeMap const *GetMap() const
    {
        return &worldMap;
    }
    float GetPositionX() const;
    float GetPositionY() const;
    float GetPositionZ() const;
    float GetOrientation() const;
    Unit *GetVehicleBase() const
    {
        return vehicleBase;
    }
    bool GetVehicle() const
    {
        return vehicle;
    }
    bool HasUnitMovementFlag(uint32) const
    {
        return flag;
    }
    bool IsInWorld() const
    {
        return world;
    }
    bool IsAlive() const
    {
        return alive;
    }
    bool CanSeeOrDetect(Unit const* other) const
    {
        return other->visible;
    }
    bool IsInMap(Unit const *u) const
    {
        return map == u->map;
    }
    bool IsInMap(Transport const *t) const;
    bool InSamePhase(Unit const *u) const
    {
        return bool(phase & u->phase);
    }
    bool InSamePhase(Transport const *t) const;
    bool HasUnitState(uint32 s) const
    {
        return (state & s) != 0;
    }
    void AddUnitState(uint32 s)
    {
        state |= s;
    }
    void ClearUnitState(uint32 s)
    {
        state &= ~s;
    }
    virtual Player const *ToPlayer() const
    {
        return nullptr;
    }
    virtual Creature *ToCreature()
    {
        return nullptr;
    }
    float GetTransOffsetX() const
    {
        return m_movementInfo.transport.pos.x;
    }
    float GetTransOffsetY() const
    {
        return m_movementInfo.transport.pos.y;
    }
    float GetTransOffsetZ() const
    {
        return m_movementInfo.transport.pos.z;
    }
    float GetHoverHeight() const
    {
        return hover;
    }
    float GetCollisionRadius() const
    {
        return radius;
    }
    float GetCollisionHeight() const
    {
        return height;
    }
    float GetCombatReach() const
    {
        return reach;
    }
    uint32 GetPhaseMask() const
    {
        return phase;
    }
    bool IsWalking() const
    {
        return walking;
    }
    bool IsGuardian() const
    {
        return guardian;
    }
    void DisableSpline()
    {
        ++disables;
        spline.done = true;
    }
    void StopMovingOnCurrentPos()
    {
        ++stops;
        DisableSpline();
    }
};
struct Player : Unit
{
    bool teleport = false, farTeleport = false;
    Player const *ToPlayer() const override
    {
        return this;
    }
    bool IsBeingTeleported() const
    {
        return teleport || farTeleport;
    }
    bool IsBeingTeleportedFar() const
    {
        return farTeleport;
    }
};
struct Creature : Unit
{
    bool casting = false;
    Creature *ToCreature() override
    {
        return this;
    }
    bool IsMovementPreventedByCasting() const
    {
        return casting;
    }
};
struct GameObjectModel
{
    Transport *carrier = nullptr;
    bool enabled = true, hole = false, wall = false;
    float halfWidth = 8, minX = -8, floor = 0;
    float wallX = 1.125f, wallMinY = -4, wallMaxY = 4;
    float narrowUntilX = -100, narrowHalfWidth = 0.2f;
    bool supportNotch = false, laterNotch = false;
    mutable unsigned rayCalls = 0;
    std::function<bool(G3D::Ray const&, float&)> meshQuery;
    bool isEnabled() const
    {
        return enabled;
    }
    bool intersectRay(G3D::Ray const &, float &, bool, uint32, VMAP::ModelIgnoreFlags) const;
};
struct MotionTransport;
struct Transport
{
    ObjectGuid guid{10};
    std::set<Unit *> passengers;
    bool world = true;
    uint32 phase = 1, map = 0;
    float x = 100, y = 200, z = 50, o = 0;
    GameObjectModel model;
    GameObjectModel *m_model = &model;
    Transport()
    {
        model.carrier = this;
    }
    virtual ~Transport() = default;
    virtual MotionTransport const *ToMotionTransport() const
    {
        return nullptr;
    }
    auto const &GetPassengers() const
    {
        return passengers;
    }
    ObjectGuid GetGUID() const
    {
        return guid;
    }
    bool IsInWorld() const
    {
        return world;
    }
    void CalculatePassengerPosition(float &a, float &b, float &c) const
    {
        float q = a;
        a = x + q * std::cos(o) - b * std::sin(o);
        b = y + q * std::sin(o) + b * std::cos(o);
        c += z;
    }
    void CalculatePassengerOffset(float &a, float &b, float &c) const
    {
        a -= x;
        b -= y;
        float q = a;
        a = q * std::cos(o) + b * std::sin(o);
        b = -q * std::sin(o) + b * std::cos(o);
        c -= z;
    }
};
struct MotionTransport : Transport
{
    std::set<Unit *> crew;
    MotionTransport const *ToMotionTransport() const override
    {
        return this;
    }
    auto const &GetStaticPassengers() const
    {
        return crew;
    }
};
float Unit::GetPositionX() const
{
    float a = GetTransOffsetX(), b = GetTransOffsetY(), c = GetTransOffsetZ();
    if (transport)
    {
        transport->CalculatePassengerPosition(a, b, c);
        return a;
    }
    return worldPosition.x;
}
float Unit::GetPositionY() const
{
    float a = GetTransOffsetX(), b = GetTransOffsetY(), c = GetTransOffsetZ();
    if (transport)
    {
        transport->CalculatePassengerPosition(a, b, c);
        return b;
    }
    return worldPosition.y;
}
float Unit::GetPositionZ() const
{
    return transport ? GetTransOffsetZ() + transport->z : worldPosition.z;
}
float Unit::GetOrientation() const
{
    return transport ? m_movementInfo.transport.pos.o + transport->o : worldPosition.o;
}
bool Unit::IsInMap(Transport const *t) const
{
    return map == t->map;
}
bool Unit::InSamePhase(Transport const *t) const
{
    return bool(phase & t->phase);
}
bool GameObjectModel::intersectRay(G3D::Ray const &ray, float &length, bool, uint32 phase, VMAP::ModelIgnoreFlags) const
{
    ++rayCalls;
    if (!enabled || !(phase & carrier->phase))
        return false;
    G3D::Vector3 a = ray.from, b = ray.from + ray.dir * length;
    carrier->CalculatePassengerOffset(a.x, a.y, a.z);
    carrier->CalculatePassengerOffset(b.x, b.y, b.z);
    if (meshQuery)
        return meshQuery(G3D::Ray(a, (b - a) / length), length);
    if (std::fabs(ray.dir.z + 1.f) < .001f)
    {
        if ((a.x < narrowUntilX && std::fabs(a.y) > narrowHalfWidth)
            || (supportNotch && a.x > .5f && a.x < 1.0f && a.y > .2f)
            || (laterNotch && a.x > 1.5f && a.y > .2f))
            return false;
        if (a.x < minX || a.x > halfWidth || std::fabs(a.y) > halfWidth ||
            (hole && a.x > 1.f && a.x < 3.f && std::fabs(a.y) < 2.f))
            return false;
        float hit = a.z - floor;
        if (hit < 0 || hit > length)
            return false;
        length = hit;
        return true;
    }
    if (wall && std::fabs(b.x - a.x) > 0.001f)
    {
        float fraction = (wallX - a.x) / (b.x - a.x);
        float hitY = a.y + (b.y - a.y) * fraction;
        if (fraction > 0 && fraction < 1 && hitY >= wallMinY && hitY <= wallMaxY)
        {
            length *= fraction;
            return true;
        }
    }
    return false;
}
struct TimeTrackerSmall
{
    std::int64_t expiry = 0;
    explicit TimeTrackerSmall(uint32 v = 0) : expiry(v)
    {
    }
    void Reset(uint32 v)
    {
        expiry = v;
    }
    void Update(uint32 v)
    {
        expiry -= v;
    }
    bool Passed() const
    {
        return expiry <= 0;
    }
};
struct PathGenerator
{
};
struct ChaseAngle
{
    float RelativeAngle = 0;
};
namespace Movement
{
    struct MoveSplineInit
    {
        Unit *u;
        bool transform = true;
        PointsArray path;
        explicit MoveSplineInit(Unit *a) : u(a)
        {
        }
        void DisableTransportPathTransformations()
        {
            transform = false;
        }
        void MovebyPath(PointsArray const &p)
        {
            path = p;
            u->transformed = transform;
        }
        void SetFacing(float f)
        {
            u->facing = f;
        }
        void SetWalk(bool)
        {
        }
        void SetVelocity(float)
        {
        }
        void Launch()
        {
            ++u->launches;
            u->launched = path;
            u->spline.done = false;
        }
    };
} // namespace Movement
static Optional<float> GetVelocity(Unit *, Unit *, G3D::Vector3 const &, bool)
{
    return {};
}
template <class T> struct FollowMovementGenerator
{
    std::unique_ptr<PathGenerator> i_path;
    Optional<Position> _lastTargetPosition, _lastPredictedPosition, _lastTransportTargetPosition, _transportDestination;
    ObjectGuid _transportFrame;
    ObjectGuid _transportFollowTarget;
    ObjectGuid _transportFollowCarrier;
    uint32 _transportFollowMapId = 0;
    uint32 _transportFollowWaitMs = 0;
    TimeTrackerSmall _transportFollowLookupTimer;
    bool _transportFollowPending = false;
    TimeTrackerSmall _transportRecheckTimer;
    TimeTrackerSmall _transportTransitionTimer;
    bool _transportFollowActive = false;
    bool _transportTransitionActive = false;
    float _range = 1;
    ChaseAngle _angle;
    bool _inheritWalkState = true, _inheritSpeed = true;
    Unit *followTarget = nullptr;
    Unit *GetTarget() const
    {
        return followTarget;
    }
    void SetTarget(Unit* target)
    {
        followTarget = target;
    }
    ObjectGuid GetFollowTargetGuid() const
    {
        return GetTarget() ? GetTarget()->GetGUID() :
            _transportFollowPending ? _transportFollowTarget : ObjectGuid::Empty;
    }
    bool IsWaitingForTransportTransfer() const
    {
        return _transportFollowPending;
    }
    void ClearTransportFollowTarget();
    bool ResumeTransportFollowTarget(T*, uint32);
    bool DoUpdate(T *, uint32);
    bool UpdateTransportFollow(T *, Unit *, uint32);
    void MovementInform(T *u)
    {
        ++u->informs;
    }
};

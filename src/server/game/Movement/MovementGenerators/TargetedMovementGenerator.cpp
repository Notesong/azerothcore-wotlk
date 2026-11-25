/*
 * This file is part of the AzerothCore Project. See AUTHORS file for Copyright information
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
 * more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program. If not, see <http://www.gnu.org/licenses/>.
 */

#include "TargetedMovementGenerator.h"
#include "Creature.h"
#include "CreatureAI.h"
#include "GameObjectModel.h"
#include "Map.h"
#include <G3D/Ray.h>
#include <array>
#include <limits>
#include <map>
#include <tuple>
#include "MoveSplineInit.h"
#include "Pet.h"
#include "Player.h"
#include "Spell.h"
#include "Transport.h"

static bool IsMutualChase(Unit* owner, Unit* target)
{
    if (target->GetMotionMaster()->GetCurrentMovementGeneratorType() != CHASE_MOTION_TYPE)
        return false;

    return target->GetVictim() == owner;
}

inline float GetChaseRange(Unit const* owner, Unit const* target)
{
    float hitboxSum = owner->GetCombatReach() + target->GetCombatReach();

    float hoverDelta = owner->GetHoverHeight() - target->GetHoverHeight();
    if (hoverDelta != 0.0f)
        return std::sqrt(std::max(hitboxSum * hitboxSum - hoverDelta * hoverDelta, 0.0f));

    return hitboxSum;
}

template<class T>
bool ChaseMovementGenerator<T>::PositionOkay(T* owner, Unit* target, Optional<float> maxDistance, Optional<ChaseAngle> angle)
{
    float const distSq = owner->GetExactDistSq(target);

    // Distance between owner(chaser) and target is greater than the allowed distance.
    if (maxDistance && distSq > G3D::square(*maxDistance))
        return false;

    // owner's relative angle to its target is not within boundaries
    if (angle && !angle->IsAngleOkay(target->GetRelativeAngle(owner)))
        return false;

    // owner cannot see its target
    if (!owner->IsWithinLOSInMap(target))
        return false;
    return true;
}

template<class T>
void ChaseMovementGenerator<T>::SetOffsetAndAngle(std::optional<ChaseRange> dist, std::optional<ChaseAngle> angle)
{
    _range = dist;
    _angle = angle;
    _fallbackPositioning = false;
    _lastTargetPosition.reset();
}

template<class T>
void ChaseMovementGenerator<T>::SetNewTarget(Unit* target)
{
    SetTarget(target);
    _fallbackPositioning = false;
    _lastTargetPosition.reset();
}

template<class T>
void ChaseMovementGenerator<T>::DistanceYourself(T* owner, float distance)
{
    // make a new path if we have to...
    if (!i_path)
        i_path = std::make_unique<PathGenerator>(owner);

    float x, y, z;
    GetTarget()->GetNearPoint(owner, x, y, z, owner->GetBoundaryRadius(), distance, GetTarget()->GetAngle(owner));
    if (DispatchSplineToPosition(owner, x, y, z, false, false, 0.f, false, false))
    {
        m_currentMode = CHASE_MODE_DISTANCING;
        if constexpr (!std::is_same_v<T, Player>)
        {
            owner->AI()->DistancingStarted();
        }
    }
}

template<class T>
bool ChaseMovementGenerator<T>::DispatchSplineToPosition(T* owner, float x, float y, float z, bool walk, bool cutPath, float maxTarget, bool forceDest, bool target)
{
    Creature* cOwner = owner->ToCreature();
    G3D::Vector3 const targetPos = GetTarget()->GetPosition();

    if (owner->IsHovering())
        owner->UpdateAllowedPositionZ(x, y, z);

    auto isPathUsable = [&]()
    {
        uint32 pathType = i_path->GetPathType();
        if (pathType & PATHFIND_NOPATH)
            return false;

        // For pets, treat incomplete paths as failures to avoid clipping through geometry
        // Players and Player-controlled units have more erratic movement, skip failure
        if (cOwner && (cOwner->IsPet() || cOwner->IsControlledByPlayer())
            && !GetTarget()->IsCharmedOwnedByPlayerOrPlayer())
            if (pathType & PATHFIND_INCOMPLETE)
                return false;

        return true;
    };

    bool pathFailed = !i_path->CalculatePath(x, y, z, forceDest) || !isPathUsable();
    bool usedFallback = false;

    // Targets with an oversized combat reach can stand entirely over unwalkable space
    // (e.g. Kologarn) so pathing to their center or to an angled near point (pets chase
    // to behind the target, which may hang over the void) fails even though the melee
    // ring covers the navmesh. Retry against the nearest point on the ring, ignoring the
    // chase angle, via GetNearPoint2D: GetNearPoint's LoS repositioning must be avoided
    // here, it can rotate the point to the far side of the target.
    if (pathFailed && (!_range || _range->MaxRange <= CONTACT_DISTANCE)
        && !GetTarget()->IsCharmedOwnedByPlayerOrPlayer() && GetTarget()->GetCombatReach() > NOMINAL_MELEE_RANGE)
    {
        GetTarget()->GetNearPoint2D(owner, x, y, 0.0f, GetTarget()->GetAngle(owner));
        z = targetPos.z;
        owner->UpdateAllowedPositionZ(x, y, z);
        if (std::abs(z - targetPos.z) < maxTarget)
        {
            pathFailed = !i_path->CalculatePath(x, y, z, forceDest) || !isPathUsable();
            // the destination already lies on the melee ring, nothing to cut
            cutPath = false;

            if (!pathFailed)
                usedFallback = true;
        }

        if (pathFailed)
        {
            // If the nearest point on the melee ring is also unpathable (e.g. Brain of Yogg-Saron
            // where the 30yd combat reach extends beyond the room's walls into geometry, but the
            // floor directly underneath the target is walkable), fall back to pathing directly
            // toward the target's ground position and cut the path once within combat range.
            float groundZ = targetPos.z;
            owner->UpdateAllowedPositionZ(targetPos.x, targetPos.y, groundZ);
            if (std::abs(groundZ - targetPos.z) < maxTarget)
            {
                x = targetPos.x;
                y = targetPos.y;
                z = groundZ;
                pathFailed = !i_path->CalculatePath(x, y, z, forceDest) || !isPathUsable();
                cutPath = true;
                if (!pathFailed)
                    usedFallback = true;
            }
        }
    }

    if (pathFailed)
    {
        _fallbackPositioning = false;
        if (cOwner)
        {
            cOwner->SetCannotReachTarget(GetTarget()->GetGUID());

            if (cOwner->IsPet() || cOwner->IsControlledByPlayer())
                cOwner->AttackStop();
        }

        owner->StopMoving();
        return false;
    }

    _fallbackPositioning = usedFallback;

    if (cutPath)
        i_path->ShortenPathUntilDist(targetPos, maxTarget);

    if (cOwner)
    {
        cOwner->SetCannotReachTarget();
    }

    owner->AddUnitState(UNIT_STATE_CHASE_MOVE);
    i_recalculateTravel = true;

    Movement::MoveSplineInit init(owner);
    init.MovebyPath(i_path->GetPath());
    if (target)
        init.SetFacing(GetTarget());
    init.SetWalk(walk);
    init.Launch();

    return true;
}

template<class T>
bool ChaseMovementGenerator<T>::DoUpdate(T* owner, uint32 time_diff)
{
    if (!GetTarget() || !GetTarget()->IsInWorld() || !owner->IsInMap(GetTarget()))
        return false;

    if (!owner || !owner->IsAlive())
        return false;

    if (owner->HasUnitState(UNIT_STATE_NO_COMBAT_MOVEMENT)) // script paused combat movement
    {
        owner->StopMoving();
        _lastTargetPosition.reset();
        return true;
    }

    Creature* cOwner = owner->ToCreature();
    bool isStoppedBecauseOfCasting = cOwner && cOwner->IsMovementPreventedByCasting();

    // the owner might be unable to move (rooted or casting), or we have lost the target, pause movement
    if (owner->HasUnitState(UNIT_STATE_NOT_MOVE) || HasLostTarget(owner) || isStoppedBecauseOfCasting)
    {
        // Every time a caster mob stops to cast a spell, the leash timer ticks down. Once the timer expires, the mob evades and walks home.
        owner->StopMoving();
        _lastTargetPosition.reset();

        if (cOwner)
            cOwner->SetCannotReachTarget();

        return true;
    }

    bool forceDest =
        //(cOwner && (cOwner->isWorldBoss() || cOwner->IsDungeonBoss())) || // force for all bosses, even not in instances
        (GetTarget()->IsPlayer() && GetTarget()->ToPlayer()->IsGameMaster()) || // for .npc follow
        (owner->CanFly())
        ; // closes "bool forceDest", that way it is more appropriate, so we can comment out crap whenever we need to

    Unit* target = GetTarget();

    bool mutualChase = IsMutualChase(owner, target);
    bool const mutualTarget = target->GetVictim() == owner;
    float const chaseRange = GetChaseRange(owner, target);
    float const meleeRange = owner->GetMeleeRange(target);
    float const minTarget = (_range ? _range->MinTolerance : 0.0f) + chaseRange;
    float const maxRange = _range ? _range->MaxRange + chaseRange : meleeRange; // melee range already includes hitboxes
    float const maxTarget = _range ? _range->MaxTolerance + chaseRange : CONTACT_DISTANCE + chaseRange;

    Optional<ChaseAngle> angle = (mutualChase || _fallbackPositioning) ? Optional<ChaseAngle>() : _angle;

    // Prevent almost infinite spinning of mutual targets.
    if (angle && !mutualChase && _mutualChase && mutualTarget && chaseRange < meleeRange)
    {
        angle = Optional<ChaseAngle>();
        mutualChase = true;
    }

    // Prevent almost infinite spinning for pets with mutualTarget
    // _mutualChase is false for previous check
    if (angle && !mutualChase && !_mutualChase && mutualTarget && chaseRange < meleeRange && cOwner && cOwner->IsPet())
    {
        angle = Optional<ChaseAngle>();
        mutualChase = true;
    }

    // periodically check if we're already in the expected range...
    i_recheckDistance.Update(time_diff);
    if (i_recheckDistance.Passed())
    {
        i_recheckDistance.Reset(400); // Sniffed value

        if (m_currentMode != CHASE_MODE_DISTANCING)
        {
            if (i_recalculateTravel && PositionOkay(owner, target, _movingTowards ? maxTarget : Optional<float>(), angle))
            {
                if ((owner->HasUnitState(UNIT_STATE_CHASE_MOVE) && !target->isMoving() && !mutualChase) || _range)
                {
                    i_recalculateTravel = false;
                    i_path = nullptr;
                    if (cOwner)
                        cOwner->SetCannotReachTarget();
                    owner->StopMoving();
                    owner->SetInFront(target);
                    MovementInform(owner);
                    return true;
                }
            }
        }
    }

    // if we're done moving, we want to clean up
    if (owner->HasUnitState(UNIT_STATE_CHASE_MOVE) && owner->movespline->Finalized())
    {
        i_recalculateTravel = false;
        i_path = nullptr;
        owner->ClearUnitState(UNIT_STATE_CHASE_MOVE);
        owner->SetInFront(target);

        if (cOwner)
            cOwner->SetCannotReachTarget();

        MovementInform(owner);
    }

    if (cOwner)
    {
        if (i_recalculateTravel)
            i_leashExtensionTimer.Reset(cOwner->GetAttackTime(BASE_ATTACK));
    }

    if (m_currentMode == CHASE_MODE_DISTANCING)
        return true;

    // if the target moved, we have to consider whether to adjust
    if (!_lastTargetPosition || target->GetPosition() != _lastTargetPosition.value() || mutualChase != _mutualChase || !owner->IsWithinLOSInMap(target))
    {
        _lastTargetPosition = target->GetPosition();
        _mutualChase = mutualChase;
        _fallbackPositioning = false;
        angle = mutualChase ? Optional<ChaseAngle>() : _angle;
        if (owner->HasUnitState(UNIT_STATE_CHASE_MOVE) || !PositionOkay(owner, target, maxTarget, angle))
        {
            // can we get to the target?
            if (cOwner && !target->isInAccessiblePlaceFor(cOwner))
            {
                cOwner->SetCannotReachTarget(target->GetGUID());
                cOwner->StopMoving();
                i_path = nullptr;
                return true;
            }

            // figure out which way we want to move
            float x, y, z;
            target->GetPosition(x, y, z);
            bool withinRange = owner->IsInDist(target, maxRange);
            bool withinLOS = owner->IsWithinLOS(x, y, z);
            bool moveToward = !(withinRange && withinLOS);

            // make a new path if we have to...
            if (!i_path || moveToward != _movingTowards)
                i_path = std::make_unique<PathGenerator>(owner);
            else
                i_path->Clear();

            // Predict chase destination to keep up with chase target
            float additionalRange = 0;
            bool predictDestination = !mutualChase && target->isMoving();
            if (predictDestination)
            {
                UnitMoveType moveType = MOVE_RUN;
                if (target->CanFly())
                    moveType = target->HasUnitMovementFlag(MOVEMENTFLAG_BACKWARD) ? MOVE_FLIGHT_BACK : MOVE_FLIGHT;
                else
                {
                    if (target->IsWalking())
                        moveType = MOVE_WALK;
                    else
                        moveType = target->HasUnitMovementFlag(MOVEMENTFLAG_BACKWARD) ? MOVE_RUN_BACK : MOVE_RUN;
                }
                float speed = target->GetSpeed(moveType) * 0.5f;
                additionalRange = owner->GetExactDistSq(target) < G3D::square(speed) ? 0 : speed;
            }

            bool shortenPath;

            // if we want to move toward the target and there's no fixed angle...
            if (moveToward && !angle)
            {
                // ...we'll pathfind to the center, then shorten the path
                shortenPath = true;
            }
            else
            {
                // otherwise, we fall back to nearpoint finding
                target->GetNearPoint(owner, x, y, z, (moveToward ? maxTarget : minTarget) - chaseRange - additionalRange, 0, angle ? target->ToAbsoluteAngle(angle->RelativeAngle) : target->GetAngle(owner));
                shortenPath = false;
            }

            bool walk = false;
            if (cOwner && !cOwner->IsPet())
            {
                switch (cOwner->GetMovementTemplate().GetChase())
                {
                    case CreatureChaseMovementType::CanWalk:
                        walk = owner->IsWalking();
                        break;
                    case CreatureChaseMovementType::AlwaysWalk:
                        walk = true;
                        break;
                    default:
                        break;
                }
            }

            DispatchSplineToPosition(owner, x, y, z, walk, shortenPath, maxTarget, forceDest, true);
        }
    }

    return true;
}

//-----------------------------------------------//
template<>
void ChaseMovementGenerator<Player>::DoInitialize(Player* owner)
{
    i_path = nullptr;
    _lastTargetPosition.reset();
    _fallbackPositioning = false;
    owner->StopMoving();
    owner->AddUnitState(UNIT_STATE_CHASE);
}

template<>
void ChaseMovementGenerator<Creature>::DoInitialize(Creature* owner)
{
    i_path = nullptr;
    _lastTargetPosition.reset();
    _fallbackPositioning = false;
    i_recheckDistance.Reset(0);
    i_leashExtensionTimer.Reset(owner->GetAttackTime(BASE_ATTACK));
    owner->AddUnitState(UNIT_STATE_CHASE);
}

template<class T>
void ChaseMovementGenerator<T>::DoFinalize(T* owner)
{
    owner->ClearUnitState(UNIT_STATE_CHASE | UNIT_STATE_CHASE_MOVE);
    if (Creature* cOwner = owner->ToCreature())
    {
        cOwner->SetCannotReachTarget();
    }
}

template<class T>
void ChaseMovementGenerator<T>::DoReset(T* owner)
{
    DoInitialize(owner);
}

template<class T>
void ChaseMovementGenerator<T>::MovementInform(T* owner)
{
    if (!owner->IsCreature())
        return;

    switch (m_currentMode)
    {
        default:
        {
            // Pass back the GUIDLow of the target. If it is pet's owner then PetAI will handle
            if (CreatureAI* AI = owner->ToCreature()->AI())
                AI->MovementInform(CHASE_MOTION_TYPE, GetTarget()->GetGUID().GetCounter());
            break;
        }
        case CHASE_MODE_DISTANCING:
        {
            if (CreatureAI* AI = owner->ToCreature()->AI())
                AI->DistancingEnded();
            break;
        }
    }

    m_currentMode = CHASE_MODE_NORMAL;
}

//-----------------------------------------------//

// Sniffed: a pet catching up to its owner tops out at 2.6x the owner's current run speed.
constexpr float FOLLOW_CATCHUP_MAX_MULTIPLIER = 2.6f;

static float GetTargetSpeedInMotion(Unit* target)
{
    if (!target->movespline->Finalized())
        return target->movespline->Velocity();

    return target->GetSpeed(target->m_movementInfo.GetSpeedType());
}

static Optional<float> GetVelocity(Unit* owner, Unit* target, G3D::Vector3 const& dest, bool playerPet)
{
    Optional<float> speed = {};
    if (owner->IsInCombat() || owner->IsVehicle() || owner->HasUnitFlag(UNIT_FLAG_POSSESSED))
        return speed;

    // Guardians without a pet bar (Mirror Image, Shaman Elementals, ...) keep their own run speed.
    if (owner->IsGuardian() && !owner->IsControllableGuardian())
        return speed;

    bool isPetLike = owner->IsPet() || owner->IsGuardian() || owner->GetGUID() == target->GetCritterGUID() || owner->GetCharmerOrOwnerGUID() == target->GetGUID();

    // For pets/guardians/critters or creature-to-creature follow: sync with target's speed
    if (isPetLike || (owner->IsCreature() && target->IsCreature()))
    {
        speed = GetTargetSpeedInMotion(target);

        if (playerPet)
        {
            float distance = owner->GetDistance2d(dest.x, dest.y) - target->GetObjectSize() - (*speed / 2.f);
            if (distance > 0.f)
            {
                float const multiplier = std::min(1.f + (distance / 10.f), FOLLOW_CATCHUP_MAX_MULTIPLIER);
                *speed *= multiplier;
            }
        }
    }

    return speed;
}

static Position const PredictPosition(Unit* target)
{
    Position pos = target->GetPosition();
    // 0.5 - it's time (0.5 sec) between starting movement opcode (e.g. MSG_MOVE_START_FORWARD) and MSG_MOVE_HEARTBEAT sent by client
    float speed = target->GetSpeed(target->m_movementInfo.GetSpeedType()) * 0.5f;
    float orientation = target->GetOrientation();

    if (target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_FORWARD))
    {
        pos.m_positionX += cos(orientation) * speed;
        pos.m_positionY += std::sin(orientation) * speed;
    }
    else if (target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_BACKWARD))
    {
        pos.m_positionX -= cos(orientation) * speed;
        pos.m_positionY -= std::sin(orientation) * speed;
    }

    if (target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_STRAFE_LEFT))
    {
        pos.m_positionX += cos(orientation + M_PI / 2.f) * speed;
        pos.m_positionY += std::sin(orientation + M_PI / 2.f) * speed;
    }
    else if (target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_STRAFE_RIGHT))
    {
        pos.m_positionX += cos(orientation - M_PI / 2.f) * speed;
        pos.m_positionY += std::sin(orientation - M_PI / 2.f) * speed;
    }

    return pos;
}

static bool IsValidPredictedPosition(Unit* target, Position const& predicted)
{
    Position current = target->GetPosition();

    if (current.GetExactDist2d(&predicted) > 15.0f)
        return false;

    // Check line of sight from current to predicted to avoid clipping through geometry
    if (!target->IsWithinLOS(predicted.GetPositionX(), predicted.GetPositionY(), predicted.GetPositionZ()))
        return false;

    return true;
}

template<class T>
bool FollowMovementGenerator<T>::PositionOkay(Unit* target, bool isPlayerPet, bool& targetIsMoving, uint32 diff)
{
    if (!_lastTargetPosition)
        return false;

    float exactDistSq = target->GetExactDistSq(_lastTargetPosition->GetPositionX(), _lastTargetPosition->GetPositionY(), _lastTargetPosition->GetPositionZ());
    float distanceTolerance = 0.25f;
    // For creatures, increase tolerance
    if (target->IsCreature())
    {
        distanceTolerance += _range + _range;
    }

    if (isPlayerPet)
    {
        targetIsMoving = target->m_movementInfo.HasMovementFlag(MOVEMENTFLAG_FORWARD | MOVEMENTFLAG_BACKWARD | MOVEMENTFLAG_STRAFE_LEFT | MOVEMENTFLAG_STRAFE_RIGHT);
    }

    if (exactDistSq > distanceTolerance)
        return false;

    if (isPlayerPet)
    {
        if (!targetIsMoving)
        {
            if (i_recheckPredictedDistanceTimer.GetExpiry())
            {
                i_recheckPredictedDistanceTimer.Update(diff);
                if (i_recheckPredictedDistanceTimer.Passed())
                {
                    i_recheckPredictedDistanceTimer = 0;
                    return false;
                }
            }

            return true;
        }

        return false;
    }

    return true;
}

// Transport paths are local to the carrier. World terrain paths can select the ground below its deck.
static bool IsVerifiedFollowPassenger(Unit const* unit, Transport const* transport)
{
    if (!transport || unit->GetVehicle() || unit->GetTransport() != transport ||
        !unit->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) ||
        unit->m_movementInfo.transport.guid != transport->GetGUID())
        return false;

    if (transport->GetPassengers().count(const_cast<Unit*>(unit)))
        return true;

    MotionTransport const* motion = transport->ToMotionTransport();
    return motion && motion->GetStaticPassengers().count(const_cast<Unit*>(unit));
}

static bool FollowPassengerTeleporting(Unit const* unit)
{
    Player const* player = unit->ToPlayer();
    return player && player->IsBeingTeleported();
}

static bool TransportFollowDeckPoint(Transport const* transport, Unit const* owner, G3D::Vector3& local)
{
    if (!transport->m_model || !transport->m_model->isEnabled() ||
        !std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z))
        return false;

    G3D::Vector3 world = local;
    world.z -= owner->GetHoverHeight();
    transport->CalculatePassengerPosition(world.x, world.y, world.z);
    // Only a surface at the expected feet height is contact, not another deck far below the passenger.
    float distance = 1.2f;
    G3D::Ray ray(world + G3D::Vector3(0.0f, 0.0f, 0.6f), G3D::Vector3(0.0f, 0.0f, -1.0f));
    if (!transport->m_model->intersectRay(ray, distance, false, owner->GetPhaseMask(),
        VMAP::ModelIgnoreFlags::Nothing) || !std::isfinite(distance) || distance < 0.0f || distance > 1.2f)
        return false;

    world.z += 0.6f - distance + owner->GetHoverHeight();
    transport->CalculatePassengerOffset(world.x, world.y, world.z);
    local = world;
    return true;
}

static bool TransportFollowSegmentClear(Transport const* transport, Unit const* owner,
    G3D::Vector3 const& from, G3D::Vector3 const& to)
{
    if (!owner->GetMap()->isInLineOfSight(from.x, from.y, from.z, to.x, to.y, to.z,
        owner->GetPhaseMask(), LINEOFSIGHT_ALL_CHECKS, VMAP::ModelIgnoreFlags::Nothing) ||
        !owner->GetMap()->GetDynamicMapTree().isInLineOfSight(from.x, from.y, from.z,
            to.x, to.y, to.z, owner->GetPhaseMask(), VMAP::ModelIgnoreFlags::Nothing))
        return false;
    G3D::Vector3 delta = to - from;
    float length = delta.length();
    if (length <= 0.001f)
        return true;
    G3D::Ray ray(from, delta / length);
    return !transport->m_model->intersectRay(ray, length, false, owner->GetPhaseMask(),
        VMAP::ModelIgnoreFlags::Nothing);
}

static bool TransportFollowWorldPoint(Transport const* transport, Unit const* owner, G3D::Vector3& point);

struct TransportFollowSupport
{
    uint32 count = 0;
    G3D::Vector3 inward{0.0f, 0.0f, 0.0f};
};

static TransportFollowSupport SampleTransportFollowSupport(Transport const* transport, Unit const* owner,
    G3D::Vector3 const& point)
{
    TransportFollowSupport support;
    for (uint32 sample = 0; sample < 8; ++sample)
    {
        float angle = float(sample) * float(M_PI / 4.0f);
        G3D::Vector3 direction(std::cos(angle), std::sin(angle), 0.0f);
        G3D::Vector3 edge = point + direction * owner->GetCollisionRadius();
        transport->CalculatePassengerPosition(edge.x, edge.y, edge.z);
        if (!TransportFollowWorldPoint(transport, owner, edge))
            continue;
        transport->CalculatePassengerOffset(edge.x, edge.y, edge.z);
        if (std::fabs(edge.z - point.z) > 0.6f)
            continue;
        ++support.count;
        support.inward = support.inward + direction;
    }
    if (support.count)
        support.inward = support.inward / float(support.count);
    return support;
}

struct TransportFollowRecovery
{
    bool active = false;
    uint32 support = 8;
    float distance = 0.0f;
};

static bool InitializeTransportFollowRecovery(Transport const* transport, Unit const* owner,
    G3D::Vector3 const& start, TransportFollowRecovery& recovery)
{
    G3D::Vector3 floor = start;
    if (!TransportFollowDeckPoint(transport, owner, floor))
        return false;
    recovery.support = SampleTransportFollowSupport(transport, owner, floor).count;
    recovery.active = recovery.support < 8;
    recovery.distance = std::fabs(floor.z - start.z);
    return !recovery.active || (IsVerifiedFollowPassenger(owner, transport) && recovery.distance <= 0.1f);
}

static bool BuildTransportFollowEdge(Transport const* transport, Unit const* owner, G3D::Vector3 start,
    Position const& destination, Movement::PointsArray& path, TransportFollowRecovery& recovery,
    bool requireFullEndpoint, float maximumStep)
{
    G3D::Vector3 end(destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ());
    float distance = (end - start).length();
    if (!std::isfinite(distance) || distance > 40.0f || !transport->m_model)
        return false;

    G3D::Vector3 first = start;
    if (!TransportFollowDeckPoint(transport, owner, first))
        return false;
    TransportFollowSupport firstSupport = SampleTransportFollowSupport(transport, owner, first);
    TransportFollowRecovery next = recovery;
    if ((!next.active && firstSupport.count != 8) || firstSupport.count < next.support)
        return false;
    float recoveryLimit = owner->GetCollisionRadius() + 0.25f;
    if (next.active && (!std::isfinite(recoveryLimit) || recoveryLimit <= 0))
        return false;
    G3D::Vector3 direction = end - start;
    float horizontal = std::hypot(direction.x, direction.y);
    if (next.active && horizontal <= 0.001f)
        return false;
    uint32 steps = std::max<uint32>(1,
        static_cast<uint32>(std::ceil(distance / (next.active ? 0.25f : maximumStep))));
    G3D::Vector3 side(-(end.y - start.y), end.x - start.x, 0.0f);
    float width = side.length();
    if (width > 0.001f)
        side *= owner->GetCollisionRadius() / width;
    else
        side = G3D::Vector3(owner->GetCollisionRadius(), 0.0f, 0.0f);

    path.clear();
    for (uint32 index = 0; index <= steps; ++index)
    {
        G3D::Vector3 point = start + (end - start) * (float(index) / float(steps));
        if (!TransportFollowDeckPoint(transport, owner, point))
            return false;

        TransportFollowSupport support = index == 0 ? firstSupport
            : SampleTransportFollowSupport(transport, owner, point);
        if (next.active)
        {
            if (index)
                next.distance += (point - path.back()).length();
            if (next.distance > recoveryLimit + 0.001f || support.count < next.support)
                return false;
            if (support.count == 8)
                next.active = false;
            else if ((support.inward.x * direction.x + support.inward.y * direction.y) / horizontal <= 0.01f)
                return false; // Recover only inward, never farther over the unsupported edge.
            next.support = support.count;
        }
        else if (support.count != 8)
            return false; // No unsupported re-entry after reaching full support.

        if (!path.empty())
        {
            // Validate the body corridor against this carrier's own model, never the world ground below it.
            for (float offset : {-1.0f, 0.0f, 1.0f})
                for (float height : {0.3f, std::max(0.3f, owner->GetCollisionHeight() * 0.75f),
                    std::max(0.3f, owner->GetCollisionHeight() - 0.05f)})
                {
                    G3D::Vector3 from = path.back() + side * offset + G3D::Vector3(0.0f, 0.0f, height);
                    G3D::Vector3 to = point + side * offset + G3D::Vector3(0.0f, 0.0f, height);
                    transport->CalculatePassengerPosition(from.x, from.y, from.z);
                    transport->CalculatePassengerPosition(to.x, to.y, to.z);
                    if (!TransportFollowSegmentClear(transport, owner, from, to))
                        return false;
                }
        }
        path.push_back(point);
    }
    if (requireFullEndpoint && next.active)
        return false;
    recovery = next;
    return true;
}

static bool BuildTransportFollowPath(Transport const* transport, Unit const* owner, Position const& destination,
    Movement::PointsArray& path)
{
    G3D::Vector3 start(owner->GetTransOffsetX(), owner->GetTransOffsetY(), owner->GetTransOffsetZ());
    TransportFollowRecovery recovery;
    return InitializeTransportFollowRecovery(transport, owner, start, recovery)
        && BuildTransportFollowEdge(transport, owner, start, destination, path, recovery, true, 0.5f);
}

struct TransportFollowSearchStats
{
    uint32 expanded = 0;
    uint32 nodes = 0;
    uint32 edges = 0;
    std::array<uint32, 2> goalExpansions{};
};

static float TransportFollowEdgeLength(G3D::Vector3 const& start, Movement::PointsArray const& edge)
{
    float length = (edge.front() - start).length();
    for (std::size_t index = 1; index < edge.size(); ++index)
        length += (edge[index] - edge[index - 1]).length();
    return length;
}

static bool SearchTransportFollowGoal(Transport const* transport, Unit const* owner, G3D::Vector3 const& start,
    G3D::Vector3 const& goal, TransportFollowRecovery const& initial, uint32 maximumExpanded, uint32 maximumNodes,
    uint32 goalIndex, Movement::PointsArray& path, TransportFollowSearchStats& stats)
{
    struct Node
    {
        G3D::Vector3 point{0.0f, 0.0f, 0.0f};
        int x = 0;
        int y = 0;
        float cost = 0.0f;
        float estimate = 0.0f;
        std::size_t parent = std::numeric_limits<std::size_t>::max();
        bool closed = false;
        TransportFollowRecovery recovery;
        Movement::PointsArray incoming;
    };
    using Key = std::tuple<int, int, int, uint32, bool>;
    std::vector<Node> nodes;
    nodes.reserve(maximumNodes);
    std::map<Key, std::vector<std::size_t>> seen;
    nodes.push_back(Node{});
    nodes.back().point = start;
    nodes.back().recovery = initial;
    nodes.back().estimate = (goal - start).length();
    ++stats.nodes;
    seen[Key{0, 0, int(std::lround(start.z * 10.0f)), initial.support, initial.active}].push_back(0);
    uint32 expanded = 0;
    std::array<std::pair<int, int>, 8> directions{{{1, 0}, {0, 1}, {-1, 0}, {0, -1},
        {1, 1}, {-1, 1}, {-1, -1}, {1, -1}}};
    while (expanded < maximumExpanded && stats.edges < 1280)
    {
        std::size_t current = nodes.size();
        for (std::size_t index = 0; index < nodes.size(); ++index)
            if (!nodes[index].closed && (current == nodes.size() || nodes[index].estimate < nodes[current].estimate))
                current = index;
        if (current == nodes.size())
            return false;
        nodes[current].closed = true;
        ++expanded;
        ++stats.expanded;
        ++stats.goalExpansions[goalIndex];
        // Copy before growing the node vector. No raw actor/world references are cached beyond this search.
        Node const from = nodes[current];
        if ((goal - from.point).length() <= 0.75f)
        {
            Movement::PointsArray finish;
            TransportFollowRecovery recovery = from.recovery;
            ++stats.edges;
            if (BuildTransportFollowEdge(transport, owner, from.point, Position(goal.x, goal.y, goal.z),
                finish, recovery, true, 0.25f) && from.cost + TransportFollowEdgeLength(from.point, finish) <= 40.0f)
            {
                std::vector<std::size_t> chain;
                for (std::size_t index = current; nodes[index].parent != std::numeric_limits<std::size_t>::max();
                    index = nodes[index].parent)
                    chain.push_back(index);
                std::reverse(chain.begin(), chain.end());
                path.clear();
                path.push_back(start);
                for (std::size_t index : chain)
                    path.insert(path.end(), nodes[index].incoming.begin() + 1, nodes[index].incoming.end());
                path.insert(path.end(), finish.begin() + 1, finish.end());
                return true;
            }
        }
        for (auto const& [dx, dy] : directions)
        {
            if (stats.edges >= 1280)
                return false;
            int cellX = from.x + dx;
            int cellY = from.y + dy;
            G3D::Vector3 candidate(start.x + float(cellX) * 0.5f, start.y + float(cellY) * 0.5f, from.point.z);
            if ((candidate - start).length() > 40.0f || !TransportFollowDeckPoint(transport, owner, candidate))
                continue;
            Movement::PointsArray edge;
            TransportFollowRecovery recovery = from.recovery;
            ++stats.edges;
            if (!BuildTransportFollowEdge(transport, owner, from.point,
                Position(candidate.x, candidate.y, candidate.z), edge, recovery, false, 0.25f))
                continue;
            candidate = edge.back();
            float cost = from.cost + TransportFollowEdgeLength(from.point, edge);
            float estimate = cost + (goal - candidate).length();
            if (!std::isfinite(estimate) || estimate > 40.0f)
                continue;
            Key key{cellX, cellY, int(std::lround(candidate.z * 10.0f)), recovery.support, recovery.active};
            auto& alternatives = seen[key];
            bool dominated = false;
            std::size_t replacement = nodes.size();
            for (std::size_t index : alternatives)
            {
                Node const& existing = nodes[index];
                // The quantized layer is only a bucket. Distinct actual projected points are never merged.
                if (existing.point.x != candidate.x || existing.point.y != candidate.y
                    || existing.point.z != candidate.z)
                    continue;
                if (existing.cost <= cost && (!recovery.active || existing.recovery.distance <= recovery.distance))
                {
                    dominated = true;
                    break;
                }
                if (cost < existing.cost && (!recovery.active || recovery.distance <= existing.recovery.distance))
                    replacement = index;
            }
            if (dominated)
                continue;
            Node node;
            node.point = candidate;
            node.x = cellX;
            node.y = cellY;
            node.cost = cost;
            node.estimate = estimate;
            node.parent = current;
            node.recovery = recovery;
            node.incoming = std::move(edge);
            if (replacement != nodes.size())
                nodes[replacement] = std::move(node);
            else if (nodes.size() < maximumNodes)
            {
                alternatives.push_back(nodes.size());
                nodes.push_back(std::move(node));
                ++stats.nodes;
            }
        }
    }
    return false;
}

static bool SearchTransportFollowPath(Transport const* transport, Unit const* owner,
    std::vector<Position> const& destinations, Movement::PointsArray& path,
    TransportFollowSearchStats* measured = nullptr)
{
    TransportFollowSearchStats stats;
    auto finish = [&](bool result)
    {
        if (measured)
            *measured = stats;
        return result;
    };
    if (!IsVerifiedFollowPassenger(owner, transport) || !owner->IsInMap(transport)
        || !owner->InSamePhase(transport) || destinations.empty() || destinations.size() > 2)
        return finish(false);
    G3D::Vector3 start(owner->GetTransOffsetX(), owner->GetTransOffsetY(), owner->GetTransOffsetZ());
    TransportFollowRecovery initial;
    if (!InitializeTransportFollowRecovery(transport, owner, start, initial))
        return finish(false);
    std::vector<G3D::Vector3> goals;
    for (Position const& destination : destinations)
    {
        G3D::Vector3 point(destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ());
        if ((point - start).length() <= 40.0f && TransportFollowDeckPoint(transport, owner, point)
            && SampleTransportFollowSupport(transport, owner, point).count == 8)
            goals.push_back(point);
    }
    for (std::size_t index = 0; index < goals.size(); ++index)
    {
        // An unreachable preferred formation must not consume the radial fallback's entire budget.
        uint32 expansions = goals.size() == 2 && index == 0 ? 64 : 128 - stats.expanded;
        uint32 nodes = goals.size() == 2 && index == 0 ? 256 : 512 - stats.nodes;
        if (SearchTransportFollowGoal(transport, owner, start, goals[index], initial, expansions, nodes,
            uint32(index), path, stats))
            return finish(true);
    }
    return finish(false);
}

static bool TransportFollowWorldPoint(Transport const* transport, Unit const* owner, G3D::Vector3& point)
{
    G3D::Vector3 local = point;
    transport->CalculatePassengerOffset(local.x, local.y, local.z);
    bool deck = TransportFollowDeckPoint(transport, owner, local);
    if (deck)
        transport->CalculatePassengerPosition(local.x, local.y, local.z);

    float feetZ = point.z - owner->GetHoverHeight();
    float floor = owner->GetMap()->GetHeight(owner->GetPhaseMask(), point.x, point.y, feetZ + 0.6f, true, 1.2f);
    bool ground = std::isfinite(floor) && std::fabs(floor - feetZ) <= 0.6f;
    floor += owner->GetHoverHeight();
    if (!deck && !ground)
        return false;

    point.z = ground && (!deck || floor > local.z) ? floor : local.z;
    return true;
}

static bool BuildTransportTransitionPath(Transport const* transport, Unit const* owner, Position const& destination,
    Movement::PointsArray& path)
{
    G3D::Vector3 start(owner->GetPositionX(), owner->GetPositionY(), owner->GetPositionZ());
    G3D::Vector3 end(destination.GetPositionX(), destination.GetPositionY(), destination.GetPositionZ());
    float distance = (end - start).length();
    if (!transport->m_model || !std::isfinite(distance) || distance > 12.0f || distance < 0.01f)
        return false;

    if (!owner->GetTransport())
    {
        G3D::Vector3 local = end;
        transport->CalculatePassengerOffset(local.x, local.y, local.z);
        if (!TransportFollowDeckPoint(transport, owner, local))
            return false;
    }
    else
    {
        float feetZ = end.z - owner->GetHoverHeight();
        float floor = owner->GetMap()->GetHeight(owner->GetPhaseMask(), end.x, end.y, feetZ + 0.6f, true, 1.2f);
        if (!std::isfinite(floor) || std::fabs(floor - feetZ) > 0.6f)
            return false;
    }

    uint32 steps = std::max<uint32>(1, static_cast<uint32>(std::ceil(distance / 0.25f)));
    G3D::Vector3 side(-(end.y - start.y), end.x - start.x, 0.0f);
    float width = side.length();
    if (width > 0.001f)
        side *= owner->GetCollisionRadius() / width;
    else
        side = G3D::Vector3(owner->GetCollisionRadius(), 0.0f, 0.0f);

    Movement::PointsArray supported;
    for (uint32 index = 0; index <= steps; ++index)
    {
        G3D::Vector3 point = start + (end - start) * (float(index) / float(steps));
        if (!TransportFollowWorldPoint(transport, owner, point))
            return false;
        for (uint32 sample = 0; sample < 8; ++sample)
        {
            float angle = float(sample) * float(M_PI / 4.0f);
            G3D::Vector3 edge = point + G3D::Vector3(std::cos(angle), std::sin(angle), 0.0f) *
                owner->GetCollisionRadius();
            if (!TransportFollowWorldPoint(transport, owner, edge) || std::fabs(edge.z - point.z) > 0.6f)
                return false;
        }

        if (!supported.empty())
            for (float offset : {-1.0f, 0.0f, 1.0f})
                for (float height : {0.3f, std::max(0.3f, owner->GetCollisionHeight() * 0.75f),
                    std::max(0.3f, owner->GetCollisionHeight() - 0.05f)})
                {
                    G3D::Vector3 from = supported.back() + side * offset + G3D::Vector3(0.0f, 0.0f, height);
                    G3D::Vector3 to = point + side * offset + G3D::Vector3(0.0f, 0.0f, height);
                    if (!TransportFollowSegmentClear(transport, owner, from, to))
                        return false;
                }
        supported.push_back(point);
    }

    // Recheck the connection before another half yard. Departure must not leave a long world spline active.
    path.clear();
    path.push_back(supported.front());
    float travel = 0.0f;
    for (std::size_t index = 1; index < supported.size(); ++index)
    {
        float length = (supported[index] - path.back()).length();
        if (travel + length > 0.5f)
        {
            path.push_back(path.back() + (supported[index] - path.back()) * ((0.5f - travel) / length));
            break;
        }
        path.push_back(supported[index]);
        travel += length;
        if (travel >= 0.5f)
            break;
    }
    return path.size() > 1;
}

// Shore proof is static terrain/VMAP only; the phased height overload also includes this carrier's model.
static bool TransportStaticShorePoint(Transport const* transport, Unit const* owner, G3D::Vector3& point)
{
    float feetZ = point.z - owner->GetHoverHeight();
    float floor = owner->GetMap()->GetHeight(point.x, point.y, feetZ + 0.6f, true, 1.2f);
    if (!std::isfinite(floor) || std::fabs(floor - feetZ) > 0.6f)
        return false;
    point.z = floor + owner->GetHoverHeight();
    for (uint32 sample = 0; sample < 8; ++sample)
    {
        float angle = float(sample) * float(M_PI / 4.0f);
        float x = point.x + std::cos(angle) * owner->GetCollisionRadius();
        float y = point.y + std::sin(angle) * owner->GetCollisionRadius();
        float edge = owner->GetMap()->GetHeight(x, y, floor + 0.6f, true, 1.2f);
        if (!std::isfinite(edge) || std::fabs(edge - floor) > 0.6f)
            return false;
    }

    // A genuine shore endpoint must also leave the carrier's center contact, even where a dock overlaps it.
    float contactDistance = 0.35f;
    G3D::Ray contact(G3D::Vector3(point.x, point.y, floor + 0.1f), G3D::Vector3(0.0f, 0.0f, -1.0f));
    return !transport->m_model->intersectRay(contact, contactDistance, false, owner->GetPhaseMask(),
        VMAP::ModelIgnoreFlags::Nothing);
}

static bool BuildTransportShoreConnector(Transport const* transport, Unit const* owner, Unit const* target,
    Movement::PointsArray& path)
{
    if (!owner->CanSeeOrDetect(target))
        return false;
    G3D::Vector3 start(owner->GetPositionX(), owner->GetPositionY(), owner->GetPositionZ());
    G3D::Vector3 lead(target->GetPositionX(), target->GetPositionY(),
        target->GetPositionZ() - target->GetHoverHeight() + owner->GetHoverHeight());
    float distance = (lead - start).length();
    if (!transport->m_model || !std::isfinite(distance) || distance < 0.6f)
        return false;

    // At most twelve nearer endpoints; no destination or executed connection exceeds the existing 12yd bound.
    for (uint32 candidate = 0; candidate < 12; ++candidate)
    {
        float reach = 11.5f - float(candidate);
        if (reach >= distance - 0.1f)
            continue;
        G3D::Vector3 end = start + (lead - start) * (reach / distance);
        if (!TransportStaticShorePoint(transport, owner, end) || (lead - end).length() >= distance - 0.1f)
            continue;
        if (BuildTransportTransitionPath(transport, owner,
            Position(end.x, end.y, end.z, target->GetOrientation()), path))
            return true;
    }
    return false;
}

template<class T>
void FollowMovementGenerator<T>::ClearTransportFollowTarget()
{
    _transportFollowTarget.Clear();
    _transportFollowCarrier.Clear();
    _transportFollowMapId = 0;
    _transportFollowWaitMs = 0;
    _transportFollowLookupTimer.Reset(0);
    _transportFollowPending = false;
}

template<class T>
bool FollowMovementGenerator<T>::ResumeTransportFollowTarget(T* owner, uint32 diff)
{
    // RemoveAllFollowers must clear pointers when a player leaves its map. Retain only a previously verified intent.
    Transport* carrier = owner->GetTransport();
    if (!_transportFollowTarget || !_transportFollowCarrier || !carrier ||
        carrier->GetGUID() != _transportFollowCarrier || !carrier->IsInWorld() ||
        !owner->InSamePhase(carrier) || !IsVerifiedFollowPassenger(owner, carrier))
    {
        ClearTransportFollowTarget();
        return false;
    }

    Player const* player = owner->ToPlayer();
    bool worldport = player && player->IsBeingTeleportedFar();
    if (!_transportFollowPending && !worldport && owner->GetMapId() == _transportFollowMapId)
    {
        // A leader's ordinary teleport/logout does not authorize following it to another map.
        ClearTransportFollowTarget();
        return false;
    }
    if (!_transportFollowPending)
    {
        owner->DisableSpline();
        owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
        _lastTargetPosition.reset();
        _lastPredictedPosition.reset();
        _lastTransportTargetPosition.reset();
        _transportDestination.reset();
        _transportFollowLookupTimer.Reset(0);
        _transportFollowPending = true;
    }
    _transportFollowWaitMs += std::min<uint32>(diff, 30000 - _transportFollowWaitMs);
    if (_transportFollowWaitMs >= 30000)
    {
        ClearTransportFollowTarget();
        return false;
    }
    if (!owner->IsInWorld() || worldport || FollowPassengerTeleporting(owner) || !owner->IsInMap(carrier))
        return true;

    _transportFollowLookupTimer.Update(diff);
    if (!_transportFollowLookupTimer.Passed())
        return true;
    _transportFollowLookupTimer.Reset(100);

    // The current map owns these players during its update. Never dereference a global cross-map player lookup.
    for (auto const& reference : owner->GetMap()->GetPlayers())
    {
        Player* target = reference.GetSource();
        if (!target || target->GetGUID() != _transportFollowTarget)
            continue;
        if (FollowPassengerTeleporting(target))
            return true;
        if (!target->IsInWorld() || !target->IsAlive() || !owner->IsInMap(target) ||
            !owner->InSamePhase(target) || !IsVerifiedFollowPassenger(target, carrier))
        {
            ClearTransportFollowTarget();
            return false;
        }
        SetTarget(target);
        _transportFollowPending = false;
        _transportFollowWaitMs = 0;
        return true;
    }
    return true;
}

template<class T>
bool FollowMovementGenerator<T>::UpdateTransportFollow(T* owner, Unit* target, uint32 diff)
{
    Transport* ownerTransport = owner->GetTransport();
    Transport* targetTransport = target->GetTransport();
    if (_transportFollowTarget && (target->GetGUID() != _transportFollowTarget ||
        !ownerTransport || ownerTransport != targetTransport))
        ClearTransportFollowTarget();
    bool targetVehicleOnCarrier = target->GetVehicle() && target->GetVehicleBase() &&
        target->GetVehicleBase()->GetTransport();
    // A ground vehicle rider still has a normal world follow position; its ONTRANSPORT flag is a vehicle frame.
    bool transportFrame = ownerTransport || targetTransport || owner->GetVehicle() || targetVehicleOnCarrier ||
        owner->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) ||
        (!target->GetVehicle() && target->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT));
    if (!transportFrame && !_transportFollowActive)
        return false;

    ObjectGuid frame = ownerTransport ? ownerTransport->GetGUID() : ObjectGuid::Empty;
    bool frameChanged = !_transportFollowActive || _transportFrame != frame;
    bool ownerFrameReady = owner->IsInWorld() && !FollowPassengerTeleporting(owner) &&
        (ownerTransport ? owner->IsInMap(ownerTransport) && IsVerifiedFollowPassenger(owner, ownerTransport) :
            !owner->GetVehicle() && !owner->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) &&
            !owner->m_movementInfo.transport.guid);
    if (frameChanged)
    {
        // Do not sample an old world/carrier spline after its coordinate frame has changed.
        owner->DisableSpline();
        if (ownerFrameReady)
            owner->StopMovingOnCurrentPos();
        owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
        i_path = nullptr;
        _lastTargetPosition.reset();
        _lastPredictedPosition.reset();
        _lastTransportTargetPosition.reset();
        _transportDestination.reset();
        _transportTransitionActive = false;
        _transportRecheckTimer.Reset(0);
        _transportTransitionTimer.Reset(0);
        _transportFrame = frame;
    }
    _transportFollowActive = transportFrame;
    if (!transportFrame)
        return false;

    bool crossing = bool(ownerTransport) != bool(targetTransport);
    Transport* connection = ownerTransport ? ownerTransport : targetTransport;
    bool crossingReady = crossing && !owner->GetVehicle() && !target->GetVehicle() && ownerFrameReady &&
        (ownerTransport ? IsVerifiedFollowPassenger(owner, connection) &&
            !target->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT) && !target->m_movementInfo.transport.guid :
            IsVerifiedFollowPassenger(target, connection)) && owner->IsInMap(target) && owner->IsInMap(connection) &&
        owner->InSamePhase(target) && owner->InSamePhase(connection) && target->IsInWorld() &&
        connection->IsInWorld() && !FollowPassengerTeleporting(target);
    Creature* creature = owner->ToCreature();
    bool movementBlocked = owner->HasUnitState(UNIT_STATE_NOT_MOVE) ||
        (creature && creature->IsMovementPreventedByCasting());
    if (crossingReady && !movementBlocked)
    {
        if (!_transportTransitionActive)
        {
            owner->StopMovingOnCurrentPos();
            _transportTransitionActive = true;
            _transportTransitionTimer.Reset(0);
        }
        if (!_transportTransitionTimer.Passed())
        {
            _transportTransitionTimer.Update(diff);
            if (!_transportTransitionTimer.Passed())
                return true;
        }
        _lastTransportTargetPosition.reset();
        float range = owner->GetCombatReach() + _range;
        float angle = target->GetOrientation() + _angle.RelativeAngle;
        Position destination(target->GetPositionX() + std::cos(angle) * range,
            target->GetPositionY() + std::sin(angle) * range,
            target->GetPositionZ() - target->GetHoverHeight() + owner->GetHoverHeight(), target->GetOrientation());
        Movement::PointsArray path;
        bool connected = BuildTransportTransitionPath(connection, owner, destination, path);
        if (!connected && owner->CanSeeOrDetect(target))
        {
            // The beside offset can point through a rail while the leader used the actual boarding opening.
            // During a frame crossing only, try the fresh leader position through the same physical checks.
            Position lead(target->GetPositionX(), target->GetPositionY(),
                target->GetPositionZ() - target->GetHoverHeight() + owner->GetHoverHeight(), target->GetOrientation());
            connected = BuildTransportTransitionPath(connection, owner, lead, path);
            if (!connected && ownerTransport)
                connected = BuildTransportShoreConnector(connection, owner, target, path);
        }
        if (!connected)
        {
            _transportTransitionTimer.Reset(500);
            if (!owner->movespline->Finalized())
                owner->StopMovingOnCurrentPos();
            owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
            return true;
        }
        _transportTransitionTimer.Reset(100);
        if (!owner->movespline->Finalized())
            return true;

        Movement::MoveSplineInit init(owner);
        if (ownerTransport)
        {
            for (G3D::Vector3& point : path)
                connection->CalculatePassengerOffset(point.x, point.y, point.z);
            init.DisableTransportPathTransformations();
        }
        init.MovebyPath(path);
        if (_inheritWalkState)
            init.SetWalk(target->IsWalking());
        owner->AddUnitState(UNIT_STATE_FOLLOW_MOVE);
        init.Launch();
        return true;
    }
    if (_transportTransitionActive)
    {
        owner->DisableSpline();
        if (ownerFrameReady)
            owner->StopMovingOnCurrentPos();
        _transportTransitionActive = false;
        _lastTransportTargetPosition.reset();
    }

    bool verified = ownerTransport && ownerTransport == targetTransport &&
        IsVerifiedFollowPassenger(owner, ownerTransport) && IsVerifiedFollowPassenger(target, ownerTransport);
    bool coherent = verified && owner->IsInWorld() && target->IsInWorld() && ownerTransport->IsInWorld() &&
        owner->IsInMap(target) && owner->IsInMap(ownerTransport) && owner->InSamePhase(target) &&
        owner->InSamePhase(ownerTransport) && !FollowPassengerTeleporting(owner) && !FollowPassengerTeleporting(target);
    if (!coherent || movementBlocked)
    {
        if (!owner->movespline->Finalized() || frameChanged)
        {
            owner->DisableSpline();
            if (ownerFrameReady)
                owner->StopMovingOnCurrentPos();
        }
        owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
        _lastTransportTargetPosition.reset();
        return true;
    }

    if (target->ToPlayer())
    {
        _transportFollowTarget = target->GetGUID();
        _transportFollowCarrier = ownerTransport->GetGUID();
        _transportFollowMapId = owner->GetMapId();
        _transportFollowWaitMs = 0;
        _transportFollowPending = false;
    }
    else
        ClearTransportFollowTarget();

    if (!_transportRecheckTimer.Passed())
    {
        _transportRecheckTimer.Update(diff);
        if (!_transportRecheckTimer.Passed())
            return true;
    }

    Position local = target->m_movementInfo.transport.pos;
    bool unchanged = _lastTransportTargetPosition && local.GetExactDistSq(&*_lastTransportTargetPosition) <= 0.25f &&
        std::fabs(std::remainder(local.GetOrientation() - _lastTransportTargetPosition->GetOrientation(),
            float(2.0f * M_PI))) <= 0.1f;
    bool arrived = _transportDestination && owner->m_movementInfo.transport.pos.GetExactDistSq(
        &*_transportDestination) <= 0.0625f;
    if (unchanged && (!owner->movespline->Finalized() || arrived))
    {
        if (owner->HasUnitState(UNIT_STATE_FOLLOW_MOVE) && owner->movespline->Finalized())
        {
            owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
            MovementInform(owner);
        }
        return true;
    }

    float angle = local.GetOrientation() + _angle.RelativeAngle;
    float range = owner->GetCombatReach() + _range;
    Position destination(local.GetPositionX() + std::cos(angle) * range,
        local.GetPositionY() + std::sin(angle) * range,
        local.GetPositionZ() - target->GetHoverHeight() + owner->GetHoverHeight(), local.GetOrientation());
    Movement::PointsArray path;
    bool safe = BuildTransportFollowPath(ownerTransport, owner, destination, path);
    std::vector<Position> searchGoals{destination};
    if (!safe && owner->CanSeeOrDetect(target))
    {
        Position const& current = owner->m_movementInfo.transport.pos;
        float dx = current.GetPositionX() - local.GetPositionX();
        float dy = current.GetPositionY() - local.GetPositionY();
        float separation = std::hypot(dx, dy);
        if (std::isfinite(separation) && separation > range + 0.01f)
        {
            // Approach along the current lead line while preserving the configured center separation.
            Position radial(local.GetPositionX() + dx * range / separation,
                local.GetPositionY() + dy * range / separation, destination.GetPositionZ(), local.GetOrientation());
            searchGoals.push_back(radial);
            safe = BuildTransportFollowPath(ownerTransport, owner, radial, path);
        }
    }
    if (!safe && owner->CanSeeOrDetect(target))
        safe = SearchTransportFollowPath(ownerTransport, owner, searchGoals, path);
    if (!safe)
    {
        if (!owner->movespline->Finalized())
            owner->StopMovingOnCurrentPos();
        owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
        _transportRecheckTimer.Reset(500);
        return true;
    }

    _lastTransportTargetPosition = local;
    _transportDestination = Position(path.back().x, path.back().y, path.back().z, local.GetOrientation());
    owner->AddUnitState(UNIT_STATE_FOLLOW_MOVE);
    Movement::MoveSplineInit init(owner);
    init.DisableTransportPathTransformations();
    init.MovebyPath(path);
    init.SetFacing(local.GetOrientation());
    if (_inheritWalkState)
        init.SetWalk(target->IsWalking());
    if (_inheritSpeed)
    {
        G3D::Vector3 world = path.back();
        ownerTransport->CalculatePassengerPosition(world.x, world.y, world.z);
        if (Optional<float> velocity = GetVelocity(owner, target, world, owner->IsGuardian()))
            init.SetVelocity(*velocity);
    }
    init.Launch();
    return true;
}

template<class T>
bool FollowMovementGenerator<T>::DoUpdate(T* owner, uint32 time_diff)
{
    if (!owner || !owner->IsAlive())
        return false;
    if (!GetTarget() && !ResumeTransportFollowTarget(owner, time_diff))
        return false;
    if (!GetTarget())
        return true;

    if (UpdateTransportFollow(owner, GetTarget(), time_diff))
        return true;

    if (!GetTarget()->IsInWorld() || !owner->IsInMap(GetTarget()))
        return false;

    Creature* cOwner = owner->ToCreature();
    Unit* target = GetTarget();

    // the owner might be unable to move (rooted or casting), or we have lost the target, pause movement
    if (owner->HasUnitState(UNIT_STATE_NOT_MOVE) || (cOwner && owner->ToCreature()->IsMovementPreventedByCasting()))
    {
        i_path = nullptr;
        owner->StopMoving();
        _lastTargetPosition.reset();
        return true;
    }

    bool followingMaster = false;
    Pet* oPet = owner->ToPet();
    if (oPet)
    {
        if (target->GetGUID() == oPet->GetOwnerGUID())
            followingMaster = true;
    }

    bool forceDest =
        (followingMaster) || // allow pets following their master to cheat while generating paths
        (GetTarget()->IsPlayer() && GetTarget()->ToPlayer()->IsGameMaster()) // for .npc follow
        ; // closes "bool forceDest", that way it is more appropriate, so we can comment out crap whenever we need to

    bool targetIsMoving = false;
    bool isPlayerPet = owner->IsGuardian() && target->IsPlayer();
    bool isFollowingPlayer = target->IsPlayer();

    if (PositionOkay(target, isPlayerPet, targetIsMoving, time_diff))
    {
        if (owner->HasUnitState(UNIT_STATE_FOLLOW_MOVE) && owner->movespline->Finalized())
        {
            owner->ClearUnitState(UNIT_STATE_FOLLOW_MOVE);
            i_path = nullptr;
            MovementInform(owner);

            if (i_recheckPredictedDistance)
            {
                i_recheckPredictedDistanceTimer.Reset(1000);
            }

            owner->SetFacingTo(target->GetOrientation());
        }
    }
    else
    {
        Position targetPosition = target->GetPosition();
        _lastTargetPosition = targetPosition;

        // If player is moving and their position is not updated, we need to predict position
        if (targetIsMoving)
        {
            Position predictedPosition = PredictPosition(target);
            if (_lastPredictedPosition && _lastPredictedPosition->GetExactDistSq(&predictedPosition) < 0.25f)
                return true;

            if (IsValidPredictedPosition(target, predictedPosition))
            {
                _lastPredictedPosition = predictedPosition;
                targetPosition = predictedPosition;
                i_recheckPredictedDistance = true;
            }
            else
            {
                _lastPredictedPosition.reset();
                i_recheckPredictedDistance = false;
            }
        }
        else
        {
            i_recheckPredictedDistance = false;
            i_recheckPredictedDistanceTimer.Reset(0);
            _lastPredictedPosition.reset();
        }

        if (!i_path)
            i_path = std::make_unique<PathGenerator>(owner);
        else
            i_path->Clear();

        target->MovePositionToFirstCollision(targetPosition, owner->GetCombatReach() + _range, target->ToAbsoluteAngle(_angle.RelativeAngle) - target->GetOrientation());

        float x, y, z;
        targetPosition.GetPosition(x, y, z);

        if (owner->IsHovering())
            owner->UpdateAllowedPositionZ(x, y, z);

        bool success = i_path->CalculatePath(x, y, z, forceDest);
        if (!success || (i_path->GetPathType() & PATHFIND_NOPATH && !followingMaster))
        {
            if (!owner->IsStopped())
                owner->StopMoving();

            // Teleport if stuck and too far away
            if (cOwner && isFollowingPlayer)
            {
                float const distance = owner->GetDistance2d(target);
                if (distance > 20.f)
                {
                    float teleX;
                    float teleY;
                    float teleZ;

                    target->GetClosePoint(teleX, teleY, teleZ, owner->GetCombatReach());
                    teleZ = owner->GetMapHeight(teleX, teleY, teleZ);
                    owner->NearTeleportTo(teleX, teleY, teleZ, target->GetOrientation());
                    _lastTargetPosition.reset();
                    _lastPredictedPosition.reset();
                }
            }
            return true;
        }

        owner->AddUnitState(UNIT_STATE_FOLLOW_MOVE);

        Movement::MoveSplineInit init(owner);
        init.MovebyPath(i_path->GetPath());
        if (_inheritWalkState)
            init.SetWalk(target->IsWalking());

        if (_inheritSpeed)
            if (Optional<float> velocity = GetVelocity(owner, target, i_path->GetActualEndPosition(), owner->IsGuardian()))
                init.SetVelocity(*velocity);
        init.Launch();
    }

    return true;
}

template<class T>
void FollowMovementGenerator<T>::DoInitialize(T* owner)
{
    i_path = nullptr;
    _lastTargetPosition.reset();
    _lastTransportTargetPosition.reset();
    _transportDestination.reset();
    _transportFollowActive = false;
    _transportTransitionActive = false;
    _transportFrame.Clear();
    ClearTransportFollowTarget();
    _transportRecheckTimer.Reset(0);
    _transportTransitionTimer.Reset(0);
    owner->AddUnitState(UNIT_STATE_FOLLOW);
}

template<class T>
void FollowMovementGenerator<T>::DoFinalize(T* owner)
{
    owner->ClearUnitState(UNIT_STATE_FOLLOW | UNIT_STATE_FOLLOW_MOVE);
}

template<class T>
void FollowMovementGenerator<T>::DoReset(T* owner)
{
    DoInitialize(owner);
}

template<class T>
void FollowMovementGenerator<T>::MovementInform(T* owner)
{
    if (!owner->IsCreature())
        return;

    // Pass back the GUIDLow of the target. If it is pet's owner then PetAI will handle
    if (CreatureAI* AI = owner->ToCreature()->AI())
        AI->MovementInform(FOLLOW_MOTION_TYPE, GetTarget()->GetGUID().GetCounter());
}

//-----------------------------------------------//

template void ChaseMovementGenerator<Player>::DoFinalize(Player*);
template void ChaseMovementGenerator<Creature>::DoFinalize(Creature*);
template void ChaseMovementGenerator<Player>::DoReset(Player*);
template void ChaseMovementGenerator<Creature>::DoReset(Creature*);
template bool ChaseMovementGenerator<Player>::DoUpdate(Player*, uint32);
template bool ChaseMovementGenerator<Creature>::DoUpdate(Creature*, uint32);
template void ChaseMovementGenerator<Unit>::MovementInform(Unit*);

template void ChaseMovementGenerator<Creature>::SetOffsetAndAngle(std::optional<ChaseRange>, std::optional<ChaseAngle>);
template void ChaseMovementGenerator<Creature>::SetNewTarget(Unit*);
template void ChaseMovementGenerator<Creature>::DistanceYourself(Creature*, float);
template void ChaseMovementGenerator<Player>::SetOffsetAndAngle(std::optional<ChaseRange>, std::optional<ChaseAngle>);
template void ChaseMovementGenerator<Player>::SetNewTarget(Unit*);
template void ChaseMovementGenerator<Player>::DistanceYourself(Player*, float);

template void FollowMovementGenerator<Player>::DoInitialize(Player*);
template void FollowMovementGenerator<Creature>::DoInitialize(Creature*);
template void FollowMovementGenerator<Player>::DoFinalize(Player*);
template void FollowMovementGenerator<Creature>::DoFinalize(Creature*);
template void FollowMovementGenerator<Player>::DoReset(Player*);
template void FollowMovementGenerator<Creature>::DoReset(Creature*);
template bool FollowMovementGenerator<Player>::DoUpdate(Player*, uint32);
template bool FollowMovementGenerator<Creature>::DoUpdate(Creature*, uint32);

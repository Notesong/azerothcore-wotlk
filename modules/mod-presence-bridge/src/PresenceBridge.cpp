/*
 * Local structured gameplay bridge for AzerothCore.
 * Released under the GNU GPL v2, or (at your option) any later version.
 */

#include "AccountMgr.h"
#include "AllCreatureScript.h"
#include "Bag.h"
#include "BankPackets.h"
#include "Base64.h"
#include "CellImpl.h"
#include "CharacterCache.h"
#include "CharmInfo.h"
#include "Chat.h"
#include "ConditionMgr.h"
#include "Config.h"
#include "Corpse.h"
#include "Creature.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "GameObject.h"
#include "GameObjectModel.h"
#include "GameTime.h"
#include "GossipDef.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "Group.h"
#include "Item.h"
#include "ItemPackets.h"
#include "LootMgr.h"
#include "Mail.h"
#include "MapMgr.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "NPCPackets.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Opcodes.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerScript.h"
#include "PresenceApproachGeometry.h"
#include "PresenceAreaTriggerPolicy.h"
#include "PresenceAutoRunPolicy.h"
#include "PresenceBagCommand.h"
#include "PresenceBankPolicy.h"
#include "PresenceCommercePolicy.h"
#include "PresenceEmotePolicy.h"
#include "PresenceEventJournal.h"
#include "PresenceFollowFormationPolicy.h"
#include "PresenceGuardTelemetry.h"
#include "PresenceInnBindPolicy.h"
#include "PresenceItemUsePolicy.h"
#include "PresenceLootRollPolicy.h"
#include "PresenceMailPolicy.h"
#include "PresenceObservedVisuals.h"
#include "PresencePickupPolicy.h"
#include "PresenceProtectionPolicy.h"
#include "PresenceQuestCommand.h"
#include "PresenceQuestExplorationPolicy.h"
#include "PresenceQuestLifecyclePolicy.h"
#include "PresenceResurrectionPolicy.h"
#include "PresenceSellGreysPolicy.h"
#include "PresenceTaxiPolicy.h"
#include "PresenceTradePolicy.h"
#include "QuestDef.h"
#include "QuestPackets.h"
#include "Random.h"
#include "ScriptMgr.h"
#include "Spell.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "TargetedMovementGenerator.h"
#include "Trainer.h"
#include "Transport.h"
#include "Util.h"
#include "VMapDefinitions.h"
#include "Vehicle.h"
#include "WaypointMovementGenerator.h"
#include "World.h"
#include "WorldPacket.h"
#include "WorldSession.h"
#include "WorldSessionMgr.h"
#define BOOST_JSON_NO_LIB
#define BOOST_CONTAINER_NO_LIB
#include <algorithm>
#include <atomic>
#include <boost/json/src.hpp>
#include <charconv>
#include <chrono>
#include <cmath>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace Presence
{
namespace Json = boost::json;

static_assert(SellGreysMaxStacks >= INVENTORY_SLOT_ITEM_END - INVENTORY_SLOT_ITEM_START
    + (INVENTORY_SLOT_BAG_END - INVENTORY_SLOT_BAG_START) * MAX_BAG_SIZE);

static_assert(uint32(OrdinaryTextEmote::Bow) == TEXT_EMOTE_BOW);
static_assert(uint32(OrdinaryTextEmote::Cheer) == TEXT_EMOTE_CHEER);
static_assert(uint32(OrdinaryTextEmote::Clap) == TEXT_EMOTE_CLAP);
static_assert(uint32(OrdinaryTextEmote::Dance) == TEXT_EMOTE_DANCE);
static_assert(uint32(OrdinaryTextEmote::Hug) == TEXT_EMOTE_HUG);
static_assert(uint32(OrdinaryTextEmote::Kiss) == TEXT_EMOTE_KISS);
static_assert(uint32(OrdinaryTextEmote::Laugh) == TEXT_EMOTE_LAUGH);
static_assert(uint32(OrdinaryTextEmote::Nod) == TEXT_EMOTE_NOD);
static_assert(uint32(OrdinaryTextEmote::Point) == TEXT_EMOTE_POINT);
static_assert(uint32(OrdinaryTextEmote::Salute) == TEXT_EMOTE_SALUTE);
static_assert(uint32(OrdinaryTextEmote::Shrug) == TEXT_EMOTE_SHRUG);
static_assert(uint32(OrdinaryTextEmote::Slap) == TEXT_EMOTE_SLAP);
static_assert(uint32(OrdinaryTextEmote::Smile) == TEXT_EMOTE_SMILE);
static_assert(uint32(OrdinaryTextEmote::Thank) == TEXT_EMOTE_THANK);
static_assert(uint32(OrdinaryTextEmote::Wave) == TEXT_EMOTE_WAVE);

uint64 EmoteMilliseconds()
{
    return uint64(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string Text(Json::object const& object, char const* key, std::string fallback = "")
{
    auto value = object.if_contains(key);
    if (!value)
        return fallback;
    if (!value->is_string())
        throw std::runtime_error(std::string(key) + " must be a string");
    return std::string(value->as_string());
}

double Number(Json::object const& object, char const* key, double fallback = 0)
{
    auto value = object.if_contains(key);
    if (!value)
        return fallback;
    if (!value->is_number())
        throw std::runtime_error(std::string(key) + " must be a number");
    double number = value->to_number<double>();
    if (!std::isfinite(number))
        throw std::runtime_error("Numbers must be finite");
    return number;
}

uint32 Unsigned(Json::object const& object, char const* key, uint32 fallback = 0, uint32 maximum = 0xFFFFFFFF)
{
    double number = Number(object, key, fallback);
    if (number < 0 || number > maximum || std::floor(number) != number)
        throw std::runtime_error(std::string(key) + " is outside its unsigned integer range");
    return uint32(number);
}

uint64 GuidNumber(Json::object const& object, char const* key, std::string fallback = "0")
{
    std::string value = Text(object, key, std::move(fallback));
    if (value.empty() || value.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error(std::string(key) + " must be an unsigned decimal GUID");
    return std::stoull(value);
}

std::string Timestamp()
{
    std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    std::ostringstream output;
    output << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    return output.str();
}

Json::object PositionOf(WorldObject const* object)
{
    return {{"x", object->GetPositionX()}, {"y", object->GetPositionY()},
        {"z", object->GetPositionZ()}, {"orientation", object->GetOrientation()}};
}

Json::object ObjectSemantics(GameObject const* object)
{
    auto model = sGameObjectDisplayInfoStore.LookupEntry(object->GetGOInfo()->displayId);
    if (object->GetGoType() != GAMEOBJECT_TYPE_GENERIC || !model || !model->filename)
        return {};
    std::string asset = model->filename;
    auto separator = asset.find_last_of("\\/");
    if (separator != std::string::npos)
        asset.erase(0, separator + 1);
    for (char& character : asset)
        if (character >= 'A' && character <= 'Z')
            character = char(character - 'A' + 'a');
    if (!asset.ends_with("_signpost_sign.mdx"))
        return {};
    return {{"scope", "native_gameobject_semantics_v1"}, {"source", "gameobject_type_and_display_model"},
        {"kind", "route_sign"}, {"display_id", object->GetGOInfo()->displayId}, {"model_asset", asset},
        {"label", object->GetName()}, {"is_transport", false}, {"builtin_interaction", false},
        {"presence_proves_transport_arrival", false},
        {"meaning", "Static signage carrying a route label, not a transport or boarding target. Its presence does not "
            "show whether the named transport is here. Generic signs have no built-in Use effect; a dispatched "
            "interaction does not prove activation, boarding or travel."}};
}

Json::object TransportIdentity(Transport const* transport)
{
    Json::value period = nullptr;
    if (auto motion = transport->ToMotionTransport())
        period = motion->GetPeriod();
    else if (auto fixed = transport->ToStaticTransport())
        period = fixed->GetPeriod();
    return {{"guid", std::to_string(transport->GetGUID().GetRawValue())}, {"name", transport->GetName()},
        {"entry", transport->GetEntry()}, {"type", uint32(transport->GetGoType())},
        {"map_id", transport->GetMapId()}, {"position", PositionOf(transport)},
        {"path_progress_ms", transport->GetPathProgress()}, {"period_ms", std::move(period)},
        {"moving", nullptr}, {"docked", nullptr},
        {"motion_evidence", "not_sampled; path progress alone is not movement or docking proof"}};
}

Json::object UnitTransportState(Unit const* unit)
{
    Transport const* transport = unit->GetTransport();
    bool flag = unit->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT);
    ObjectGuid movement = unit->m_movementInfo.transport.guid;
    bool vehicle = unit->GetVehicle() != nullptr;
    auto contains = [unit](auto const& passengers)
    {
        return std::find(passengers.begin(), passengers.end(), unit) != passengers.end();
    };
    bool registered = transport && contains(transport->GetPassengers());
    if (auto motion = transport ? transport->ToMotionTransport() : nullptr)
        registered = registered || contains(motion->GetStaticPassengers());
    bool sameMap = transport && transport->IsInWorld() && transport->GetMap() == unit->GetMap();
    bool verified = !vehicle && transport && sameMap && registered && flag && movement == transport->GetGUID();
    bool absent = !transport && !flag && !movement && !vehicle;
    Json::value onboard = verified ? Json::value(true) : absent ? Json::value(false) : Json::value(nullptr);
    Json::value local = nullptr;
    if (flag || movement)
        local = Json::object{{"x", unit->GetTransOffsetX()}, {"y", unit->GetTransOffsetY()},
            {"z", unit->GetTransOffsetZ()}, {"orientation", unit->GetTransOffsetO()}};
    return {{"scope", "native_transport_awareness_v1"}, {"source", "native_transport_membership_and_movement_info"},
        {"state", verified ? "onboard" : absent ? "not_on_transport"
            : vehicle ? "vehicle_attachment" : "inconsistent"},
        {"onboard", std::move(onboard)}, {"registered_passenger", registered}, {"on_transport_flag", flag},
        {"movement_info_guid", std::to_string(movement.GetRawValue())}, {"vehicle_attached", vehicle},
        {"same_map", sameMap}, {"passenger_local_position", std::move(local)},
        {"transport", transport ? Json::value(TransportIdentity(transport)) : Json::value(nullptr)}};
}

void AddNearbyTransportFacts(Player* player, float radius, Json::object& result)
{
    std::vector<Transport*> transports;
    for (Transport* transport : player->GetMap()->GetAllTransports())
        if (transport && transport->IsInWorld() && transport->GetMap() == player->GetMap()
            && player->IsWithinDistInMap(transport, radius) && player->CanSeeOrDetect(transport))
            transports.push_back(transport);
    std::sort(transports.begin(), transports.end(), [player](Transport* first, Transport* second)
    {
        float a = player->GetDistance(first);
        float b = player->GetDistance(second);
        return a != b ? a < b : first->GetGUID() < second->GetGUID();
    });
    Json::array nearby;
    for (Transport* transport : transports)
    {
        if (nearby.size() == 16)
            break;
        Json::object row = TransportIdentity(transport);
        row["distance"] = player->GetDistance(transport);
        nearby.emplace_back(std::move(row));
    }
    uint32 included = uint32(nearby.size());
    result["nearby_transports"] = std::move(nearby);
    result["nearby_transports_coverage"] = Json::object{{"scope", "native_transport_awareness_v1"},
        {"source", "map_transport_container"}, {"total", transports.size()}, {"included", included},
        {"omitted", transports.size() - included}, {"complete", transports.size() == included},
        {"limit", 16}, {"radius_yards", radius}, {"boarding_action_available", false},
        {"meaning", "Actual visible native transports in this radius, not sign labels. Coordinates alone do not "
            "prove passenger attachment. No boarding action is provided; movement/docking is not inferred."}};
}

Json::object HomeBindSnapshot(Player const* player)
{
    uint32 mapId = player->m_homebindMapId;
    uint32 areaId = player->m_homebindAreaId;
    MapEntry const* map = sMapStore.LookupEntry(mapId);
    AreaTableEntry const* area = sAreaTableStore.LookupEntry(areaId);
    char const* mapName = map ? map->name[0] : nullptr;
    char const* areaName = area && area->mapid == mapId ? area->area_name[0] : nullptr;
    bool finite = std::isfinite(player->m_homebindX) && std::isfinite(player->m_homebindY)
        && std::isfinite(player->m_homebindZ);
    bool available = finite && map && MapMgr::IsValidMapCoord(mapId,
        player->m_homebindX, player->m_homebindY, player->m_homebindZ);
    // The current homebind may name an area, not the individual inn or innkeeper.
    return {{"source", "player_homebind"}, {"available", available}, {"map_id", mapId}, {"area_id", areaId},
        {"x", std::isfinite(player->m_homebindX) ? Json::value(player->m_homebindX) : Json::value(nullptr)},
        {"y", std::isfinite(player->m_homebindY) ? Json::value(player->m_homebindY) : Json::value(nullptr)},
        {"z", std::isfinite(player->m_homebindZ) ? Json::value(player->m_homebindZ) : Json::value(nullptr)},
        {"map_name", mapName && *mapName ? Json::value(mapName) : Json::value(nullptr)},
        {"area_name", areaName && *areaName ? Json::value(areaName) : Json::value(nullptr)},
        {"names_source", "dbc_enUS"}};
}

bool IsReleasedGhost(Player const* player)
{
    return player->isDead() && player->HasPlayerFlag(PLAYER_FLAGS_GHOST);
}

enum class RecoverySpell : uint32
{
    ResurrectionSickness = 15007
};

char const* QuestStatusName(QuestStatus status)
{
    switch (status)
    {
        case QUEST_STATUS_NONE: return "none";
        case QUEST_STATUS_COMPLETE: return "complete";
        case QUEST_STATUS_INCOMPLETE: return "incomplete";
        case QUEST_STATUS_FAILED: return "failed";
        case QUEST_STATUS_REWARDED: return "rewarded";
        default: return "unknown";
    }
}

char const* QuestGiverStatusName(QuestGiverStatus status)
{
    switch (status)
    {
        case DIALOG_STATUS_NONE: return "none";
        case DIALOG_STATUS_UNAVAILABLE: return "unavailable";
        case DIALOG_STATUS_LOW_LEVEL_AVAILABLE: return "low_level_available";
        case DIALOG_STATUS_LOW_LEVEL_REWARD_REP: return "low_level_repeatable_reward";
        case DIALOG_STATUS_LOW_LEVEL_AVAILABLE_REP: return "low_level_repeatable_available";
        case DIALOG_STATUS_INCOMPLETE: return "incomplete";
        case DIALOG_STATUS_REWARD_REP: return "repeatable_reward";
        case DIALOG_STATUS_AVAILABLE_REP: return "repeatable_available";
        case DIALOG_STATUS_AVAILABLE: return "available";
        case DIALOG_STATUS_REWARD2: return "reward";
        case DIALOG_STATUS_REWARD: return "reward";
        default: return "unknown";
    }
}

std::string PerCasterBuffGroup(SpellInfo const* info)
{
    if (!info || info->SpellFamilyName != SPELLFAMILY_PALADIN
        || !info->IsAuraExclusiveBySpecificPerCasterWith(info))
        return "";
    switch (info->GetSpellSpecific())
    {
        case SPELL_SPECIFIC_SEAL:
            return "paladin_seal";
        case SPELL_SPECIFIC_AURA:
            return "paladin_aura";
        default:
            return "";
    }
}

Json::object UnitState(Unit const* unit, uint32 auraLimit = 24)
{
    Json::array services;
    bool vendor = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_VENDOR);
    bool trainer = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_TRAINER);
    bool repair = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_REPAIR);
    bool questgiver = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_QUESTGIVER);
    bool spiritHealer = unit->IsCreature() && unit->IsSpiritHealer();
    bool flightmaster = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_FLIGHTMASTER);
    bool banker = unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_BANKER);
    if (vendor)
        services.emplace_back("vendor");
    if (trainer)
        services.emplace_back("trainer");
    if (repair)
        services.emplace_back("repair");
    if (questgiver)
        services.emplace_back("questgiver");
    if (spiritHealer)
        services.emplace_back("spirit_healer");
    if (flightmaster)
        services.emplace_back("flightmaster");
    if (banker)
        services.emplace_back("banker");
    Json::array casts;
    for (uint32 slot = CURRENT_GENERIC_SPELL; slot < CURRENT_MAX_SPELL; ++slot)
        if (Spell* spell = unit->GetCurrentSpell(slot); spell && spell->getState() != SPELL_STATE_FINISHED)
        {
            SpellInfo const* info = spell->GetSpellInfo();
            Json::array effects;
            for (auto const& effect : info->Effects)
                if (effect.IsEffect())
                    effects.emplace_back(effect.Effect);
            casts.emplace_back(Json::object{{"spell_id", info->Id}, {"name", info->SpellName[0]},
                {"slot", slot}, {"state", spell->getState()}, {"remaining_ms", spell->GetCastTimeRemaining()},
                {"target_guid", std::to_string(spell->m_targets.GetUnitTargetGUID().GetRawValue())},
                {"semantic_tame", info->HasEffect(SPELL_EFFECT_TAMECREATURE)}, {"effect_ids", std::move(effects)}});
        }
    Json::object result{{"guid", std::to_string(unit->GetGUID().GetRawValue())}, {"name", unit->GetName()},
        {"entry", unit->GetEntry()}, {"position", PositionOf(unit)}, {"level", unit->GetLevel()},
        {"health", unit->GetHealth()}, {"max_health", unit->GetMaxHealth()},
        {"alive", unit->IsAlive()}, {"in_combat", unit->IsInCombat()},
        {"emote_state", unit->GetUInt32Value(UNIT_NPC_EMOTESTATE)}, {"stand_state", unit->getStandState()},
        {"is_player", unit->IsPlayer()}, {"npc_flags", uint32(unit->GetNpcFlags())},
        {"services", std::move(services)}, {"is_vendor", vendor}, {"is_trainer", trainer}, {"can_repair", repair},
        {"is_questgiver", questgiver}, {"is_spirit_healer", spiritHealer}, {"is_flightmaster", flightmaster},
        {"is_banker", banker},
        {"moving", unit->isMoving()}, {"selected_target_guid", std::to_string(unit->GetTarget().GetRawValue())},
        {"attack_victim_guid", unit->GetVictim() ? std::to_string(unit->GetVictim()->GetGUID().GetRawValue()) : "0"},
        {"channel_spell_id", unit->GetUInt32Value(UNIT_CHANNEL_SPELL)},
        {"channel_target_guid", std::to_string(unit->GetGuidValue(UNIT_FIELD_CHANNEL_OBJECT).GetRawValue())},
        {"current_spells", std::move(casts)}, {"transport_state", UnitTransportState(unit)}};
    if (Creature const* creature = unit->ToCreature())
    {
        if (CreatureTemplate const* info = creature->GetCreatureTemplate())
        {
            std::string title = info->SubName;
            utf8truncate(title, 128);
            result["title"] = std::move(title);
        }
        if (trainer)
        {
            result["trainer_type"] = nullptr;
            result["trainer_requirement"] = nullptr;
            result["trainer_class"] = nullptr;
            result["trainer_metadata_source"] = nullptr;
            // These identify the normal default provider, not its current spell offers.
            if (Trainer::Trainer const* provider = sObjectMgr->GetTrainer(creature->GetEntry()))
            {
                Trainer::Type type = provider->GetTrainerType();
                uint32 requirement = provider->GetTrainerRequirement();
                result["trainer_type"] = static_cast<uint32>(type);
                result["trainer_requirement"] = requirement;
                result["trainer_metadata_source"] = "creature_default_trainer";
                if (type == Trainer::Type::Class && requirement > 0 && requirement < MAX_CLASSES)
                    result["trainer_class"] = requirement;
            }
        }
    }
    Json::array auras;
    uint32 totalAuras = 0;
    uint32 passiveAuras = 0;
    uint32 unavailableAuras = 0;
    for (auto const& [id, application] : unit->GetAppliedAuras())
    {
        Aura const* aura = application ? application->GetBase() : nullptr;
        SpellInfo const* info = aura ? aura->GetSpellInfo() : nullptr;
        if (!info)
        {
            ++totalAuras;
            ++unavailableAuras;
            continue;
        }
        if (info->IsPassive())
        {
            ++passiveAuras;
            continue;
        }
        ++totalAuras;
        if (auras.size() >= auraLimit)
            continue;
        std::string name = info->SpellName[0] ? info->SpellName[0] : "";
        utf8truncate(name, 96);
        Json::object facts{{"spell_id", info->Id}, {"name", std::move(name)},
            {"caster_guid", std::to_string(aura->GetCasterGUID().GetRawValue())},
            {"duration_ms", aura->GetDuration()}, {"max_duration_ms", aura->GetMaxDuration()},
            {"positive", application->IsPositive()}, {"stacks", aura->GetStackAmount()},
            {"effect_mask", application->GetEffectMask()},
            {"rank_chain_id", sSpellMgr->GetFirstSpellInChain(info->Id)},
            {"spell_specific", uint32(info->GetSpellSpecific())}};
        std::string group = PerCasterBuffGroup(info);
        if (!group.empty())
            facts["exclusive_group"] = std::move(group);
        auras.emplace_back(std::move(facts));
    }
    result["auras_coverage"] = Json::object{{"total", totalAuras}, {"included", auras.size()},
        {"omitted", totalAuras - auras.size()}, {"excluded_passive", passiveAuras},
        {"unavailable", unavailableAuras}, {"limit", auraLimit}};
    result["auras"] = std::move(auras);
    return result;
}

bool PositiveAreaAura(SpellInfo const* info)
{
    return info && info->IsPositive() && std::any_of(info->GetEffects().begin(), info->GetEffects().end(),
        [](SpellEffectInfo const& effect) { return effect.IsAreaAuraEffect(); });
}

std::optional<Json::object> BuffSpellFacts(Player* player, SpellInfo const* info)
{
    if (!info->IsPositive() || info->IsPassive())
        return std::nullopt;
    bool appliesAura = false;
    bool healing = false;
    bool areaAura = false;
    Json::array effects;
    for (auto const& effect : info->GetEffects())
    {
        if (!effect.IsEffect())
            continue;
        appliesAura = appliesAura || effect.IsAura();
        areaAura = areaAura || effect.IsAreaAuraEffect();
        healing = healing || effect.IsEffect(SPELL_EFFECT_HEAL) || effect.IsEffect(SPELL_EFFECT_HEAL_PCT)
            || effect.IsEffect(SPELL_EFFECT_HEAL_MAX_HEALTH) || effect.IsAura(SPELL_AURA_PERIODIC_HEAL)
            || effect.IsAura(SPELL_AURA_OBS_MOD_HEALTH);
        effects.emplace_back(Json::object{{"index", effect.EffectIndex}, {"effect_id", effect.Effect},
            {"aura_type", uint32(effect.ApplyAuraName)}, {"target_a", uint32(effect.TargetA.GetTarget())},
            {"target_b", uint32(effect.TargetB.GetTarget())}, {"area_aura", effect.IsAreaAuraEffect()}});
    }
    if (!appliesAura || healing)
        return std::nullopt;
    uint32 targetMask = info->GetExplicitTargetMask();
    uint32 friendlyMask = TARGET_FLAG_UNIT_ALLY | TARGET_FLAG_UNIT_PARTY | TARGET_FLAG_UNIT_RAID;
    std::string targetMode = "other";
    if (!targetMask)
        targetMode = "self";
    else if ((targetMask & friendlyMask) && !(targetMask & ~(friendlyMask | TARGET_FLAG_UNIT)))
        targetMode = "friendly_unit";
    Json::array reagents;
    for (uint32 index = 0; index < MAX_SPELL_REAGENTS; ++index)
        if (info->Reagent[index] > 0 && info->ReagentCount[index])
        {
            uint32 itemId = uint32(info->Reagent[index]);
            reagents.emplace_back(Json::object{{"item_id", itemId}, {"count", info->ReagentCount[index]},
                {"current", player->GetItemCount(itemId, false)}});
        }
    Json::object facts{{"rank_chain_id", sSpellMgr->GetFirstSpellInChain(info->Id)},
        {"rank", sSpellMgr->GetSpellRank(info->Id)}, {"positive", true}, {"applies_aura", true},
        {"spell_specific", uint32(info->GetSpellSpecific())},
        {"area_aura", areaAura}, {"target_mode", targetMode}, {"explicit_target_mask", targetMask},
        {"effects", std::move(effects)}, {"power_type", info->PowerType},
        {"power_cost", info->CalcPowerCost(player, info->GetSchoolMask())},
        {"range_min", info->GetMinRange(true)}, {"range_max", info->GetMaxRange(true, player)},
        {"duration_ms", info->GetDuration()}, {"reagents", std::move(reagents)},
        {"source", "known_spell_info"}};
    std::string group = PerCasterBuffGroup(info);
    if (!group.empty())
        facts["exclusive_group"] = std::move(group);
    return facts;
}

bool HealingSpellEffect(SpellInfo const* info)
{
    return std::any_of(info->GetEffects().begin(), info->GetEffects().end(),
        [](SpellEffectInfo const& effect)
        {
            return effect.IsEffect(SPELL_EFFECT_HEAL) || effect.IsEffect(SPELL_EFFECT_HEAL_PCT)
                || effect.IsEffect(SPELL_EFFECT_HEAL_MAX_HEALTH) || effect.IsAura(SPELL_AURA_PERIODIC_HEAL)
                || effect.IsAura(SPELL_AURA_OBS_MOD_HEALTH);
        });
}

std::string CombatSpellTargetMode(SpellInfo const* info)
{
    uint32 mask = info->GetExplicitTargetMask();
    if (!mask)
        return info->IsTargetingArea() ? "self_area" : "self";
    if ((mask & TARGET_FLAG_UNIT_MASK) && !(mask & ~uint32(TARGET_FLAG_UNIT_MASK)))
        return "unit";
    return "other";
}

std::vector<Unit*> ObservedCombatTargets(Player* player, std::map<ObjectGuid, Unit*> const& observed)
{
    std::vector<Unit*> targets;
    std::set<ObjectGuid> added;
    auto add = [&targets, &added, &observed](ObjectGuid guid)
    {
        auto found = observed.find(guid);
        if (found != observed.end() && added.insert(guid).second)
            targets.push_back(found->second);
    };
    add(player->GetGUID());
    Group* group = player->GetGroup();
    if (group)
        add(group->GetLeaderGUID());
    if (Unit* victim = player->GetVictim())
        add(victim->GetGUID());
    // GUID order makes party references deterministic. Only units included in
    // this observation can contribute targets; selection alone is not intent.
    if (group)
    {
        for (auto const& [guid, member] : observed)
        {
            if (member == player || !member->IsPlayer() || !group->IsMember(guid))
                continue;
            if (Unit* victim = member->GetVictim())
                add(victim->GetGUID());
            for (uint32 slot = CURRENT_GENERIC_SPELL; slot < CURRENT_MAX_SPELL; ++slot)
            {
                Spell* spell = member->GetCurrentSpell(slot);
                if (!spell || spell->getState() == SPELL_STATE_FINISHED)
                    continue;
                SpellInfo const* info = spell->GetSpellInfo();
                if (info->IsPositive() || info->HasEffect(SPELL_EFFECT_TAMECREATURE))
                    continue;
                ObjectGuid target = spell->m_targets.GetUnitTargetGUID();
                auto found = observed.find(target);
                if (found != observed.end() && member->IsValidAttackTarget(found->second, info))
                    add(target);
            }
        }
        for (auto const& [guid, member] : observed)
            if (member->IsPlayer() && group->IsMember(guid))
                add(guid);
    }
    return targets;
}

Json::object CombatSpellFacts(Player* player, SpellInfo const* info, std::vector<Unit*> const& targets,
    bool includeChecks)
{
    Json::array checks;
    if (includeChecks)
        for (Unit* target : targets)
        {
            if (checks.size() == 6)
                break;
            SpellCastResult explicitResult = info->CheckExplicitTarget(player, target);
            SpellCastResult targetResult = info->CheckTarget(player, target, false);
            checks.emplace_back(Json::object{{"target_guid", std::to_string(target->GetGUID().GetRawValue())},
                {"explicit_target_ok", explicitResult == SPELL_CAST_OK}, {"target_ok", targetResult == SPELL_CAST_OK},
                {"explicit_target_result", uint32(explicitResult)}, {"target_result", uint32(targetResult)},
                {"base_range_min", player->GetSpellMinRangeForTarget(target, info)},
                {"base_range_max", player->GetSpellMaxRangeForTarget(target, info)},
                {"exact_range_ok", nullptr}, {"exact_castability", nullptr}});
        }
    uint32 included = uint32(checks.size());
    // These are partial target predicates and unmodified template facts. Do not
    // prepare a Spell or consume spell modifiers to predict normal cast success.
    return Json::object{{"source", "known_spell_info"}, {"positive", info->IsPositive()},
        {"healing_effect", HealingSpellEffect(info)}, {"target_mode", CombatSpellTargetMode(info)},
        {"explicit_target_mask", info->GetExplicitTargetMask()}, {"known_active", player->HasActiveSpell(info->Id)},
        {"power_type", int32(info->PowerType)}, {"base_cost", Json::object{{"flat", info->ManaCost},
            {"percent_base_resource", info->ManaCostPercentage}, {"per_second", info->ManaPerSecond}}},
        {"effective_cost", nullptr}, {"affordable", nullptr},
        {"gcd_remaining_ms", player->GetSpellHistory()->GetRemainingGlobalCooldown(info)},
        {"target_checks", std::move(checks)},
        {"target_checks_coverage", Json::object{{"total", targets.size()}, {"included", included},
            {"omitted", targets.size() - included}}}};
}

ApproachPoint ApproachPosition(WorldObject const* source)
{
    return {source->GetPositionX(), source->GetPositionY(), source->GetPositionZ()};
}

Json::object ApproachDestination(Position const& position)
{
    return {{"x", position.GetPositionX()}, {"y", position.GetPositionY()}, {"z", position.GetPositionZ()}};
}

std::optional<ApproachBox> ApproachObjectBox(GameObject const* source, double padding)
{
    auto model = sGameObjectDisplayInfoStore.LookupEntry(source->GetGOInfo()->displayId);
    if (!model)
        return std::nullopt;
    ApproachBox box{ApproachPosition(source), source->GetOrientation(), source->GetObjectScale(),
        model->minX, model->minY, model->minZ, model->maxX, model->maxY, model->maxZ, padding};
    return ApproachBoxValid(box) ? std::optional(box) : std::nullopt;
}

bool NormalGameObjectUseRange(Player* player, GameObject* object)
{
    return player && object && object->IsWithinDistInMap(player, object->GetInteractionDistance());
}

Json::object GameObjectInteractionState(Player* player, GameObject* object)
{
    Json::array reasons;
    if (!player || !player->IsInWorld() || player->IsBeingTeleported() || !player->IsAlive())
        reasons.push_back("character_not_ready");
    if (!object || !object->IsInWorld() || !object->isSpawned())
        reasons.push_back("target_not_spawned");
    if (player && object)
    {
        if (!object->IsInMap(player) || !object->InSamePhase(player) || !player->CanSeeOrDetect(object))
            reasons.push_back("target_not_visible");
        if (object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
            reasons.push_back("target_not_selectable");
        if (object->GetGoType() == GAMEOBJECT_TYPE_CHEST)
            reasons.push_back("use_loot");
        if (object->GetGoType() == GAMEOBJECT_TYPE_SPELL_FOCUS)
            reasons.push_back("spell_focus_requires_item_use");
        // This is the exact handler precheck, including native mover/vehicle/mount allowances.
        if (player->m_mover != player && !(player->IsOnVehicle(player->m_mover) || player->IsMounted())
            && !object->GetGOInfo()->IsUsableMounted())
            reasons.push_back("remote_controlled");
    }
    bool range = NormalGameObjectUseRange(player, object);
    if (!range)
        reasons.push_back("out_of_range");
    bool ready = reasons.empty();
    return {{"scope", "normal_gameobject_use_v1"}, {"source", "CMSG_GAMEOBJ_USE_prechecks"},
        {"ready", ready}, {"range_ready", range}, {"line_of_sight_required", false}, {"prechecks_only", true},
        {"reasons", std::move(reasons)}, {"next_action", ready ? Json::value(Json::object{{"type", "interact"},
            {"target_guid", std::to_string(object->GetGUID().GetRawValue())}}) : Json::value(nullptr)}};
}

bool ProspectiveGameObjectUseRange(Player* player, GameObject* object, ApproachPoint const& point)
{
    if (!player || !object || !object->IsInMap(player) || !object->InSamePhase(player) || !object->isSpawned()
        || object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) || !ApproachPointValid(point))
        return false;
    // GameObject::_IsWithinDist adds only the player's ordinary size and uses its scaled/oriented model bounds.
    float range = object->GetInteractionDistance() + player->GetObjectSize();
    return std::isfinite(range) && range >= 0
        && object->IsInRange3d(float(point.x), float(point.y), float(point.z), range);
}

bool ApproachSourceEligible(Player* player, WorldObject* source)
{
    if (!source || source == player || !source->IsInWorld() || !player->CanSeeOrDetect(source)
        || !player->IsWithinDistInMap(source, 80))
        return false;
    if (GameObject* object = source->ToGameObject())
        return object->isSpawned() && object->GetGoType() != GAMEOBJECT_TYPE_TRANSPORT
            && object->GetGoType() != GAMEOBJECT_TYPE_MO_TRANSPORT && ApproachObjectBox(object, 0).has_value();
    return source->IsUnit() || source->IsCorpse();
}

bool ApproachClearance(Player* player, WorldObject* source, ApproachPoint const& point)
{
    if (!source || !ApproachPointValid(point))
        return false;
    double self = player->GetCollisionRadius();
    if (GameObject* object = source->ToGameObject())
    {
        auto box = ApproachObjectBox(object, self + 0.5);
        return box && !ApproachBoxContains(*box, point)
            && !object->IsInRange3d(float(point.x), float(point.y), float(point.z), float(self + 0.5));
    }
    double radius = CollisionStandOff(source->GetCollisionRadius(), self);
    return std::isfinite(radius) && std::hypot(point.x - source->GetPositionX(), point.y - source->GetPositionY())
        >= radius - 0.02;
}

bool ApproachOtherPersonClearance(Player* player, Unit* other, ApproachPoint const& point)
{
    double selfTop = point.z + player->GetCollisionHeight();
    double otherBottom = other->GetPositionZ();
    double otherTop = otherBottom + other->GetCollisionHeight();
    if (!ApproachPointValid(point) || !std::isfinite(selfTop) || !std::isfinite(otherTop))
        return false;
    if (selfTop <= otherBottom || otherTop <= point.z)
        return true;
    return ApproachClearance(player, other, point);
}

bool ProspectiveApproachLOS(Player* player, WorldObject* target, ApproachPoint const& point)
{
    // IsWithinLOS adds the source object's height to its supplied destination Z.
    // Compensate once so the endpoint is the future player's actual eye position.
    float eyeZ = float(point.z) + player->GetCollisionHeight();
    return target->IsWithinLOS(float(point.x), float(point.y), eyeZ - target->GetCollisionHeight());
}

bool ProspectiveSpellFocusRange(Player* player, GameObject* focus, ApproachPoint const& point)
{
    if (!focus || focus->GetGoType() != GAMEOBJECT_TYPE_SPELL_FOCUS || !focus->isSpawned()
        || !focus->GetGOInfo()->spellFocus.focusId || !ApproachPointValid(point))
        return false;
    // GameObjectFocusCheck dispatches through GameObject::_IsWithinDist: the
    // actual scaled/rotated model bounds plus focus range and the caster's ordinary size. No LOS is required.
    float range = float(focus->GetGOInfo()->spellFocus.dist) + player->GetObjectSize();
    return std::isfinite(range) && range >= 0
        && focus->IsInRange3d(float(point.x), float(point.y), float(point.z), range);
}

void AddApproachFacts(Player* player, WorldObject* source, Json::object& facts)
{
    if (!ApproachSourceEligible(player, source))
        return;
    double self = player->GetCollisionRadius();
    Json::object geometry{{"scope", "native_approach_v1"}, {"source", "native_collision_model"},
        {"source_guid", std::to_string(source->GetGUID().GetRawValue())}, {"clearance_yards", 0.5},
        {"self_collision_radius", self}, {"path_verified", false}};
    if (GameObject* object = source->ToGameObject())
    {
        auto box = ApproachObjectBox(object, self + 0.5);
        if (!box)
            return;
        geometry["kind"] = "gameobject_model";
        geometry["model_bounds"] = Json::object{{"min_x", box->minX}, {"min_y", box->minY}, {"min_z", box->minZ},
            {"max_x", box->maxX}, {"max_y", box->maxY}, {"max_z", box->maxZ},
            {"scale", box->scale}, {"orientation", box->orientation}};
    }
    else
    {
        double radius = CollisionStandOff(source->GetCollisionRadius(), self);
        if (!std::isfinite(radius))
            return;
        geometry["kind"] = "unit_collision";
        geometry["target_collision_radius"] = source->GetCollisionRadius();
        geometry["stand_off_yards"] = radius;
    }
    facts["approach_geometry"] = std::move(geometry);
    facts["approach_action"] = Json::object{{"type", "move_to"},
        {"target_guid", std::to_string(source->GetGUID().GetRawValue())}, {"map_id", player->GetMapId()},
        {"x", source->GetPositionX()}, {"y", source->GetPositionY()}, {"z", source->GetPositionZ()}};
}

struct ApproachHazard
{
    ObjectGuid guid;
    uint32 entry = 0;
    std::string script;
    ApproachBox box;
    bool selfInside = false;
};

struct ApproachHazards
{
    std::vector<ApproachHazard> rows;
    uint32 total = 0;
    bool complete = true;
};

ApproachHazards KnownApproachHazards(Player* player)
{
    std::list<GameObject*> objects;
    auto check = [player](GameObject* object)
    {
        if (!object->isSpawned() || !player->CanSeeOrDetect(object))
            return false;
        auto const& script = sObjectMgr->GetScriptName(object->GetScriptId());
        return script == "go_flames" || script == "go_heat";
    };
    Acore::GameObjectListSearcher<decltype(check)> searcher(player, objects, check);
    Cell::VisitObjects(player, searcher, 90.0f);
    ApproachHazards result;
    result.total = uint32(objects.size());
    result.complete = objects.size() <= 64;
    for (GameObject* object : objects)
    {
        if (result.rows.size() == 64)
            break;
        auto box = ApproachObjectBox(object, 0.3);
        if (!box)
        {
            result.complete = false;
            continue;
        }
        result.rows.push_back({object->GetGUID(), object->GetEntry(),
            sObjectMgr->GetScriptName(object->GetScriptId()), *box,
            object->IsInRange3d(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ(), 0.3f)});
    }
    return result;
}

Json::object ApproachHazardFacts(ApproachHazards const& hazards)
{
    Json::array rows;
    for (auto const& hazard : hazards.rows)
        rows.emplace_back(Json::object{{"guid", std::to_string(hazard.guid.GetRawValue())},
            {"entry", hazard.entry}, {"script", hazard.script}, {"self_inside", hazard.selfInside},
            {"position", Json::object{
                {"x", hazard.box.center.x}, {"y", hazard.box.center.y}, {"z", hazard.box.center.z}}},
            {"model_bounds", Json::object{{"min_x", hazard.box.minX}, {"min_y", hazard.box.minY},
                {"min_z", hazard.box.minZ}, {"max_x", hazard.box.maxX}, {"max_y", hazard.box.maxY},
                {"max_z", hazard.box.maxZ}, {"scale", hazard.box.scale},
                {"orientation", hazard.box.orientation}, {"damage_padding_yards", hazard.box.padding}}}});
    bool inside = std::any_of(hazards.rows.begin(), hazards.rows.end(), [](ApproachHazard const& hazard)
    {
        return hazard.selfInside;
    });
    return {{"scope", "visible_known_scripted_heat"}, {"hazards", std::move(rows)},
        {"self_inside_known_heat", inside},
        {"coverage", Json::object{{"total", hazards.total}, {"included", hazards.rows.size()},
            {"complete", hazards.complete}, {"limit", 64}}},
        {"meaning", "Known go_flames/go_heat model footprints only. Cooking-fire type and linked traps alone "
            "do not imply damage. Raw waypoints remain direct control; approach paths avoid these footprints."}};
}

bool ApproachPathSafe(Player* player, Movement::PointsArray const& path, ApproachHazards const& hazards)
{
    if (!hazards.complete || path.size() < 2 || path.size() > 1024)
        return false;
    std::vector<ApproachPoint> points;
    for (auto const& point : path)
        points.push_back({point.x, point.y, point.z});
    std::vector<ApproachBox> boxes;
    for (auto const& hazard : hazards.rows)
    {
        boxes.push_back(hazard.box);
        if (GameObject* object = player->GetMap()->GetGameObject(hazard.guid))
            if (object->IsInRange3d(path.back().x, path.back().y, path.back().z, 0.3f))
                return false;
    }
    return ApproachPathAvoidsBoxes(points, boxes);
}

bool CarriedItem(Player const* player, Item const* item)
{
    if (!item || item->GetOwnerGUID() != player->GetGUID())
        return false;
    uint8 bag = item->GetBagSlot();
    uint8 slot = item->GetSlot();
    return (bag == INVENTORY_SLOT_BAG_0 && slot < INVENTORY_SLOT_ITEM_END)
        || (bag >= INVENTORY_SLOT_BAG_START && bag < INVENTORY_SLOT_BAG_END
            && player->GetBagByPos(bag) && slot < player->GetBagByPos(bag)->GetBagSize());
}

struct CookingRecipe
{
    SpellInfo const* spell = nullptr;
    uint32 output = 0;
    uint32 count = 0;
    std::string unsupported = "unsupported_cooking_recipe";
};

CookingRecipe ReviewedCookingRecipe(SpellInfo const* info)
{
    CookingRecipe result;
    if (!info || !info->IsAbilityOfSkillType(SKILL_COOKING) || info->IsPassive() || info->IsChanneled()
        || info->GetExplicitTargetMask() || info->IsTargetingArea() || info->ProcFlags || info->Mechanic)
        return result;
    auto scripts = sObjectMgr->GetSpellScriptsBounds(info->Id);
    if (scripts.first != scripts.second)
        return result;
    for (int32 link : {int32(info->Id), -int32(info->Id), int32(info->Id + SPELL_LINK_HIT),
        int32(info->Id + SPELL_LINK_AURA), -int32(info->Id + SPELL_LINK_AURA)})
        if (sSpellMgr->GetSpellLinked(link))
            return result;
    for (auto const& effect : info->GetEffects())
    {
        if (!effect.IsEffect())
            continue;
        if (effect.TargetA.GetTarget() != TARGET_UNIT_CASTER || effect.TargetB.GetTarget()
            || effect.TriggerSpell || effect.ChainTarget || effect.Mechanic || effect.ApplyAuraName
            || effect.IsTargetingArea() || effect.IsAreaAuraEffect() || effect.HasRadius()
            || effect.Amplitude || effect.MiscValueB)
            return result;
        if (effect.IsEffect(SPELL_EFFECT_CREATE_ITEM))
        {
            ItemTemplate const* output = sObjectMgr->GetItemTemplate(effect.ItemType);
            if (result.output || !output || effect.DieSides < 0 || effect.DieSides > 1 || effect.MiscValue)
                return result;
            int32 count = effect.CalcValue();
            if (count < 0 || (effect.BasePoints < 0 && (effect.RealPointsPerLevel || effect.PointsPerComboPoint)))
                return result;
            result.output = effect.ItemType;
            // Normal DoCreateItem also turns a deterministic zero into one item before its stack-size clamp.
            result.count = std::clamp<uint32>(uint32(count), 1, output->GetMaxStackSize());
        }
        else if (!effect.IsEffect(SPELL_EFFECT_KILL_CREDIT) || effect.MiscValue <= 0 || effect.ItemType)
            return result;
    }
    if (result.output)
    {
        result.spell = info;
        result.unsupported.clear();
    }
    return result;
}

Json::array CookingQuestObjectives(Player* player, SpellInfo const* info)
{
    std::set<uint32> credits;
    if (info)
        for (auto const& effect : info->GetEffects())
            if (effect.IsEffect(SPELL_EFFECT_KILL_CREDIT) && effect.MiscValue > 0)
                credits.insert(uint32(effect.MiscValue));
    Json::array result;
    for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        if (uint32 id = player->GetQuestSlotQuestId(slot))
            if (Quest const* quest = sObjectMgr->GetQuestTemplate(id))
                for (uint8 index = 0; index < QUEST_OBJECTIVES_COUNT; ++index)
                    if (quest->RequiredNpcOrGo[index] > 0
                        && credits.contains(uint32(quest->RequiredNpcOrGo[index])))
                    {
                        uint32 current = player->GetQuestSlotCounter(slot, index);
                        uint32 required = quest->RequiredNpcOrGoCount[index];
                        result.emplace_back(Json::object{{"quest_id", id}, {"title", quest->GetTitle()},
                            {"index", index}, {"target_entry", uint32(quest->RequiredNpcOrGo[index])},
                            {"current", current}, {"required", required}, {"complete", current >= required},
                            {"source", "native_quest_objective_counter"}});
                    }
    return result;
}

Json::object CookingFocusFacts(Player* player, uint32 required)
{
    Json::object result{{"required_id", required}, {"ready", !required}, {"nearby", Json::array{}},
        {"source", "normal_spell_focus_range"}, {"nearby_total", 0}, {"nearby_omitted", 0}};
    if (!required)
        return result;
    std::list<GameObject*> objects;
    auto check = [required](GameObject* go)
    {
        return go->GetGoType() == GAMEOBJECT_TYPE_SPELL_FOCUS && go->isSpawned()
            && go->GetGOInfo()->spellFocus.focusId == required;
    };
    Acore::GameObjectListSearcher<decltype(check)> searcher(player, objects, check);
    Cell::VisitObjects(player, searcher, player->GetVisibilityRange());
    std::vector<GameObject*> ordered(objects.begin(), objects.end());
    std::sort(ordered.begin(), ordered.end(), [player](GameObject* a, GameObject* b)
    {
        return player->GetDistance(a) < player->GetDistance(b);
    });
    Json::array nearby;
    bool ready = false;
    Acore::GameObjectFocusCheck inRange(player, required);
    for (GameObject* go : ordered)
    {
        bool usable = inRange(go);
        ready = ready || usable;
        if (nearby.size() < 8)
        {
            Json::object facts{{"guid", std::to_string(go->GetGUID().GetRawValue())},
                {"name", go->GetName()}, {"distance", player->GetDistance(go)},
                {"range_yards", go->GetGOInfo()->spellFocus.dist}, {"in_range", usable},
                {"approach_note", "Remain within the fire's focus range; do not move into its center. "
                    "Approach actions resolve a normal collision-cleared path at execution."}};
            AddApproachFacts(player, go, facts);
            nearby.emplace_back(std::move(facts));
        }
    }
    result["ready"] = ready;
    result["nearby_total"] = ordered.size();
    result["nearby_omitted"] = ordered.size() - nearby.size();
    result["nearby"] = std::move(nearby);
    return result;
}

Json::object CookingDifficultyFacts(Player* player, SpellInfo const* info)
{
    uint32 value = player->GetPureSkillValue(SKILL_COOKING);
    uint32 maximum = player->GetPureMaxSkillValue(SKILL_COOKING);
    Json::object result{{"scope", "cooking_skill_difficulty_v1"}, {"source", "skill_line_ability_dbc"},
        {"status", "unknown"}, {"color", nullptr}, {"reason", "missing_cooking_skill_line_record"},
        {"skill_id", uint32(SKILL_COOKING)}, {"skill_basis", "base_skill"}, {"skill_value", value},
        {"effective_skill_value", player->GetSkillValue(SKILL_COOKING)}, {"max_skill_value", maximum},
        {"at_skill_cap", player->HasSkill(SKILL_COOKING) && maximum && value >= maximum},
        {"yellow_at", nullptr}, {"green_at", nullptr}, {"grey_at", nullptr},
        {"dbc_min_skill_line_rank", nullptr}, {"source_record_ids", Json::array{}},
        {"matching_records", uint32(0)}, {"thresholds_collapsed", false}};
    if (!info)
        return result;
    auto bounds = sSpellMgr->GetSkillLineAbilityMapBounds(info->Id);
    std::optional<std::tuple<uint32, uint32, uint32>> thresholds;
    bool ambiguous = false;
    uint32 matching = 0;
    for (auto entry = bounds.first; entry != bounds.second; ++entry)
    {
        SkillLineAbilityEntry const* row = entry->second;
        if (!row || row->SkillLine != SKILL_COOKING || row->Spell != info->Id
            || (row->RaceMask && !(row->RaceMask & player->getRaceMask()))
            || (row->ClassMask && !(row->ClassMask & player->getClassMask())))
            continue;
        ++matching;
        auto band = std::tuple{row->MinSkillLineRank, row->TrivialSkillLineRankLow, row->TrivialSkillLineRankHigh};
        if (thresholds && *thresholds != band)
            ambiguous = true;
        else if (!thresholds)
            thresholds = band;
        if (result.at("source_record_ids").as_array().size() < 16)
            result.at("source_record_ids").as_array().emplace_back(row->ID);
    }
    result["matching_records"] = matching;
    if (!thresholds)
        return result;
    if (ambiguous || matching > 16)
    {
        result["reason"] = ambiguous ? "ambiguous_cooking_skill_line_records" : "too_many_cooking_skill_line_records";
        return result;
    }
    auto [minimum, yellow, grey] = *thresholds;
    result["dbc_min_skill_line_rank"] = minimum; // DBC ability metadata, not a recipe-learning requirement.
    result["yellow_at"] = yellow;
    result["grey_at"] = grey;
    if (grey < yellow)
    {
        result["reason"] = "invalid_cooking_difficulty_thresholds";
        return result;
    }
    uint32 green = yellow + (grey - yellow) / 2;
    result["green_at"] = green;
    result["thresholds_collapsed"] = grey == yellow;
    if (!player->HasSkill(SKILL_COOKING))
    {
        result["reason"] = "cooking_not_learned";
        return result;
    }
    // Derived base-skill difficulty bands, not a client observation or a skill-up probability.
    // At equal thresholds, the normal orange/grey boundary has no yellow or green interval.
    result["color"] = value >= grey ? "grey" : value >= green ? "green" : value >= yellow ? "yellow" : "orange";
    result["status"] = "known";
    result["reason"] = nullptr;
    return result;
}

Json::object CookingRecipeFacts(Player* player, SpellInfo const* info, Json::object focus)
{
    CookingRecipe recipe = ReviewedCookingRecipe(info);
    Json::array reasons;
    if (!recipe.spell)
        reasons.emplace_back(recipe.unsupported);
    if (!player->HasSkill(SKILL_COOKING))
        reasons.emplace_back("cooking_not_learned");
    if (!player->HasActiveSpell(info->Id))
        reasons.emplace_back("recipe_not_known");
    if (!player->IsAlive())
        reasons.emplace_back("dead");
    if (player->m_mover != player || player->IsBeingTeleported())
        reasons.emplace_back("character_not_ready");
    if (player->GetTradeData())
        reasons.emplace_back("trade_active");
    if (player->IsInCombat() && !info->CanBeUsedInCombat())
        reasons.emplace_back("not_usable_in_combat");
    if (player->isMoving())
        reasons.emplace_back("must_stop_to_craft");
    if (player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty())
        reasons.emplace_back("spell_in_progress");
    if (player->GetSpellHistory()->HasCooldown(info))
        reasons.emplace_back("spell_cooldown");
    if (player->GetSpellHistory()->HasGlobalCooldown(info))
        reasons.emplace_back("global_cooldown");
    if (!player->CanExecutePendingSpellCastRequest(info))
        reasons.emplace_back("spell_not_ready");
    if (!focus.at("ready").as_bool())
        reasons.emplace_back("required_spell_focus_missing");
    auto itemName = [](uint32 entry)
    {
        ItemTemplate const* item = sObjectMgr->GetItemTemplate(entry);
        return item ? item->Name1 : std::string{};
    };
    Json::array reagents;
    for (uint8 index = 0; index < MAX_SPELL_REAGENTS; ++index)
        if (info->Reagent[index] > 0 && info->ReagentCount[index])
        {
            uint32 entry = uint32(info->Reagent[index]);
            uint32 current = player->GetItemCount(entry, false);
            reagents.emplace_back(Json::object{{"item_id", entry}, {"name", itemName(entry)},
                {"required", info->ReagentCount[index]}, {"current", current}});
            if (!player->CanNoReagentCast(info) && current < info->ReagentCount[index])
                reasons.emplace_back("missing_reagent");
        }
    Json::array tools;
    Json::array categories;
    for (uint8 index = 0; index < 2; ++index)
    {
        if (uint32 entry = info->Totem[index])
        {
            uint32 current = player->GetItemCount(entry, false);
            tools.emplace_back(Json::object{{"item_id", entry}, {"name", itemName(entry)},
                {"required", 1}, {"current", current}});
            if (!current)
                reasons.emplace_back("missing_tool");
        }
        if (uint32 category = info->TotemCategory[index])
        {
            bool present = player->HasItemTotemCategory(category);
            categories.emplace_back(Json::object{{"category_id", category}, {"present", present}});
            if (!present)
                reasons.emplace_back("missing_tool_category");
        }
    }
    Json::value output = nullptr;
    if (recipe.spell)
    {
        output = Json::object{{"item_id", recipe.output}, {"name", itemName(recipe.output)}, {"count", recipe.count}};
        ItemPosCountVec destination;
        if (player->CanStoreNewItem(NULL_BAG, NULL_SLOT, destination, recipe.output, recipe.count) != EQUIP_ERR_OK)
            reasons.emplace_back("output_cannot_be_stored");
    }
    Json::array objectives = CookingQuestObjectives(player, info);
    bool ready = recipe.spell && reasons.empty();
    Json::object result{{"spell_id", info->Id}, {"name", info->SpellName[0]}, {"supported", recipe.spell != nullptr},
        {"known", player->HasActiveSpell(info->Id)}, {"output", std::move(output)},
        {"reagents", std::move(reagents)}, {"tools", std::move(tools)}, {"tool_categories", std::move(categories)},
        {"focus", std::move(focus)}, {"ready", ready}, {"reasons", std::move(reasons)},
        {"quest_relevant", !objectives.empty()}, {"quest_objectives", std::move(objectives)},
        {"difficulty", CookingDifficultyFacts(player, info)},
        {"base_cast_time_ms", info->CastTimeEntry ? info->CastTimeEntry->CastTime : 0},
        {"cooldown_ms", player->GetSpellHistory()->GetRemainingCooldown(info)}, {"readiness", "partial_native_checks"},
        {"exact_castability", nullptr}, {"next_action", nullptr}};
    if (ready)
        result["next_action"] = Json::object{{"type", "craft_recipe"}, {"spell_id", info->Id}};
    return result;
}

uint32 CookingLearnedRecipe(ItemTemplate const* info)
{
    if (!info || info->Class != ITEM_CLASS_RECIPE || info->SubClass != ITEM_SUBCLASS_COOKING_RECIPE
        || info->InventoryType != INVTYPE_NON_EQUIP || info->ScriptId || info->Spells[0].SpellId != 483
        || info->Spells[0].SpellTrigger != ITEM_SPELLTRIGGER_ON_USE || info->Spells[1].SpellId <= 0
        || info->Spells[1].SpellTrigger != ITEM_SPELLTRIGGER_LEARN_SPELL_ID)
        return 0;
    for (uint8 index = 2; index < MAX_ITEM_PROTO_SPELLS; ++index)
        if (info->Spells[index].SpellId)
            return 0;
    uint32 recipe = uint32(info->Spells[1].SpellId);
    return ReviewedCookingRecipe(sSpellMgr->GetSpellInfo(recipe)).spell ? recipe : 0;
}

Json::object CookingBookOpenState(Player* player, Item* item)
{
    ItemTemplate const* info = item ? item->GetTemplate() : nullptr;
    bool supported = info && (info->ItemId == 46809 || info->ItemId == 46810)
        && info->Class == ITEM_CLASS_RECIPE && info->SubClass == ITEM_SUBCLASS_JUNK
        && info->InventoryType == INVTYPE_NON_EQUIP && info->HasFlag(ITEM_FLAG_HAS_LOOT)
        && !info->ScriptId && !info->LockID;
    Json::array reasons;
    if (!supported)
        reasons.emplace_back("unsupported_cooking_book");
    if (!CarriedItem(player, item))
        reasons.emplace_back("item_not_carried");
    if (!player->IsAlive())
        reasons.emplace_back("dead");
    if (player->m_mover != player || player->IsBeingTeleported())
        reasons.emplace_back("character_not_ready");
    if (player->GetTradeData() || (item && item->IsInTrade()))
        reasons.emplace_back("trade_active");
    if (item && item->IsWrapped())
        reasons.emplace_back("wrapped_item_not_supported");
    if (item && !item->GetCount())
        reasons.emplace_back("empty_item_stack");
    if (item && player->CanUseItem(item) != EQUIP_ERR_OK)
        reasons.emplace_back("item_eligibility_failed");
    if (player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty())
        reasons.emplace_back("spell_in_progress");
    bool ready = supported && reasons.empty();
    return {{"scope", "cooking_cookbook_open_v1"}, {"supported", supported}, {"ready", ready},
        {"reasons", std::move(reasons)}, {"next_action", ready ? Json::value(Json::object{{"type", "open_item"},
            {"item_guid", std::to_string(item->GetGUID().GetRawValue())}}) : Json::value(nullptr)}};
}

struct ConsumableUse
{
    SpellInfo const* spell = nullptr;
    uint8 slot = 0;
    bool health = false;
    bool power = false;
    bool aura = false;
    bool homeBind = false;
    bool questNet = false;
    uint32 learnRecipeSpell = 0;
    std::vector<std::string> utilityEffects;
    std::string unsupported = "unsupported_item_family";
};

SelfDrinkEffectFacts DrinkEffectFacts(SpellEffectInfo const& effect)
{
    return {effect.IsEffect(SPELL_EFFECT_APPLY_AURA), effect.IsAura(SPELL_AURA_MOD_POWER_REGEN),
        effect.IsAura(SPELL_AURA_PERIODIC_DUMMY),
        effect.TargetA.GetTarget() == TARGET_UNIT_CASTER && !effect.TargetB.GetTarget(),
        effect.IsTargetingArea() || effect.IsAreaAuraEffect() || effect.TriggerSpell || effect.ChainTarget
            || effect.Mechanic || effect.HasRadius() || effect.MiscValueB,
        effect.BasePoints, effect.DieSides, effect.MiscValue, effect.Amplitude};
}

char const* SelfUtilityAuraName(SpellEffectInfo const& effect)
{
    if (!effect.IsEffect(SPELL_EFFECT_APPLY_AURA) || effect.Amplitude || effect.HasRadius()
        || effect.MiscValueB || effect.DieSides < 0)
        return "";
    bool flagAura = effect.IsAura(SPELL_AURA_WATER_BREATHING) || effect.IsAura(SPELL_AURA_WATER_WALK)
        || effect.IsAura(SPELL_AURA_FEATHER_FALL);
    if (effect.BasePoints < 0 && !(flagAura && effect.BasePoints == -1 && effect.DieSides == 1))
        return "";
    // These direct, non-periodic aura handlers do not execute TriggerSpell.
    // A nonzero field is separately restricted to this item's crafting recipe.
    switch (effect.ApplyAuraName)
    {
        case SPELL_AURA_MOD_INCREASE_SWIM_SPEED: return "swim_speed";
        case SPELL_AURA_WATER_BREATHING: return "water_breathing";
        case SPELL_AURA_MOD_INCREASE_SPEED: return "movement_speed";
        case SPELL_AURA_WATER_WALK: return "water_walking";
        case SPELL_AURA_FEATHER_FALL: return "slow_fall";
        case SPELL_AURA_MOD_INVISIBILITY: return "invisibility";
        case SPELL_AURA_MOD_INVISIBILITY_DETECT: return "invisibility_detection";
        case SPELL_AURA_MOD_STAT: return "stat_bonus";
        case SPELL_AURA_MOD_RESISTANCE: return "armor_or_resistance";
        case SPELL_AURA_MOD_ATTACK_POWER: return "attack_power";
        case SPELL_AURA_MOD_RANGED_ATTACK_POWER: return "ranged_attack_power";
        case SPELL_AURA_MOD_MELEE_HASTE: return "melee_haste";
        case SPELL_AURA_MOD_RANGED_HASTE: return "ranged_haste";
        default: return "";
    }
}

bool ReviewedConsumableRecipe(uint32 spellId, uint32 itemId)
{
    SpellInfo const* recipe = sSpellMgr->GetSpellInfo(spellId);
    if (!recipe)
        return false;
    uint32 createEffects = 0;
    for (auto const& effect : recipe->GetEffects())
    {
        if (!effect.IsEffect())
            continue;
        if (!effect.IsEffect(SPELL_EFFECT_CREATE_ITEM) || effect.ItemType != itemId || effect.TriggerSpell)
            return false;
        ++createEffects;
    }
    // Some elixirs retain a CREATE_ITEM recipe ID in an otherwise unused
    // aura field. This verifies the metadata; the recipe is never dispatched.
    return createEffects == 1;
}

bool ReviewedHearthstoneSpell(SpellInfo const* spell)
{
    if (!spell || spell->Id != 8690 || !spell->CastTimeEntry || spell->CastTimeEntry->CastTime != 10000
        || spell->SpellFamilyName != SPELLFAMILY_GENERIC || spell->SpellFamilyFlags[0]
        || spell->SpellFamilyFlags[1] || spell->SpellFamilyFlags[2] || spell->Effects[EFFECT_2].IsEffect())
        return false;
    for (auto const& effect : spell->GetEffects())
        if (effect.IsEffect() && (effect.TriggerSpell || effect.ChainTarget || effect.Mechanic
            || effect.IsTargetingArea() || effect.IsAreaAuraEffect() || effect.HasRadius()
            || effect.ApplyAuraName || effect.Amplitude || effect.MiscValue || effect.MiscValueB))
            return false;
    auto const& teleport = spell->Effects[EFFECT_0];
    auto const& script = spell->Effects[EFFECT_1];
    // The ordinary Hearthstone has one home destination plus its exact stock
    // secondary script effect. This does not permit arbitrary item teleports.
    return teleport.IsEffect(SPELL_EFFECT_TELEPORT_UNITS) && teleport.TargetA.GetTarget() == TARGET_UNIT_CASTER
        && teleport.TargetB.GetTarget() == TARGET_DEST_HOME && teleport.BasePoints == -1
        && teleport.DieSides == 1 && script.IsEffect(SPELL_EFFECT_SCRIPT_EFFECT)
        && script.TargetA.GetTarget() == TARGET_UNIT_CASTER && !script.TargetB.GetTarget()
        && script.BasePoints == 0 && script.DieSides == 0;
}

ConsumableUse SelfConsumableUse(Item const* item)
{
    ConsumableUse result;
    if (!item)
        return result;
    ItemTemplate const* info = item->GetTemplate();
    uint32 cookingRecipe = CookingLearnedRecipe(info);
    bool hearthstone = info->ItemId == 6948 && info->Class == ITEM_CLASS_MISC
        && info->SubClass == ITEM_SUBCLASS_JUNK && info->InventoryType == INVTYPE_NON_EQUIP;
    bool questNet = info->ItemId == 23654 && info->Class == ITEM_CLASS_QUEST
        && info->InventoryType == INVTYPE_NON_EQUIP;
    if (!hearthstone && !cookingRecipe && !questNet && (info->Class != ITEM_CLASS_CONSUMABLE
        || (info->SubClass != ITEM_SUBCLASS_POTION && info->SubClass != ITEM_SUBCLASS_FOOD
            && info->SubClass != ITEM_SUBCLASS_ELIXIR && info->SubClass != ITEM_SUBCLASS_FLASK)
        || info->InventoryType != INVTYPE_NON_EQUIP))
        return result;
    result.unsupported = "scripted_item_not_supported";
    if (info->ScriptId)
        return result;
    result.unsupported = "on_use_enchantment_not_supported";
    for (uint8 slot = 0; slot < MAX_ENCHANTMENT_SLOT; ++slot)
        if (auto enchant = sSpellItemEnchantmentStore.LookupEntry(item->GetEnchantmentId(EnchantmentSlot(slot))))
            for (uint8 effect = 0; effect < MAX_SPELL_ITEM_ENCHANTMENT_EFFECTS; ++effect)
                if (enchant->type[effect] == ITEM_ENCHANTMENT_TYPE_USE_SPELL)
                    return result;
    result.unsupported = "single_on_use_spell_required";
    uint32 spellId = cookingRecipe ? 483 : 0;
    for (uint8 slot = 0; !cookingRecipe && slot < MAX_ITEM_PROTO_SPELLS; ++slot)
        if (info->Spells[slot].SpellId)
        {
            // Exclude equip, chance-on-hit, learning and secondary spells too.
            if (spellId || info->Spells[slot].SpellId < 0
                || info->Spells[slot].SpellTrigger != ITEM_SPELLTRIGGER_ON_USE)
                return result;
            spellId = uint32(info->Spells[slot].SpellId);
            result.slot = slot;
        }
    SpellInfo const* spell = sSpellMgr->GetSpellInfo(spellId);
    result.unsupported = "reviewed_self_consumable_spell_required";
    if (questNet)
    {
        result.unsupported = "reviewed_quest_item_spell_required";
        if (!spell)
            return result;
        auto scripts = sObjectMgr->GetSpellScriptsBounds(spellId);
        std::string_view scriptName;
        if (scripts.first != scripts.second)
            scriptName = sObjectMgr->GetScriptName(scripts.first->second);
        auto const& dummy = spell->Effects[EFFECT_0];
        auto const& activate = spell->Effects[EFFECT_1];
        QuestNetUseFacts facts{info->ItemId, info->Class, info->InventoryType, spell->Id,
            spell->RequiresSpellFocus, uint32(std::distance(scripts.first, scripts.second)),
            scriptName,
            !spell->GetExplicitTargetMask(),
            dummy.IsEffect(SPELL_EFFECT_DUMMY) && dummy.TargetA.GetTarget() == TARGET_GAMEOBJECT_NEARBY_ENTRY
                && !dummy.TargetB.GetTarget() && !dummy.TriggerSpell,
            activate.IsEffect(SPELL_EFFECT_ACTIVATE_OBJECT)
                && activate.TargetA.GetTarget() == TARGET_GAMEOBJECT_NEARBY_ENTRY
                && !activate.TargetB.GetTarget() && !activate.TriggerSpell && activate.MiscValue == 15,
            spell->Effects[EFFECT_2].IsEffect(),
            spell->IsPassive() || spell->IsChanneled() || spell->ProcFlags};
        if (!ReviewedQuestNetUse(facts))
            return result;
        Quest const* quest = sObjectMgr->GetQuestTemplate(9452);
        if (!quest || quest->GetSrcItemId() != info->ItemId)
            return result;
        for (int32 link : {int32(spellId), -int32(spellId), int32(spellId + SPELL_LINK_HIT),
            int32(spellId + SPELL_LINK_AURA), -int32(spellId + SPELL_LINK_AURA)})
            if (sSpellMgr->GetSpellLinked(link))
                return result;
        result.spell = spell;
        result.questNet = true;
        result.unsupported.clear();
        return result;
    }
    if (cookingRecipe)
    {
        // Normal item spell 483 derives its learned spell from template slot 1.
        // The caller never selects a new spell or grants profession knowledge.
        auto scripts = sObjectMgr->GetSpellScriptsBounds(483);
        if (scripts.first != scripts.second)
            return result;
        for (int32 link : {int32(483), -int32(483), int32(483 + SPELL_LINK_HIT),
            int32(483 + SPELL_LINK_AURA), -int32(483 + SPELL_LINK_AURA)})
            if (sSpellMgr->GetSpellLinked(link))
                return result;
        if (spell && !spell->IsPassive() && !spell->IsChanneled() && !spell->ProcFlags
            && !spell->IsTargetingArea() && spell->Effects[EFFECT_0].IsEffect(SPELL_EFFECT_LEARN_SPELL)
            && !spell->Effects[EFFECT_1].IsEffect() && !spell->Effects[EFFECT_2].IsEffect())
        {
            result.spell = spell;
            result.learnRecipeSpell = cookingRecipe;
            result.unsupported.clear();
        }
        return result;
    }
    if (!spell || !spell->IsPositive() || spell->IsPassive() || spell->IsChanneled()
        || spell->GetExplicitTargetMask() || spell->IsTargetingArea() || spell->ProcFlags || spell->Mechanic)
        return result;
    auto scripts = sObjectMgr->GetSpellScriptsBounds(spellId);
    bool reviewedDrink = false;
    if (scripts.first != scripts.second)
    {
        auto script = scripts.first;
        std::string const& name = sObjectMgr->GetScriptName(script->second);
        uint32 count = uint32(std::distance(scripts.first, scripts.second));
        bool genericFamily = spell->SpellFamilyName == SPELLFAMILY_GENERIC && !spell->SpellFamilyFlags[0]
            && !spell->SpellFamilyFlags[1] && !spell->SpellFamilyFlags[2];
        reviewedDrink = ReviewedSelfDrink(name, count, info->SubClass == ITEM_SUBCLASS_FOOD, genericFamily,
            DrinkEffectFacts(spell->Effects[EFFECT_0]), DrinkEffectFacts(spell->Effects[EFFECT_1]),
            spell->Effects[EFFECT_2].IsEffect());
    }
    if (scripts.first != scripts.second && !reviewedDrink)
        return result;
    for (int32 link : {int32(spellId), -int32(spellId), int32(spellId + SPELL_LINK_HIT),
        int32(spellId + SPELL_LINK_AURA), -int32(spellId + SPELL_LINK_AURA)})
        if (sSpellMgr->GetSpellLinked(link))
            return result;
    if (hearthstone)
    {
        if (ReviewedHearthstoneSpell(spell))
        {
            result.spell = spell;
            result.homeBind = true;
            result.unsupported.clear();
        }
        return result;
    }
    for (auto const& effect : spell->GetEffects())
    {
        if (!effect.IsEffect())
            continue;
        std::string utility = info->SubClass == ITEM_SUBCLASS_FOOD ? "" : SelfUtilityAuraName(effect);
        if (effect.TargetA.GetTarget() != TARGET_UNIT_CASTER || effect.TargetB.GetTarget()
            || effect.IsTargetingArea() || effect.IsAreaAuraEffect() || effect.ChainTarget || effect.Mechanic
            || (effect.TriggerSpell && (utility.empty()
                || !ReviewedConsumableRecipe(effect.TriggerSpell, info->ItemId)))
            || (effect.BasePoints < 0 && utility.empty() && !(reviewedDrink && effect.EffectIndex == EFFECT_0)))
            return result;
        if (!utility.empty())
        {
            if (std::find(result.utilityEffects.begin(), result.utilityEffects.end(), utility)
                == result.utilityEffects.end())
                result.utilityEffects.push_back(utility);
            result.aura = true;
        }
        else if (effect.IsEffect(SPELL_EFFECT_HEAL) || effect.IsEffect(SPELL_EFFECT_HEAL_PCT))
            result.health = true;
        else if ((effect.IsEffect(SPELL_EFFECT_ENERGIZE) || effect.IsEffect(SPELL_EFFECT_ENERGIZE_PCT))
            && effect.MiscValue == POWER_MANA)
            result.power = true;
        else if (effect.IsEffect(SPELL_EFFECT_APPLY_AURA))
        {
            if (effect.IsAura(SPELL_AURA_MOD_REGEN) || effect.IsAura(SPELL_AURA_PERIODIC_HEAL)
                || effect.IsAura(SPELL_AURA_OBS_MOD_HEALTH))
                result.health = true;
            else if ((effect.IsAura(SPELL_AURA_MOD_POWER_REGEN) || effect.IsAura(SPELL_AURA_PERIODIC_ENERGIZE)
                || effect.IsAura(SPELL_AURA_OBS_MOD_POWER)) && effect.MiscValue == POWER_MANA)
                result.power = true;
            // Only the exact reviewed drink pair permits a timing dummy.
            else if (!reviewedDrink || effect.EffectIndex != EFFECT_1
                || !effect.IsAura(SPELL_AURA_PERIODIC_DUMMY))
                return result;
            result.aura = true;
        }
        else
            return result;
    }
    if (result.health || result.power || !result.utilityEffects.empty())
    {
        result.spell = spell;
        result.unsupported.clear();
    }
    return result;
}

Json::object ItemUseState(Player* player, Item* item)
{
    ConsumableUse use = SelfConsumableUse(item);
    GameObject* questFocus = use.questNet ? player->FindNearestGameObject(181616, 3.0f) : nullptr;
    bool questFocusReady = questFocus && questFocus->GetGoType() == GAMEOBJECT_TYPE_SPELL_FOCUS
        && questFocus->GetGOInfo()->spellFocus.focusId == 1369 && questFocus->isSpawned()
        && !questFocus->GetRespawnTime() && questFocus->IsInMap(player)
        && questFocus->InSamePhase(player) && player->CanSeeOrDetect(questFocus);
    Json::array reasons;
    if (!use.spell)
        reasons.emplace_back(use.unsupported);
    else
    {
        if (!CarriedItem(player, item))
            reasons.emplace_back("item_not_carried");
        if (!item->GetCount())
            reasons.emplace_back("empty_item_stack");
        if (!player->IsAlive())
            reasons.emplace_back("dead");
        if (player->CanUseItem(item) != EQUIP_ERR_OK)
            reasons.emplace_back("item_eligibility_failed");
        if (item->IsInTrade() || player->GetTradeData())
            reasons.emplace_back("trade_active");
        if (player->m_mover != player || player->IsBeingTeleported())
            reasons.emplace_back("character_not_ready");
        if (player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty())
            reasons.emplace_back("spell_in_progress");
        if (player->GetSpellHistory()->HasCooldown(use.spell, item->GetEntry()))
            reasons.emplace_back("item_cooldown");
        if (player->GetSpellHistory()->HasGlobalCooldown(use.spell))
            reasons.emplace_back("global_cooldown");
        if (!player->CanExecutePendingSpellCastRequest(use.spell))
            reasons.emplace_back("spell_not_ready");
        if (player->IsInCombat() && !use.spell->CanBeUsedInCombat())
            reasons.emplace_back("not_usable_in_combat");
        if (player->isMoving() && item->GetTemplate()->Class == ITEM_CLASS_CONSUMABLE
            && item->GetTemplate()->SubClass == ITEM_SUBCLASS_FOOD)
            reasons.emplace_back("must_stop_to_eat_or_drink");
        if (use.learnRecipeSpell && player->HasSpell(use.learnRecipeSpell))
            reasons.emplace_back("recipe_already_known");
        if (use.homeBind && player->isMoving())
            reasons.emplace_back("must_stop_to_use_hearthstone");
        if (use.homeBind && !HomeBindSnapshot(player).at("available").as_bool())
            reasons.emplace_back("home_bind_unavailable");
        if (use.aura && player->HasAura(use.spell->Id))
            reasons.emplace_back(use.utilityEffects.empty()
                ? "restoration_aura_already_present" : "self_aura_already_present");
        if (item->GetTemplate()->Spells[use.slot].SpellCharges && !item->GetSpellCharges(use.slot))
            reasons.emplace_back("no_charges");
        if (use.questNet)
        {
            if (player->GetQuestStatus(9452) != QUEST_STATUS_INCOMPLETE)
                reasons.emplace_back("quest_not_incomplete");
            if (!questFocusReady)
                reasons.emplace_back("quest_focus_not_ready_in_range");
            ItemPosCountVec destination;
            if (player->CanStoreNewItem(NULL_BAG, NULL_SLOT, destination, 23614, 1) != EQUIP_ERR_OK)
                reasons.emplace_back("quest_item_inventory_unavailable");
        }
    }
    Json::array utilityEffects;
    if (use.spell)
        for (std::string const& effect : use.utilityEffects)
            utilityEffects.emplace_back(effect);
    bool ready = use.spell && reasons.empty();
    Json::object result{{"supported", use.spell != nullptr}, {"ready", ready},
        {"reasons", std::move(reasons)}, {"target_mode", use.questNet ? "implicit_gameobject" : "self"},
        {"scope", use.questNet ? "quest_focus_item_use_v1"
            : use.learnRecipeSpell ? "cooking_recipe_learn_v1" : use.homeBind ? "self_home_bind_v1"
            : use.utilityEffects.empty() ? "self_restoration_v1" : "self_consumable_v2"},
        {"utility_effects", std::move(utilityEffects)},
        {"readiness", "partial_native_checks"}, {"exact_castability", nullptr},
        {"spell_id", use.spell ? use.spell->Id : 0},
        {"spell_name", use.spell ? use.spell->SpellName[0] : ""},
        {"restores_health", use.spell && use.health}, {"restores_power", use.spell && use.power},
        {"cooldown_ms", use.spell ? player->GetSpellHistory()->GetRemainingCooldown(use.spell, item->GetEntry()) : 0},
        {"next_action", nullptr}};
    if (use.questNet)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(9452);
        result["quest_id"] = 9452;
        result["quest_title"] = quest ? quest->GetTitle() : "";
        result["quest_incomplete"] = player->GetQuestStatus(9452) == QUEST_STATUS_INCOMPLETE;
        result["focus_guid"] = questFocus ? std::to_string(questFocus->GetGUID().GetRawValue()) : "0";
        result["focus_entry"] = 181616;
        result["focus_name"] = questFocus ? questFocus->GetName() : "School of Red Snapper";
        result["focus_distance"] = questFocus ? Json::value(player->GetDistance(questFocus)) : Json::value(nullptr);
        result["focus_radius_yards"] = 3;
        result["focus_available"] = questFocusReady;
        result["cast_may_spawn_hostile"] = true;
        result["quest_item_id"] = 23614;
        result["quest_item_count"] = player->GetItemCount(23614, false);
    }
    if (use.learnRecipeSpell)
    {
        result["expected_recipe_spell_id"] = use.learnRecipeSpell;
        result["recipe_known"] = player->HasSpell(use.learnRecipeSpell);
        result["recipe_known_before"] = player->HasSpell(use.learnRecipeSpell);
        Json::array objectives = CookingQuestObjectives(player, sSpellMgr->GetSpellInfo(use.learnRecipeSpell));
        result["quest_relevant"] = !objectives.empty();
        result["quest_objectives"] = std::move(objectives);
        result["item_class"] = uint32(ITEM_CLASS_RECIPE);
        result["item_subclass"] = uint32(ITEM_SUBCLASS_COOKING_RECIPE);
    }
    if (use.homeBind)
    {
        result["teleports_to_home_bind"] = true;
        result["home_bind_destination"] = HomeBindSnapshot(player);
    }
    if (use.spell)
    {
        result["charges"] = item->GetSpellCharges(use.slot);
        result["gcd_remaining_ms"] = player->GetSpellHistory()->GetRemainingGlobalCooldown(use.spell);
        result["base_cast_time_ms"] = use.spell->CastTimeEntry ? use.spell->CastTimeEntry->CastTime : 0;
        result["aura_duration_ms"] = use.spell->GetDuration();
        result["self_health_missing"] = player->GetMaxHealth() - player->GetHealth();
        result["self_mana_missing"] = player->GetMaxPower(POWER_MANA) - player->GetPower(POWER_MANA);
        if (ready)
            result["next_action"] = Json::object{{"type", "use_item"},
                {"item_guid", std::to_string(item->GetGUID().GetRawValue())}};
    }
    return result;
}

void FenceItemUseFacts(Json::object& facts, bool pending)
{
    if (!pending)
        return;
    auto state = facts.if_contains("use_state");
    if (state && state->is_object() && state->as_object().at("supported").as_bool())
    {
        auto& use = state->as_object();
        use["ready"] = false;
        use["next_action"] = nullptr;
        use.at("reasons").as_array().emplace_back("item_use_receipt_pending");
    }
}

char const* EquipmentSlotName(uint8 slot)
{
    static char const* const names[] = {"head", "neck", "shoulder", "shirt", "chest", "waist", "legs", "feet",
        "wrists", "hands", "finger_1", "finger_2", "trinket_1", "trinket_2", "back", "main_hand", "off_hand",
        "ranged", "tabard", "bag_1", "bag_2", "bag_3", "bag_4"};
    return slot < INVENTORY_SLOT_BAG_END ? names[slot] : "";
}

bool CanAddQuestSilently(Player* player, Quest const* quest)
{
    // CanAddQuest(false) still sends item-capacity errors and a failure sound.
    // Keep observations pure while applying the same normal capacity checks.
    if (!quest || !player->SatisfyQuestLog(false))
        return false;
    if (!quest->GetSrcItemId())
        return true;
    ItemPosCountVec destination;
    InventoryResult result = player->CanStoreNewItem(NULL_BAG, NULL_SLOT, destination,
        quest->GetSrcItemId(), quest->GetSrcItemCount());
    return result == EQUIP_ERR_OK || result == EQUIP_ERR_CANT_CARRY_MORE_OF_THIS;
}

Json::object ItemDestroyState(Player* player, Item* item)
{
    Json::array reasons;
    bool carried = CarriedItem(player, item);
    if (!carried)
        reasons.emplace_back("item_not_carried");
    bool inventory = carried && ((item->GetBagSlot() == INVENTORY_SLOT_BAG_0
        && item->GetSlot() >= INVENTORY_SLOT_ITEM_START && item->GetSlot() < INVENTORY_SLOT_ITEM_END)
        || (item->GetBagSlot() >= INVENTORY_SLOT_BAG_START && item->GetBagSlot() < INVENTORY_SLOT_BAG_END));
    if (carried && !inventory)
        reasons.emplace_back("inventory_contents_only");
    if (item)
    {
        if (!item->GetCount())
            reasons.emplace_back("empty_item_stack");
        if (item->IsInTrade() || player->GetTradeData())
            reasons.emplace_back("trade_active");
        if (item->IsWrapped())
            reasons.emplace_back("wrapped_item_not_supported");
        if (item->GetTemplate()->HasFlag(ITEM_FLAG_NO_USER_DESTROY))
            reasons.emplace_back("item_cannot_be_destroyed");
        if (Bag const* bag = item->ToBag(); bag && !bag->IsEmpty())
            reasons.emplace_back("bag_not_empty");
    }
    if (!player->IsAlive())
        reasons.emplace_back("dead");
    if (player->m_mover != player || player->IsBeingTeleported())
        reasons.emplace_back("character_not_ready");
    bool ready = reasons.empty();
    uint32 count = item ? item->GetCount() : 0;
    Json::object result{{"ready", ready}, {"reasons", std::move(reasons)},
        {"scope", "owned_inventory_contents"}, {"max_count", count},
        {"max_partial_count", count ? std::min<uint32>(255, count - 1) : 0},
        {"full_stack_supported", true}, {"explicit_count_required", true},
        {"normal_recovery_rules", true}, {"next_action", nullptr}};
    if (ready)
        result["next_action"] = Json::object{{"type", "destroy_item"},
            {"item_guid", std::to_string(item->GetGUID().GetRawValue())}, {"count", count}};
    return result;
}

Json::object ItemFacts(Player* player, ItemTemplate const* info, Item* item = nullptr)
{
    Json::array stats;
    for (uint32 index = 0; index < std::min(info->StatsCount, uint32(MAX_ITEM_PROTO_STATS)); ++index)
        stats.emplace_back(Json::object{{"type", info->ItemStat[index].ItemStatType},
            {"value", info->ItemStat[index].ItemStatValue}});
    Json::array spells;
    for (auto const& spell : info->Spells)
        if (spell.SpellId > 0)
        {
            SpellInfo const* effect = sSpellMgr->GetSpellInfo(uint32(spell.SpellId));
            spells.emplace_back(Json::object{{"spell_id", spell.SpellId}, {"trigger", spell.SpellTrigger},
                {"name", effect ? effect->SpellName[0] : ""}});
        }
    Json::object result{{"entry", info->ItemId}, {"item_id", info->ItemId}, {"name", info->Name1},
        {"quality", info->Quality}, {"item_level", info->ItemLevel}, {"inventory_type", info->InventoryType},
        {"class", info->Class}, {"subclass", info->SubClass}, {"armor", info->Armor},
        {"damage_min", info->Damage[0].DamageMin}, {"damage_max", info->Damage[0].DamageMax},
        {"delay_ms", info->Delay}, {"stats", std::move(stats)}, {"stats_source", "item_template"},
        {"item_spells", std::move(spells)}, {"required_level", info->RequiredLevel},
        {"required_skill", info->RequiredSkill}, {"required_skill_rank", info->RequiredSkillRank},
        {"required_spell", info->RequiredSpell}, {"required_class_mask", info->AllowableClass},
        {"required_race_mask", info->AllowableRace}, {"container_slots", info->ContainerSlots},
        {"bag_family", info->BagFamily}, {"max_stack", info->GetMaxStackSize()},
        {"is_bag", info->Class == ITEM_CLASS_CONTAINER || info->Class == ITEM_CLASS_QUIVER},
        {"sell_price", info->SellPrice}, {"sell_price_is_estimate", true}, {"buy_count", info->BuyCount},
        {"equippable", info->InventoryType != INVTYPE_NON_EQUIP},
        {"is_quest", info->Class == ITEM_CLASS_QUEST || player->HasQuestForItem(info->ItemId)},
        {"bonding", info->Bonding}};
    InventoryResult usable = item ? player->CanUseItem(item) : player->CanUseItem(info);
    result["usable"] = usable == EQUIP_ERR_OK;
    result["use_error"] = uint32(usable);
    result["usability_error"] = uint32(usable);
    if (item)
    {
        result["guid"] = std::to_string(item->GetGUID().GetRawValue());
        result["count"] = item->GetCount();
        result["bag"] = item->GetBagSlot();
        result["slot"] = item->GetSlot();
        result["equipped"] = Player::IsEquipmentPos(item->GetPos());
        result["use_state"] = ItemUseState(player, item);
        result["destroy_state"] = ItemDestroyState(player, item);
        if (info->ItemId == 46809 || info->ItemId == 46810)
            result["open_state"] = CookingBookOpenState(player, item);
        if (CarriedItem(player, item))
        {
            result["start_quest"] = nullptr;
            if (uint32 questId = info->StartQuest)
            {
                Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
                Json::object start{{"id", questId}, {"source", "item_template.StartQuest"},
                    {"status", uint32(player->GetQuestStatus(questId))},
                    {"status_name", QuestStatusName(player->GetQuestStatus(questId))},
                    {"in_log", player->FindQuestSlot(questId) < MAX_QUEST_LOG_SIZE},
                    {"rewarded", player->IsQuestRewarded(questId)},
                    {"can_take", quest && player->CanTakeQuest(quest, false)},
                    {"can_add", CanAddQuestSilently(player, quest)},
                    {"template_available", quest != nullptr}};
                if (quest)
                {
                    std::string title = quest->GetTitle();
                    utf8truncate(title, 128);
                    start["title"] = std::move(title);
                }
                result["start_quest"] = std::move(start);
            }
        }
        if (Player::IsEquipmentPos(item->GetPos()))
        {
            result["equipment_slot"] = item->GetSlot();
            result["slot_name"] = EquipmentSlotName(item->GetSlot());
            result["empty"] = false;
        }
        result["soulbound"] = item->IsSoulBound();
        result["durability"] = item->GetUInt32Value(ITEM_FIELD_DURABILITY);
        result["max_durability"] = item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY);
        uint16 destination = 0;
        InventoryResult equip = player->CanEquipItem(NULL_SLOT, destination, item, true);
        result["equip_error"] = uint32(equip);
        result["can_equip_now"] = equip == EQUIP_ERR_OK;
        if (equip == EQUIP_ERR_OK)
            result["candidate_equipment_slot"] = uint32(destination & 0xFF);
        Json::array enchantments;
        for (uint8 slot = 0; slot < MAX_ENCHANTMENT_SLOT; ++slot)
            if (uint32 enchantment = item->GetEnchantmentId(EnchantmentSlot(slot)))
            {
                Json::object row{{"slot", slot}, {"id", enchantment},
                    {"remaining_ms", item->GetEnchantmentDuration(EnchantmentSlot(slot))}};
                if (SpellItemEnchantmentEntry const* entry = sSpellItemEnchantmentStore.LookupEntry(enchantment))
                {
                    row["description"] = entry->description[0];
                    Json::array effects;
                    for (uint32 index = 0; index < MAX_SPELL_ITEM_ENCHANTMENT_EFFECTS; ++index)
                        if (entry->type[index])
                            effects.emplace_back(Json::object{{"type", entry->type[index]},
                                {"amount", entry->amount[index]}, {"argument", entry->spellid[index]}});
                    row["effects"] = std::move(effects);
                }
                enchantments.emplace_back(std::move(row));
            }
        result["enchantments"] = std::move(enchantments);
        result["random_property_id"] = item->GetItemRandomPropertyId();
        result["suffix_factor"] = item->GetItemSuffixFactor();
        result["modifiers_resolved"] = false;
        int32 property = item->GetItemRandomPropertyId();
        char const* suffix = nullptr;
        if (property > 0)
        {
            if (ItemRandomPropertiesEntry const* entry = sItemRandomPropertiesStore.LookupEntry(uint32(property)))
                suffix = entry->Name[0];
        }
        else if (property < 0)
            if (ItemRandomSuffixEntry const* entry = sItemRandomSuffixStore.LookupEntry(uint32(-int64(property))))
                suffix = entry->Name[0];
        if (suffix && *suffix)
        {
            result["random_property_name"] = suffix;
            result["name"] = info->Name1 + " " + suffix;
        }
    }
    return result;
}

Json::object BagCapacity(Player* player)
{
    uint32 backpackSlots = INVENTORY_SLOT_ITEM_END - INVENTORY_SLOT_ITEM_START;
    uint32 backpackUsed = 0;
    for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
        if (player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            ++backpackUsed;
    uint32 total = backpackSlots;
    uint32 used = backpackUsed;
    uint32 generalFree = backpackSlots - backpackUsed;
    Json::array bags;
    for (uint8 slot = INVENTORY_SLOT_BAG_START; slot < INVENTORY_SLOT_BAG_END; ++slot)
    {
        Bag* bag = player->GetBagByPos(slot);
        uint32 slots = bag ? std::min(bag->GetBagSize(), uint32(MAX_BAG_SIZE)) : 0;
        uint32 occupied = 0;
        for (uint32 index = 0; index < slots; ++index)
            if (bag->GetItemByPos(uint8(index)))
                ++occupied;
        ItemTemplate const* info = bag ? bag->GetTemplate() : nullptr;
        bool general = info && info->Class == ITEM_CLASS_CONTAINER && info->SubClass == ITEM_SUBCLASS_CONTAINER;
        bags.emplace_back(Json::object{{"equipment_slot", slot}, {"slot_name", EquipmentSlotName(slot)},
            {"empty", !bag}, {"bag_guid", bag ? std::to_string(bag->GetGUID().GetRawValue()) : "0"},
            {"total_slots", slots}, {"used_slots", occupied}, {"free_slots", slots - occupied},
            {"general_purpose", general}, {"bag_family", info ? info->BagFamily : 0}});
        total += slots;
        used += occupied;
        if (general)
            generalFree += slots - occupied;
    }
    return {{"total_slots", total}, {"used_slots", used}, {"free_slots", total - used},
        {"general_free_slots", generalFree},
        {"backpack", Json::object{{"bag", INVENTORY_SLOT_BAG_0}, {"total_slots", backpackSlots},
            {"used_slots", backpackUsed}, {"free_slots", backpackSlots - backpackUsed}}},
        {"bags", std::move(bags)}};
}

struct CommerceMenu
{
    ObjectGuid source;
    Json::array rows;
    uint32 total = 0;
    uint32 page = 0;
    uint64 revision = 0;
    std::chrono::steady_clock::time_point opened;
};

struct QuestFrame
{
    ObjectGuid source;
    uint32 quest = 0;
    std::string phase;
    Json::object fields;
    Json::array rows;
    uint64 revision = 0;
    std::chrono::steady_clock::time_point opened;
};

struct SpiritHealerFrame
{
    ObjectGuid source;
    ObjectGuid character;
    uint32 map = 0;
    uint32 instance = 0;
    uint32 menu = 0;
    std::set<uint32> options;
    std::string receivedAt;
    std::chrono::steady_clock::time_point received;
};

struct CachedRequest
{
    std::string encoded;
    Json::object response;
    std::string actionType;
};

struct NativeJournal
{
    ObjectGuid observer;
    JournalBuffer<Json::object> buffer;
    uint64 excludedAddon = 0;
    uint64 excludedDecodeError = 0;
};

struct TradeFrame
{
    uint64 id = 0;
    uint32 revision = 0;
    ObjectGuid partner;
    bool active = false;
    bool open = false;
    uint32 lastStatus = 0;
    uint64 statusSequence = 0;
    uint32 inventoryResult = 0;
    bool targetResult = false;
    uint32 limitedItem = 0;
    std::string fingerprint;
    Json::object receipt;
    bool pendingConsent = false;
};

struct LootRollFrame
{
    std::string id;
    ObjectGuid group;
    ObjectGuid item;
    uint32 map = 0;
    uint32 slot = 0;
    uint32 entry = 0;
    uint32 count = 0;
    int32 property = 0;
    uint32 suffix = 0;
    uint8 mask = 0;
    bool advertised = false;
    bool clockKnown = false;
    bool resolved = false;
    std::string submittedRequest;
    std::string submittedChoice;
    std::chrono::steady_clock::time_point received;
    std::chrono::steady_clock::time_point deadline;
};

struct LootRollVoteContext
{
    ObjectGuid owner;
    ObjectGuid item;
    std::string id;
    uint32 slot = 0;
    uint32 entry = 0;
    int32 property = 0;
    uint32 suffix = 0;
    LootRollChoice acknowledged = LootRollChoice::Invalid;
    bool resolved = false;
};

thread_local LootRollVoteContext* CurrentLootRollVote = nullptr;

struct LootRollVoteScope
{
    explicit LootRollVoteScope(LootRollVoteContext& context) : previous(CurrentLootRollVote)
    {
        CurrentLootRollVote = &context;
    }

    ~LootRollVoteScope() { CurrentLootRollVote = previous; }

    LootRollVoteContext* previous;
};

struct MailPacketContext
{
    WorldSession* session = nullptr;
    ObjectGuid owner;
    uint32 mail = 0;
    uint32 item = 0;
    bool listing = false;
    bool listed = false;
    bool acknowledged = false;
    uint32 result = 0xFFFFFFFF;
    uint32 count = 0;
};

thread_local MailPacketContext* CurrentMailPacket = nullptr;

struct MailPacketScope
{
    explicit MailPacketScope(MailPacketContext& context) : previous(CurrentMailPacket)
    {
        CurrentMailPacket = &context;
    }

    ~MailPacketScope() { CurrentMailPacket = previous; }

    MailPacketContext* previous;
};

struct TaxiMenu
{
    std::string id;
    ObjectGuid source;
    uint32 node = 0;
    uint32 map = 0;
    uint32 instance = 0;
    float discount = 1;
    std::set<uint32> known;
    std::map<uint32, TaxiRoute> routes;
    std::chrono::steady_clock::time_point expires;
};

struct TaxiOperation
{
    std::string character;
    Json::object action;
    Json::object receipt;
    bool observedFlight = false;
};

struct TaxiPacketContext
{
    WorldSession* session = nullptr;
    bool learned = false;
    uint32 menuNode = 0;
    ObjectGuid menuSource;
    std::optional<uint32> reply;
};

thread_local TaxiPacketContext* CurrentTaxiPacket = nullptr;

struct TaxiPacketScope
{
    explicit TaxiPacketScope(TaxiPacketContext& context) : previous(CurrentTaxiPacket)
    {
        CurrentTaxiPacket = &context;
    }

    ~TaxiPacketScope() { CurrentTaxiPacket = previous; }

    TaxiPacketContext* previous;
};

struct FeastFood
{
    uint32 spell;
    uint32 helping;
    uint32 canEat;
    uint32 serving;
    uint32 wellFed;
    char const* name;
};

std::array<FeastFood, 5> const FeastFoods{{
    {61784, 61842, 61801, 61807, 65414, "turkey"},
    {61785, 61841, 61798, 61804, 65412, "cranberries"},
    {61788, 61843, 61800, 61806, 65416, "stuffing"},
    {61786, 61844, 61802, 61808, 65410, "sweet_potatoes"},
    {61787, 61845, 61799, 61805, 65415, "pie"},
}};

FeastFood const* FeastFoodForSpell(uint32 spell)
{
    for (auto const& food : FeastFoods)
        if (food.spell == spell)
            return &food;
    return nullptr;
}

bool ReviewedFeastChair(Creature* chair)
{
    if (!chair || !chair->IsInWorld() || !chair->IsAlive())
        return false;
    switch (chair->GetEntry())
    {
        case 34812:
        case 34819:
        case 34822:
        case 34823:
        case 34824:
            return chair->GetVehicleKit() && chair->GetVehicleKit()->GetVehicleInfo()->m_ID == 321;
        default:
            return false;
    }
}

Json::object FeastAura(Unit* unit, uint32 spell)
{
    Aura* aura = unit ? unit->GetAura(spell) : nullptr;
    return {{"spell_id", spell}, {"present", aura != nullptr},
        {"stacks", aura ? aura->GetStackAmount() : 0},
        {"duration_ms", aura ? aura->GetDuration() : 0},
        {"max_duration_ms", aura ? aura->GetMaxDuration() : 0}};
}

Json::array FeastQuestObjectives(Player* player)
{
    Json::array objectives;
    for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        if (uint32 id = player->GetQuestSlotQuestId(slot))
            if (Quest const* quest = sObjectMgr->GetQuestTemplate(id))
                for (uint8 index = 0; index < QUEST_OBJECTIVES_COUNT; ++index)
                    if (quest->RequiredNpcOrGo[index] == 34806)
                    {
                        uint32 current = player->GetQuestSlotCounter(slot, index);
                        uint32 required = quest->RequiredNpcOrGoCount[index];
                        objectives.emplace_back(Json::object{{"quest_id", id}, {"title", quest->GetTitle()},
                            {"index", index}, {"target_entry", 34806}, {"current", current}, {"required", required},
                            {"complete", current >= required}, {"source", "native_quest_objective_counter"}});
                    }
    return objectives;
}

Json::array FeastFoodProgress(Player* player)
{
    Json::array result;
    for (auto const& food : FeastFoods)
        result.emplace_back(Json::object{{"food", food.name}, {"helpings", FeastAura(player, food.helping)},
            {"well_fed", FeastAura(player, food.wellFed)}, {"helpings_for_well_fed", 5}});
    return result;
}

Json::object FeastSample(Player* player)
{
    Unit* base = player->GetVehicleBase();
    return {{"vehicle_guid", base ? Json::value(std::to_string(base->GetGUID().GetRawValue())) : Json::value(nullptr)},
        {"mover_guid", player->m_mover ? std::to_string(player->m_mover->GetGUID().GetRawValue()) : "0"},
        {"charm_guid", std::to_string(player->GetCharmGUID().GetRawValue())},
        {"self_mover", player->m_mover == player}, {"food_progress", FeastFoodProgress(player)},
        {"spirit_of_sharing", FeastAura(player, 61849)}, {"quest_objectives", FeastQuestObjectives(player)}};
}

bool FeastChairControlledBy(Player* player, Creature* chair)
{
    if (!ReviewedFeastChair(chair) || player->GetVehicleBase() != chair || player->m_mover != chair
        || player->GetCharmGUID() != chair->GetGUID() || chair->GetCharmerGUID() != player->GetGUID())
        return false;
    auto seat = chair->GetVehicleKit()->GetSeatIteratorForPassenger(player);
    return seat != chair->GetVehicleKit()->Seats.end() && seat->second.Passenger.Guid == player->GetGUID();
}

Json::object FeastFoodActionFacts(Player* player, Creature* chair, uint8 slot)
{
    uint32 spell = slot >= 2 && slot <= 6 && ReviewedFeastChair(chair) ? chair->m_spells[slot - 1] : 0;
    FeastFood const* food = FeastFoodForSpell(spell);
    SpellInfo const* info = food ? sSpellMgr->GetSpellInfo(spell) : nullptr;
    Json::array reasons;
    if (!info || info->IsPassive() || info->IsChanneled()
        || info->Effects[EFFECT_0].TargetA.GetTarget() != TARGET_UNIT_CASTER
        || info->Effects[EFFECT_0].TargetB.GetTarget())
        reasons.emplace_back("unsupported_feast_food_button");
    if (!player->IsAlive() || player->IsBeingTeleported())
        reasons.emplace_back("character_not_ready");
    if (!FeastChairControlledBy(player, chair))
        reasons.emplace_back("chair_not_currently_controlled");
    bool conditions = false;
    if (info && chair)
    {
        auto required = sConditionMgr->GetConditionsForVehicleSpell(chair->GetEntry(), spell);
        conditions = sConditionMgr->IsObjectMeetToConditions(player, chair, required);
        if (!conditions)
            reasons.emplace_back("vehicle_button_conditions_not_met");
        if (info->CasterAuraSpell && !chair->HasAura(info->CasterAuraSpell))
            reasons.emplace_back("required_food_not_available");
        if (chair->GetSpellHistory()->HasCooldown(info))
            reasons.emplace_back("food_spell_cooldown");
        if (chair->GetSpellHistory()->HasGlobalCooldown(info))
            reasons.emplace_back("vehicle_global_cooldown");
        if (chair->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty())
            reasons.emplace_back("spell_in_progress");
        if (!player->CanExecutePendingSpellCastRequest(info))
            reasons.emplace_back("player_cast_queue_not_ready");
    }
    Json::object result{{"action_slot", slot}, {"spell_id", spell},
        {"name", info ? info->SpellName[0] : ""}, {"food", food ? food->name : ""},
        {"advertised", info && conditions}, {"ready", info && reasons.empty()}, {"reasons", std::move(reasons)},
        {"cooldown_ms", info && chair ? chair->GetSpellHistory()->GetRemainingCooldown(info) : 0},
        {"required_caster_aura", info ? info->CasterAuraSpell : 0},
        {"has_required_caster_aura", info && chair
            && (!info->CasterAuraSpell || chair->HasAura(info->CasterAuraSpell))},
        {"readiness", "partial_normal_vehicle_checks"}, {"exact_castability", nullptr}, {"next_action", nullptr}};
    if (food)
    {
        result["serving_stock"] = FeastAura(chair, food->serving);
        result["player_helpings"] = FeastAura(player, food->helping);
        result["stock_meaning"] = "Own-food availability may have no serving-stack aura; can-eat is authoritative.";
    }
    if (result.at("ready").as_bool())
        result["next_action"] = Json::object{{"type", "vehicle_action"},
            {"vehicle_guid", std::to_string(chair->GetGUID().GetRawValue())}, {"action_slot", slot}};
    return result;
}

Json::object FeastChairFacts(Player* player, Creature* chair)
{
    Json::array reasons;
    Vehicle* vehicle = chair->GetVehicleKit();
    if (!player->IsAlive() || player->IsBeingTeleported() || player->m_mover != player || player->GetVehicle())
        reasons.emplace_back("character_not_ready_to_board");
    bool visible = player->CanSeeOrDetect(chair);
    bool range = player->IsWithinDistInMap(chair, INTERACTION_DISTANCE);
    bool sight = player->IsWithinLOSInMap(chair);
    bool clickable = player->CanSeeSpellClickOn(chair);
    if (!visible || !range || !sight)
        reasons.emplace_back("chair_not_visible_or_in_interaction_range");
    if (!clickable)
        reasons.emplace_back("spell_click_not_available");
    bool empty = false;
    Json::array seats;
    for (auto const& [id, seat] : vehicle->Seats)
    {
        bool enter = seat.SeatInfo && (seat.SeatInfo->CanEnterOrExit() || seat.SeatInfo->IsUsableByOverride());
        empty = empty || (enter && seat.IsEmpty());
        seats.emplace_back(Json::object{{"seat_index", id},
            {"seat_id", seat.SeatInfo ? seat.SeatInfo->m_ID : 0}, {"available", enter && seat.IsEmpty()},
            {"passenger_guid", seat.Passenger.Guid
                ? Json::value(std::to_string(seat.Passenger.Guid.GetRawValue())) : Json::value(nullptr)}});
    }
    if (!empty)
        reasons.emplace_back("chair_occupied");
    bool ready = reasons.empty();
    return {{"guid", std::to_string(chair->GetGUID().GetRawValue())}, {"entry", chair->GetEntry()},
        {"name", chair->GetName()}, {"vehicle_id", 321}, {"distance", player->GetDistance(chair)},
        {"visible", visible}, {"in_interaction_range", range}, {"line_of_sight", sight},
        {"spell_click_available", clickable}, {"seats", std::move(seats)}, {"ready", ready},
        {"reasons", std::move(reasons)}, {"next_action", ready ? Json::value(Json::object{{"type", "vehicle_board"},
            {"target_guid", std::to_string(chair->GetGUID().GetRawValue())}}) : Json::value(nullptr)}};
}

bool OwnedTransportContact(Player const* player, Transport const* transport, bool requireFullSupport = true)
{
    if (!player || !transport || !transport->IsInWorld() || !transport->IsInMap(player)
        || !transport->InSamePhase(player) || !transport->m_model || !transport->m_model->isEnabled())
        return false;
    if (transport->GetGoType() == GAMEOBJECT_TYPE_TRANSPORT)
        if (auto model = sGameObjectDisplayInfoStore.LookupEntry(transport->GetGOInfo()->displayId);
            model && model->filename)
        {
            std::string asset = model->filename;
            auto separator = asset.find_last_of("\\/");
            if (separator != std::string::npos)
                asset.erase(0, separator + 1);
            for (char& character : asset)
                if (character >= 'A' && character <= 'Z')
                    character = char(character - 'A' + 'a');
            // The synchronized lift door is moving collision, not the passenger platform.
            // Keep it resolvable for normal removal of an existing wrong attachment.
            if (asset == "undeadelevatordoor.mdx")
                return false;
        }
    float x = player->GetPositionX();
    float y = player->GetPositionY();
    float feetZ = player->GetPositionZ() - player->GetHoverHeight();
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(feetZ)
        || transport->GetExactDistSq(x, y, feetZ) > 75.0f * 75.0f)
        return false;
    auto surfaceAt = [&](float atX, float atY, float top, float bottom, float& surface)
    {
        G3D::Ray ray(G3D::Vector3(atX, atY, top), G3D::Vector3(0, 0, -1));
        float distance = top - bottom;
        if (!transport->m_model->intersectRay(ray, distance, false, player->GetPhaseMask(),
            VMAP::ModelIgnoreFlags::Nothing) || !std::isfinite(distance) || distance < 0 || distance > top - bottom)
            return false;
        surface = top - distance;
        return std::isfinite(surface);
    };
    float center;
    // A nearby side wall above the feet is not a deck. Do not attach a passenger merely passing below a rail.
    if (!surfaceAt(x, y, feetZ + 0.1f, feetZ - 0.25f, center))
        return false;
    float radius = std::clamp(player->GetCollisionRadius() * 0.5f, 0.05f, 0.2f);
    if (!std::isfinite(radius))
        return false;
    // Match the default mmap walkable slope (Config.h): tan(60 degrees), with only float round-off tolerance.
    constexpr float maximumSlope = 1.732051f;
    std::array<std::pair<float, float>, 4> offsets{{{radius, 0.0f}, {-radius, 0.0f}, {0.0f, radius}, {0.0f, -radius}}};
    std::array<float, 4> surfaces{};
    bool complete = true;
    for (std::size_t index = 0; index < offsets.size(); ++index)
    {
        auto const& [dx, dy] = offsets[index];
        if (!surfaceAt(x + dx, y + dy, center + 1.0f, center - 1.0f, surfaces[index]))
        {
            complete = false;
            continue;
        }
    }
    if (!complete)
        return !requireFullSupport; // A real registered center contact may remain at a partially observed edge.
    bool planar = std::abs((surfaces[0] + surfaces[1]) * 0.5f - center) <= 0.04f
        && std::abs((surfaces[2] + surfaces[3]) * 0.5f - center) <= 0.04f;
    if (!planar)
        return !requireFullSupport; // Adjacent stairs/rails do not prove the registered center floor invalid.
    float slopeX = (surfaces[0] - surfaces[1]) / (2.0f * radius);
    float slopeY = (surfaces[2] - surfaces[3]) / (2.0f * radius);
    bool walkablePatch = std::hypot(slopeX, slopeY) <= maximumSlope;
    if (!requireFullSupport || !walkablePatch)
        return walkablePatch;

    // Keep the validated world boarding spline until this carrier supports the
    // full footprint used by native Follow. A tiny rail patch must not switch frames early.
    float bodyRadius = player->GetCollisionRadius();
    if (!std::isfinite(bodyRadius) || bodyRadius <= 0.0f)
        return false;
    float localX = x, localY = y, localZ = center;
    transport->CalculatePassengerOffset(localX, localY, localZ);
    if (!std::isfinite(localX) || !std::isfinite(localY) || !std::isfinite(localZ))
        return false;
    for (uint32 sample = 0; sample < 8; ++sample)
    {
        float angle = float(sample) * float(M_PI / 4.0f);
        float atX = localX + std::cos(angle) * bodyRadius;
        float atY = localY + std::sin(angle) * bodyRadius;
        float atZ = localZ;
        transport->CalculatePassengerPosition(atX, atY, atZ);
        if (!std::isfinite(atX) || !std::isfinite(atY) || !std::isfinite(atZ))
            return false;
        float surface;
        if (!surfaceAt(atX, atY, atZ + 0.6f, atZ - 0.6f, surface)
            || std::fabs(surface - center) > 0.6f)
            return false;
    }
    return true;
}

Transport* OwnedTransportSupport(Player* player)
{
    if (Transport* current = player->GetTransport())
        if (OwnedTransportContact(player, current, false))
            return current;
    Transport* support = nullptr;
    for (Transport* transport : player->GetMap()->GetAllTransports())
        if (OwnedTransportContact(player, transport))
        {
            if (support)
                return nullptr; // Overlapping carriers do not identify an unambiguous new frame.
            support = transport;
        }
    return support;
}

struct AutoRunMotion
{
    bool active = false;
    uint64 manualEpoch = 0;
    std::string source = "none";
    std::string requestId;
    std::string lastRequestId;
    std::string actionSignature;
    std::string lastActionSignature;
    std::string phase = "stopped";
    std::string blockedReason;
    double heading = 0.0;
    double localHeading = 0.0;
    double duration = 0.0;
    ObjectGuid frame;
    uint32 map = 0;
    uint32 instance = 0;
    uint32 phaseMask = 0;
    uint32 splineId = 0;
    uint32 completedSteps = 0;
    Json::object lastResult;
    std::chrono::steady_clock::time_point deadline;
    std::chrono::steady_clock::time_point nextCheck;
};

struct AutoRunCommand
{
    ObjectGuid issuer;
    ObjectGuid group;
    ObjectGuid character;
    AutoRunInput input;
    uint64 eventId = 0;
    std::chrono::steady_clock::time_point received;
};

struct Actor
{
    std::unique_ptr<WorldSession> session;
    AutoRunMotion autorun;
    Json::object mailReceipt;
    Json::object mailRequest;
    std::string pendingId;
    std::string phase;
    std::string motionId;
    bool motionAsGhost = false;
    uint32 motionSplineId = 0;
    ObjectGuid motionTarget;
    Json::object motionRequested;
    Json::object motionApproach;
    bool loginCancelled = false;
    Position destination;
    std::chrono::steady_clock::time_point loginDeadline;
    std::chrono::steady_clock::time_point motionDeadline;
    ObjectGuid protectedGroup;
    ObjectGuid protectedTarget;
    std::string protectedName;
    std::string protectionMode = "inactive";
    std::string protectionReason;
    std::chrono::steady_clock::time_point nextEscape;
    Position escapeDestination;
    std::map<ObjectGuid, ReactStates> petReactions;
    ObjectGuid inspectedItem;
    std::string lootId;
    ObjectGuid lootTarget;
    uint32 lootSpell = 0;
    uint8 lootCastCount = 0;
    uint8 nextLootCastCount = 0;
    uint8 nextItemUseCastCount = 0;
    uint8 nextCookingCastCount = 0;
    uint8 nextFeastCastCount = 0;
    uint64 teleportAckSerial = 0;
    Json::object journalBasic;
    bool journalDetailsReady = false;
    std::chrono::steady_clock::time_point journalNextDetails;
    std::map<uint32, uint64> journalInventory;
    std::map<uint32, Json::object> journalQuests;
    std::map<ObjectGuid, bool> journalParty;
    std::map<ObjectGuid, Json::object> journalPartyUnits;
    std::chrono::steady_clock::time_point lootDeadline;
    std::chrono::steady_clock::time_point nextInteractionGesture;
    TaxiMenu taxiMenu;
    std::string taxiFlightRequest;
    uint32 taxiAcknowledgedSpline = 0;
    std::string resurrectionRequest;
    uint64 resurrectionRevision = 0;
    std::chrono::steady_clock::time_point resurrectionDeadline;
    QuestAreaTriggerEpisodes questAreaTriggers;
    AreaTriggerEntryEpisodes portalAreaTriggers;
};

struct ResurrectionOfferFrame
{
    Player::ResurrectionRequestData data;
    std::string id;
    std::string casterName;
    std::string receivedAt;
    std::chrono::steady_clock::time_point received;
    bool consumed = false;
};

struct QuestLifecycleFrame
{
    QuestLifecycleEpisodes episodes;
    std::deque<Json::object> receipts;
    uint64 dropped = 0;
};

struct OpeningLoot
{
    std::string request;
    ObjectGuid target;
    uint32 spell = 0;
    uint8 count = 0;
};

struct PendingItemUse
{
    std::string request;
    ObjectGuid owner;
    ObjectGuid item;
    uint32 entry = 0;
    uint32 spell = 0;
    uint8 count = 0;
    uint8 slot = 0;
    bool aura = false;
    bool homeBind = false;
    bool questNet = false;
    ObjectGuid questFocus;
    uint32 learnRecipeSpell = 0;
    bool recipeKnownBefore = false;
    Json::object homeBindDestination;
    uint64 teleportAckSerial = 0;
    bool go = false;
    bool rejected = false;
    bool unknown = false;
    uint32 failure = 0;
    std::string failureSource;
    Json::object before;
    std::chrono::steady_clock::time_point started;
};

struct PendingCookingRecipe
{
    std::string request;
    ObjectGuid owner;
    uint32 spell = 0;
    uint8 count = 0;
    uint32 output = 0;
    uint32 expected = 0;
    uint32 createdCount = 0;
    bool reagentsRequired = true;
    bool go = false;
    bool rejected = false;
    bool unknown = false;
    uint32 failure = 0;
    Json::object before;
    std::chrono::steady_clock::time_point started;
    uint32 batchRequested = 1;
    uint32 batchCompleted = 0;
    uint64 confirmedOutput = 0;
    bool betweenCasts = false;
    bool stopRequested = false;
    std::string stopReason;
    Json::object batchBefore;
    Json::object lastCast;
};

struct PendingCookingBook
{
    std::string request;
    ObjectGuid owner;
    ObjectGuid item;
    uint32 entry = 0;
    bool unknown = false;
    std::chrono::steady_clock::time_point started;
};

struct PendingFeast
{
    std::string request;
    std::string action;
    ObjectGuid owner;
    ObjectGuid vehicle;
    uint8 slot = 0;
    uint32 spell = 0;
    uint8 count = 0;
    bool go = false;
    bool rejected = false;
    bool unknown = false;
    bool cooldownRecorded = false;
    uint32 failure = 0;
    Json::object before;
    std::chrono::steady_clock::time_point started;
};

struct TameAttempt
{
    ObjectGuid group;
    ObjectGuid tamer;
    ObjectGuid target;
    uint32 spell = 0;
    std::chrono::steady_clock::time_point observed;
    uint32 attempts = 1;
    std::string phase = "attempt";
    std::deque<std::pair<std::string, std::chrono::steady_clock::time_point>> phases;
    uint8 castCount = 0;
};

struct ProtectionBinding
{
    ObjectGuid actor;
    StickyProtection policy;
    std::string protectorName;
    std::string targetName;
    uint32 map = 0;
    uint32 instance = 0;
    uint32 entry = 0;
    uint32 spawn = 0;
    bool recoveredDynamic = false;
};

struct MarkerChange
{
    ObjectGuid setter;
    ObjectGuid group;
    uint8 icon = 0;
    ObjectGuid target;
    ObjectGuid moon;
    bool clearCommand = false;
};

struct GuardActionContext
{
    ObjectGuid owner;
    std::string request;
    std::string action;
    uint64 observedSequence = 0;
    Json::array interventions;
    uint32 dropped = 0;
    uint32 quest = 0;
    bool questRewarded = false;
    bool interactionVisualObserved = false;
};

// Only synchronous hooks on this action's thread may claim its request identity.
// Delayed effects on map workers deliberately have no planner attribution.
thread_local GuardActionContext* CurrentGuardAction = nullptr;

class GuardActionScope
{
public:
    explicit GuardActionScope(GuardActionContext& context) : _previous(CurrentGuardAction)
    {
        CurrentGuardAction = &context;
    }

    ~GuardActionScope() { CurrentGuardAction = _previous; }

private:
    GuardActionContext* _previous;
};

struct InnBindPacketContext
{
    WorldSession* session;
    InnBindProtocol protocol;
    std::chrono::steady_clock::time_point expires;
};

thread_local InnBindPacketContext* CurrentInnBindPacket = nullptr;

struct InnBindPacketScope
{
    explicit InnBindPacketScope(InnBindPacketContext& context) : previous(CurrentInnBindPacket)
    {
        CurrentInnBindPacket = &context;
    }

    ~InnBindPacketScope() { CurrentInnBindPacket = previous; }

    InnBindPacketContext* previous;
};

std::optional<Json::object> SpeechProvenance(Json::object const& request)
{
    auto raw = request.if_contains("speech_provenance");
    if (!raw || !raw->is_object())
        return std::nullopt;
    auto const& fields = raw->as_object();
    auto version = fields.if_contains("v");
    auto origin = fields.if_contains("origin");
    if (fields.size() != 4 || !version || !origin || !origin->is_string()
        || !((version->is_int64() && version->as_int64() == 1)
            || (version->is_uint64() && version->as_uint64() == 1)))
        return std::nullopt;
    std::string lane(origin->as_string());
    if (lane != "body" && lane != "social" && lane != "mcp")
        return std::nullopt;
    auto identifier = [](Json::value const* value, size_t limit)
    {
        if (!value)
            return false;
        if (value->is_null())
            return true;
        if (!value->is_string())
            return false;
        auto const& text = value->as_string();
        return !text.empty() && text.size() <= limit && text != "-"
            && std::all_of(text.begin(), text.end(), [](char character)
            {
                return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
                    || (character >= '0' && character <= '9') || character == '.' || character == '_'
                    || character == ':' || character == '/' || character == '-';
            });
    };
    auto provider = fields.if_contains("provider");
    auto model = fields.if_contains("model");
    if (!identifier(provider, 24) || !identifier(model, 96)
        || (lane == "mcp" && (!provider->is_null() || !model->is_null())))
        return std::nullopt;
    return fields;
}

uint32 SpeechChecksum(std::string const& text)
{
    // Adler-32 over the actual packet's UTF-8 bytes; Lua can reproduce it exactly.
    uint32 a = 1;
    uint32 b = 0;
    for (uint8 byte : text)
    {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

std::string SpeechHex(uint64 value, uint32 width)
{
    std::ostringstream stream;
    stream << std::hex << std::setfill('0') << std::setw(width) << value;
    return stream.str();
}

struct SpeechContext
{
    ObjectGuid sender;
    uint32 chatType = 0;
    std::optional<Json::object> provenance;
    std::string nonce;
    uint32 sequence = 0;
    std::optional<std::string> actualText;
    uint32 actualChatType = 0;
    std::set<ObjectGuid> recipients;
    uint32 announced = 0;
    bool announcing = false;
};

thread_local SpeechContext* CurrentSpeech = nullptr;

class SpeechScope
{
public:
    explicit SpeechScope(SpeechContext& context) : _previous(CurrentSpeech) { CurrentSpeech = &context; }
    ~SpeechScope() { CurrentSpeech = _previous; }

private:
    SpeechContext* _previous;
};

Json::object SpeechReceipt(SpeechContext const& speech)
{
    Json::object result{{"origin", "unknown"}, {"provider", nullptr}, {"model", nullptr},
        {"status", "unknown"}, {"announcement_count", speech.announced}};
    if (!speech.provenance)
        return result;
    result = *speech.provenance;
    result["status"] = speech.announced ? "announced" : "not_announced";
    result["announcement_count"] = speech.announced;
    result["nonce"] = speech.nonce;
    result["sequence"] = speech.sequence;
    if (speech.actualText)
    {
        result["text_bytes"] = speech.actualText->size();
        result["text_checksum"] = SpeechHex(SpeechChecksum(*speech.actualText), 8);
        result["chat_type"] = speech.actualChatType;
    }
    return result;
}

struct GuardTelemetry
{
    GuardTelemetryWindow window;
    std::deque<Json::object> events;
};

struct LootSlot
{
    uint8 slot;
    uint32 item;
    uint32 count;
};

struct LootWindow
{
    ObjectGuid guid;
    uint32 gold = 0;
    uint8 visibleSlots = 0;
    bool valid = false;
    std::vector<LootSlot> allowed;
    std::string openingRequest;
};

struct PartyInvite
{
    ObjectGuid inviter;
    ObjectGuid leader;
    ObjectGuid group;
    std::string name;
};

struct SharedQuestOffer
{
    ObjectGuid sharer;
    uint32 quest = 0;
    bool confirmation = false;
    uint64 sequence = 0;
    std::chrono::steady_clock::time_point received;
};

struct QuestAbandonCommand
{
    ObjectGuid sender;
    ObjectGuid group;
    ObjectGuid character;
    std::string name;
    uint32 quest = 0;
    std::chrono::steady_clock::time_point received;
};

struct FollowFormationCommand
{
    ObjectGuid sender;
    ObjectGuid group;
    ObjectGuid character;
    std::string name;
    FollowFormationInput input;
    std::chrono::steady_clock::time_point received;
};

struct BagReportCommand
{
    ObjectGuid sender;
    ObjectGuid group;
    ObjectGuid character;
    std::string name;
    BagReportInput input;
    std::chrono::steady_clock::time_point received;
};

struct QuestLootQuery
{
    ObjectGuid requester;
    ObjectGuid companion;
    ObjectGuid source;
    std::string nonce;
    std::string sourceText;
    std::chrono::steady_clock::time_point received;
};

using QuestLootSource = std::tuple<uint32, uint32, ObjectGuid>;

struct QuestLootGeneration
{
    std::chrono::steady_clock::time_point observed;
    std::map<ObjectGuid, std::set<uint32>> collected;
};

struct QuestLootHint
{
    uint32 item = 0;
    uint32 remaining = 0;
    uint32 needed = 0;
    uint32 owned = 0;
    uint32 required = 0;
    bool collected = false;
    bool uncertain = false;
    uint32 available = 0;
    std::string state;
};

class Bridge
{
public:
    static Bridge& Instance()
    {
        // Explicit OnShutdown cleanup happens while the core is still alive.
        static Bridge* bridge = new Bridge();
        return *bridge;
    }

    void Configure()
    {
        _accountName = sConfigMgr->GetOption<std::string>("PresenceBridge.Account", "PRESENCE");
        std::string names = sConfigMgr->GetOption<std::string>(
            "PresenceBridge.AllowedCharacters", "Vesper,Acoreprobe");
        _allowed.clear();
        std::istringstream input(names);
        std::string name;
        while (std::getline(input, name, ','))
            if (normalizePlayerName(name))
                _allowed.insert(name);
        if (!_protectionLoaded)
        {
            _protectionLoaded = true;
            _protectedCharacter = sConfigMgr->GetOption<std::string>("PresenceBridge.ProtectedCharacter", "Vesper");
            _protectionFile = sConfigMgr->GetOption<std::string>(
                "PresenceBridge.ProtectionFile", "presence-bridge-protection.jsonl");
            LoadProtection();
        }
        if (!_followFormationsLoaded)
        {
            _followFormationsLoaded = true;
            _followFormationFile = sConfigMgr->GetOption<std::string>(
                "PresenceBridge.FollowFormationFile", "presence-bridge-follow-formations.json");
            LoadFollowFormations();
        }
        if (!_taxiLoaded)
        {
            _taxiLoaded = true;
            _taxiFile = sConfigMgr->GetOption<std::string>(
                "PresenceBridge.TaxiReceiptFile", "presence-bridge-taxi.jsonl");
            LoadTaxiOperations();
        }
        if (!_sellGreysLoaded)
        {
            _sellGreysLoaded = true;
            _sellGreysFile = sConfigMgr->GetOption<std::string>(
                "PresenceBridge.SellGreysReceiptFile", "presence-bridge-sell-greys.jsonl");
            LoadSellGreysReceipts();
        }
    }

    Json::object Response(Json::object const& request, bool ok, Json::object result = {})
    {
        return {{"v", 1}, {"id", Text(request, "id")}, {"op", Text(request, "op")},
            {"character", Text(request, "character")}, {"ok", ok}, {"result", std::move(result)}};
    }

    Json::object Error(Json::object const& request, char const* code, std::string const& message)
    {
        auto response = Response(request, false);
        response["error"] = Json::object{{"code", code}, {"message", message}};
        return response;
    }

    Json::object Request(std::string const& encoded)
    {
        Json::object request;
        try
        {
            if (encoded.empty() || encoded.size() > 32768)
                return Error(request, "invalid_request", "Encoded request must contain 1 to 32768 bytes");
            auto decoded = Acore::Encoding::Base64::Decode(encoded);
            if (!decoded)
                return Error(request, "invalid_request", "Invalid standard base64");
            auto parsed = Json::parse(std::string(decoded->begin(), decoded->end()));
            if (!parsed.is_object())
                return Error(request, "invalid_request", "Request must be a JSON object");
            request = parsed.as_object();
            // Validate envelope before constructing any error response from it.
            std::string id = Text(request, "id");
            std::string op = Text(request, "op");
            std::string name = Text(request, "character");
            if (Number(request, "v") != 1 || id.empty() || id.size() > 128 || op.empty())
                return Error(request, "invalid_request", "Expected v=1, id (1-128 characters), and op");
            if (op == "capabilities")
                return Response(request, true, {{"protocol", 1}, {"operations", Json::array{
                    "observe", "events", "action", "action_result", "capabilities", "attach", "detach"}},
                    {"actions", Json::array{"say", "emote", "move_to", "autorun", "stop", "follow", "target",
                        "attack", "cast", "interact", "loot", "loot_roll", "query_quest", "accept_quest",
                        "complete_quest",
                        "request_reward", "reward_quest",
                        "bank_list", "bank_deposit", "bank_withdraw", "mail_list", "mail_take_item",
                        "party_accept", "party_decline", "vendor_list", "vendor_buy", "vendor_sell", "sell_greys",
                        "vendor_repair",
                        "trainer_list", "train_spell", "equip_item", "unequip_item", "inspect_item", "use_item",
                        "craft_recipe", "open_item", "vehicle_board", "vehicle_action", "vehicle_exit",
                        "destroy_item",
                        "gossip_select",
                        "spirit_healer_activate", "reclaim_corpse", "taxi_list", "taxi_start",
                        "resurrection_respond",
                        "vendor_buyback", "trade_begin", "trade_accept", "trade_unaccept", "trade_cancel",
                        "trade_offer_item", "trade_offer_money", "trade_clear_item"}},
                    {"loot", Json::object{{"target_types", Json::array{"creature_corpse", "gameobject_chest"}},
                        {"operation", "open_loot"}, {"async_opening", true}}},
                    {"loot_roll", Json::object{{"required", Json::array{"type", "roll_id", "choice"}},
                        {"choices", Json::array{"need", "greed", "pass"}},
                        {"scope", "own_pending_group_roll"}, {"receipt", "vote_recorded_not_item_awarded"}}},
                    {"loot_roll_need_policy", Json::object{{"scope", "rare_bop_cloth_armor_v1"},
                        {"applies_to", "presence_actor"}, {"cloak_exempt", true}, {"other_choices_unchanged", true}}},
                    {"autorun", Json::object{{"scope", "native_autorun_v1"},
                        {"optional", Json::array{"duration_sec", "heading_radians"}},
                        {"duration_default_sec", AutoRunDefaultSeconds},
                        {"duration_max_sec", AutoRunMaximumSeconds}, {"local_execution", true},
                        {"blocked_door_retries", true}, {"stop_action", "stop"}}},
                    {"mail", Json::object{{"scope", "native_mail_receive_v1"}, {"receive_only", true},
                        {"list_required", Json::array{"type", "target_guid"}},
                        {"take_required", Json::array{"type", "target_guid", "mail_id", "item_guid"}},
                        {"cod_supported", false}, {"money_supported", false},
                        {"receipt", "native_mail_take_item_v1"}, {"whole_attachment_only", true}}},
                    {"bank", Json::object{{"scope", "native_bank_v1"},
                        {"list_required", Json::array{"type", "target_guid"}},
                        {"transfer_required", Json::array{"type", "target_guid", "item_guid"}},
                        {"transfer_optional", Json::array{"count"}}, {"transfer_policy", "whole_stack_only"},
                        {"ordinary_banker_required", true}, {"receipt", "verified_storage_delta"}}},
                    {"taxi", Json::object{{"list_required", Json::array{"type", "target_guid"}},
                        {"start_required", Json::array{"type", "target_guid", "taxi_menu_id", "destination_node_id"}},
                        {"scope", "ordinary_known_faction_network"}, {"paid_start_receipt", "original_request_uuid"},
                        {"arrival", "observed_native_flight_completion"}, {"menu_lifetime_sec", 60}}},
                    {"resurrection", Json::object{{"required", Json::array{"type", "resurrection_offer_id",
                        "caster_guid", "choice"}}, {"choices", Json::array{"accept", "decline"}},
                        {"scope", "actual_current_native_request"}, {"acceptance_is_recovery", false}}},
                    {"item_use", Json::object{{"scope", "self_consumable_v2"},
                        {"supported_scopes", Json::array{"self_restoration_v1", "self_consumable_v2",
                            "self_home_bind_v1", "cooking_recipe_learn_v1", "quest_focus_item_use_v1"}},
                        {"required", Json::array{"type", "item_guid"}}, {"additional_fields", false},
                        {"async_receipt", true}, {"target_mode", "scope_dependent"},
                        {"target_modes", Json::array{"self", "implicit_gameobject"}}}},
                    {"feast", Json::object{{"scope", "pilgrims_feast_v1"}, {"vehicle_id", 321},
                        {"board_required", Json::array{"type", "target_guid"}},
                        {"food_required", Json::array{"type", "vehicle_guid", "action_slot"}},
                        {"exit_required", Json::array{"type", "vehicle_guid"}},
                        {"food_slots", Json::array{2, 3, 4, 5, 6}}, {"accepted_is_eaten", false}}},
                    {"cooking", Json::object{{"scope", "known_cooking_recipe_v1"},
                        {"craft_required", Json::array{"type", "spell_id"}}, {"casts_per_request", 1},
                        {"accepted_is_product", false}, {"open_item_required", Json::array{"type", "item_guid"}},
                        {"book_scope", "cooking_cookbook_open_v1"},
                        {"recipe_learning_scope", "cooking_recipe_learn_v1"}}},
                    {"item_destroy", Json::object{{"required", Json::array{"type", "item_guid", "count"}},
                        {"additional_fields", false}, {"scope", "owned_inventory_contents"},
                        {"explicit_positive_count", true}, {"max_partial_count", 255},
                        {"full_stack_supported", true}, {"normal_recovery_rules", true}}},
                    {"headless", true}, {"allowed_characters", AllowedNames()}});
            if (op == "action_result")
            {
                std::string original = Text(request, "request_id");
                if (auto receipt = KnownMailReceipt(name, original))
                {
                    Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                        {"character", Text(*receipt, "character", name)}};
                    return Response(request, true, {{"request_id", original},
                        {"response", Response(envelope, true, *receipt)}});
                }
                if (auto receipt = KnownAutoRunReceipt(name, original))
                {
                    Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                        {"character", Text(*receipt, "character", name)}};
                    return Response(request, true, {{"request_id", original},
                        {"response", Response(envelope, true, *receipt)}});
                }
                if (auto actor = _actors.find(name); actor != _actors.end())
                    if (Player* player = actor->second->session->GetPlayer(); player && player->IsInWorld())
                        ReconcileSellGreys(player);
                if (auto receipt = SellGreysReceipt(original, name))
                {
                    Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                        {"character", Text(*receipt, "character")}};
                    return Response(request, true, {{"request_id", original},
                        {"response", Response(envelope, true, *receipt)}});
                }
                auto found = _requests.find(original);
                if (found == _requests.end())
                {
                    auto paid = _taxiOperations.find(original);
                    if (paid != _taxiOperations.end())
                    {
                        Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                            {"character", paid->second.character}};
                        bool ok = Text(paid->second.receipt, "status") != "failed";
                        return Response(request, true, {{"request_id", original},
                            {"response", Response(envelope, ok, paid->second.receipt)}});
                    }
                    if (auto receipt = ResurrectionReceipt(original))
                    {
                        Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                            {"character", Text(*receipt, "character")}};
                        return Response(request, true, {{"request_id", original},
                            {"response", Response(envelope, Text(*receipt, "status") != "failed", *receipt)}});
                    }
                    if (auto receipt = ItemDestroyReceipt(original))
                    {
                        Json::object envelope{{"v", 1}, {"id", original}, {"op", "action"},
                            {"character", Text(*receipt, "character")}};
                        return Response(request, true, {{"request_id", original},
                            {"response", Response(envelope, Text(*receipt, "status") != "failed", *receipt)}});
                    }
                    return Error(request, "unknown_request", "Request is not in the bounded result cache");
                }
                return Response(request, true, {{"request_id", original}, {"response", found->second.response}});
            }
            if (!normalizePlayerName(name))
                return Error(request, "invalid_character", "Character name is invalid");
            request["character"] = name;
            if (op == "observe")
                return Observe(request, name);
            if (!_allowed.contains(name))
                return Error(request, "character_not_allowed", "Character is outside PresenceBridge.AllowedCharacters");
            if (op == "events")
                return JournalRead(request, name);
            if (op == "action")
                if (auto receipt = SellGreysReceipt(id, name))
                {
                    auto proposed = request.if_contains("action");
                    auto current = _actors.find(name);
                    Player* owner = current != _actors.end() ? current->second->session->GetPlayer() : nullptr;
                    if (!proposed || !proposed->is_object()
                        || proposed->as_object() != receipt->at("attempted_action").as_object()
                        || (owner && owner->GetGUID().GetRawValue() != GuidNumber(*receipt, "actor_guid")))
                        return Error(request, "id_conflict", "Original sale UUID has another action identity");
                    return Response(request, true, *receipt);
                }
            auto duplicate = _requests.find(id);
            if (duplicate != _requests.end())
            {
                if (duplicate->second.encoded != encoded)
                    return Error(request, "id_conflict", "A request id cannot be reused for a different request");
                return duplicate->second.response;
            }
            if (op == "action")
                if (auto paid = _taxiOperations.find(id); paid != _taxiOperations.end())
                {
                    auto proposed = request.if_contains("action");
                    if (paid->second.character != name || !proposed || !proposed->is_object()
                        || proposed->as_object() != paid->second.action)
                        return Error(request, "id_conflict", "Original paid-flight UUID has another action identity");
                    return Response(request, Text(paid->second.receipt, "status") != "failed", paid->second.receipt);
                }
            if (op == "action")
                if (auto receipt = ResurrectionReceipt(id))
                {
                    auto proposed = request.if_contains("action");
                    bool matching = proposed && proposed->is_object() && Text(*receipt, "character") == name;
                    if (matching)
                    {
                        auto const& action = proposed->as_object();
                        matching = action.size() == 4 && Text(action, "type") == "resurrection_respond"
                            && Text(action, "resurrection_offer_id") == Text(*receipt, "resurrection_offer_id")
                            && Text(action, "caster_guid") == Text(*receipt, "caster_guid")
                            && Text(action, "choice") == Text(*receipt, "choice");
                    }
                    if (!matching)
                        return Error(request, "id_conflict", "Original resurrection UUID has another action identity");
                    return Response(request, Text(*receipt, "status") != "failed", *receipt);
                }
            if (op == "action")
                if (auto receipt = KnownMailReceipt(name, id))
                {
                    auto actor = _actors.find(name);
                    if (actor == _actors.end() || actor->second->mailRequest != request)
                        return Error(request, "id_conflict", "Original mail claim UUID has another request identity");
                    return Response(request, true, *receipt);
                }
            Json::object response;
            if (op == "create" || op == "attach")
                response = Connect(request, name, op == "create");
            else if (op == "detach")
            {
                auto actor = _actors.find(name);
                if (actor != _actors.end())
                {
                    if (actor->second->phase == "creating" || actor->second->phase == "loading")
                        return Error(request, "busy", "Wait for the pending creation/login before detaching");
                    EndAutoRun(*actor->second, actor->second->session->GetPlayer(), "interrupted", "detached");
                    FinalizeCookingSession(*actor->second, actor->second->session->GetPlayer(), "detached");
                    CancelOpeningLoot(*actor->second, "detached");
                    if (Player* player = actor->second->session->GetPlayer())
                        RestorePetReactions(*actor->second, player);
                    actor->second->session->LogoutPlayer(true);
                    RemoveCreationResult(actor->second->session.get());
                    _actors.erase(actor);
                }
                response = Response(request, true, {{"status", "completed"}, {"attached", false}});
            }
            else if (op == "action")
                response = Action(request, name);
            else
                response = Error(request, "unknown_operation", "Operation is not supported");
            std::string actionType;
            if (auto action = request.if_contains("action"); op == "action" && action && action->is_object())
                actionType = Text(action->as_object(), "type");
            Remember(id, encoded, response, actionType);
            if (op == "action")
                JournalAction(name, id, actionType, response);
            return response;
        }
        catch (std::exception const& exception)
        {
            // Malformed envelope fields must never make the error formatter throw again.
            Json::object envelope;
            for (char const* key : {"id", "op", "character"})
                if (auto value = request.if_contains(key); value && value->is_string())
                    envelope[key] = *value;
            return Error(envelope, "invalid_request", exception.what());
        }
    }

    static std::set<std::string> const& JournalTypes()
    {
        static std::set<std::string> const types{"chat", "text_emote", "combat_started", "combat_ended",
            "damage", "death", "resurrected", "area_changed", "quest_changed", "inventory_changed",
            "party_separation", "party_rejoined", "arrival", "action_result", "loot_result",
            "loot_roll_started", "loot_roll_vote", "loot_roll_resolved", "taxi_node_learned",
            "taxi_menu_opened", "taxi_started", "taxi_arrived", "taxi_interrupted", "resurrection_offer_changed",
            "trade_request", "trade_open", "trade_offer_changed", "trade_partner_accepted", "trade_acceptance_reset",
            "trade_complete", "trade_cancelled", "trade_error", "trade_closed"};
        return types;
    }

    void JournalAppendLocked(Player* player, std::string const& type, Json::object payload, ObjectGuid actor = {})
    {
        auto& journal = _journals[player->GetName()];
        journal.observer = player->GetGUID();
        if (journal.buffer.Newest() == std::numeric_limits<uint64>::max())
            return;
        std::string sequence = std::to_string(journal.buffer.Newest() + 1);
        journal.buffer.Push(Json::object{{"type", type}, {"timestamp", Timestamp()},
            {"cursor", _journalEpoch + ":" + sequence}, {"sequence", sequence},
            {"observer_guid", std::to_string(player->GetGUID().GetRawValue())},
            {"actor_guid", std::to_string((actor ? actor : player->GetGUID()).GetRawValue())},
            {"payload", std::move(payload)}});
    }

    void JournalAppend(Player* player, std::string const& type, Json::object payload, ObjectGuid actor = {})
    {
        if (!player || !player->GetSession())
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (_ownedSessions.contains(player->GetSession()))
            JournalAppendLocked(player, type, std::move(payload), actor);
    }

    Json::object JournalRead(Json::object const& request, std::string const& name)
    {
        std::set<std::string> selected;
        if (auto filters = request.if_contains("event_types"))
        {
            if (!filters->is_array() || filters->as_array().size() > JournalTypes().size())
                return Error(request, "invalid_filter", "event_types must be a bounded array of journal types");
            for (auto const& value : filters->as_array())
            {
                if (!value.is_string() || !JournalTypes().contains(std::string(value.as_string())))
                    return Error(request, "invalid_filter", "A journal event type is not supported");
                selected.insert(std::string(value.as_string()));
            }
        }
        if (auto maximum = request.if_contains("max_events"); maximum
            && !maximum->is_int64() && !maximum->is_uint64())
            return Error(request, "invalid_limit", "max_events must be an integer from 1 through 512");
        double maximum = Number(request, "max_events", 128);
        if (maximum < 1 || maximum > 512)
            return Error(request, "invalid_limit", "max_events must be an integer from 1 through 512");
        std::optional<JournalCursor> supplied;
        if (auto since = request.if_contains("since"))
        {
            if (!since->is_string() || !(supplied = ParseJournalCursor(std::string(since->as_string()))))
                return Error(request, "invalid_cursor", "since must be a 32-lowercase-hex epoch:decimal cursor");
        }
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _journals.find(name);
        if (found == _journals.end())
            return Error(request, "journal_unavailable", "No owned-character journal is available yet");
        NativeJournal const& journal = found->second;
        bool reset = supplied && supplied->epoch != _journalEpoch;
        uint64 since = supplied ? (reset ? 0 : supplied->sequence) : journal.buffer.Newest();
        if (supplied && !reset && since > journal.buffer.Newest())
            return Error(request, "cursor_ahead", "Cursor is ahead of this character's journal");
        auto page = journal.buffer.Read(since, std::size_t(maximum), [&selected](Json::object const& event)
        {
            return selected.empty() || selected.contains(Text(event, "type"));
        });
        Json::array events;
        for (auto const& entry : page.events)
            events.push_back(entry.value);
        return Response(request, true, {{"schema", "native-event-journal/v1"}, {"epoch", _journalEpoch},
            {"observer_guid", std::to_string(journal.observer.GetRawValue())},
            {"cursor", _journalEpoch + ":" + std::to_string(page.cursor)}, {"events", std::move(events)},
            {"oldest", _journalEpoch + ":" + std::to_string(journal.buffer.Oldest())},
            {"newest", _journalEpoch + ":" + std::to_string(journal.buffer.Newest())},
            {"has_more", page.hasMore}, {"gap", page.gap}, {"reset", reset}, {"baseline", !supplied},
            {"lost_events", std::to_string(page.lost)}, {"previous_epoch_loss_unknown", reset},
            {"dropped_total", std::to_string(journal.buffer.Dropped())},
            {"excluded_addon_total", std::to_string(journal.excludedAddon)},
            {"excluded_decode_error_total", std::to_string(journal.excludedDecodeError)},
            {"sampling", Json::object{{"basic", "owned_world_update"}, {"details_interval_ms", 250},
                {"damage", "net_health_drop_not_full_combat_log"}, {"scope", "owned_self_and_visible_party"},
                {"party_baseline", "cleared_when_invisible"}}}});
    }

    void JournalAction(std::string const& name, std::string const& id, std::string const& type,
        Json::object const& response)
    {
        auto actor = _actors.find(name);
        if (actor == _actors.end())
            return;
        Player* player = actor->second->session->GetPlayer();
        if (!player)
            return;
        bool ok = response.at("ok").as_bool();
        auto field = response.if_contains("result");
        Json::object result = field && field->is_object() ? field->as_object() : Json::object{};
        std::string status = ok ? Text(result, "status") : (Text(result, "status") == "unknown" ? "unknown" : "failed");
        if (status.empty())
            status = ok ? "completed" : "failed";
        Json::object facts{{"request_id", id}, {"action_type", type}, {"status", status}, {"ok", ok}};
        if (std::string reference = Text(result, "request_id"); !reference.empty() && reference != id)
            facts["referenced_request_id"] = reference;
        if (auto error = response.if_contains("error"); error && error->is_object())
            facts["error_code"] = Text(error->as_object(), "code");
        if (std::string reason = Text(result, "reason"); !reason.empty())
            facts["reason"] = reason.substr(0, 128);
        for (char const* key : {"target_guid", "quest_id", "arrived", "partial", "copper", "skipped_slots",
                               "reward_receipt", "tracking_quest_rewarded"})
            if (auto value = result.if_contains(key); value && !value->is_object() && !value->is_array())
                facts[key] = *value;
        JournalAppend(player, "action_result", facts);
        if (type == "loot" && ok && status == "completed")
        {
            if (auto items = result.if_contains("items"); items && items->is_array())
                facts["items"] = *items;
            JournalAppend(player, "loot_result", std::move(facts));
        }
    }

    void JournalStateTransitions(Player* observer, Json::object const& before, Json::object const& after,
        ObjectGuid actor, char const* source, uint32 interval)
    {
        if (before.empty())
            return;
        JournalActorDelta delta = CompareJournalActorStates(
            {before.at("alive").as_bool(), before.at("combat").as_bool(), before.at("health").to_number<uint64>()},
            {after.at("alive").as_bool(), after.at("combat").as_bool(), after.at("health").to_number<uint64>()});
        Json::object facts{{"source", source}, {"sample_interval_ms", interval}};
        if (delta.combatStarted || delta.combatEnded)
        {
            facts["in_combat"] = delta.combatStarted;
            JournalAppend(observer, delta.combatStarted ? "combat_started" : "combat_ended", facts, actor);
        }
        if (delta.died || delta.resurrected)
        {
            facts["alive"] = delta.resurrected;
            JournalAppend(observer, delta.died ? "death" : "resurrected", facts, actor);
        }
        if (delta.healthLoss)
        {
            facts["before_health"] = before.at("health");
            facts["health"] = after.at("health");
            facts["net_health_loss"] = delta.healthLoss;
            facts["damage_semantics"] = "net_health_drop_not_full_combat_log";
            JournalAppend(observer, "damage", std::move(facts), actor);
        }
    }

    void SampleJournal(Actor& actor, Player* player)
    {
        Json::object basic{{"health", player->GetHealth()}, {"alive", player->IsAlive()},
            {"combat", player->IsInCombat()}, {"map_id", player->GetMapId()},
            {"zone_id", player->GetZoneId()}, {"area_id", player->GetAreaId()}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _journals[player->GetName()].observer = player->GetGUID();
        }
        if (!actor.journalBasic.empty())
        {
            JournalStateTransitions(player, actor.journalBasic, basic, player->GetGUID(),
                "owned_world_update", 0);
            if (actor.journalBasic.at("map_id") != basic.at("map_id")
                || actor.journalBasic.at("zone_id") != basic.at("zone_id")
                || actor.journalBasic.at("area_id") != basic.at("area_id"))
                JournalAppend(player, "area_changed", {{"before_map_id", actor.journalBasic.at("map_id")},
                    {"map_id", player->GetMapId()}, {"zone_id", player->GetZoneId()},
                    {"area_id", player->GetAreaId()}});
        }
        actor.journalBasic = std::move(basic);
        auto now = std::chrono::steady_clock::now();
        if (now < actor.journalNextDetails)
            return;
        actor.journalNextDetails = now + std::chrono::milliseconds(250);
        SampleJournalDetails(actor, player);
    }

    void SampleJournalDetails(Actor& actor, Player* player)
    {
        std::map<uint32, uint64> items;
        auto itemCount = [&items](Item* item)
        {
            if (item)
                items[item->GetEntry()] += item->GetCount();
        };
        for (uint8 slot = 0; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            itemCount(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    itemCount(container->GetItemByPos(uint8(slot)));
        if (actor.journalDetailsReady && items != actor.journalInventory)
        {
            Json::array changes;
            std::set<uint32> identifiers;
            for (auto const& [id, count] : items)
                identifiers.insert(id);
            for (auto const& [id, count] : actor.journalInventory)
                identifiers.insert(id);
            for (uint32 id : identifiers)
            {
                uint64 before = actor.journalInventory.contains(id) ? actor.journalInventory.at(id) : 0;
                uint64 after = items.contains(id) ? items.at(id) : 0;
                if (before != after)
                    changes.emplace_back(Json::object{{"item_id", id}, {"before", before}, {"after", after}});
            }
            JournalAppend(player, "inventory_changed",
                {{"changes", std::move(changes)}, {"source", "carried_item_counts"}});
        }
        actor.journalInventory = std::move(items);
        std::map<uint32, Json::object> quests;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 id = player->GetQuestSlotQuestId(slot))
            {
                Json::array objectives;
                Json::array questItems;
                for (uint8 index = 0; index < QUEST_OBJECTIVES_COUNT; ++index)
                    objectives.push_back(player->GetQuestSlotCounter(slot, index));
                if (Quest const* quest = sObjectMgr->GetQuestTemplate(id))
                    for (uint8 index = 0; index < QUEST_ITEM_OBJECTIVES_COUNT; ++index)
                        if (quest->RequiredItemId[index])
                            questItems.emplace_back(Json::object{{"item_id", quest->RequiredItemId[index]},
                                {"current", player->GetItemCount(quest->RequiredItemId[index])},
                                {"required", quest->RequiredItemCount[index]}});
                quests[id] = {{"status", uint32(player->GetQuestStatus(id))},
                    {"objectives", std::move(objectives)}, {"item_objectives", std::move(questItems)}};
                quests[id]["exploration_or_event"] = QuestCompletionFacts(player, id).at("exploration_or_event");
            }
        if (actor.journalDetailsReady)
        {
            for (auto const& [id, facts] : quests)
                if (!actor.journalQuests.contains(id) || actor.journalQuests.at(id) != facts)
                    JournalAppend(player, "quest_changed", {{"quest_id", id},
                        {"change", actor.journalQuests.contains(id) ? "updated" : "added"}, {"current", facts}});
            for (auto const& [id, facts] : actor.journalQuests)
                if (!quests.contains(id))
                    JournalAppend(player, "quest_changed", {{"quest_id", id}, {"change", "removed"}});
        }
        actor.journalQuests = std::move(quests);
        std::set<ObjectGuid> currentMembers;
        if (Group* group = player->GetGroup())
            for (auto const& member : group->GetMemberSlots())
            {
                if (member.guid == player->GetGUID() || currentMembers.size() == MAXRAIDSIZE)
                    continue;
                currentMembers.insert(member.guid);
                Player* other = ObjectAccessor::FindPlayer(member.guid);
                bool sameMap = other && other->IsInWorld() && other->GetMap() == player->GetMap();
                bool visible = sameMap && player->HaveAtClient(other) && player->CanSeeOrDetect(other);
                bool before = actor.journalParty.contains(member.guid) && actor.journalParty.at(member.guid);
                float distance = visible ? player->GetDistance(other) : 0;
                bool separated = !visible || (before ? distance > 25.0f : distance >= 30.0f);
                if (actor.journalDetailsReady && actor.journalParty.contains(member.guid) && separated != before)
                {
                    Json::object facts{{"member_guid", std::to_string(member.guid.GetRawValue())},
                        {"visible", visible}, {"same_map", sameMap}, {"separated", separated},
                        {"separation_yards", 30}, {"recovery_yards", 25},
                        {"reason", !sameMap ? "offline_or_different_map" : !visible ? "not_visible" : "distance"}};
                    facts["distance"] = visible ? Json::value(distance) : Json::value(nullptr);
                    JournalAppend(player, separated ? "party_separation" : "party_rejoined",
                        std::move(facts), member.guid);
                }
                actor.journalParty[member.guid] = separated;
                if (visible)
                {
                    Json::object state{{"health", other->GetHealth()}, {"alive", other->IsAlive()},
                        {"combat", other->IsInCombat()}};
                    if (auto previous = actor.journalPartyUnits.find(member.guid);
                        previous != actor.journalPartyUnits.end())
                        JournalStateTransitions(player, previous->second, state, member.guid,
                            "visible_party_sample", 250);
                    actor.journalPartyUnits[member.guid] = std::move(state);
                }
                else
                    actor.journalPartyUnits.erase(member.guid); // No invented damage across invisible intervals.
            }
        for (auto it = actor.journalParty.begin(); it != actor.journalParty.end();)
            if (!currentMembers.contains(it->first))
            {
                if (actor.journalDetailsReady && !it->second)
                    JournalAppend(player, "party_separation", {{"member_guid", std::to_string(it->first.GetRawValue())},
                        {"reason", "left_party"}, {"separated", true}}, it->first);
                actor.journalPartyUnits.erase(it->first);
                it = actor.journalParty.erase(it);
            }
            else
                ++it;
        actor.journalDetailsReady = true;
    }

    void LoadTaxiOperations()
    {
        if (_taxiFile.empty())
        {
            _taxiJournalHealthy = false;
            return;
        }
        std::ifstream input(_taxiFile);
        if (!input)
        {
            std::error_code error;
            bool exists = std::filesystem::exists(_taxiFile, error);
            _taxiJournalHealthy = !error && !exists;
            return;
        }
        try
        {
            std::string line;
            while (std::getline(input, line))
            {
                if (line.empty())
                    continue;
                Json::object record = Json::parse(line).as_object();
                std::string id = Text(record, "request_id");
                TaxiOperation operation;
                operation.character = Text(record, "character");
                operation.action = record.at("action").as_object();
                operation.receipt = record.at("receipt").as_object();
                operation.observedFlight = record.at("observed_flight").as_bool();
                if (id.empty() || id.size() > 128 || operation.character.empty()
                    || Text(operation.receipt, "request_id") != id
                    || Text(operation.receipt, "operation") != "taxi_start"
                    || !operation.receipt.at("pending").is_bool()
                    || !operation.receipt.at("terminal").is_bool()
                    || !operation.receipt.at("arrived").is_bool()
                    || Text(operation.receipt, "phase").empty()
                    || Text(operation.receipt, "status").empty()
                    || Text(operation.receipt, "target_guid").empty()
                    || !ValidJournalEpoch(Text(operation.receipt, "taxi_menu_id"))
                    || !Unsigned(operation.receipt, "destination_node_id", 0, TaxiMaskSize * 32)
                    || !Unsigned(operation.receipt, "source_node_id", 0, TaxiMaskSize * 32)
                    || !operation.receipt.at("route_node_ids").is_array()
                    || Text(operation.action, "type") != "taxi_start"
                    || Text(operation.action, "target_guid") != Text(operation.receipt, "target_guid")
                    || Text(operation.action, "taxi_menu_id") != Text(operation.receipt, "taxi_menu_id")
                    || Unsigned(operation.action, "destination_node_id")
                        != Unsigned(operation.receipt, "destination_node_id")
                    || operation.receipt.at("terminal").as_bool() == operation.receipt.at("pending").as_bool())
                    throw std::runtime_error("Invalid persisted taxi identity");
                _taxiOperations[id] = std::move(operation);
            }
            if (!input.eof())
                _taxiJournalHealthy = false;
        }
        catch (std::exception const&)
        {
            // A partial/corrupt paid-operation fence must never authorize another charge.
            _taxiJournalHealthy = false;
        }
    }

    bool PersistTaxiOperation(std::string const& id, TaxiOperation const& operation)
    {
        if (!_taxiJournalHealthy)
            return false;
        try
        {
            std::ofstream output(_taxiFile, std::ios::app | std::ios::binary);
            output << Json::serialize(Json::object{{"request_id", id}, {"character", operation.character},
                {"action", operation.action}, {"receipt", operation.receipt},
                {"observed_flight", operation.observedFlight}}) << '\n';
            output.flush();
            if (!output)
            {
                _taxiJournalHealthy = false;
                return false;
            }
            return true;
        }
        catch (std::exception const&)
        {
            _taxiJournalHealthy = false;
            return false;
        }
    }

    std::string PendingTaxiRequest(std::string const& character) const
    {
        for (auto const& [id, operation] : _taxiOperations)
            if (operation.character == character && operation.receipt.at("pending").as_bool())
                return id;
        return "";
    }

    bool TaxiNodeAllowed(Player* player, uint32 id) const
    {
        if (!id || id > TaxiMaskSize * 32)
            return false;
        TaxiNodesEntry const* node = sTaxiNodesStore.LookupEntry(id);
        uint32 field = (id - 1) / 32;
        uint32 bit = uint32(1) << ((id - 1) % 32);
        return node && (sTaxiNodesMask[field] & bit) != 0
            && (node->MountCreatureID[player->GetTeamId(true) == TEAM_ALLIANCE ? 1 : 0]
                || (node->MountCreatureID[0] == 32981
                    && player->IsClass(CLASS_DEATH_KNIGHT, CLASS_CONTEXT_TAXI)))
            && player->m_taxi.IsTaximaskNodeKnown(id);
    }

    std::set<uint32> KnownTaxiNodes(Player* player) const
    {
        std::set<uint32> result;
        for (uint32 id = 1; id < sTaxiNodesStore.GetNumRows() && id <= TaxiMaskSize * 32; ++id)
            if (TaxiNodeAllowed(player, id))
                result.insert(id);
        return result;
    }

    std::map<uint32, TaxiRoute> TaxiRoutes(Player* player, Creature* npc, uint32 source,
        std::set<uint32> const& known)
    {
        std::vector<TaxiEdge> edges;
        for (auto const& [from, destinations] : sTaxiPathSetBySource)
            if (known.contains(from))
                for (auto const& [to, path] : destinations)
                    if (known.contains(to) && path && path->ID < sTaxiPathNodesByPath.size()
                        && !sTaxiPathNodesByPath[path->ID].empty())
                        edges.push_back({from, to, path->price});
        return KnownTaxiRoutes(source, known, edges, player->GetReputationPriceDiscount(npc));
    }

    Creature* TaxiNpc(Player* player, ObjectGuid guid)
    {
        Creature* npc = player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_FLIGHTMASTER);
        return npc && !player->IsHostileTo(npc) && player->CanSeeOrDetect(npc)
            && player->IsWithinLOSInMap(npc) ? npc : nullptr;
    }

    bool TaxiMenuCurrent(Actor const& actor, Player* player, Creature* npc) const
    {
        TaxiMenu const& menu = actor.taxiMenu;
        return npc && !menu.id.empty() && menu.source == npc->GetGUID() && menu.map == player->GetMapId()
            && menu.instance == player->GetInstanceId() && menu.expires > std::chrono::steady_clock::now()
            && menu.node == sObjectMgr->GetNearestTaxiNode(*npc, player->GetTeamId(true))
            && menu.discount == player->GetReputationPriceDiscount(npc) && menu.known == KnownTaxiNodes(player)
            && !player->isTaxiCheater() && !player->IsInFlight();
    }

    Json::array TaxiRouteNodes(TaxiRoute const& route) const
    {
        Json::array result;
        for (uint32 node : route.nodes)
            result.emplace_back(node);
        return result;
    }

    Json::object TaxiSnapshot(Player* player)
    {
        bool inFlight = player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT);
        Json::object result{{"in_flight", inFlight}, {"phase", inFlight ? "in_flight" : "idle"},
            {"menu", nullptr}, {"flight", nullptr}, {"last_result", nullptr},
            {"journal_healthy", _taxiJournalHealthy}};
        auto actorEntry = _actors.find(player->GetName());
        if (actorEntry == _actors.end() || actorEntry->second->session->GetPlayer() != player)
            return result;
        Actor& actor = *actorEntry->second;
        TaxiMenu const& menu = actor.taxiMenu;
        if (!menu.id.empty())
        {
            Creature* npc = TaxiNpc(player, menu.source);
            bool valid = TaxiMenuCurrent(actor, player, npc);
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                menu.expires - std::chrono::steady_clock::now()).count();
            Json::array destinations;
            for (auto const& [id, route] : menu.routes)
                if (TaxiNodesEntry const* node = sTaxiNodesStore.LookupEntry(id))
                    destinations.emplace_back(Json::object{{"destination_node_id", id}, {"name", node->name[0]},
                        {"map_id", node->map_id}, {"route_node_ids", TaxiRouteNodes(route)},
                        {"price_copper", route.price}, {"affordable", player->GetMoney() >= route.price},
                        {"available", valid}, {"known", true}, {"faction_eligible", true}});
            TaxiNodesEntry const* source = sTaxiNodesStore.LookupEntry(menu.node);
            result["menu"] = Json::object{{"taxi_menu_id", menu.id},
                {"target_guid", std::to_string(menu.source.GetRawValue())}, {"source_node_id", menu.node},
                {"source_name", source ? source->name[0] : ""}, {"valid", valid}, {"current", valid},
                {"remaining_ms", std::max<int64>(remaining, 0)}, {"destinations", std::move(destinations)}};
            if (!inFlight && valid)
                result["phase"] = "menu_open";
        }
        std::string pending = PendingTaxiRequest(player->GetName());
        auto operation = _taxiOperations.find(pending.empty() ? actor.taxiFlightRequest : pending);
        if (operation != _taxiOperations.end())
        {
            Json::object flight = operation->second.receipt;
            flight["current_source_node_id"] = player->m_taxi.GetTaxiSource();
            flight["current_destination_node_id"] = player->m_taxi.GetTaxiDestination();
            flight["map_id"] = player->GetMapId();
            flight["path_node_index"] = nullptr;
            flight["path_node_count"] = nullptr;
            if (auto movement = dynamic_cast<FlightPathMovementGenerator*>(player->GetMotionMaster()->top()))
            {
                flight["path_node_index"] = movement->GetCurrentNode();
                flight["path_node_count"] = movement->GetPath().size();
            }
            result["last_result"] = operation->second.receipt;
            if (inFlight || operation->second.receipt.at("pending").as_bool())
            {
                result["flight"] = std::move(flight);
                result["phase"] = Text(operation->second.receipt, "phase");
            }
        }
        return result;
    }

    void ProcessTaxi(Actor& actor, Player* player)
    {
        if (actor.taxiFlightRequest.empty())
            actor.taxiFlightRequest = PendingTaxiRequest(player->GetName());
        bool flying = player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT);
        auto flight = dynamic_cast<FlightPathMovementGenerator*>(player->GetMotionMaster()->top());
        if (player->movespline && TaxiSplineAckReady(flying, player->IsBeingTeleported(),
            player->movespline->Finalized(), flight != nullptr, player->movespline->GetId(),
            actor.taxiAcknowledgedSpline))
        {
            // The regular client sends SPLINE_DONE only after this server spline ends.
            // The normal handler performs the cross-map taxi transfer and its path bookkeeping.
            uint32 end = flight->GetPathAtMapEnd();
            TaxiNodesEntry const* next = sTaxiNodesStore.LookupEntry(player->m_taxi.GetTaxiDestination());
            if (next && next->map_id != player->GetMapId() && end < flight->GetPath().size()
                && flight->GetCurrentNode() < flight->GetPath().size()
                && flight->GetPath()[end]->mapid == next->map_id)
            {
                actor.taxiAcknowledgedSpline = player->movespline->GetId();
                MovementInfo movement = player->m_movementInfo;
                movement.guid = player->GetGUID();
                movement.pos.Relocate(player->GetPosition());
                WorldPacket packet(CMSG_MOVE_SPLINE_DONE, 64);
                actor.session->WriteMovementInfo(&packet, &movement);
                packet << player->movespline->GetId();
                actor.session->HandleMoveSplineDoneOpcode(packet);
            }
        }
        auto found = _taxiOperations.find(actor.taxiFlightRequest);
        if (found == _taxiOperations.end() || !found->second.receipt.at("pending").as_bool())
            return;
        TaxiOperation& operation = found->second;
        if (flying)
        {
            if (!operation.observedFlight)
            {
                operation.observedFlight = true;
                operation.receipt["phase"] = "in_flight";
                PersistTaxiOperation(found->first, operation);
            }
            return;
        }
        if (player->IsBeingTeleported() || !operation.observedFlight)
            return;
        uint32 destination = Unsigned(operation.receipt, "destination_node_id");
        TaxiNodesEntry const* node = sTaxiNodesStore.LookupEntry(destination);
        bool arrived = TaxiLandedAtDestination(operation.observedFlight, flying, player->IsBeingTeleported(),
            player->IsAlive(), player->m_taxi.empty(), flight != nullptr,
            node && player->GetMapId() == node->map_id,
            node ? player->GetDistance(node->x, node->y, node->z) : 100000.0f);
        operation.receipt["status"] = arrived ? "completed" : "failed";
        operation.receipt["phase"] = arrived ? "arrived" : "interrupted";
        operation.receipt["pending"] = false;
        operation.receipt["terminal"] = true;
        operation.receipt["arrived"] = arrived;
        operation.receipt["position"] = PositionOf(player);
        operation.receipt["reason"] = arrived ? "normal_native_flight_landed" : "flight_ended_without_destination";
        bool persisted = PersistTaxiOperation(found->first, operation);
        operation.receipt["receipt_persisted"] = persisted;
        Finish(found->first, arrived, operation.receipt);
        JournalAppend(player, arrived ? "taxi_arrived" : "taxi_interrupted", operation.receipt);
    }

    Json::object TaxiAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        std::string type = Text(action, "type");
        std::string id = Text(request, "id");
        for (auto const& field : action)
            if (field.key() != "type" && field.key() != "target_guid"
                && !(type == "taxi_start" && (field.key() == "taxi_menu_id" || field.key() == "destination_node_id")))
                return Error(request, "invalid_taxi_action", "Taxi actions accept only their advertised exact fields");
        if (!action.if_contains("target_guid") || !GuidNumber(action, "target_guid"))
            return Error(request, "invalid_flightmaster", "target_guid must identify the advertised flightmaster");
        if (type == "taxi_start" && (!ValidJournalEpoch(Text(action, "taxi_menu_id"))
            || !Unsigned(action, "destination_node_id", 0, TaxiMaskSize * 32)))
            return Error(request, "invalid_taxi_action",
                "Use the advertised taxi nonce and a positive destination node");
        if (!player->IsAlive())
            return Error(request, "dead", "Ordinary flightmasters do not transport dead characters");
        if (type == "taxi_start")
        {
            auto previous = _taxiOperations.find(id);
            if (previous != _taxiOperations.end())
            {
                if (previous->second.character != player->GetName() || previous->second.action != action)
                    return Error(request, "id_conflict", "Original paid-flight UUID is bound to another action");
                return Response(request, Text(previous->second.receipt, "status") != "failed",
                    previous->second.receipt);
            }
        }
        if (player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT))
            return Error(request, "in_flight", "Observe the existing native flight; do not start or reopen it");
        if (!_taxiJournalHealthy)
            return Error(request, "taxi_journal_unavailable", "Paid-flight uncertainty journal requires repair");
        if (!PendingTaxiRequest(player->GetName()).empty())
            return Error(request, "taxi_outcome_unknown", "Monitor the original paid-flight UUID; do not retry");
        if (player->isTaxiCheater())
            return Error(request, "taxi_cheat_enabled",
                "Ordinary paid-flight discovery requires the real known-node mask");
        Creature* npc = TaxiNpc(player, ObjectGuid(GuidNumber(action, "target_guid")));
        if (!npc)
            return Error(request, "invalid_flightmaster",
                "Use a visible friendly flightmaster in normal interaction range");
        uint32 source = sObjectMgr->GetNearestTaxiNode(*npc, player->GetTeamId(true));
        if (!source || source > TaxiMaskSize * 32)
            return Error(request, "taxi_node_unavailable", "The flightmaster has no ordinary faction taxi node");
        if (type == "taxi_list")
        {
            ObjectGuid sourceGuid = npc->GetGUID();
            TaxiPacketContext context;
            context.session = actor.session.get();
            TaxiPacketScope scope(context);
            actor.taxiMenu = {};
            WorldPacket packet(CMSG_TAXIQUERYAVAILABLENODES, 8);
            packet << sourceGuid;
            actor.session->HandleTaxiQueryAvailableNodes(packet);
            if (context.learned)
            {
                Json::object result{{"status", "completed"}, {"phase", "node_learned"},
                    {"request_id", id}, {"target_guid", std::to_string(sourceGuid.GetRawValue())},
                    {"source_node_id", source}, {"next_action", "taxi_list"}, {"menu_open", false}};
                JournalAppend(player, "taxi_node_learned", result);
                return Response(request, true, std::move(result));
            }
            npc = TaxiNpc(player, sourceGuid);
            if (!npc || context.menuNode != source || context.menuSource != sourceGuid)
                return Error(request, "taxi_menu_not_open", "The normal flightmaster query did not open a menu");
            TaxiMenu& menu = actor.taxiMenu;
            for (uint8 index = 0; index < 4; ++index)
                menu.id += SpeechHex(urand(0, 0xFFFFFFFF), 8);
            menu.source = npc->GetGUID();
            menu.node = source;
            menu.map = player->GetMapId();
            menu.instance = player->GetInstanceId();
            menu.discount = player->GetReputationPriceDiscount(npc);
            menu.known = KnownTaxiNodes(player);
            menu.routes = TaxiRoutes(player, npc, source, menu.known);
            menu.expires = std::chrono::steady_clock::now() + std::chrono::seconds(60);
            Json::object result{{"status", "completed"}, {"phase", "menu_open"}, {"request_id", id},
                {"menu_open", true}, {"taxi", TaxiSnapshot(player)}};
            JournalAppend(player, "taxi_menu_opened", {{"request_id", id}, {"taxi_menu_id", menu.id},
                {"target_guid", std::to_string(menu.source.GetRawValue())}, {"source_node_id", source}});
            return Response(request, true, std::move(result));
        }
        if (sWorld->getIntConfig(CONFIG_INSTANT_TAXI) != 0)
            return Error(request, "instant_taxi_disabled",
                "The bridge requires normal flight, not instant-taxi configuration");
        TaxiMenu const& menu = actor.taxiMenu;
        if (Text(action, "taxi_menu_id") != menu.id || !TaxiMenuCurrent(actor, player, npc))
            return Error(request, "stale_taxi_menu", "Open a fresh normal flightmaster menu before selecting a route");
        uint32 destination = Unsigned(action, "destination_node_id", 0, TaxiMaskSize * 32);
        auto route = menu.routes.find(destination);
        auto currentRoutes = TaxiRoutes(player, npc, source, menu.known);
        auto current = currentRoutes.find(destination);
        if (route == menu.routes.end() || current == currentRoutes.end() || route->second != current->second)
            return Error(request, "stale_taxi_route",
                "Select an unchanged known reachable destination from the current menu");
        if (player->GetMoney() < route->second.price)
            return Error(request, "not_enough_money",
                "The normal route's complete copper fare is no longer affordable");
        if (player->IsInCombat() || player->HasUnitState(UNIT_STATE_STUNNED | UNIT_STATE_ROOT)
            || player->IsMounted() || player->IsNonMeleeSpellCast(false) || player->GetSession()->IsLoggingOut())
            return Error(request, "taxi_player_busy", "The character cannot begin a normal paid flight now");
        if (_taxiOperations.size() >= 4096)
            return Error(request, "taxi_journal_full",
                "Paid-operation history requires archival before another flight");
        TaxiOperation operation;
        operation.character = player->GetName();
        operation.action = action;
        operation.receipt = {{"operation", "taxi_start"}, {"request_id", id},
            {"target_guid", std::to_string(npc->GetGUID().GetRawValue())}, {"taxi_menu_id", menu.id},
            {"source_node_id", source}, {"destination_node_id", destination},
            {"route_node_ids", TaxiRouteNodes(route->second)}, {"price_copper", route->second.price},
            {"status", "accepted"}, {"phase", "outcome_unknown"}, {"pending", true},
            {"terminal", false}, {"arrived", false}, {"persistent", true}};
        if (!PersistTaxiOperation(id, operation))
            return Error(request, "taxi_journal_unavailable",
                "No charge attempted because the paid-flight fence could not be saved");
        _taxiOperations[id] = operation;
        actor.taxiFlightRequest = id;
        if (!actor.motionId.empty())
        {
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_taxi"}});
            actor.motionId.clear();
        }
        ClearCosmeticEmote(actor, player);
        CancelOpeningLoot(actor, "superseded_by_taxi");
        uint32 money = player->GetMoney();
        TaxiPacketContext context;
        context.session = actor.session.get();
        TaxiPacketScope scope(context);
        WorldPacket packet(CMSG_ACTIVATETAXIEXPRESS, 12 + route->second.nodes.size() * 4);
        packet << npc->GetGUID() << uint32(route->second.nodes.size());
        for (uint32 node : route->second.nodes)
            packet << node;
        actor.session->HandleActivateTaxiExpressOpcode(packet);
        TaxiOperation& saved = _taxiOperations.at(id);
        saved.receipt["activation_reply"] = context.reply ? Json::value(*context.reply) : Json::value(nullptr);
        saved.receipt["initial_charge_copper"] = money >= player->GetMoney() ? money - player->GetMoney() : 0;
        bool flying = player->IsInFlight() && player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT)
            && player->GetMotionMaster()->GetCurrentMovementGeneratorType() == FLIGHT_MOTION_TYPE;
        saved.observedFlight = flying;
        if (flying)
        {
            saved.receipt["phase"] = "in_flight";
            actor.taxiMenu = {};
            JournalAppend(player, "taxi_started", saved.receipt);
        }
        else if (context.reply && *context.reply != ERR_TAXIOK && player->GetMoney() == money)
        {
            saved.receipt["status"] = "failed";
            saved.receipt["phase"] = "rejected";
            saved.receipt["pending"] = false;
            saved.receipt["terminal"] = true;
            saved.receipt["reason"] = "normal_taxi_handler_rejected";
        }
        saved.receipt["receipt_persisted"] = PersistTaxiOperation(id, saved);
        return Response(request, Text(saved.receipt, "status") != "failed", saved.receipt);
    }

    bool QuestAreaTriggerPlayerReady(Actor const& actor, Player* player)
    {
        if (actor.phase != "ready" || !player || player->GetSession() != actor.session.get()
            || !actor.session->IsHeadless() || !player->IsInWorld() || !player->IsAlive()
            || player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT)
            || player->IsBeingTeleportedFar() || player->IsBeingTeleportedNear()
            || player->GetTransport() || player->GetVehicle())
            return false;
        auto currentActor = _actors.find(player->GetName());
        if (currentActor == _actors.end() || currentActor->second.get() != &actor)
            return false;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto owned = _ownedCharacters.find(actor.session.get());
        return owned != _ownedCharacters.end() && owned->second == player->GetGUID();
    }

    bool ProcessQuestAreaTriggers(Actor& actor, Player*& player)
    {
        if (!QuestAreaTriggerPlayerReady(actor, player))
        {
            actor.questAreaTriggers.Reset();
            return player != nullptr;
        }
        ObjectGuid actorGuid = player->GetGUID();
        uint32 map = player->GetMapId();
        uint32 instance = player->GetInstanceId();
        if (!actor.questAreaTriggers.BeginSample(EmoteMilliseconds(), map, instance))
            return true;
        // Copy IDs, not ObjectMgr iterators or pointers, across script callbacks.
        std::vector<std::pair<uint32, uint32>> candidates;
        for (auto const& relation : sObjectMgr->GetQuestAreaTriggerStore())
            candidates.emplace_back(relation.first, relation.second);
        std::set<uint32> observed;
        for (auto const& [triggerId, expectedQuest] : candidates)
        {
            // Teleport-linked triggers use one shared normal notification below,
            // including any quest credit the same handler awards before teleporting.
            if (sObjectMgr->GetAreaTriggerTeleport(triggerId))
                continue;
            observed.insert(triggerId);
            uint32 questId = sObjectMgr->GetQuestForAreaTrigger(triggerId);
            AreaTrigger const* area = sObjectMgr->GetAreaTrigger(triggerId);
            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            auto const& statuses = player->getQuestStatusMap();
            auto status = statuses.find(questId);
            QuestAreaTriggerFacts facts;
            facts.ownedReady = QuestAreaTriggerPlayerReady(actor, player);
            facts.triggerKnown = area != nullptr;
            facts.linkedQuestKnown = quest && questId && questId == expectedQuest;
            facts.questStatusKnown = status != statuses.end();
            facts.questIncomplete = player->GetQuestStatus(questId) == QUEST_STATUS_INCOMPLETE;
            facts.explorationRequired = quest && quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT);
            facts.explorationRecorded = status != statuses.end() && status->second.Explored;
            bool eligible = QuestAreaTriggerEligible(facts);
            bool inside = eligible && player->IsInAreaTriggerRadius(area);
            if (!actor.questAreaTriggers.Observe(triggerId, questId, eligible, inside))
                continue;
            // This replaces the client's proximity notification only. The normal
            // handler rechecks map/geometry, scripts and held quest state; it owns credit.
            WorldPacket packet(CMSG_AREATRIGGER, 4);
            packet << triggerId;
            actor.session->HandleAreaTriggerOpcode(packet);
            player = actor.session->GetPlayer();
            if (!QuestAreaTriggerPlayerReady(actor, player) || player->GetGUID() != actorGuid
                || player->GetMapId() != map || player->GetInstanceId() != instance)
            {
                actor.questAreaTriggers.Reset();
                return false;
            }
        }
        actor.questAreaTriggers.Retain(observed);
        return true;
    }

    bool PortalAreaTriggerPlayerCurrent(Actor const& actor, Player* player)
    {
        if (actor.phase != "ready" || !player || actor.session->GetPlayer() != player
            || player->GetSession() != actor.session.get() || !actor.session->IsHeadless()
            || !player->IsInWorld() || player->IsDuringRemoveFromWorld())
            return false;
        auto currentActor = _actors.find(player->GetName());
        if (currentActor == _actors.end() || currentActor->second.get() != &actor)
            return false;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto owned = _ownedCharacters.find(actor.session.get());
        return owned != _ownedCharacters.end() && owned->second == player->GetGUID();
    }

    bool PortalAreaTriggerPlayerReady(Actor const& actor, Player* player)
    {
        return PortalAreaTriggerPlayerCurrent(actor, player) && (player->IsAlive() || IsReleasedGhost(player))
            && player->m_mover == player && !player->IsInFlight() && !player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT)
            && !player->IsBeingTeleportedFar() && !player->IsBeingTeleportedNear()
            && !player->GetTransport() && !player->GetVehicle();
    }

    bool ProcessPortalAreaTriggers(Actor& actor, Player*& player)
    {
        if (!PortalAreaTriggerPlayerReady(actor, player))
        {
            actor.portalAreaTriggers.Reset();
            return PortalAreaTriggerPlayerCurrent(actor, player)
                && !player->IsBeingTeleportedFar() && !player->IsBeingTeleportedNear();
        }
        ObjectGuid actorGuid = player->GetGUID();
        uint32 map = player->GetMapId();
        uint32 instance = player->GetInstanceId();
        if (!actor.portalAreaTriggers.BeginSample(EmoteMilliseconds(), map, instance))
            return true;
        // Keep only IDs across normal handlers: scripts may reload definitions or detach this actor.
        std::vector<uint32> candidates;
        for (auto const& relation : sObjectMgr->GetAllAreaTriggerTeleports())
            candidates.push_back(relation.first);
        std::sort(candidates.begin(), candidates.end());
        std::set<uint32> observed;
        for (uint32 triggerId : candidates)
        {
            AreaTrigger const* area = sObjectMgr->GetAreaTrigger(triggerId);
            if (!sObjectMgr->GetAreaTriggerTeleport(triggerId) || !area || area->map != map)
                continue;
            observed.insert(triggerId);
            if (!actor.portalAreaTriggers.Observe(triggerId, player->IsInAreaTriggerRadius(area)))
                continue;
            // Replace only the missing client proximity packet. The normal handler
            // owns scripts, group/bind/access checks and any resulting instance transfer.
            WorldPacket packet(CMSG_AREATRIGGER, 4);
            packet << triggerId;
            actor.session->HandleAreaTriggerOpcode(packet);
            player = actor.session->GetPlayer();
            if (!PortalAreaTriggerPlayerReady(actor, player) || player->GetGUID() != actorGuid
                || player->GetMapId() != map || player->GetInstanceId() != instance)
            {
                actor.portalAreaTriggers.Reset();
                return false;
            }
        }
        actor.portalAreaTriggers.Retain(observed);
        return true;
    }

    bool ReconcileOwnedTransport(std::string const& name, Actor& actor, Player* player)
    {
        if (!player || actor.phase != "ready" || actor.session->GetPlayer() != player
            || !actor.session->IsHeadless() || !player->IsInWorld() || player->IsDuringRemoveFromWorld()
            || player->IsBeingTeleported() || player->m_mover != player || player->GetVehicle()
            || player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT))
            return true;
        Transport* previous = player->GetTransport();
        // Missing/transitioning collision data is unknown, not evidence to leave
        // a native carrier during loading, removal or its normal worldport.
        if (previous && (!previous->IsInWorld() || !previous->IsInMap(player)
            || !previous->InSamePhase(player) || !previous->m_model || !previous->m_model->isEnabled()))
            return true;
        // AddPassenger(withAll) assumes any existing pointer can be removed.
        // Do not re-enter the same carrier's lock to repair an orphan pointer.
        if (previous && !previous->GetPassengers().contains(player))
            return true;
        Transport* support = OwnedTransportSupport(player);
        ObjectGuid previousGuid = previous ? previous->GetGUID() : ObjectGuid::Empty;
        ObjectGuid supportGuid = support ? support->GetGUID() : ObjectGuid::Empty;
        bool consistent = !previous || (previous->GetPassengers().contains(player)
            && player->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT)
            && player->m_movementInfo.transport.guid == previous->GetGUID());
        if (previous == support && consistent)
            return true;
        auto stillOwned = [this, &name, &actor, player]()
        {
            auto found = _actors.find(name);
            return found != _actors.end() && found->second.get() == &actor
                && actor.session->GetPlayer() == player;
        };
        Map* originalMap = player->GetMap();
        uint32 originalPhase = player->GetPhaseMask();
        Position originalPosition(*player);
        auto stillReady = [&]()
        {
            return stillOwned() && actor.phase == "ready" && actor.session->IsHeadless()
                && player->IsInWorld() && !player->IsDuringRemoveFromWorld() && !player->IsBeingTeleported()
                && player->m_mover == player && !player->GetVehicle() && !player->IsInFlight()
                && !player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT) && player->GetMap() == originalMap
                && player->GetPhaseMask() == originalPhase
                && player->GetPositionX() == originalPosition.GetPositionX()
                && player->GetPositionY() == originalPosition.GetPositionY()
                && player->GetPositionZ() == originalPosition.GetPositionZ();
        };
        auto resolveCarrier = [&](ObjectGuid guid, bool requireContact) -> Transport*
        {
            // Re-resolve after callbacks. A previously sampled raw pointer may
            // have left this map or been removed without ending the session.
            for (Transport* current : player->GetMap()->GetAllTransports())
                if (current->GetGUID() == guid && current->IsInWorld() && current->IsInMap(player)
                    && current->InSamePhase(player) && current->m_model && current->m_model->isEnabled()
                    && (!requireContact || OwnedTransportContact(player, current, guid != previousGuid)))
                    return current;
            return nullptr;
        };
        // Never evaluate an old world/local spline in a newly changed frame.
        // Preserve normal Follow/Chase generators; only an owned fixed world
        // point is retired and reported as interrupted, never as arrival.
        player->DisableSpline();
        if (!actor.motionId.empty())
        {
            player->GetMotionMaster()->Clear();
            Finish(actor.motionId, false, {{"status", "failed"}, {"action_type", "move_to"},
                {"request_id", actor.motionId}, {"reason", "transport_frame_changed"}, {"arrived", false},
                {"previous_transport_guid", std::to_string(previousGuid.GetRawValue())},
                {"transport_guid", std::to_string(supportGuid.GetRawValue())}});
            actor.motionId.clear();
        }
        if (!stillReady())
            return false;
        // Normal Playerbots/owned-creature passenger bookkeeping, with stricter
        // physical contact and no relocation or automatic boarding destination.
        if (previousGuid)
        {
            Transport* current = resolveCarrier(previousGuid, false);
            if (!current || player->GetTransport() != current || !current->GetPassengers().contains(player))
                return false;
            current->RemovePassenger(player, true);
        }
        if (!stillReady() || player->GetTransport())
            return false;
        if (supportGuid)
        {
            Transport* current = resolveCarrier(supportGuid, true);
            if (!current)
                return false;
            current->AddPassenger(player, true);
        }
        if (!stillReady())
            return false;
        if (supportGuid)
        {
            Transport* current = resolveCarrier(supportGuid, true);
            if (!current || player->GetTransport() != current || !current->GetPassengers().contains(player)
                || !player->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT)
                || player->m_movementInfo.transport.guid != supportGuid)
                return false;
        }
        else if (player->GetTransport())
            return false;
        player->StopMovingOnCurrentPos();
        return true;
    }

    void Update()
    {
        // World::Update calls this after MapMgr::Update has joined its workers.
        PruneQuestLootGenerations();
        ProcessQuestLootQueries();
        // Normal handlers/scripts may detach actors; retain stable owners and iteration.
        auto const actors = _actors;
        for (auto const& [name, actor] : actors)
        {
            auto registered = [this, &name, &actor]()
            {
                auto current = _actors.find(name);
                return current != _actors.end() && current->second == actor;
            };
            if (!registered())
                continue;
            actor->session->ProcessQueryCallbacks();
            if (!registered())
                continue;
            if (actor->phase == "loading" && std::chrono::steady_clock::now() > actor->loginDeadline)
            {
                // The eventual callback checks this flag before loading a Player.
                actor->loginCancelled = true;
                actor->phase = "failed";
                Finish(actor->pendingId, false, {{"status", "failed"}, {"reason", "login_timeout"}});
            }
            if (actor->phase == "creating")
            {
                int code = CreationResult(actor->session.get());
                if (code >= 0)
                {
                    actor->phase = code == CHAR_CREATE_SUCCESS ? "created" : "failed";
                    Finish(actor->pendingId, code == CHAR_CREATE_SUCCESS, {
                        {"status", code == CHAR_CREATE_SUCCESS ? "completed" : "failed"},
                        {"creation_code", code}, {"character", name}});
                }
            }
            Player* player = actor->session->GetPlayer();
            if (!player)
            {
                EndAutoRun(*actor, nullptr, "interrupted", "actor_session_ended");
                FinalizeCookingSession(*actor, nullptr, "actor_session_ended");
                continue;
            }
            if (player->IsBeingTeleportedFar())
            {
                actor->session->HandleMoveWorldportAck();
                if (!registered())
                    continue;
                player = actor->session->GetPlayer();
                if (!player)
                    continue;
                ++actor->teleportAckSerial;
            }
            if (player->IsBeingTeleportedNear())
            {
                WorldPacket packet(MSG_MOVE_TELEPORT_ACK, 20);
                packet << player->GetPackGUID() << uint32(0) << uint32(0);
                actor->session->HandleMoveTeleportAck(packet);
                if (!registered())
                    continue;
                player = actor->session->GetPlayer();
                if (!player)
                    continue;
                ++actor->teleportAckSerial;
            }
            if (actor->phase == "ready")
            {
                bool carrierReady = ReconcileOwnedTransport(name, *actor, player);
                if (!registered())
                    continue;
                player = actor->session->GetPlayer();
                if (!player)
                {
                    EndAutoRun(*actor, nullptr, "interrupted", "actor_session_ended");
                    continue;
                }
                ProcessAutoRunCommands(*actor, player, carrierReady);
                if (!registered())
                    continue;
                player = actor->session->GetPlayer();
                if (!player || actor->phase != "ready")
                    continue;
                if (!carrierReady)
                {
                    if (actor->autorun.active)
                    {
                        actor->autorun.phase = "blocked";
                        actor->autorun.blockedReason = "transport_frame_not_ready";
                        if (std::chrono::steady_clock::now() >= actor->autorun.deadline)
                            EndAutoRun(*actor, player, "expired", "duration_elapsed", true);
                    }
                    continue;
                }
                if (!ProcessQuestAreaTriggers(*actor, player))
                    continue;
                if (!ProcessPortalAreaTriggers(*actor, player))
                    continue;
                ProcessResurrectionResponse(*actor, player);
                RefreshResurrectionOffer(player);
                RefreshQuestLifecycleBaseline(player);
                RefreshBankFrame(player);
                ProcessBagReportCommands(*actor, player);
                ProcessFollowFormationCommands(*actor, player);
                ProcessTaxi(*actor, player);
                if (player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT))
                {
                    // Native taxi motion owns execution until landing; no follow/escape/housekeeping clear.
                    ProcessProtectionChanges(*actor, player);
                    if (player->IsInWorld())
                        SampleJournal(*actor, player);
                    continue;
                }
                RefreshSpiritHealerFrames(player);
                if (player->isMoving() || player->IsInCombat() || player->IsNonMeleeSpellCast(false))
                    ClearCosmeticEmote(*actor, player);
                RefreshTrade(player);
                ProcessSharedQuest(*actor, player);
                ProcessQuestAbandonCommands(*actor, player);
                UpdateProtection(*actor, player);
                ProcessAutoRun(*actor, player);
                if (!registered())
                    continue;
                player = actor->session->GetPlayer();
                if (!player || !player->IsInWorld())
                    continue;
                ProcessOpeningLoot(*actor, player);
                ProcessItemUse(*actor, player);
                ProcessFeast(*actor, player);
                ProcessCooking(*actor, player);
                ProcessCookingBook(*actor, player);
                RefreshFollowFormation(*actor, player);
                if (player->IsInWorld())
                    SampleJournal(*actor, player);
            }
            if (!actor->motionId.empty())
            {
                bool ghost = IsReleasedGhost(player);
                if ((!player->IsAlive() && !ghost) || ghost != actor->motionAsGhost
                    || std::chrono::steady_clock::now() > actor->motionDeadline)
                {
                    player->GetMotionMaster()->Clear();
                    player->StopMoving();
                    Finish(actor->motionId, false, {{"status", "failed"}, {"reason", "movement_timeout_or_death"}});
                    actor->motionId.clear();
                }
                else
                    CompleteOwnedPointMovement(*actor, player);
            }
        }
    }

    void Shutdown()
    {
        for (auto const& [name, actor] : _actors)
        {
            EndAutoRun(*actor, actor->session->GetPlayer(), "interrupted", "server_shutdown");
            FinalizeCookingSession(*actor, actor->session->GetPlayer(), "server_shutdown");
            CancelOpeningLoot(*actor, "server_shutdown");
            if (Player* player = actor->session->GetPlayer())
                RestorePetReactions(*actor, player);
            actor->session->LogoutPlayer(true);
            RemoveCreationResult(actor->session.get());
        }
        _actors.clear();
    }

    bool QueueQuestLootQuery(Player* requester, Player* companion, uint32 type, uint32 language,
        std::string const& message)
    {
        std::string const prefix = "VESPERLOOT\t";
        if (type != CHAT_MSG_WHISPER || language != LANG_ADDON || !message.starts_with(prefix))
            return false;
        // Consume this separate read-only protocol, including invalid requests,
        // before it can become chat or a command for the companion's model.
        if (!requester || !companion || requester == companion || OwnedPlayer(companion) != companion
            || !requester->GetSession() || requester->GetSession()->IsHeadless())
            return true;
        Group* group = companion->GetGroup();
        if (!group || group->isBGGroup() || requester->GetGroup() != group
            || group->GetLeaderGUID() != requester->GetGUID())
            return true;
        std::string body = message.substr(prefix.size());
        size_t split = body.find('|', 3);
        if (!body.starts_with("Q1|") || split == std::string::npos)
            return true;
        std::string nonce = body.substr(3, split - 3);
        std::string guid = body.substr(split + 1);
        if (nonce.empty() || nonce.size() > 24
            || nonce.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")
                != std::string::npos
            || guid.size() != 18 || !guid.starts_with("0x")
            || guid.find_first_not_of("0123456789ABCDEF", 2) != std::string::npos)
            return true;
        uint64 raw = 0;
        auto parsed = std::from_chars(guid.data() + 2, guid.data() + guid.size(), raw, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != guid.data() + guid.size() || !raw)
            return true;
        auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(_eventMutex);
        for (auto it = _questLootThrottle.begin(); it != _questLootThrottle.end();)
            if (now - it->second > std::chrono::seconds(60))
                it = _questLootThrottle.erase(it);
            else
                ++it;
        auto found = _questLootThrottle.find(requester->GetGUID());
        if ((found != _questLootThrottle.end() && now - found->second < std::chrono::milliseconds(500))
            || _questLootQueries.size() >= 32 || (found == _questLootThrottle.end() && _questLootThrottle.size() >= 32))
            return true;
        _questLootThrottle[requester->GetGUID()] = now;
        _questLootQueries.push_back({requester->GetGUID(), companion->GetGUID(), ObjectGuid(raw),
            std::move(nonce), std::move(guid), now});
        return true;
    }

    void ObserveQuestLootGeneration(Player* credited, Creature* source)
    {
        Group* group = credited ? credited->GetGroup() : nullptr;
        if (!source || !group || group->isBGGroup())
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        bool relevant = false;
        for (auto const& [session, guid] : _ownedCharacters)
            if (group->IsMember(guid))
                relevant = true;
        if (!relevant)
            return;
        if (_questLootGenerations.size() >= 128)
            _questLootGenerations.erase(std::min_element(_questLootGenerations.begin(), _questLootGenerations.end(),
                [](auto const& left, auto const& right) { return left.second.observed < right.second.observed; }));
        _questLootGenerations[{source->GetMapId(), source->GetInstanceId(), source->GetGUID()}] = {
            std::chrono::steady_clock::now(), {}};
    }

    void PruneQuestLootGenerations()
    {
        std::vector<QuestLootSource> sources;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            for (auto const& [key, generation] : _questLootGenerations)
                sources.push_back(key);
        }
        // Inspect only the bounded tracked set at the world safe point. A
        // respawn timer is not a corpse epoch: normal looting shortens it.
        for (auto const& key : sources)
        {
            auto const& [mapId, instance, guid] = key;
            Map* map = sMapMgr->FindMap(mapId, instance);
            Creature* source = map ? map->GetCreature(guid) : nullptr;
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _questLootGenerations.find(key);
            if (found != _questLootGenerations.end() && (!source || source->IsAlive()
                || std::chrono::steady_clock::now() - found->second.observed >= std::chrono::minutes(10)))
                _questLootGenerations.erase(found);
        }
    }

    void ForgetQuestLootGeneration(Creature* source)
    {
        if (!source)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        _questLootGenerations.erase({source->GetMapId(), source->GetInstanceId(), source->GetGUID()});
    }

    void ObserveQuestLootCollection(Player* player, Item* item, ObjectGuid source)
    {
        if (!player || !item || !source.IsCreatureOrVehicle() || OwnedPlayer(player) != player)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _questLootGenerations.find({player->GetMapId(), player->GetInstanceId(), source});
        if (found != _questLootGenerations.end())
            found->second.collected[player->GetGUID()].insert(item->GetEntry());
    }

    uint32 QuestLootRequirement(Player* player, uint32 itemId)
    {
        uint32 required = 0;
        for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            uint32 questId = player->GetQuestSlotQuestId(slot);
            Quest const* quest = questId ? sObjectMgr->GetQuestTemplate(questId) : nullptr;
            QuestStatus status = player->GetQuestStatus(questId);
            if (!quest || (status != QUEST_STATUS_INCOMPLETE && status != QUEST_STATUS_COMPLETE))
                continue;
            for (uint8 index = 0; index < QUEST_ITEM_OBJECTIVES_COUNT; ++index)
                if (quest->RequiredItemId[index] == itemId)
                    required = std::max(required, quest->RequiredItemCount[index]);
            for (uint8 index = 0; index < QUEST_SOURCE_ITEM_IDS_COUNT; ++index)
                if (quest->ItemDrop[index] == itemId)
                    if (ItemTemplate const* item = sObjectMgr->GetItemTemplate(itemId))
                        required = std::max(required, item->MaxCount > 0 ? uint32(item->MaxCount)
                            : quest->ItemDropQuantity[index] ? quest->ItemDropQuantity[index]
                            : item->GetMaxStackSize());
        }
        return required;
    }

    void SendQuestLootHints(Player* requester, Player* companion, QuestLootQuery const& query,
        std::string state, std::vector<QuestLootHint> const& rows)
    {
        auto send = [requester, companion](std::string const& body)
        {
            std::string message = "VESPERLOOT\t" + body;
            if (message.size() > 255)
                return;
            WorldPacket packet;
            // Mirror Player::Whisper: both packet GUID fields identify the
            // whispering player; delivery chooses the actual recipient.
            ChatHandler::BuildChatPacket(packet, CHAT_MSG_WHISPER, LANG_ADDON, companion, companion, message);
            requester->SendDirectMessage(&packet);
        };
        std::string identity = query.nonce + "|" + query.sourceText + "|";
        size_t count = std::min<size_t>(8, rows.size());
        if (rows.size() > count)
            state = "partial";
        std::string header = identity + state + "|" + std::to_string(count);
        send("R1|" + header);
        for (size_t index = 0; index < count; ++index)
        {
            auto const& row = rows[index];
            send("I1|" + identity + std::to_string(row.item) + "|" + std::to_string(row.remaining) + "|"
                + std::to_string(row.needed) + "|" + std::to_string(row.owned) + "|"
                + std::to_string(row.required) + "|" + row.state);
        }
        send("E1|" + header);
    }

    void ProcessQuestLootQueries()
    {
        std::deque<QuestLootQuery> queries;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            queries.swap(_questLootQueries);
        }
        for (auto const& query : queries)
        {
            Player* requester = ObjectAccessor::FindPlayer(query.requester);
            Player* companion = ObjectAccessor::FindPlayer(query.companion);
            Group* group = companion ? companion->GetGroup() : nullptr;
            if (!requester || !companion || OwnedPlayer(companion) != companion || !requester->IsInWorld()
                || !companion->IsInWorld() || !group || group->isBGGroup() || requester->GetGroup() != group
                || group->GetLeaderGUID() != requester->GetGUID()
                || std::chrono::steady_clock::now() - query.received > std::chrono::seconds(3))
                continue;
            Creature* source = companion->GetMap()->GetCreature(query.source);
            if (!source || source->IsAlive() || requester->GetMap() != companion->GetMap()
                || !requester->HaveAtClient(source) || !companion->HaveAtClient(source)
                || !requester->CanSeeOrDetect(source) || !companion->CanSeeOrDetect(source)
                || !requester->IsWithinDistInMap(source, 60) || !companion->IsWithinDistInMap(source, 60))
            {
                SendQuestLootHints(requester, companion, query, "unavailable", {});
                continue;
            }
            bool generated = false;
            std::set<uint32> collected;
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                auto key = QuestLootSource{source->GetMapId(), source->GetInstanceId(), source->GetGUID()};
                auto found = _questLootGenerations.find(key);
                generated = found != _questLootGenerations.end()
                    && std::chrono::steady_clock::now() - found->second.observed < std::chrono::minutes(10);
                if (generated)
                    if (auto recorded = found->second.collected.find(companion->GetGUID());
                        recorded != found->second.collected.end())
                        collected = recorded->second;
            }
            if (!generated || source->loot.loot_type == LOOT_SKINNING)
            {
                SendQuestLootHints(requester, companion, query, "unknown", {});
                continue;
            }
            if (source->GetLootRecipientGroup() != group || !source->IsDamageEnoughForLootingAndReward()
                || source->IsLootRewardDisabled() || companion->HasPendingBind())
            {
                SendQuestLootHints(requester, companion, query, "unavailable", {});
                continue;
            }
            ::Loot const& loot = source->loot;
            std::map<uint32, QuestLootHint> hints;
            bool partial = false;
            auto inspect = [&](LootItem const& item, bool questItem, uint32 index)
            {
                uint32 required = QuestLootRequirement(companion, item.itemid);
                if (!item.needs_quest && !required)
                    return;
                auto& hint = hints[item.itemid];
                hint.item = item.itemid;
                hint.required = required;
                hint.owned = companion->GetItemCount(item.itemid, true);
                bool show = true;
                bool needed = companion->HasQuestForItem(item.itemid, 0, false, &show);
                hint.needed = needed && required > hint.owned ? required - hint.owned : 0;
                if (needed && !hint.needed)
                    hint.uncertain = true;
                bool personal = questItem || item.freeforall || !item.conditions.empty();
                bool registered = !personal;
                bool consumed = false;
                if (personal)
                {
                    auto const& records = questItem ? loot.GetPlayerQuestItems()
                        : item.freeforall ? loot.GetPlayerFFAItems() : loot.GetPlayerNonQuestNonFFAConditionalItems();
                    auto found = records.find(companion->GetGUID());
                    if (found != records.end() && found->second)
                        for (auto const& record : *found->second)
                            if (record.index == index)
                            {
                                registered = true;
                                consumed = record.is_looted;
                                break;
                            }
                }
                hint.collected = collected.contains(item.itemid);
                if (!registered)
                    hint.uncertain = true;
                if (!consumed && !item.is_looted)
                {
                    if (uint64(hint.remaining) + item.count > UINT32_MAX)
                        hint.uncertain = true;
                    else
                        hint.remaining += item.count;
                    bool blocked = (!questItem && item.is_blocked)
                        || (item.rollWinnerGUID && item.rollWinnerGUID != companion->GetGUID());
                    LootMethod method = group->GetLootMethod();
                    bool restricted = item.follow_loot_rules && (item.is_blocked || method == MASTER_LOOT);
                    if ((item.follow_loot_rules || !personal) && !item.is_underthreshold
                        && (method == GROUP_LOOT || method == NEED_BEFORE_GREED) && !item.rollWinnerGUID)
                        restricted = true;
                    if (!personal && loot.roundRobinPlayer && loot.roundRobinPlayer != companion->GetGUID()
                        && method != FREE_FOR_ALL)
                        restricted = true;
                    if (!questItem && !item.is_underthreshold && method == MASTER_LOOT
                        && group->GetMasterLooterGuid() != companion->GetGUID() && !personal)
                        restricted = true;
                    if (registered && needed && hint.needed && !blocked && !restricted
                        && companion->IsAlive() && !companion->HasPlayerFlag(PLAYER_FLAGS_NO_PLAY_TIME)
                        && companion->isAllowedToLoot(source) && item.AllowedForPlayer(companion, source->GetGUID()))
                    {
                        if (uint64(hint.available) + item.count > UINT32_MAX)
                            hint.uncertain = true;
                        else
                            hint.available += item.count;
                    }
                }
            };
            for (uint32 index = 0; index < loot.quest_items.size(); ++index)
                inspect(loot.quest_items[index], true, index);
            for (uint32 index = 0; index < loot.items.size(); ++index)
                inspect(loot.items[index], false, index);
            std::vector<QuestLootHint> rows;
            for (auto& [item, hint] : hints)
            {
                if (hint.available)
                {
                    hint.state = "available";
                    hint.remaining = hint.available;
                }
                else if (hint.collected && !hint.remaining)
                    hint.state = "collected";
                else if (!hint.needed && !hint.uncertain)
                    hint.state = "not_needed";
                else if (hint.uncertain)
                    hint.state = "unknown";
                else
                    hint.state = "unavailable";
                partial = partial || hint.uncertain;
                rows.push_back(std::move(hint));
            }
            SendQuestLootHints(requester, companion, query, partial ? "partial" : "checked", rows);
        }
    }

    Creature* SpiritHealerNpc(Player* player, ObjectGuid guid)
    {
        if (!player || !IsReleasedGhost(player) || !player->IsInWorld() || player->IsBeingTeleported())
            return nullptr;
        Creature* npc = player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_SPIRITHEALER);
        return npc && player->CanSeeOrDetect(npc) && player->IsWithinLOSInMap(npc) ? npc : nullptr;
    }

    bool SpiritHealerFrameCurrent(Player* player, SpiritHealerFrame const& frame)
    {
        return frame.character == player->GetGUID() && frame.source == player->GetTarget()
            && frame.map == player->GetMapId() && frame.instance == player->GetInstanceId()
            && std::chrono::steady_clock::now() - frame.received < std::chrono::seconds(30)
            && SpiritHealerNpc(player, frame.source);
    }

    void ClearSpiritHealerFrames(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        _spiritHealerMenus.erase(session);
        _spiritHealerConfirmations.erase(session);
    }

    void ClearSpiritRecovery(Player* player)
    {
        if (!player)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        _spiritHealerMenus.erase(player->GetSession());
        _spiritHealerConfirmations.erase(player->GetSession());
        _spiritRecoveryReceipts.erase(player->GetSession());
    }

    std::optional<SpiritHealerFrame> CurrentSpiritHealerFrame(WorldSession* session, bool menu)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto const& frames = menu ? _spiritHealerMenus : _spiritHealerConfirmations;
        auto found = frames.find(session);
        return found == frames.end() ? std::nullopt : std::optional<SpiritHealerFrame>(found->second);
    }

    void RefreshSpiritHealerFrames(Player* player)
    {
        for (bool menu : {true, false})
            if (auto frame = CurrentSpiritHealerFrame(player->GetSession(), menu);
                frame && !SpiritHealerFrameCurrent(player, *frame))
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                auto& frames = menu ? _spiritHealerMenus : _spiritHealerConfirmations;
                auto found = frames.find(player->GetSession());
                if (found != frames.end() && found->second.received == frame->received)
                    frames.erase(found);
            }
    }

    void CaptureSpiritHealerFrame(WorldSession* session, WorldPacket const& packet, bool menu)
    {
        // A new menu supersedes any previous recovery dialog, including other NPCs.
        ClearSpiritHealerFrames(session);
        try
        {
            if (!menu && packet.size() != 8)
                return;
            Player* player = session->GetPlayer();
            WorldPacket copy(packet);
            SpiritHealerFrame frame;
            copy >> frame.source;
            if (!player || frame.source != player->GetTarget() || !SpiritHealerNpc(player, frame.source))
                return;
            frame.character = player->GetGUID();
            frame.map = player->GetMapId();
            frame.instance = player->GetInstanceId();
            frame.received = std::chrono::steady_clock::now();
            frame.receivedAt = Timestamp();
            if (menu)
            {
                uint32 textId, count;
                copy >> frame.menu >> textId >> count;
                if (count > 64)
                    return;
                for (uint32 index = 0; index < count; ++index)
                {
                    uint32 option, money;
                    uint8 icon, coded;
                    std::string text, confirmation;
                    copy >> option >> icon >> coded >> money >> text >> confirmation;
                    frame.options.insert(option);
                }
            }
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return;
            (menu ? _spiritHealerMenus : _spiritHealerConfirmations)[session] = std::move(frame);
        }
        catch (std::exception const&)
        {
            // Only an actual, decoded normal server dialog can authorize recovery.
        }
    }

    Json::value CorpseReclaimSnapshot(Player* player)
    {
        Corpse* corpse = player->GetCorpse();
        if (!corpse)
        {
            if (!player->HasCorpse())
                return nullptr;
            // A remembered location does not prove a currently resolvable corpse GUID or reclaim eligibility.
            WorldLocation location = player->GetCorpseLocation();
            return Json::object{{"target_guid", nullptr}, {"map_id", location.GetMapId()},
                {"instance_id", nullptr}, {"position", Json::object{{"x", location.GetPositionX()},
                    {"y", location.GetPositionY()}, {"z", location.GetPositionZ()},
                    {"orientation", location.GetOrientation()}}},
                {"same_map", nullptr}, {"distance_yards", nullptr},
                {"reclaim_radius_yards", CORPSE_RECLAIM_RADIUS}, {"within_range", nullptr},
                {"remaining_delay_ms", nullptr}, {"can_reclaim", false},
                {"reason", "corpse_not_resolved_on_current_map"}, {"next_action", nullptr}};
        }
        bool sameMap = corpse->IsInMap(player);
        bool withinRange = sameMap && corpse->IsWithinDist(player, CORPSE_RECLAIM_RADIUS, true);
        time_t availableAt = corpse->GetGhostTime()
            + player->GetCorpseReclaimDelay(corpse->GetType() == CORPSE_RESURRECTABLE_PVP);
        int64 remaining = std::max<int64>(0, int64(availableAt) - GameTime::GetGameTime().count())
            * IN_MILLISECONDS;
        std::string reason;
        if (player->IsAlive())
            reason = "already_alive";
        else if (player->InArena())
            reason = "arena";
        else if (!IsReleasedGhost(player))
            reason = "not_released_ghost";
        else if (corpse->GetOwnerGUID() != player->GetGUID())
            reason = "corpse_owner_mismatch";
        else if (remaining)
            reason = "reclaim_delay";
        else if (!sameMap)
            reason = "different_map_or_instance";
        else if (!withinRange)
            reason = "out_of_range";
        std::string guid = std::to_string(corpse->GetGUID().GetRawValue());
        Json::object result{{"target_guid", guid}, {"map_id", corpse->GetMapId()},
            {"instance_id", corpse->GetInstanceId()}, {"position", PositionOf(corpse)},
            {"same_map", sameMap}, {"distance_yards", sameMap ? Json::value(corpse->GetDistance(player)) : nullptr},
            {"reclaim_radius_yards", CORPSE_RECLAIM_RADIUS},
            {"within_range", sameMap ? Json::value(withinRange) : nullptr},
            {"remaining_delay_ms", remaining}, {"can_reclaim", reason.empty()},
            {"reason", reason}, {"next_action", nullptr}};
        if (reason.empty())
            result["next_action"] = Json::object{{"type", "reclaim_corpse"}, {"target_guid", guid}};
        return result;
    }

    std::optional<ResurrectionOfferFrame> ResurrectionFrame(Player* player)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _resurrectionOffers.find(player->GetSession());
        return found == _resurrectionOffers.end() ? std::nullopt
            : std::optional<ResurrectionOfferFrame>(found->second);
    }

    bool ResurrectionFrameCurrent(Player* player, ResurrectionOfferFrame const& frame, bool allowConsumed = false)
    {
        auto current = player->GetResurrectionRequestData();
        return ResurrectionOfferCurrent(frame.data.caster.GetRawValue(), frame.data.revision,
            current.caster.GetRawValue(), current.revision, player->isResurrectRequested(), player->IsAlive(),
            frame.consumed && !allowConsumed);
    }

    void CaptureResurrectionOffer(WorldSession* session, WorldPacket const& packet)
    {
        if (packet.GetOpcode() != SMSG_RESURRECT_REQUEST || packet.size() < 8)
            return;
        Player* player = session->GetPlayer();
        auto data = player->GetResurrectionRequestData();
        WorldPacket copy(packet);
        ObjectGuid caster;
        copy >> caster;
        if (!data.revision || data.caster != caster || !player->isResurrectRequestedBy(caster) || player->IsAlive())
            return;
        ResurrectionOfferFrame frame;
        frame.data = data;
        frame.received = std::chrono::steady_clock::now();
        frame.receivedAt = Timestamp();
        for (uint8 index = 0; index < 4; ++index)
            frame.id += SpeechHex(urand(0, 0xFFFFFFFF), 8);
        if (caster.IsPlayer())
            sCharacterCache->GetCharacterNameByGuid(caster, frame.casterName);
        else if (Unit* unit = ObjectAccessor::GetUnit(*player, caster))
            frame.casterName = unit->GetName();
        bool replaced = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return;
            if (auto prior = _resurrectionOffers.find(session); prior != _resurrectionOffers.end())
            {
                // A retransmitted packet for the exact request is not a new offer.
                if (prior->second.data.revision == data.revision)
                    return;
                replaced = true;
            }
            _resurrectionOffers[session] = frame;
        }
        RecordEvent(session, {{"type", "resurrection_offer_changed"}, {"state", replaced ? "replaced" : "offered"},
            {"resurrection_offer_id", frame.id}, {"caster_guid", std::to_string(caster.GetRawValue())},
            {"request_revision", std::to_string(data.revision)}});
    }

    void RefreshResurrectionOffer(Player* player)
    {
        auto frame = ResurrectionFrame(player);
        if (!frame || ResurrectionFrameCurrent(player, *frame, true))
            return;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _resurrectionOffers.find(player->GetSession());
            if (found == _resurrectionOffers.end() || found->second.id != frame->id)
                return;
            _resurrectionOffers.erase(found);
        }
        RecordEvent(player->GetSession(), {{"type", "resurrection_offer_changed"}, {"state", "cleared"},
            {"resurrection_offer_id", frame->id}, {"caster_guid", std::to_string(frame->data.caster.GetRawValue())},
            {"reason", player->IsAlive() ? "character_alive" : "native_request_changed_or_cleared"}});
    }

    Json::value ResurrectionOfferSnapshot(Player* player)
    {
        auto frame = ResurrectionFrame(player);
        if (!frame)
            return nullptr;
        bool available = ResurrectionFrameCurrent(player, *frame) && !player->IsBeingTeleported()
            && !player->HasPreventResurectionAura();
        auto age = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - frame->received).count();
        std::string caster = std::to_string(frame->data.caster.GetRawValue());
        Json::array actions;
        if (available)
            for (char const* choice : {"accept", "decline"})
                actions.emplace_back(Json::object{{"type", "resurrection_respond"},
                    {"resurrection_offer_id", frame->id}, {"caster_guid", caster}, {"choice", choice}});
        return Json::object{{"resurrection_offer_id", frame->id}, {"caster_guid", caster},
            {"caster_name", frame->casterName.empty() ? Json::value(nullptr) : Json::value(frame->casterName)},
            {"caster_is_player", frame->data.caster.IsPlayer()}, {"spell_id", nullptr}, {"spell_name", nullptr},
            {"source", "normal_resurrection_request"}, {"request_revision", std::to_string(frame->data.revision)},
            {"received_at", frame->receivedAt}, {"age_ms", std::max<int64>(age, 0)},
            {"expires_at", nullptr}, {"remaining_ms", nullptr}, {"expiry_policy", "native_request_has_no_timeout"},
            {"restore_health", frame->data.health}, {"restore_mana", frame->data.mana},
            {"destination", Json::object{{"map_id", frame->data.mapId}, {"x", frame->data.x},
                {"y", frame->data.y}, {"z", frame->data.z}, {"instance_id", nullptr}}},
            {"available", available}, {"blocked_reason", available ? "" : frame->consumed ? "response_dispatched"
                : player->HasPreventResurectionAura() ? "resurrection_prevented" : "native_request_not_ready"},
            {"next_actions", std::move(actions)}};
    }

    void SaveResurrectionReceipt(WorldSession* session, Json::object const& receipt)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        _resurrectionReceipts[session] = receipt;
    }

    std::optional<Json::object> ResurrectionReceipt(std::string const& id)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        for (auto const& [session, receipt] : _resurrectionReceipts)
            if (_ownedSessions.contains(session) && Text(receipt, "request_id") == id)
                return receipt;
        return std::nullopt;
    }

    void ProcessResurrectionResponse(Actor& actor, Player* player)
    {
        if (actor.resurrectionRequest.empty())
            return;
        Json::object receipt;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _resurrectionReceipts.find(actor.session.get());
            if (found == _resurrectionReceipts.end())
                return;
            receipt = found->second;
        }
        bool recovered = ResurrectionRecoveryComplete(true, player->IsAlive(), IsReleasedGhost(player),
            player->IsBeingTeleported());
        bool replaced = player->GetResurrectionRequestData().revision != actor.resurrectionRevision;
        if (!recovered && (player->IsBeingTeleported() || !replaced))
        {
            if (std::chrono::steady_clock::now() > actor.resurrectionDeadline)
            {
                receipt["phase"] = "outcome_unknown";
                SaveResurrectionReceipt(actor.session.get(), receipt);
            }
            return;
        }
        receipt["status"] = recovered ? "completed" : "failed";
        receipt["phase"] = recovered ? "recovered" : "native_request_replaced";
        receipt["pending"] = false;
        receipt["terminal"] = true;
        receipt["recovered"] = recovered;
        receipt["alive_after"] = player->IsAlive();
        receipt["is_ghost_after"] = IsReleasedGhost(player);
        receipt["health_after"] = player->GetHealth();
        receipt["mana_after"] = player->GetPower(POWER_MANA);
        receipt["position_after"] = PositionOf(player);
        SaveResurrectionReceipt(actor.session.get(), receipt);
        Finish(actor.resurrectionRequest, recovered, receipt);
        actor.resurrectionRequest.clear();
    }

    Json::object ResurrectionResponseAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        for (auto const& field : action)
            if (field.key() != "type" && field.key() != "resurrection_offer_id"
                && field.key() != "caster_guid" && field.key() != "choice")
                return Error(request, "invalid_resurrection_response", "Use only the exact current offer fields");
        ResurrectionChoice choice = ParseResurrectionChoice(Text(action, "choice"));
        std::string offer = Text(action, "resurrection_offer_id");
        ObjectGuid caster(GuidNumber(action, "caster_guid"));
        if (!ValidJournalEpoch(offer) || !caster || choice == ResurrectionChoice::Invalid)
            return Error(request, "invalid_resurrection_response",
                "Select accept or decline for an exact current offer");
        RefreshResurrectionOffer(player);
        auto frame = ResurrectionFrame(player);
        if (!frame || frame->id != offer || frame->data.caster != caster || !ResurrectionFrameCurrent(player, *frame))
            return Error(request, "stale_resurrection_offer",
                "This is not the character's current native resurrection request");
        if (player->HasPreventResurectionAura())
            return Error(request, "resurrection_prevented",
                "The normal resurrection response handler is currently blocked");
        if (!actor.resurrectionRequest.empty())
            return Error(request, "resurrection_response_pending", "Resolve the original resurrection response UUID");
        std::string id = Text(request, "id");
        Json::object receipt{{"operation", "resurrection_respond"}, {"request_id", id},
            {"character", player->GetName()},
            {"resurrection_offer_id", offer}, {"caster_guid", std::to_string(caster.GetRawValue())},
            {"choice", Text(action, "choice")}, {"status", "accepted"}, {"phase", "normal_response_dispatched"},
            {"pending", true}, {"terminal", false}, {"recovered", false}, {"declined", false},
            {"alive_after", false}, {"is_ghost_after", IsReleasedGhost(player)}, {"response_dispatched", true}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _resurrectionOffers.find(actor.session.get());
            if (found == _resurrectionOffers.end() || found->second.id != offer || found->second.consumed)
                return Error(request, "stale_resurrection_offer", "The current offer was already consumed or replaced");
            found->second.consumed = true;
            _resurrectionReceipts[actor.session.get()] = receipt;
        }
        if (choice == ResurrectionChoice::Accept)
        {
            // Fence the original UUID before dispatch; exceptions afterward leave recovery reserved.
            actor.resurrectionRequest = id;
            actor.resurrectionRevision = frame->data.revision;
            actor.resurrectionDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
            // A chosen resurrection must not resume the previous ghost point or follow motion afterward.
            ClearCosmeticEmote(actor, player);
            player->GetMotionMaster()->Clear();
            player->StopMoving();
            if (!actor.motionId.empty())
                Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_resurrection"}});
            actor.motionId.clear();
        }
        WorldPacket packet(CMSG_RESURRECT_RESPONSE, 9);
        packet << caster << uint8(choice);
        actor.session->HandleResurrectResponseOpcode(packet);
        bool recovered = ResurrectionRecoveryComplete(true, player->IsAlive(), IsReleasedGhost(player),
            player->IsBeingTeleported());
        bool declined = choice == ResurrectionChoice::Decline && !player->isResurrectRequested();
        bool pending = choice == ResurrectionChoice::Accept && player->IsBeingTeleported();
        receipt["status"] = pending ? "accepted" : recovered || declined ? "completed" : "failed";
        receipt["phase"] = pending ? "awaiting_native_recovery" : recovered ? "recovered"
            : declined ? "declined" : "normal_handler_did_not_verify_response";
        receipt["pending"] = pending;
        receipt["terminal"] = !pending;
        receipt["recovered"] = recovered;
        receipt["declined"] = declined;
        receipt["alive_after"] = player->IsAlive();
        receipt["is_ghost_after"] = IsReleasedGhost(player);
        receipt["health_after"] = player->GetHealth();
        receipt["mana_after"] = player->GetPower(POWER_MANA);
        receipt["position_after"] = PositionOf(player);
        SaveResurrectionReceipt(actor.session.get(), receipt);
        if (!pending)
            actor.resurrectionRequest.clear();
        RefreshResurrectionOffer(player);
        if (pending || recovered || declined)
            return Response(request, true, std::move(receipt));
        auto response = Error(request, "resurrection_response_failed",
            "The normal handler did not verify the requested recovery or decline");
        response["result"] = std::move(receipt);
        return response;
    }

    Json::object RecoverySnapshot(Player* player)
    {
        RefreshSpiritHealerFrames(player);
        RefreshResurrectionOffer(player);
        Json::object result{{"is_ghost", IsReleasedGhost(player)}, {"corpse", CorpseReclaimSnapshot(player)},
            {"spirit_healer_confirmation", nullptr}, {"receipt", nullptr},
            {"resurrection_offer", ResurrectionOfferSnapshot(player)}, {"resurrection_receipt", nullptr}};
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (auto found = _spiritHealerConfirmations.find(player->GetSession());
            found != _spiritHealerConfirmations.end())
        {
            SpiritHealerFrame const& frame = found->second;
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                frame.received + std::chrono::seconds(30) - std::chrono::steady_clock::now()).count();
            std::string guid = std::to_string(frame.source.GetRawValue());
            result["spirit_healer_confirmation"] = Json::object{{"target_guid", guid}, {"available", true},
                {"received_at", frame.receivedAt}, {"remaining_ms", std::max<int64>(0, remaining)},
                {"next_action", Json::object{{"type", "spirit_healer_activate"}, {"target_guid", guid}}}};
        }
        if (auto found = _spiritRecoveryReceipts.find(player->GetSession()); found != _spiritRecoveryReceipts.end())
            result["receipt"] = found->second;
        if (auto found = _resurrectionReceipts.find(player->GetSession()); found != _resurrectionReceipts.end())
            result["resurrection_receipt"] = found->second;
        return result;
    }

    Json::object ReclaimCorpseAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        ObjectGuid target(GuidNumber(action, "target_guid"));
        Corpse* corpse = player->GetCorpse();
        if (!target || !corpse || corpse->GetGUID() != target || corpse->GetOwnerGUID() != player->GetGUID())
            return Error(request, "corpse_not_current", "Select this character's currently observed own corpse GUID");
        Json::value state = CorpseReclaimSnapshot(player);
        if (!state.is_object() || !state.as_object().at("can_reclaim").as_bool())
            return Error(request, "corpse_reclaim_unavailable",
                "Normal corpse reclaim requires a released ghost outside an arena, "
                "elapsed delay and nearby own corpse");
        bool aliveBefore = player->IsAlive();
        bool ghostBefore = IsReleasedGhost(player);
        uint32 healthBefore = player->GetHealth();
        // This is a chosen local reclaim attempt; do not carry ghost travel into the living state.
        ClearCosmeticEmote(actor, player);
        player->GetMotionMaster()->Clear();
        player->StopMoving();
        if (!actor.motionId.empty())
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_corpse_reclaim"}});
        actor.motionId.clear();
        WorldPacket packet(CMSG_RECLAIM_CORPSE, 8);
        packet << target;
        actor.session->HandleReclaimCorpseOpcode(packet);
        // The normal handler converts/deletes the corpse; never dereference the previous pointer here.
        bool aliveAfter = player->IsAlive();
        bool ghostAfter = IsReleasedGhost(player);
        bool recovered = !aliveBefore && ghostBefore && aliveAfter && !ghostAfter;
        Json::object receipt{{"request_id", Text(request, "id")},
            {"target_guid", std::to_string(target.GetRawValue())}, {"method", "normal_corpse_reclaim"},
            {"status", recovered ? "completed" : "failed"},
            {"reason", recovered ? "" : "normal_handler_did_not_restore_life"},
            {"life_changed", aliveBefore != aliveAfter}, {"alive_before", aliveBefore}, {"alive_after", aliveAfter},
            {"is_ghost_before", ghostBefore}, {"is_ghost_after", ghostAfter},
            {"health_before", healthBefore}, {"health_after", player->GetHealth()},
            {"corpse_before", std::move(state)}, {"corpse_remaining", player->GetCorpse() != nullptr}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _spiritRecoveryReceipts[actor.session.get()] = receipt;
        }
        return Response(request, true, {{"status", recovered ? "completed" : "failed"},
            {"reason", recovered ? "" : "normal_handler_did_not_restore_life"},
            {"request_id", Text(request, "id")}, {"recovery_receipt", std::move(receipt)}});
    }

    Json::object SpiritHealerAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player, std::string const& type)
    {
        ObjectGuid target(GuidNumber(action, "target_guid"));
        RefreshSpiritHealerFrames(player);
        Creature* npc = SpiritHealerNpc(player, target);
        if (!npc)
            return Error(request, "invalid_spirit_healer",
                "Recovery requires a released ghost and a visible Spirit Healer in normal range and line of sight");
        std::string guid = std::to_string(target.GetRawValue());
        if (type == "interact")
        {
            ClearSpiritHealerFrames(actor.session.get());
            player->SetSelection(target);
            WorldPacket packet(CMSG_GOSSIP_HELLO, 8);
            packet << target;
            actor.session->HandleGossipHelloOpcode(packet);
            return Response(request, true, {{"status", "accepted"}, {"request_id", Text(request, "id")},
                {"target_guid", guid}, {"recovery", RecoverySnapshot(player)}});
        }
        if (type == "gossip_select")
        {
            if (!player->PlayerTalkClass || !action.if_contains("menu_id") || !action.if_contains("option_id"))
                return Error(request, "invalid_gossip", "Choose an explicit advertised Spirit Healer menu option");
            uint32 menuId = Unsigned(action, "menu_id");
            uint32 optionId = Unsigned(action, "option_id");
            GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
            GossipMenuItem const* option = menu.GetItem(optionId);
            auto frame = CurrentSpiritHealerFrame(actor.session.get(), true);
            bool captured = frame && frame->source == target && frame->menu == menuId
                && frame->options.contains(optionId) && SpiritHealerFrameCurrent(player, *frame);
            if (!captured || menu.GetSenderGUID() != target || menu.GetMenuId() != menuId || !option
                || option->IsCoded || option->OptionType != GOSSIP_OPTION_SPIRITHEALER || !menu.GetItemData(optionId))
                return Error(request, "stale_gossip", "Choose the current normal Spirit Healer recovery option");
            ClearSpiritHealerFrames(actor.session.get());
            WorldPacket packet(CMSG_GOSSIP_SELECT_OPTION, 16);
            packet << target << menuId << optionId;
            actor.session->HandleGossipSelectOptionOpcode(packet);
            return Response(request, true, {{"status", "accepted"}, {"request_id", Text(request, "id")},
                {"target_guid", guid}, {"menu_id", menuId}, {"option_id", optionId},
                {"recovery", RecoverySnapshot(player)}});
        }
        auto frame = CurrentSpiritHealerFrame(actor.session.get(), false);
        bool confirmed = frame && frame->source == target && SpiritHealerFrameCurrent(player, *frame);
        if (!confirmed)
            return Error(request, "spirit_healer_confirmation_required",
                "First open and select the normal Spirit Healer dialog; its confirmation expires after 30 seconds");
        ClearSpiritHealerFrames(actor.session.get());
        std::map<ObjectGuid, std::pair<uint32, uint32>> durability;
        auto remember = [&durability, player](Item* item)
        {
            if (CarriedItem(player, item) && item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY))
                durability[item->GetGUID()] = {item->GetUInt32Value(ITEM_FIELD_DURABILITY),
                    item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY)};
        };
        for (uint8 slot = 0; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            remember(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    remember(container->GetItemByPos(uint8(slot)));
        bool aliveBefore = player->IsAlive();
        bool ghostBefore = IsReleasedGhost(player);
        uint32 healthBefore = player->GetHealth();
        float lossRate = sWorld->getRate(RATE_DURABILITY_LOSS_ON_SPIRIT_RESURRECT);
        WorldPacket packet(CMSG_SPIRIT_HEALER_ACTIVATE, 8);
        packet << target;
        actor.session->HandleSpiritHealerActivateOpcode(packet);
        bool aliveAfter = player->IsAlive();
        bool ghostAfter = IsReleasedGhost(player);
        bool recovered = !aliveBefore && ghostBefore && aliveAfter && !ghostAfter;
        Json::array changes;
        for (auto const& [itemGuid, before] : durability)
            if (Item* item = player->GetItemByGuid(itemGuid); CarriedItem(player, item)
                && item->GetUInt32Value(ITEM_FIELD_DURABILITY) != before.first)
                changes.emplace_back(Json::object{{"item_guid", std::to_string(itemGuid.GetRawValue())},
                    {"before", before.first}, {"after", item->GetUInt32Value(ITEM_FIELD_DURABILITY)},
                    {"max_durability", before.second}});
        Json::object receipt{{"request_id", Text(request, "id")}, {"target_guid", guid},
            {"status", recovered ? "completed" : "failed"},
            {"reason", recovered ? "" : "normal_handler_did_not_restore_life"},
            {"life_changed", aliveBefore != aliveAfter}, {"alive_before", aliveBefore}, {"alive_after", aliveAfter},
            {"is_ghost_before", ghostBefore}, {"is_ghost_after", ghostAfter},
            {"health_before", healthBefore}, {"health_after", player->GetHealth()},
            {"durability_loss_rate_percent", lossRate}, {"durability_changes", std::move(changes)},
            {"resurrection_sickness", nullptr}};
        if (Aura* sickness = player->GetAura(uint32(RecoverySpell::ResurrectionSickness)))
            receipt["resurrection_sickness"] = Json::object{{"spell_id", uint32(RecoverySpell::ResurrectionSickness)},
                {"duration_ms", sickness->GetDuration()}, {"max_duration_ms", sickness->GetMaxDuration()}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _spiritRecoveryReceipts[actor.session.get()] = receipt;
        }
        return Response(request, true, {{"status", recovered ? "completed" : "failed"},
            {"reason", recovered ? "" : "normal_handler_did_not_restore_life"},
            {"request_id", Text(request, "id")}, {"recovery_receipt", std::move(receipt)}});
    }

    std::set<uint32> HeldQuestIds(Player* player)
    {
        std::set<uint32> result;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 quest = player->GetQuestSlotQuestId(slot))
                result.insert(quest);
        return result;
    }

    void RefreshQuestLifecycleBaseline(Player* player)
    {
        if (!player || !player->GetSession())
            return;
        auto held = HeldQuestIds(player);
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (_ownedSessions.contains(player->GetSession()))
            _questLifecycle[player->GetGUID()].episodes.Baseline(std::move(held));
    }

    void QuestLifecycleTransition(Player* player, Quest const* quest, bool reward)
    {
        if (!player || !quest || !player->GetSession() || !player->GetSession()->IsHeadless())
            return;
        uint32 id = quest->GetQuestId();
        QuestStatus status = player->GetQuestStatus(id);
        bool inLog = player->FindQuestSlot(id) < MAX_QUEST_LOG_SIZE;
        bool active = player->IsActiveQuest(id);
        bool rewarded = player->IsQuestRewarded(id);
        bool verified = reward ? QuestRewardVerified(inLog, active, rewarded)
            : QuestAcceptanceVerified(inLog, active,
                status == QUEST_STATUS_INCOMPLETE || status == QUEST_STATUS_COMPLETE);
        if (!verified)
            return;
        auto held = HeldQuestIds(player);
        Json::object receipt;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(player->GetSession()))
                return;
            QuestLifecycleFrame& frame = _questLifecycle[player->GetGUID()];
            if (!frame.episodes.Initialized())
            {
                // Existing login state is a baseline, never an acceptance backfill.
                frame.episodes.Baseline(std::move(held));
                if (!reward)
                    return;
            }
            if (!reward && !frame.episodes.Accepted(id, verified))
                return;
            if (reward)
                frame.episodes.Released(id);
            if (_questLifecycleSequence == std::numeric_limits<uint64>::max())
                return;
            std::string sequence = std::to_string(++_questLifecycleSequence);
            receipt = {{"transition_id", _journalEpoch + ":quest:" + sequence}, {"sequence", sequence},
                {"actor_guid", std::to_string(player->GetGUID().GetRawValue())}, {"quest_id", id},
                {"title", quest->GetTitle()}, {"kind", reward ? "rewarded" : "accepted"},
                {"timestamp", Timestamp()}, {"source", reward ? "normal_player_reward_quest_hook"
                    : "normal_player_quest_accept_hook"}, {"in_log", inLog}, {"active", active},
                {"quest_status", uint32(status)}, {"quest_status_name", QuestStatusName(status)},
                {"rewarded", rewarded}};
            frame.receipts.push_back(receipt);
            if (frame.receipts.size() > 64)
            {
                frame.receipts.pop_front();
                ++frame.dropped;
            }
        }
        // Both streams carry this same transition identity. The packet notification
        // below remains a legacy diagnostic and does not create another lifecycle fact.
        receipt["type"] = "quest_changed";
        RecordEvent(player->GetSession(), std::move(receipt));
    }

    void QuestAccepted(Player* player, Quest const* quest)
    {
        QuestLifecycleTransition(player, quest, false);
    }

    void QuestAbandoned(Player* player, uint32 quest)
    {
        if (!player || !player->GetSession())
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (_ownedSessions.contains(player->GetSession()))
            if (auto frame = _questLifecycle.find(player->GetGUID()); frame != _questLifecycle.end())
                frame->second.episodes.Released(quest);
    }

    Json::object QuestLifecycleSnapshot(Player* player)
    {
        Json::object result{{"schema", "native-quest-lifecycle/v1"}, {"epoch", _journalEpoch},
            {"actor_guid", std::to_string(player->GetGUID().GetRawValue())}, {"capacity", 64},
            {"oldest_sequence", "0"}, {"newest_sequence", "0"}, {"dropped_total", "0"},
            {"included", 0}, {"receipts", Json::array{}}, {"scope", "owned_character_actual_hooks"},
            {"backfilled_from_quest_log", false}};
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto frame = _questLifecycle.find(player->GetGUID());
        if (frame == _questLifecycle.end())
            return result;
        Json::array receipts;
        for (auto const& receipt : frame->second.receipts)
            receipts.emplace_back(receipt);
        if (!receipts.empty())
        {
            result["oldest_sequence"] = frame->second.receipts.front().at("sequence");
            result["newest_sequence"] = frame->second.receipts.back().at("sequence");
        }
        result["included"] = receipts.size();
        result["receipts"] = std::move(receipts);
        result["dropped_total"] = std::to_string(frame->second.dropped);
        return result;
    }

    void QuestRewarded(Player* player, Quest const* quest)
    {
        // This hook is called exactly once at the actual end of RewardQuest,
        // including silent tracking rewards and repeatable rewards without a new log entry.
        QuestLifecycleTransition(player, quest, true);
        GuardActionContext* context = CurrentGuardAction;
        if (context && player && quest && context->owner == player->GetGUID()
            && context->quest == quest->GetQuestId())
        {
            context->questRewarded = true;
            std::lock_guard<std::mutex> lock(_eventMutex);
            for (auto* frames : {&_questMenus, &_questDialogs})
                if (auto found = frames->find(player->GetSession()); found != frames->end()
                    && found->second.quest == quest->GetQuestId())
                    frames->erase(found);
        }
    }

    void ClearQuestFrames(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        _questMenus.erase(session);
        _questDialogs.erase(session);
    }

    Json::array ReadQuestItems(WorldPacket& packet, bool choices, uint32 maximum)
    {
        uint32 count;
        packet >> count;
        if (count > maximum)
            throw std::runtime_error("Quest item count exceeds the normal window limit");
        Json::array items;
        for (uint32 index = 0; index < count; ++index)
        {
            uint32 item, amount, display;
            packet >> item >> amount >> display;
            Json::object row{{"item_id", item}, {"count", amount}, {"display_id", display}};
            if (choices)
                row["reward_index"] = index;
            items.emplace_back(std::move(row));
        }
        return items;
    }

    bool CaptureQuestFrame(WorldSession* session, WorldPacket const& packet)
    {
        try
        {
            WorldPacket copy(packet);
            QuestFrame frame;
            copy >> frame.source;
            if (frame.source.IsPlayer())
            {
                ClearQuestFrames(session);
                return false; // Shared quests have their existing separate confirmation path.
            }
            frame.opened = std::chrono::steady_clock::now();
            bool menu = packet.GetOpcode() == SMSG_GOSSIP_MESSAGE
                || packet.GetOpcode() == SMSG_QUESTGIVER_QUEST_LIST;
            if (menu)
            {
                frame.phase = "menu";
                uint32 count;
                if (packet.GetOpcode() == SMSG_GOSSIP_MESSAGE)
                {
                    uint32 menuId, textId;
                    copy >> menuId >> textId >> count;
                    if (count > 64)
                        throw std::runtime_error("Gossip option count exceeds the bridge window limit");
                    for (uint32 index = 0; index < count; ++index)
                    {
                        uint32 option, cost;
                        uint8 icon, coded;
                        std::string text, confirmation;
                        copy >> option >> icon >> coded >> cost >> text >> confirmation;
                    }
                    copy >> count;
                }
                else
                {
                    std::string greeting;
                    uint32 delay, emote;
                    uint8 size;
                    copy >> greeting >> delay >> emote >> size;
                    count = size;
                }
                if (count > 64)
                    throw std::runtime_error("Quest menu exceeds the bridge window limit");
                for (uint32 index = 0; index < count; ++index)
                {
                    uint32 quest, icon, flags;
                    int32 level;
                    uint8 repeatable;
                    std::string title;
                    copy >> quest >> icon >> level >> flags >> repeatable >> title;
                    frame.rows.emplace_back(Json::object{{"id", quest}, {"icon", icon},
                        {"level", level}, {"flags", flags}, {"repeatable", repeatable != 0},
                        {"title", title.substr(0, 256)}});
                }
            }
            else
            {
                bool details = packet.GetOpcode() == SMSG_QUESTGIVER_QUEST_DETAILS;
                if (details)
                {
                    ObjectGuid divider;
                    copy >> divider;
                }
                std::string title, text, objectives;
                copy >> frame.quest >> title >> text;
                frame.fields["title"] = title.substr(0, 256);
                frame.fields["text"] = text.substr(0, 4096);
                frame.fields["text_truncated"] = text.size() > 4096;
                uint32 flags, suggested;
                if (details)
                {
                    frame.phase = "details";
                    uint8 accept, finished;
                    copy >> objectives >> accept >> flags >> suggested >> finished;
                    frame.fields["activate_accept"] = accept != 0;
                    frame.fields["objective_text"] = objectives.substr(0, 2048);
                    frame.fields["objective_text_truncated"] = objectives.size() > 2048;
                }
                else if (packet.GetOpcode() == SMSG_QUESTGIVER_OFFER_REWARD)
                {
                    frame.phase = "offer_reward";
                    uint8 next;
                    uint32 emotes;
                    copy >> next >> flags >> suggested >> emotes;
                    if (emotes > QUEST_EMOTE_COUNT)
                        throw std::runtime_error("Quest reward emote count exceeds the normal limit");
                    for (uint32 index = 0; index < emotes; ++index)
                    {
                        uint32 delay, emote;
                        copy >> delay >> emote;
                    }
                }
                else
                {
                    frame.phase = "request_items";
                    uint32 unknown, emote, close, money, complete;
                    copy >> unknown >> emote >> close >> flags >> suggested >> money;
                    frame.fields["money_required"] = money;
                    frame.fields["required_items"] = ReadQuestItems(copy, false, QUEST_ITEM_OBJECTIVES_COUNT);
                    copy >> complete;
                    frame.fields["can_complete"] = complete == 3;
                }
                frame.fields["flags"] = flags;
                frame.fields["rewards_hidden"] = details && (flags & QUEST_FLAGS_HIDDEN_REWARDS) != 0;
                frame.fields["rewards_visible"] = frame.phase != "request_items"
                    && !frame.fields.at("rewards_hidden").as_bool();
                frame.fields["suggested_players"] = suggested;
                if (frame.phase == "offer_reward")
                    frame.fields["can_complete"] = true;
                if (frame.phase != "request_items")
                {
                    frame.fields["choice_rewards"] = ReadQuestItems(copy, true, QUEST_REWARD_CHOICES_COUNT);
                    frame.fields["fixed_rewards"] = ReadQuestItems(copy, false, QUEST_REWARDS_COUNT);
                    int32 money;
                    uint32 xp;
                    copy >> money >> xp;
                    frame.fields["money_reward"] = money > 0 ? uint32(money) : 0;
                    frame.fields["money_required"] = money < 0 ? uint32(-int64(money)) : 0;
                    frame.fields["xp_reward"] = xp;
                }
                frame.rows.emplace_back(Json::object{{"id", frame.quest}, {"title", title.substr(0, 256)},
                    {"icon", details ? 2 : 4}});
            }
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return false;
            frame.revision = ++_questFrameSequence;
            _vendorMenus.erase(session);
            _trainerMenus.erase(session);
            _bankFrames.erase(session);
            _mailFrames.erase(session);
            _questMenus[session] = frame;
            if (menu)
                _questDialogs.erase(session);
            else
                _questDialogs[session] = std::move(frame);
            return true;
        }
        catch (std::exception const&)
        {
            ClearQuestFrames(session);
            return false;
        }
    }

    std::optional<QuestFrame> CurrentQuestFrame(WorldSession* session, bool dialog)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto const& frames = dialog ? _questDialogs : _questMenus;
        auto found = frames.find(session);
        return found == frames.end() ? std::nullopt : std::optional<QuestFrame>(found->second);
    }

    Object* QuestSource(Player* player, ObjectGuid guid, uint32 questId = 0)
    {
        if (guid.IsItem())
        {
            Item* item = player->GetItemByGuid(guid);
            if (!CarriedItem(player, item) || !item->GetTemplate()->StartQuest
                || (questId && item->GetTemplate()->StartQuest != questId)
                || !player->CanInteractWithQuestGiver(item))
                return nullptr;
            return item;
        }
        WorldObject* source = ObjectAccessor::GetWorldObject(*player, guid);
        if (!source || (!source->IsCreature() && !source->IsGameObject()) || !player->CanSeeOrDetect(source)
            || !player->IsWithinDistInMap(source, INTERACTION_DISTANCE) || !player->IsWithinLOSInMap(source)
            || !player->CanInteractWithQuestGiver(source))
            return nullptr;
        return source;
    }

    bool QuestFrameAvailable(Player* player, QuestFrame const& frame)
    {
        return std::chrono::steady_clock::now() - frame.opened <= std::chrono::minutes(2)
            && QuestSource(player, frame.source, frame.quest);
    }

    Json::object QuestRelations(Player* player, WorldObject* source)
    {
        Json::array turnIns;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 quest = player->GetQuestSlotQuestId(slot); quest && source->hasInvolvedQuest(quest))
                turnIns.emplace_back(quest);
        QuestGiverStatus status = player->GetQuestDialogStatus(source);
        return {{"quest_status", uint32(status)}, {"quest_status_name", QuestGiverStatusName(status)},
            {"turn_in_quest_ids", std::move(turnIns)}};
    }

    Json::object QuestCompletionFacts(Player* player, uint32 questId)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        bool inLog = player->FindQuestSlot(questId) < MAX_QUEST_LOG_SIZE;
        Json::value required = nullptr;
        Json::value completed = nullptr;
        Json::value canComplete = nullptr;
        if (quest)
        {
            bool needsExploration = quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT);
            required = needsExploration;
            auto const& statuses = player->getQuestStatusMap();
            auto found = statuses.find(questId);
            if (needsExploration && found != statuses.end())
                completed = found->second.Explored;
            canComplete = player->GetQuestStatus(questId) == QUEST_STATUS_COMPLETE
                || player->CanCompleteQuest(questId);
        }
        return {{"in_log", inLog}, {"can_complete", canComplete},
            {"exploration_or_event", Json::object{{"required", required}, {"completed", completed}}}};
    }

    Json::value QuestDialogSnapshot(Player* player)
    {
        auto frame = CurrentQuestFrame(player->GetSession(), true);
        if (!frame)
            return nullptr;
        Json::object result = frame->fields;
        bool available = QuestFrameAvailable(player, *frame);
        result["target_guid"] = std::to_string(frame->source.GetRawValue());
        result["quest_id"] = frame->quest;
        result["phase"] = frame->phase;
        result["available"] = available;
        result["stale"] = !available;
        result["revision"] = frame->revision;
        result["quest_status"] = uint32(player->GetQuestStatus(frame->quest));
        result["quest_status_name"] = QuestStatusName(player->GetQuestStatus(frame->quest));
        for (auto const& field : QuestCompletionFacts(player, frame->quest))
            // The dialog's can_complete is the actual packet phase flag, not the log's readiness.
            if (field.key() != "can_complete" || !result.contains("can_complete"))
                result[field.key()] = field.value();
        for (char const* key : {"choice_rewards", "fixed_rewards"})
        {
            Json::array enriched;
            if (auto rows = result.if_contains(key); rows && rows->is_array())
                for (auto const& value : rows->as_array())
                {
                    Json::object row = value.as_object();
                    if (ItemTemplate const* info = sObjectMgr->GetItemTemplate(Unsigned(row, "item_id")))
                    {
                        Json::object facts = ItemFacts(player, info);
                        for (auto const& field : row)
                            facts[field.key()] = field.value();
                        row = std::move(facts);
                    }
                    enriched.emplace_back(std::move(row));
                }
            result[key] = std::move(enriched);
        }
        if (auto required = result.if_contains("required_items"); required && required->is_array())
            for (auto& value : required->as_array())
            {
                value.as_object()["current"] = player->GetItemCount(Unsigned(value.as_object(), "item_id"), false);
                if (ItemTemplate const* info = sObjectMgr->GetItemTemplate(Unsigned(value.as_object(), "item_id")))
                    value.as_object()["name"] = info->Name1;
            }
        return result;
    }

    Json::array QuestMenuSnapshot(Player* player)
    {
        Json::array result;
        auto frame = CurrentQuestFrame(player->GetSession(), false);
        if (!frame)
            return result;
        bool available = QuestFrameAvailable(player, *frame);
        Object* source = available ? QuestSource(player, frame->source, frame->quest) : nullptr;
        for (auto const& value : frame->rows)
        {
            Json::object row = value.as_object();
            uint32 quest = Unsigned(row, "id");
            bool start = source && source->hasQuest(quest);
            bool turnIn = source && source->hasInvolvedQuest(quest);
            row["target_guid"] = std::to_string(frame->source.GetRawValue());
            row["quest_status"] = uint32(player->GetQuestStatus(quest));
            row["quest_status_name"] = QuestStatusName(player->GetQuestStatus(quest));
            row["relation"] = start ? (turnIn ? "both" : "start") : (turnIn ? "turn_in" : "none");
            row["available"] = available;
            Json::object completion = QuestCompletionFacts(player, quest);
            for (auto const& field : completion)
                row[field.key()] = field.value();
            Quest const* info = sObjectMgr->GetQuestTemplate(quest);
            bool inLog = completion.at("in_log").as_bool();
            bool ready = completion.at("can_complete").is_bool()
                && completion.at("can_complete").as_bool();
            auto canAccept = QuestAcceptMenuEligibility(
                available && start && info && !inLog && !player->IsActiveQuest(quest)
                    && player->CanTakeQuest(info, false),
                player->FindQuestSlot(0) < MAX_QUEST_LOG_SIZE, info && info->GetSrcItemId());
            row["can_accept"] = canAccept ? Json::value(*canAccept) : Json::value(nullptr);
            bool unheldAutoCompleteVisible = info && !inLog
                && (info->IsAutoComplete() || !info->GetQuestMethod()) && player->CanSeeStartQuest(info);
            // Readiness to open this involved source's normal turn-in dialog, not a reward guarantee.
            // Method-0/auto-complete quests can legitimately open without entering the quest log.
            row["can_turn_in"] = QuestTurnInDialogReady(available, turnIn, info != nullptr,
                ready, inLog, unheldAutoCompleteVisible);
            result.emplace_back(std::move(row));
        }
        return result;
    }

    void CaptureCommerceMenu(WorldSession* session, WorldPacket const& packet, bool trainer)
    {
        try
        {
            WorldPacket copy(packet);
            CommerceMenu menu;
            copy >> menu.source;
            menu.opened = std::chrono::steady_clock::now();
            if (trainer)
            {
                uint32 type;
                copy >> type >> menu.total;
                if (menu.total > 4096)
                    return;
                for (uint32 index = 0; index < menu.total; ++index)
                {
                    uint32 spell, skill, rank;
                    uint8 state, level;
                    int32 cost, points, profession;
                    uint32 required[3];
                    copy >> spell >> state >> cost >> points >> profession >> level >> skill >> rank;
                    for (uint32& ability : required)
                        copy >> ability;
                    if (menu.rows.size() < 1024)
                    {
                        Json::array abilities;
                        for (uint32 ability : required)
                            if (ability)
                                abilities.emplace_back(ability);
                        menu.rows.emplace_back(Json::object{{"spell_id", spell}, {"state", state}, {"cost", cost},
                            {"required_level", level}, {"required_skill", skill}, {"required_skill_rank", rank},
                            {"required_spells", std::move(abilities)}, {"profession_points", profession}});
                    }
                }
            }
            else
            {
                uint8 count;
                copy >> count;
                menu.total = count;
                for (uint32 index = 0; index < count; ++index)
                {
                    uint32 slot, item, display, stock, price, durability, bundle, extended;
                    copy >> slot >> item >> display >> stock >> price >> durability >> bundle >> extended;
                    menu.rows.emplace_back(Json::object{{"vendor_slot", slot}, {"item_id", item},
                        {"price", price}, {"buy_count", bundle}, {"stock", stock == 0xFFFFFFFF ? -1 : int64(stock)},
                        {"extended_cost_id", extended}});
                }
            }
            std::lock_guard<std::mutex> lock(_eventMutex);
            _bankFrames.erase(session);
            _mailFrames.erase(session);
            auto& target = trainer ? _trainerMenus : _vendorMenus;
            if (!_ownedSessions.contains(session))
                return;
            auto found = target.find(session);
            menu.revision = ++_commerceSequence;
            if (found != target.end() && found->second.source == menu.source)
                menu.page = found->second.page;
            target[session] = std::move(menu);
            _questMenus.erase(session);
            _questDialogs.erase(session);
        }
        catch (std::exception const&)
        {
            // A malformed outgoing menu cannot authorize a purchase.
        }
    }

    CommerceMenu CommerceMenuFor(WorldSession* session, bool trainer)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto& menus = trainer ? _trainerMenus : _vendorMenus;
        auto found = menus.find(session);
        return found != menus.end() ? found->second : CommerceMenu{};
    }

    bool CommerceMenuCurrent(Player* player, ObjectGuid source, bool trainer, CommerceMenu& menu)
    {
        menu = CommerceMenuFor(player->GetSession(), trainer);
        return menu.source == source && menu.revision
            && std::chrono::steady_clock::now() - menu.opened < std::chrono::minutes(2);
    }

    Creature* CommerceNpc(Player* player, ObjectGuid guid, NPCFlags flags)
    {
        Creature* npc = player->GetNPCIfCanInteractWith(guid, flags);
        return npc && player->CanSeeOrDetect(npc) && player->IsWithinLOSInMap(npc) ? npc : nullptr;
    }

    std::optional<Json::object> KnownAutoRunReceipt(std::string const& name, std::string const& original) const
    {
        for (auto const& [actorName, actor] : _actors)
        {
            if (!name.empty() && actorName != name)
                continue;
            auto const& run = actor->autorun;
            if (run.active && original == run.requestId)
            {
                auto result = AutoRunReceipt(*actor, "accepted", run.phase == "blocked"
                    ? "waiting_for_clearance" : "running");
                result["autorun"] = AutoRunSnapshot(*actor);
                result["character"] = actorName;
                return result;
            }
            if (!run.lastRequestId.empty() && original == run.lastRequestId)
            {
                auto result = run.lastResult;
                result["autorun"] = AutoRunSnapshot(*actor);
                result["character"] = actorName;
                return result;
            }
        }
        return std::nullopt;
    }

    Json::object AutoRunSnapshot(Actor const& actor) const
    {
        auto const& run = actor.autorun;
        double remaining = run.active ? std::max(0.0, std::chrono::duration<double>(
            run.deadline - std::chrono::steady_clock::now()).count()) : 0.0;
        return {{"scope", "native_autorun_v1"}, {"active", run.active}, {"manual_epoch", run.manualEpoch},
            {"source", run.source}, {"request_id", run.requestId}, {"phase", run.phase},
            {"blocked_reason", run.blockedReason}, {"heading_radians", run.heading},
            {"remaining_sec", remaining}, {"duration_sec", run.duration},
            {"last_request_id", run.lastRequestId},
            {"last_result", run.lastResult.empty() ? Json::value(nullptr) : Json::value(run.lastResult)}};
    }

    Json::object AutoRunReceipt(Actor const& actor, std::string const& status, std::string const& reason) const
    {
        auto const& run = actor.autorun;
        return {{"scope", "native_autorun_v1"}, {"action_type", "autorun"}, {"request_id", run.requestId},
            {"status", status}, {"reason", reason}, {"pending", run.active}, {"active", run.active},
            {"persistent", run.active}, {"phase", run.phase}, {"manual_epoch", run.manualEpoch},
            {"source", run.source}, {"duration_sec", run.duration}, {"heading_radians", run.heading},
            {"blocked_reason", run.blockedReason}, {"completed_local_steps", run.completedSteps}};
    }

    void StopAutoRunSpline(Actor& actor, Player* player)
    {
        if (player && actor.session->GetPlayer() == player && actor.autorun.splineId && player->movespline
            && player->movespline->GetId() == actor.autorun.splineId)
        {
            ObjectGuid frame;
            if (AutoRunFrame(player, frame))
                player->StopMovingOnCurrentPos();
            else
                player->DisableSpline();
        }
        actor.autorun.splineId = 0;
    }

    void EndAutoRun(Actor& actor, Player* player, std::string const& phase,
        std::string const& reason, bool completed = false)
    {
        auto& run = actor.autorun;
        if (!run.active)
            return;
        if (actor.session->GetPlayer() != player)
            player = nullptr;
        StopAutoRunSpline(actor, player);
        std::string lastBlocked = run.blockedReason;
        run.active = false;
        run.phase = phase;
        run.blockedReason.clear();
        ++run.manualEpoch;
        run.lastRequestId = run.requestId;
        run.lastActionSignature = run.actionSignature;
        run.lastResult = AutoRunReceipt(actor, completed ? "completed" : "failed", reason);
        run.lastResult["last_blocked_reason"] = lastBlocked;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _autorunActiveSessions.erase(actor.session.get());
        }
        if (player && player->IsInWorld())
            run.lastResult["actual_position"] = PositionOf(player);
        auto receipt = run.lastResult;
        receipt["autorun"] = AutoRunSnapshot(actor);
        // An interrupted input interval is a typed outcome, not a transport error.
        Finish(run.requestId, true, std::move(receipt));
        RecordEvent(actor.session.get(), {{"type", "autorun_result"}, {"source", "server"},
            {"request_id", run.requestId}, {"manual_epoch", run.manualEpoch}, {"phase", phase},
            {"reason", reason}, {"active", false}});
    }

    bool AutoRunFrame(Player* player, ObjectGuid& frame)
    {
        auto state = UnitTransportState(player);
        std::string kind = Text(state, "state");
        if (kind == "not_on_transport")
        {
            frame.Clear();
            return true;
        }
        if (kind != "onboard" || !player->GetTransport())
            return false;
        frame = player->GetTransport()->GetGUID();
        return true;
    }

    std::string AutoRunUnavailable(Actor const& actor, Player* player)
    {
        if (!player || actor.phase != "ready" || actor.session->GetPlayer() != player
            || player->GetSession() != actor.session.get() || !actor.session->IsHeadless())
            return "not_owned";
        if (!player->IsAlive())
            return "dead";
        if (!player->IsInWorld() || player->IsBeingTeleported() || player->IsDuringRemoveFromWorld())
            return "character_not_ready";
        if (player->m_mover != player || player->GetVehicle() || player->IsInFlight()
            || player->IsFlying() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT)
            || player->HasUnitMovementFlag(MOVEMENTFLAG_FALLING | MOVEMENTFLAG_FALLING_FAR | MOVEMENTFLAG_SWIMMING))
            return "not_on_foot";
        if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path"
            || ProtectionUncertain(player))
            return "protection_escape";
        return {};
    }

    bool AutoRunRayClear(Player* player, G3D::Vector3 const& from, G3D::Vector3 const& to)
    {
        if (!Acore::IsValidMapCoord(from.x, from.y, from.z) || !Acore::IsValidMapCoord(to.x, to.y, to.z))
            return false;
        if ((to - from).squaredLength() < 0.000001f)
            return true;
        auto const& collision = player->GetMap()->GetMapCollisionData();
        float x = to.x, y = to.y, z = to.z;
        if (collision.GetStaticTree().GetObjectHitPos(from.x, from.y, from.z,
            to.x, to.y, to.z, x, y, z, 0.0f))
            return false;
        return !collision.GetDynamicTree().GetObjectHitPos(player->GetPhaseMask(),
            from.x, from.y, from.z, to.x, to.y, to.z, x, y, z, 0.0f);
    }

    bool AutoRunCorridorClear(Player* player, AutoRunPoint const& from, AutoRunPoint const& to, double heading)
    {
        float hover = player->GetHoverHeight();
        float radius = player->GetCollisionRadius();
        float height = player->GetCollisionHeight();
        if (!std::isfinite(radius) || !std::isfinite(height) || radius <= 0.0f || height <= 0.1f
            || radius > 2.0f || height > 6.0f)
            return false;
        float raisedFeet = float(std::max(from.z, to.z)) - hover;
        float sideX = float(-std::sin(heading)) * radius;
        float sideY = float(std::cos(heading)) * radius;
        float frontX = float(std::cos(heading)) * radius;
        float frontY = float(std::sin(heading)) * radius;
        for (float side : {-1.0f, 0.0f, 1.0f})
        {
            // Raise before stepping up (or lower after a step down), checking headroom.
            for (auto const& point : {from, to})
            {
                G3D::Vector3 bottom(float(point.x) + sideX * side, float(point.y) + sideY * side,
                    float(point.z) - hover + height - 0.05f);
                G3D::Vector3 top(bottom.x, bottom.y, raisedFeet + height - 0.05f);
                if (!AutoRunRayClear(player, bottom, top))
                    return false;
            }
            for (float offset = 0.05f; offset < height; offset += 0.25f)
            {
                float rayZ = raisedFeet + std::min(offset, height - 0.05f);
                G3D::Vector3 start(float(from.x) + sideX * side, float(from.y) + sideY * side, rayZ);
                G3D::Vector3 end(float(to.x) + sideX * side + frontX,
                    float(to.y) + sideY * side + frontY, rayZ);
                if (!AutoRunRayClear(player, start, end))
                    return false;
            }
        }
        return true;
    }

    AutoRunStepPlan AutoRunNextStep(Player* player, double heading, double distance)
    {
        AutoRunPoint start{player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()};
        auto floorAt = [player](double x, double y, double previousZ) -> std::optional<double>
        {
            float hover = player->GetHoverHeight();
            float feet = float(previousZ) - hover;
            // A nearby sampled floor, never a carrier origin or a distant floor below a shaft.
            float floor = player->GetMap()->GetHeight(player->GetPhaseMask(), float(x), float(y),
                feet + 0.6f, true, 1.2f);
            if (!std::isfinite(floor) || floor <= INVALID_HEIGHT || std::abs(floor - feet) > 0.5f)
                return std::nullopt;
            return double(floor + hover);
        };
        return PlanAutoRunStep(start, heading, distance, floorAt,
            [this, player, heading](AutoRunPoint const& from, AutoRunPoint const& to)
            { return AutoRunCorridorClear(player, from, to, heading); });
    }

    void ProcessAutoRun(Actor& actor, Player* player)
    {
        auto& run = actor.autorun;
        if (!run.active)
            return;
        auto now = std::chrono::steady_clock::now();
        std::string unavailable = AutoRunUnavailable(actor, player);
        if (!unavailable.empty())
        {
            EndAutoRun(actor, player, "interrupted", unavailable);
            return;
        }
        if (player->GetMapId() != run.map || player->GetInstanceId() != run.instance
            || player->GetPhaseMask() != run.phaseMask)
        {
            EndAutoRun(actor, player, "interrupted", "map_or_phase_changed");
            return;
        }
        if (now >= run.deadline)
        {
            EndAutoRun(actor, player, "expired", "duration_elapsed", true);
            return;
        }
        ObjectGuid frame;
        bool frameReady = AutoRunFrame(player, frame);
        bool changed = frameReady && frame != run.frame;
        if (changed)
        {
            // ReconcileOwnedTransport already retired the old coordinate-frame spline.
            run.splineId = 0;
            run.frame = frame;
            run.localHeading = frame ? AutoRunCanonicalHeading(run.heading
                - player->GetTransport()->GetOrientation()) : run.heading;
            run.nextCheck = now;
        }
        if (frameReady && frame)
            run.heading = AutoRunCanonicalHeading(run.localHeading + player->GetTransport()->GetOrientation());
        auto blocked = [&](std::string const& reason)
        {
            StopAutoRunSpline(actor, player);
            run.phase = "blocked";
            run.blockedReason = reason;
            run.nextCheck = now + std::chrono::milliseconds(100);
        };
        if (!frameReady)
            blocked("transport_frame_not_ready");
        else if (player->HasUnitState(UNIT_STATE_NOT_MOVE))
            blocked("movement_disabled");
        else if (run.splineId && player->movespline->GetId() != run.splineId)
        {
            EndAutoRun(actor, player, "interrupted", "movement_superseded");
            return;
        }
        else if (run.splineId && !player->movespline->Finalized())
            return;
        else if (now >= run.nextCheck)
        {
            if (run.splineId)
            {
                ++run.completedSteps;
                run.splineId = 0;
            }
            float speed = player->GetSpeed(MOVE_RUN);
            if (!std::isfinite(speed) || speed <= 0.0f)
                blocked("movement_speed_unavailable");
            else
            {
                double distance = std::min(0.75, double(speed) * 0.1);
                auto path = AutoRunNextStep(player, run.heading, distance);
                if (path.points.size() < 2)
                    blocked(path.blockedReason.empty() ? "movement_unavailable" : std::string(path.blockedReason));
                else
                {
                    Movement::PointsArray points;
                    for (auto const& point : path.points)
                    {
                        G3D::Vector3 position(float(point.x), float(point.y), float(point.z));
                        if (frame)
                            player->GetTransport()->CalculatePassengerOffset(position.x, position.y, position.z);
                        points.push_back(position);
                    }
                    Movement::MoveSplineInit init(player);
                    if (frame)
                        init.DisableTransportPathTransformations();
                    init.MovebyPath(points);
                    init.SetWalk(false);
                    init.SetVelocity(speed);
                    init.SetFacing(float(frame ? run.localHeading : run.heading));
                    if (init.Launch() <= 0)
                        blocked("movement_launch_unavailable");
                    else
                    {
                        if (actor.session->GetPlayer() != player)
                        {
                            EndAutoRun(actor, nullptr, "interrupted", "character_changed");
                            return;
                        }
                        run.splineId = player->movespline->GetId();
                        run.phase = "running";
                        run.blockedReason.clear();
                        run.nextCheck = now;
                    }
                }
            }
        }
        // Keep action_result current without emitting a journal event every short step.
        if (auto cached = _requests.find(run.requestId); cached != _requests.end())
        {
            auto result = AutoRunReceipt(actor, "accepted",
                run.phase == "blocked" ? "waiting_for_clearance" : "running");
            result["autorun"] = AutoRunSnapshot(actor);
            cached->second.response["result"] = std::move(result);
        }
    }

    Json::object StartAutoRun(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player, std::string const& source = "api")
    {
        for (auto const& field : action)
            if (field.key() != "type" && field.key() != "duration_sec" && field.key() != "heading_radians")
                return Error(request, "invalid_autorun", "Autorun accepts only duration_sec and heading_radians");
        double duration = Number(action, "duration_sec", AutoRunDefaultSeconds);
        double heading = Number(action, "heading_radians", AutoRunCanonicalHeading(player->GetOrientation()));
        if (!AutoRunValidDuration(duration) || !AutoRunValidHeading(heading))
            return Error(request, "invalid_autorun", "Use duration 0.1..120 seconds and heading 0 <= radians < 2pi");
        std::string unavailable = AutoRunUnavailable(actor, player);
        if (!unavailable.empty())
            return Error(request, unavailable.c_str(), "Normal on-foot forward movement is unavailable");
        ObjectGuid frame;
        if (!AutoRunFrame(player, frame))
            return Error(request, "transport_frame_not_ready", "Current world/carrier membership is unconfirmed");
        auto owner = _actors.find(player->GetName());
        if (owner == _actors.end() || owner->second.get() != &actor)
            return Error(request, "not_owned", "The character owner changed before forward input");
        auto keepActor = owner->second;
        uint32 initialMap = player->GetMapId(), initialInstance = player->GetInstanceId();
        uint32 initialPhase = player->GetPhaseMask();
        EndAutoRun(actor, player, "interrupted", "superseded_by_autorun");
        StopCookingBatch(actor, player, "superseded_by_autorun");
        CancelOpeningLoot(actor, "superseded_by_autorun");
        if (keepActor->session->GetPlayer() != player)
            return Error(request, "not_ready", "Character changed while finishing its previous activity");
        if (!actor.motionId.empty())
        {
            Finish(actor.motionId, false, {{"status", "failed"}, {"request_id", actor.motionId},
                {"action_type", "move_to"}, {"reason", "superseded_by_autorun"}, {"arrived", false}});
            actor.motionId.clear();
        }
        player->AttackStop();
        player->InterruptNonMeleeSpells(false);
        if (keepActor->session->GetPlayer() != player)
            return Error(request, "not_ready", "Character changed while stopping its cast");
        player->GetMotionMaster()->Clear();
        if (keepActor->session->GetPlayer() != player)
            return Error(request, "not_ready", "Character changed while stopping its old motion");
        player->StopMovingOnCurrentPos();
        ClearCosmeticEmote(actor, player);
        if (player->IsStandUpOnMovementState())
            player->SetStandState(UNIT_STAND_STATE_STAND);
        if (keepActor->session->GetPlayer() != player || !AutoRunUnavailable(actor, player).empty()
            || player->GetMapId() != initialMap || player->GetInstanceId() != initialInstance
            || player->GetPhaseMask() != initialPhase)
            return Error(request, "not_ready", "Character changed while preparing forward movement");
        ObjectGuid currentFrame;
        if (!AutoRunFrame(player, currentFrame) || currentFrame != frame)
            return Error(request, "transport_frame_not_ready", "Platform changed before forward movement started");
        auto& run = actor.autorun;
        ++run.manualEpoch;
        run.active = true;
        run.source = source;
        run.requestId = Text(request, "id");
        run.actionSignature = Json::serialize(action);
        run.phase = "running";
        run.blockedReason.clear();
        run.heading = heading;
        run.localHeading = frame
            ? AutoRunCanonicalHeading(heading - player->GetTransport()->GetOrientation()) : heading;
        run.frame = frame;
        run.map = player->GetMapId();
        run.instance = player->GetInstanceId();
        run.phaseMask = player->GetPhaseMask();
        run.duration = duration;
        run.splineId = 0;
        run.completedSteps = 0;
        auto now = std::chrono::steady_clock::now();
        run.deadline = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(duration));
        run.nextCheck = now;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _autorunActiveSessions.insert(actor.session.get());
        }
        // A zero-length ordinary facing spline changes orientation without relocating the player.
        Movement::MoveSplineInit facing(player);
        facing.MoveTo(player->GetPositionX(), player->GetPositionY(), player->GetPositionZ());
        facing.SetFacing(float(heading));
        facing.Launch();
        ProcessAutoRun(actor, player);
        auto result = AutoRunReceipt(actor, "accepted", "forward_input_started");
        result["autorun"] = AutoRunSnapshot(actor);
        return Response(request, true, std::move(result));
    }

    void CaptureAutoRunCommand(WorldSession* session, Json::object& event)
    {
        if (Text(event, "type") != "chat" || event.if_contains("decode_error"))
            return;
        uint32 chat = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
        if (chat != CHAT_MSG_PARTY && chat != CHAT_MSG_PARTY_LEADER)
            return;
        Player* player = session->GetPlayer();
        if (!player)
            return;
        auto input = ParseAutoRunCommand(Text(event, "text"), player->GetName());
        if (!input.addressed)
            return;
        ObjectGuid issuer(GuidNumber(event, "sender_guid"));
        Group* group = player->GetGroup();
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto queued = _autorunCommands.find(session);
        bool pendingStart = queued != _autorunCommands.end() && !queued->second.empty()
            && !queued->second.front().input.stop;
        if (!_ownedSessions.contains(session)
            || (input.stop && !_autorunActiveSessions.contains(session) && !pendingStart))
            return; // Outside a held or queued forward intent, ordinary "stop" remains model input.
        event["handled_by"] = "native_autorun_v1";
        event["native_command"] = input.stop ? "stop" : "autorun";
        if (!issuer || issuer == player->GetGUID() || !group || !group->IsLeader(issuer))
        {
            event["native_command_status"] = "rejected";
            event["native_command_reason"] = "not_party_leader";
            return;
        }
        auto& commands = _autorunCommands[session];
        if (!commands.empty() && (!input.stop || commands.back().input.stop || commands.size() >= 2))
        {
            event["native_command_status"] = commands.back().input.stop && input.stop ? "queued" : "queue_full";
            return;
        }
        // A stop can follow one queued start in the same world tick; it is never lost behind that start.
        uint64 serial = ++_autorunCommandSequence;
        commands.push_back({issuer, group->GetGUID(), player->GetGUID(), input,
            serial, std::chrono::steady_clock::now()});
        event["native_command_status"] = "queued";
        event["autorun_command_id"] = std::to_string(serial);
    }

    void ProcessAutoRunCommands(Actor& actor, Player* player, bool movementReady)
    {
        std::deque<AutoRunCommand> commands;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _autorunCommands.find(actor.session.get());
            if (found != _autorunCommands.end())
            {
                commands = std::move(found->second);
                _autorunCommands.erase(found);
            }
        }
        for (auto const& command : commands)
        {
            Group* group = player->GetGroup();
            Player* issuer = nullptr;
            for (auto const& reference : player->GetMap()->GetPlayers())
                if (Player* current = reference.GetSource(); current && current->GetGUID() == command.issuer)
                    issuer = current;
            bool fresh = std::chrono::steady_clock::now() - command.received <= std::chrono::seconds(5);
            bool leader = command.character == player->GetGUID() && group && group->GetGUID() == command.group
                && group->IsLeader(command.issuer);
            bool directionReady = issuer && issuer->GetGroup() == group && issuer->IsInWorld()
                && player->IsInMap(issuer) && player->InSamePhase(issuer)
                && player->IsWithinDistInMap(issuer, 90) && player->CanSeeOrDetect(issuer);
            bool authorized = leader && fresh && (command.input.stop || directionReady);
            std::string line;
            std::string status = "rejected";
            std::string requestId;
            if (!authorized)
                line = "That autorun request is no longer valid; please send it again nearby.";
            else if (!command.input.valid)
                line = "Use: " + player->GetName() + " autorun [seconds 0.1..120], or " + player->GetName() + " stop.";
            else if (command.input.stop)
            {
                requestId = actor.autorun.requestId;
                EndAutoRun(actor, player, "stopped", "stopped_by_party_command", true);
                line = "Autorun stopped.";
                status = "completed";
            }
            else if (!movementReady)
                line = "I cannot confirm the current platform frame yet; please retry autorun in a moment.";
            else
            {
                std::string id = "autorun-party-" + _journalEpoch + '-' + std::to_string(command.eventId);
                requestId = id;
                Json::object request{{"v", 1}, {"id", id}, {"op", "action"}, {"character", player->GetName()}};
                Json::object action{{"type", "autorun"}, {"duration_sec", command.input.seconds},
                    {"heading_radians", AutoRunCanonicalHeading(issuer->GetOrientation())}};
                auto response = StartAutoRun(request, action, actor, player, "party_command");
                Remember(id, "", response, "autorun");
                JournalAction(Text(request, "character"), id, "autorun", response);
                if (actor.session->GetPlayer() != player)
                    return;
                status = response.at("ok").as_bool() ? "accepted" : "rejected";
                line = response.at("ok").as_bool()
                    ? "Autorun set. I'll keep your current direction until you say stop or the time is up."
                    : "I cannot start autorun: " + Text(response.at("error").as_object(), "code") + ".";
            }
            RecordEvent(actor.session.get(), {{"type", "autorun_command_result"}, {"source", "server"},
                {"status", status}, {"request_id", requestId}, {"autorun", AutoRunSnapshot(actor)}});
            if (leader && player->GetGroup() == group)
            {
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                WorldPacket reply(CMSG_MESSAGECHAT, line.size() + 9);
                reply << uint32(CHAT_MSG_PARTY) << uint32(language) << line;
                actor.session->HandleMessagechatOpcode(reply);
            }
        }
    }

    BankFrame BankFrameFor(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _bankFrames.find(session);
        return found == _bankFrames.end() ? BankFrame{} : found->second;
    }

    Creature* BankNpc(Player* player, ObjectGuid guid)
    {
        Creature* npc = CommerceNpc(player, guid, UNIT_NPC_FLAG_BANKER);
        return npc && npc->IsAlive() && !player->IsHostileTo(npc) ? npc : nullptr;
    }

    BankAccessFacts BankFacts(Player* player)
    {
        BankAccessFacts facts;
        if (!player || !player->GetSession())
            return facts;
        WorldSession* session = player->GetSession();
        auto actor = _actors.find(player->GetName());
        facts.owned = actor != _actors.end() && actor->second->phase == "ready"
            && actor->second->session.get() == session && session->GetPlayer() == player && session->IsHeadless();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto owner = _ownedCharacters.find(session);
            facts.owned = facts.owned && owner != _ownedCharacters.end() && owner->second == player->GetGUID();
        }
        facts.alive = player->IsAlive();
        facts.combat = player->IsInCombat();
        facts.ready = player->IsInWorld() && player->m_mover == player && !player->IsBeingTeleported()
            && !player->IsInFlight() && !player->GetVehicle() && !session->IsLoggingOut();
        facts.busy = player->GetTradeData() || player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty();
        if (facts.owned)
        {
            facts.ready = facts.ready && actor->second->protectionMode != "evading"
                && actor->second->protectionMode != "stopped_no_safe_path" && !ProtectionUncertain(player);
            facts.busy = facts.busy || !actor->second->lootId.empty();
        }
        return facts;
    }

    void CaptureBankFrame(WorldSession* session, WorldPacket const& packet)
    {
        if (packet.GetOpcode() != SMSG_SHOW_BANK || packet.size() != 8 || !session->IsHeadless())
            return;
        Player* player = session->GetPlayer();
        if (!player || !player->IsInWorld() || player->GetSession() != session)
            return;
        WorldPacket copy(packet);
        ObjectGuid banker;
        copy >> banker;
        if (!banker || !banker.IsCreature())
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto owner = _ownedCharacters.find(session);
        if (!_ownedSessions.contains(session) || owner == _ownedCharacters.end() || owner->second != player->GetGUID())
            return;
        _mailFrames.erase(session);
        _bankFrames[session] = {reinterpret_cast<std::uintptr_t>(session), player->GetGUID().GetRawValue(),
            banker.GetRawValue(), player->GetMapId(), player->GetInstanceId(), ++_bankFrameSequence};
        _vendorMenus.erase(session);
        _trainerMenus.erase(session);
        _questMenus.erase(session);
        _questDialogs.erase(session);
    }

    BankFrame RefreshBankFrame(Player* player)
    {
        WorldSession* session = player->GetSession();
        BankFrame frame = BankFrameFor(session);
        if (!frame.banker)
            return frame;
        BankAccessFacts facts = BankFacts(player);
        uint64 revision = frame.revision;
        if (!RetainBankFrame(frame, reinterpret_cast<std::uintptr_t>(session), player->GetGUID().GetRawValue(),
            player->GetMapId(), player->GetInstanceId(), facts.owned, facts.alive, facts.combat,
            facts.ready, BankNpc(player, ObjectGuid(frame.banker)) != nullptr))
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto current = _bankFrames.find(session);
            if (current != _bankFrames.end() && current->second.revision == revision)
                _bankFrames.erase(current);
            return {};
        }
        return frame;
    }

    BankRegion BankItemRegion(Player* player, Item* item)
    {
        static_assert(INVENTORY_SLOT_BAG_0 == 255 && INVENTORY_SLOT_ITEM_START == 23
            && INVENTORY_SLOT_ITEM_END == 39 && BANK_SLOT_ITEM_START == 39 && BANK_SLOT_ITEM_END == 67
            && BANK_SLOT_BAG_START == 67 && BANK_SLOT_BAG_END == 74);
        if (!item || item->GetOwnerGUID() != player->GetGUID())
            return BankRegion::Other;
        Bag* bag = item->GetBagSlot() == INVENTORY_SLOT_BAG_0 ? nullptr : player->GetBagByPos(item->GetBagSlot());
        return BankContentRegion(item->GetBagSlot(), item->GetSlot(),
            bag ? std::min(bag->GetBagSize(), uint32(MAX_BAG_SIZE)) : 0,
            std::min(player->GetBankBagSlotCount(), uint8(BANK_SLOT_BAG_END - BANK_SLOT_BAG_START)));
    }

    std::vector<Item*> BankRegionItems(Player* player, BankRegion region)
    {
        std::vector<Item*> items;
        auto add = [&](Item* item)
        {
            if (BankItemRegion(player, item) == region)
                items.push_back(item);
        };
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < BANK_SLOT_ITEM_END; ++slot)
            add(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < BANK_SLOT_BAG_END; ++bag)
            if (bag < INVENTORY_SLOT_BAG_END || bag >= BANK_SLOT_BAG_START)
                if (Bag* container = player->GetBagByPos(bag))
                    for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                        add(container->GetItemByPos(uint8(slot)));
        return items;
    }

    std::vector<BankStack> BankStacks(Player* player, BankRegion region)
    {
        std::vector<BankStack> rows;
        for (Item* item : BankRegionItems(player, region))
            rows.push_back({item->GetGUID().GetRawValue(), item->GetEntry(), item->GetCount(),
                item->GetBagSlot(), item->GetSlot()});
        return rows;
    }

    Json::object BankSnapshot(Player* player)
    {
        BankFrame frame = RefreshBankFrame(player);
        BankAccessFacts facts = BankFacts(player);
        facts.frame = frame.banker != 0;
        Creature* npc = frame.banker ? BankNpc(player, ObjectGuid(frame.banker)) : nullptr;
        facts.banker = npc != nullptr;
        std::string reason(BankUnavailableReason(facts));
        bool available = reason.empty();
        Json::array items;
        uint32 total = 0, slots = 0, free = 0;
        if (available)
        {
            for (Item* item : BankRegionItems(player, BankRegion::Bank))
            {
                ++total;
                if (items.size() < 384)
                {
                    Json::object row = ItemFacts(player, item->GetTemplate(), item);
                    row["storage"] = "bank";
                    row["can_equip_now"] = false;
                    row.erase("candidate_equipment_slot");
                    row["equip_blocked_reason"] = "withdraw_from_bank_first";
                    row["withdraw_action"] = Json::object{{"type", "bank_withdraw"},
                        {"target_guid", std::to_string(frame.banker)},
                        {"item_guid", std::to_string(item->GetGUID().GetRawValue())}, {"count", item->GetCount()}};
                    items.emplace_back(std::move(row));
                }
            }
            for (uint8 slot = BANK_SLOT_ITEM_START; slot < BANK_SLOT_ITEM_END; ++slot)
            {
                ++slots;
                if (!player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                    ++free;
            }
            for (uint8 bag = BANK_SLOT_BAG_START; bag < BANK_SLOT_BAG_END; ++bag)
                if (bag - BANK_SLOT_BAG_START < player->GetBankBagSlotCount())
                    if (Bag* container = player->GetBagByPos(bag))
                        for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                        {
                            ++slots;
                            if (!container->GetItemByPos(uint8(slot)))
                                ++free;
                        }
        }
        return {{"scope", "native_bank_v1"}, {"available", available}, {"reason", reason},
            {"banker_guid", frame.banker ? Json::value(std::to_string(frame.banker)) : Json::value(nullptr)},
            {"banker_name", npc ? npc->GetName() : ""}, {"revision", frame.revision},
            {"transfer_policy", "whole_stack_only"}, {"items", std::move(items)},
            {"coverage", Json::object{{"total", total}, {"included", std::min(total, uint32(384))},
                {"complete", available && total <= 384}, {"limit", 384}}},
            {"capacity", available ? Json::value(Json::object{{"base_slots", BANK_SLOT_ITEM_END - BANK_SLOT_ITEM_START},
                {"unlocked_bag_slots", player->GetBankBagSlotCount()},
                {"bank_bag_slots_total", BANK_SLOT_BAG_END - BANK_SLOT_BAG_START},
                {"bag_item_slots_total", slots - uint32(BANK_SLOT_ITEM_END - BANK_SLOT_ITEM_START)},
                {"slots_total", slots}, {"free_slots", free}}) : Json::value(nullptr)}};
    }

    Json::object BankAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player, std::string const& type)
    {
        bool listing = type == "bank_list";
        for (auto const& field : action)
            if (field.key() != "type" && field.key() != "target_guid"
                && (listing || (field.key() != "item_guid" && field.key() != "count")))
                return Error(request, "invalid_bank_action", "Bank actions accept only their declared fields");
        uint64 banker = 0;
        if (!BankCanonicalGuid(Text(action, "target_guid"), banker))
            return Error(request, "invalid_bank_action", "Use the observed canonical banker GUID");
        ObjectGuid target(banker);
        BankAccessFacts facts = BankFacts(player);
        facts.frame = true;
        facts.banker = BankNpc(player, target) != nullptr;
        std::string unavailable(BankUnavailableReason(facts));
        if (!unavailable.empty())
            return Error(request, unavailable.c_str(), "The ordinary banker is not currently available");
        if (listing)
        {
            uint64 before = BankFrameFor(actor.session.get()).revision;
            WorldPacket packet(CMSG_BANKER_ACTIVATE, 8);
            packet << target;
            actor.session->HandleBankerActivateOpcode(packet);
            BankFrame frame = RefreshBankFrame(player);
            if (frame.banker != banker || frame.revision == before)
                return Error(request, "bank_open_unconfirmed", "The normal banker did not open a fresh bank frame");
            InteractionGesture(actor, player, BankNpc(player, target), EMOTE_ONESHOT_TALK);
            return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
                {"scope", "native_bank_v1"}, {"action_type", type}, {"target_guid", std::to_string(banker)},
                {"banker_guid", std::to_string(banker)}, {"bank", BankSnapshot(player)}});
        }
        BankFrame frame = RefreshBankFrame(player);
        if (frame.banker != banker)
            return Error(request, "bank_not_open", "Open this banker with bank_list before transferring items");
        uint64 original = 0;
        if (!BankCanonicalGuid(Text(action, "item_guid"), original))
            return Error(request, "invalid_bank_action", "Use an exact current owned item GUID");
        Item* item = player->GetItemByGuid(ObjectGuid(original));
        BankRegion from = type == "bank_deposit" ? BankRegion::Inventory : BankRegion::Bank;
        BankRegion to = type == "bank_deposit" ? BankRegion::Bank : BankRegion::Inventory;
        if (!BankSourceSafe(item && item->GetOwnerGUID() == player->GetGUID(), BankItemRegion(player, item), from,
            item && item->IsInTrade(), item && item->IsWrapped(), item && item->IsNotEmptyBag()))
            return Error(request, "invalid_bank_item", "Transfer only owned, unoffered inventory/bank contents");
        bool specified = action.if_contains("count") != nullptr;
        if (specified && !(action.at("count").is_int64() || action.at("count").is_uint64()))
            return Error(request, "invalid_bank_count", "Count must be a positive uint32 integer");
        uint32 count = item->GetCount();
        uint32 requested = specified ? Unsigned(action, "count") : count;
        if (!requested || !BankWholeStackCount(specified, requested, count))
            return Error(request, "bank_partial_stack_unsupported",
                "Initial bank transfers require the entire current stack");
        uint32 entry = item->GetEntry();
        uint8 bag = item->GetBagSlot(), slot = item->GetSlot();
        ItemPosCountVec destination;
        InventoryResult capacity = to == BankRegion::Bank
            ? player->CanBankItem(NULL_BAG, NULL_SLOT, destination, item, false)
            : player->CanStoreItem(NULL_BAG, NULL_SLOT, destination, item, false);
        if (capacity != EQUIP_ERR_OK)
        {
            Json::object response = Error(request, "bank_capacity", "Normal storage rules rejected the destination");
            response["result"] = Json::object{{"inventory_result", uint32(capacity)}, {"requested_count", count}};
            return response;
        }
        auto sourceBefore = BankStacks(player, from);
        auto destinationBefore = BankStacks(player, to);
        bool exception = false;
        try
        {
            if (type == "bank_deposit")
            {
                WorldPackets::Bank::AutoBankItem packet{WorldPacket(CMSG_AUTOBANK_ITEM, 2)};
                packet.Bag = bag;
                packet.Slot = slot;
                actor.session->HandleAutoBankItemOpcode(packet);
            }
            else
            {
                WorldPackets::Bank::AutoStoreBankItem packet{WorldPacket(CMSG_AUTOSTORE_BANK_ITEM, 2)};
                packet.Bag = bag;
                packet.Slot = slot;
                actor.session->HandleAutoStoreBankItemOpcode(packet);
            }
        }
        catch (...)
        {
            exception = true; // No retry: the normal handler may already have moved/merged the item.
        }
        // A merge can destroy the old Item*. Resolve only new observed stacks from here onward.
        auto proof = VerifyBankTransfer(sourceBefore, destinationBefore, BankStacks(player, from),
            BankStacks(player, to), original, entry, count);
        bool completed = !exception && proof.outcome == BankTransferOutcome::Completed;
        bool unchanged = !exception && proof.outcome == BankTransferOutcome::Unchanged;
        Json::array stored;
        if (completed)
            for (auto const& addition : proof.stored)
                stored.emplace_back(Json::object{{"item_guid", std::to_string(addition.item.guid)},
                    {"entry", addition.item.entry}, {"count", addition.item.count}, {"added_count", addition.added},
                    {"bag", addition.item.bag}, {"slot", addition.item.slot}});
        Json::object receipt{{"status", completed ? "completed" : unchanged ? "failed" : "unknown"},
            {"request_id", Text(request, "id")}, {"scope", "native_bank_v1"},
            {"action_type", type}, {"operation", type},
            {"target_guid", std::to_string(banker)}, {"banker_guid", std::to_string(banker)},
            {"item_guid", std::to_string(original)}, {"original_item_guid", std::to_string(original)},
            {"item_entry", entry}, {"requested_count", count},
            {"moved_count", completed ? Json::value(count) : Json::value(nullptr)},
            {"transfer_verified", completed}, {"dispatched", true}, {"pending", false},
            {"outcome_uncertain", !completed && !unchanged},
            {"error_code", completed ? "" : unchanged ? "bank_transfer_unchanged" : "bank_transfer_unconfirmed"},
            {"reason", completed ? "normal_bank_transfer_verified" : unchanged
                ? "normal_handler_left_storage_unchanged" : "bank_transfer_result_unconfirmed"},
            {"source_region", from == BankRegion::Bank ? "bank" : "inventory"},
            {"destination_region", to == BankRegion::Bank ? "bank" : "inventory"},
            {"stored_items", std::move(stored)}, {"bank", BankSnapshot(player)}};
        // A verified failed transfer is still a valid typed protocol result.
        return Response(request, true, std::move(receipt));
    }

    MailFrame MailFrameFor(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _mailFrames.find(session);
        return found == _mailFrames.end() ? MailFrame{} : found->second;
    }

    std::string MailAccessReason(Player* player)
    {
        auto facts = BankFacts(player);
        if (!facts.owned)
            return "not_attached";
        if (!facts.alive)
            return "dead";
        if (facts.combat)
            return "in_combat";
        if (!facts.ready)
            return "character_not_ready";
        if (facts.busy)
            return "busy";
        auto found = _actors.find(player->GetName());
        if (found != _actors.end() && found->second->autorun.active)
            return "autorun_execution_reserved";
        std::lock_guard<std::mutex> lock(_eventMutex);
        WorldSession* session = player->GetSession();
        if (_itemUses.contains(session) || _cookingCrafts.contains(session) || _cookingBooks.contains(session)
            || _openingLoot.contains(session) || _feastPending.contains(session))
            return "busy";
        return {};
    }

    WorldObject* Mailbox(Player* player, ObjectGuid guid)
    {
        if (!player || !guid || guid == player->GetGUID() || (!guid.IsGameObject() && !guid.IsAnyTypeCreature()))
            return nullptr; // Never use the GM self-mailbox route.
        WorldObject* object = ObjectAccessor::GetWorldObject(*player, guid);
        if (!object || !object->IsInWorld() || !player->CanSeeOrDetect(object)
            || !(object->GetPhaseMask() & player->GetPhaseMask()))
            return nullptr;
        if (GameObject* go = object->ToGameObject())
        {
            if (go->GetGoType() != GAMEOBJECT_TYPE_MAILBOX || !go->isSpawned()
                || go->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
                return nullptr;
        }
        else if (!object->IsCreature() || !object->ToCreature()->HasNpcFlag(UNIT_NPC_FLAG_MAILBOX))
            return nullptr;
        return player->GetSession()->CanOpenMailBox(guid) ? object : nullptr;
    }

    MailFrame RefreshMailFrame(Player* player)
    {
        MailFrame frame = MailFrameFor(player->GetSession());
        if (!frame.mailbox)
            return frame;
        bool ready = MailAccessReason(player).empty();
        if (!MailFrameCurrent(frame, reinterpret_cast<std::uintptr_t>(player->GetSession()),
            player->GetGUID().GetRawValue(), player->GetMapId(), player->GetInstanceId(), player->GetPhaseMask(),
            ready, Mailbox(player, ObjectGuid(frame.mailbox)) != nullptr))
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _mailFrames.find(player->GetSession());
            if (found != _mailFrames.end() && found->second.revision == frame.revision)
                _mailFrames.erase(found);
            return {};
        }
        return frame;
    }

    void AddMailFacts(Player* player, WorldObject* object, Json::object& row)
    {
        bool physical = object->IsGameObject()
            ? object->ToGameObject()->GetGoType() == GAMEOBJECT_TYPE_MAILBOX
            : object->IsCreature() && object->ToCreature()->HasNpcFlag(UNIT_NPC_FLAG_MAILBOX);
        if (!physical)
            return;
        row["mailbox_service"] = true;
        row["can_list_mail"] = MailAccessReason(player).empty() && Mailbox(player, object->GetGUID());
        if (row.at("can_list_mail").as_bool())
            row["mail_list_action"] = Json::object{{"type", "mail_list"},
                {"target_guid", std::to_string(object->GetGUID().GetRawValue())}};
    }

    static std::vector<BankStack> MailStacks(Player* player, Mail const* mail)
    {
        std::vector<BankStack> rows;
        if (!mail || mail->items.size() > MAX_MAIL_ITEMS)
            return rows;
        // Own Mail.receiver plus the actor's mailed-item map is authoritative. Online auction items
        // may retain the sender's in-memory owner GUID until the normal take handler extracts them.
        for (auto const& attached : mail->items)
        {
            Item* item = player->GetMItem(attached.item_guid);
            if (!item || item->GetEntry() != attached.item_template)
                return {}; // Incomplete source facts cannot prove any transfer.
            // Mail attachment order changes when one item is erased. It is not inventory geometry.
            rows.push_back({item->GetGUID().GetRawValue(), item->GetEntry(), item->GetCount(), 0, 0});
        }
        return rows;
    }

    static uint32 MailInventoryCount(std::vector<BankStack> const& rows, uint32 entry)
    {
        uint64 count = 0;
        for (auto const& row : rows)
            if (row.entry == entry)
                count += row.count;
        return uint32(std::min(count, uint64(0xFFFFFFFF)));
    }

    std::optional<Json::object> MailSnapshot(Player* player, Json::object const* world = nullptr)
    {
        MailFrame frame = RefreshMailFrame(player);
        Json::array actions;
        bool nearby = false;
        if (world)
            for (char const* key : {"nearby_units", "nearby_objects"})
                if (auto rows = world->if_contains(key); rows && rows->is_array())
                    for (auto const& value : rows->as_array())
                        if (value.is_object())
                        {
                            auto const& row = value.as_object();
                            if (auto service = row.if_contains("mailbox_service"); service && service->is_bool()
                                && service->as_bool())
                            {
                                nearby = true;
                                if (auto action = row.if_contains("mail_list_action"); action && action->is_object())
                                    actions.emplace_back(action->as_object());
                            }
                        }
        auto actor = _actors.find(player->GetName());
        bool last = actor != _actors.end() && !actor->second->mailReceipt.empty();
        bool unresolved = last && Text(actor->second->mailReceipt, "status") == "unknown";
        if (!nearby && !frame.mailbox && !last)
            return std::nullopt;
        std::string reason = MailAccessReason(player);
        if (reason.empty() && !frame.mailbox)
            reason = "mail_not_open";
        bool available = reason.empty();
        WorldObject* mailbox = frame.mailbox ? Mailbox(player, ObjectGuid(frame.mailbox)) : nullptr;
        Json::array messages;
        uint32 total = 0;
        auto now = GameTime::GetGameTime().count();
        if (available)
            for (Mail const* mail : player->GetMails())
            {
                if (!mail || mail->receiver != player->GetGUID().GetCounter() || mail->state == MAIL_STATE_DELETED
                    || mail->deliver_time > now || mail->expire_time < now)
                    continue;
                ++total;
                if (messages.size() >= 50)
                    continue;
                std::string subject = mail->subject, body = mail->body;
                char const* bodySource = "stored_body";
                if (mail->mailTemplateId)
                    if (auto info = sMailTemplateStore.LookupEntry(mail->mailTemplateId))
                    {
                        auto locale = player->GetSession()->GetSessionDbcLocale();
                        char const* text = info->content[locale];
                        if (!text || !*text)
                            text = info->content[LOCALE_enUS];
                        if (text)
                            body = text;
                        bodySource = "mail_template.content";
                    }
                size_t subjectBytes = subject.size(), bodyBytes = body.size();
                utf8truncate(subject, 256);
                utf8truncate(body, 8000);
                std::string senderName;
                if (mail->messageType == MAIL_NORMAL)
                    sCharacterCache->GetCharacterNameByGuid(ObjectGuid(HighGuid::Player, mail->sender), senderName);
                else if (mail->messageType == MAIL_CREATURE)
                    if (auto sender = sObjectMgr->GetCreatureTemplate(mail->sender))
                        senderName = sender->Name;
                Json::array attachments;
                std::string label = subject;
                char const* labelSource = subject.empty() ? "generated_mail_id" : "stored_subject";
                for (auto const& attached : mail->items)
                {
                    if (attachments.size() >= MAX_MAIL_ITEMS)
                        break;
                    Item* item = player->GetMItem(attached.item_guid);
                    ItemTemplate const* info = sObjectMgr->GetItemTemplate(attached.item_template);
                    uint64 guid = item ? item->GetGUID().GetRawValue() : 0;
                    bool owned = item && item->GetEntry() == attached.item_template && item->GetCount() > 0;
                    std::string blocked(MailAttachmentUnavailable(true, false, mail->deliver_time,
                        mail->expire_time, now, mail->COD, owned));
                    if (blocked.empty() && unresolved)
                        blocked = "mail_take_unresolved";
                    ItemPosCountVec destination;
                    if (blocked.empty() && player->CanStoreItem(NULL_BAG, NULL_SLOT, destination, item, false)
                        != EQUIP_ERR_OK)
                        blocked = "mail_capacity";
                    Json::object row{{"item_guid", guid ? Json::value(std::to_string(guid)) : Json::value(nullptr)},
                        {"item_id", attached.item_template}, {"name", info ? info->Name1 : ""},
                        {"count", item ? item->GetCount() : 0}, {"starts_quest_id", info ? info->StartQuest : 0},
                        {"can_take", blocked.empty()}, {"reason", blocked}};
                    if (blocked.empty())
                        row["take_action"] = Json::object{{"type", "mail_take_item"},
                            {"target_guid", std::to_string(frame.mailbox)}, {"mail_id", mail->messageID},
                            {"item_guid", std::to_string(guid)}};
                    attachments.emplace_back(std::move(row));
                    if (label.empty() && info)
                    {
                        label = info->Name1;
                        labelSource = "attachment_name";
                    }
                }
                if (label.empty())
                    label = "Mail " + std::to_string(mail->messageID);
                messages.emplace_back(Json::object{{"mail_id", mail->messageID}, {"subject", subject},
                    {"sender_type", mail->messageType}, {"sender_id", mail->sender}, {"sender_name", senderName},
                    {"subject_truncated", subject.size() != subjectBytes}, {"body_truncated", body.size() != bodyBytes},
                    {"display_label", label}, {"label_source", labelSource},
                    {"body", body}, {"body_source", bodySource}, {"mail_template_id", mail->mailTemplateId},
                    {"money_copper", mail->money}, {"cod_copper", mail->COD},
                    {"deliver_time", int64(mail->deliver_time)}, {"expire_time", int64(mail->expire_time)},
                    {"read", bool(mail->checked & MAIL_CHECK_MASK_READ)}, {"attachments", std::move(attachments)}});
            }
        Json::object result{{"scope", "native_mail_receive_v1"}, {"available", available}, {"reason", reason},
            {"mailbox_guid", frame.mailbox ? Json::value(std::to_string(frame.mailbox)) : Json::value(nullptr)},
            {"mailbox_name", mailbox ? mailbox->GetName() : ""}, {"revision", frame.revision},
            {"receive_only", true}, {"cod_supported", false}, {"money_supported", false},
            {"actions", std::move(actions)}, {"messages", std::move(messages)},
            {"coverage", Json::object{{"total", total}, {"included", std::min(total, uint32(50))},
                {"complete", available && total <= 50}, {"limit", 50}}}, {"pending_take", nullptr},
            {"last_receipt", last ? Json::value(actor->second->mailReceipt) : Json::value(nullptr)}};
        if (last && Text(actor->second->mailReceipt, "status") == "unknown")
        {
            Json::object pending;
            for (char const* key : {"request_id", "mailbox_guid", "mail_id", "original_item_guid", "item_id",
                "requested_count"})
                pending[key] = actor->second->mailReceipt.at(key);
            result["pending_take"] = std::move(pending);
        }
        return result;
    }

    void CaptureMailPacket(WorldSession* session, WorldPacket const& packet)
    {
        auto* context = CurrentMailPacket;
        Player* player = session->GetPlayer();
        if (!context || context->session != session || !player || player->GetGUID() != context->owner)
            return;
        if (context->listing && packet.GetOpcode() == SMSG_MAIL_LIST_RESULT && packet.size() >= 5)
            context->listed = true;
        else if (!context->listing && packet.GetOpcode() == SMSG_SEND_MAIL_RESULT && packet.size() >= 12)
        {
            WorldPacket copy(packet);
            uint32 mail, action, result;
            copy >> mail >> action >> result;
            if (mail != context->mail || action != MAIL_ITEM_TAKEN)
                return;
            context->result = result;
            if (result == MAIL_OK)
            {
                if (copy.rpos() + 8 > copy.size())
                    return;
                uint32 item, count;
                copy >> item >> count;
                if (item != context->item)
                    return;
                context->count = count;
            }
            context->acknowledged = true;
        }
    }

    Player* MailPlayer(std::shared_ptr<Actor> const& held, std::string const& name, ObjectGuid owner,
        uint32 map, uint32 instance, uint32 phase)
    {
        auto found = _actors.find(name);
        if (found == _actors.end() || found->second != held || held->phase != "ready" || !held->session)
            return nullptr;
        Player* player = held->session->GetPlayer();
        if (!player || !player->IsInWorld() || player->GetSession() != held->session.get()
            || !held->session->IsHeadless() || player->GetGUID() != owner || player->GetMapId() != map
            || player->GetInstanceId() != instance || player->GetPhaseMask() != phase)
            return nullptr;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto registered = _ownedCharacters.find(held->session.get());
        if (!_ownedSessions.contains(held->session.get()) || registered == _ownedCharacters.end()
            || registered->second != owner)
            return nullptr;
        return player;
    }

    Json::object MailAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        std::string type = Text(action, "type");
        bool listing = type == "mail_list";
        if (action.size() != (listing ? 2 : 4))
            return Error(request, "invalid_mail_action", "Use only the declared receive-only mail fields");
        for (auto const& field : action)
            if (field.key() != "type" && field.key() != "target_guid"
                && (listing || (field.key() != "mail_id" && field.key() != "item_guid")))
                return Error(request, "invalid_mail_action", "Unexpected mail action field");
        uint64 raw = 0, original = 0;
        uint32 mailId = 0;
        auto target = action.if_contains("target_guid");
        if (!target || !target->is_string() || !BankCanonicalGuid(Text(action, "target_guid"), raw))
            return Error(request, "invalid_mail_action", "Use the observed physical mailbox GUID");
        if (!listing)
        {
            auto value = action.if_contains("mail_id");
            auto item = action.if_contains("item_guid");
            if (!value || !(value->is_int64() || value->is_uint64())
                || (value->is_int64() && value->as_int64() <= 0)
                || value->to_number<uint64>() > 0xFFFFFFFF || value->to_number<uint64>() == 0
                || !item || !item->is_string() || !BankCanonicalGuid(Text(action, "item_guid"), original)
                || !ObjectGuid(original).IsItem())
                return Error(request, "invalid_mail_action", "Use a positive uint32 mail ID and full item GUID");
            mailId = value->to_number<uint32>();
        }
        std::string name = player->GetName();
        auto found = _actors.find(name);
        if (found == _actors.end() || found->second.get() != &actor)
            return Error(request, "not_attached", "The current character is not owned");
        auto held = found->second;
        ObjectGuid owner = player->GetGUID();
        uint32 map = player->GetMapId(), instance = player->GetInstanceId(), phase = player->GetPhaseMask();
        std::string unavailable = MailAccessReason(player);
        WorldObject* mailbox = Mailbox(player, ObjectGuid(raw));
        if (!unavailable.empty())
            return Error(request, unavailable.c_str(), "The ordinary mailbox is not available");
        if (!mailbox)
            return Error(request, "mailbox_unavailable", "Use a currently visible nearby physical mailbox");
        StopOwnedPointForInteraction(actor, player, mailbox);
        player = MailPlayer(held, name, owner, map, instance, phase);
        if (!player || !MailAccessReason(player).empty() || !Mailbox(player, ObjectGuid(raw)))
            return Error(request, "not_ready", "Mailbox state changed before dispatch");
        if (listing)
        {
            MailPacketContext context;
            context.session = held->session.get();
            context.owner = owner;
            context.listing = true;
            MailPacketScope scope(context);
            WorldPacket packet(CMSG_GET_MAIL_LIST, 8);
            packet << ObjectGuid(raw);
            held->session->HandleGetMailList(packet);
            player = MailPlayer(held, name, owner, map, instance, phase);
            if (!context.listed || !player || !MailAccessReason(player).empty()
                || !Mailbox(player, ObjectGuid(raw)))
                return Error(request, "mail_list_unconfirmed", "The ordinary mail list was not confirmed");
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                _mailFrames[held->session.get()] = {reinterpret_cast<std::uintptr_t>(held->session.get()),
                    owner.GetRawValue(), raw, map, instance, phase, ++_mailFrameSequence};
                _bankFrames.erase(held->session.get());
                _vendorMenus.erase(held->session.get());
                _trainerMenus.erase(held->session.get());
                _questMenus.erase(held->session.get());
                _questDialogs.erase(held->session.get());
            }
            InteractionGesture(*held, player, Mailbox(player, ObjectGuid(raw)), EMOTE_ONESHOT_TALK);
            player = MailPlayer(held, name, owner, map, instance, phase);
            if (!player)
                return Error(request, "not_ready", "Mailbox state changed after listing");
            auto snapshot = MailSnapshot(player);
            if (!snapshot || !snapshot->at("available").as_bool()
                || Text(*snapshot, "mailbox_guid") != std::to_string(raw))
                return Error(request, "mail_list_unconfirmed", "The current mailbox view is no longer available");
            return Response(request, true, {{"scope", "native_mail_receive_v1"}, {"status", "completed"},
                {"request_id", Text(request, "id")}, {"action_type", type}, {"target_guid", std::to_string(raw)},
                {"mail", std::move(*snapshot)}});
        }
        if (Text(held->mailReceipt, "status") == "unknown")
            return Error(request, "mail_take_unresolved", "Resolve the original mail claim before another claim");
        if (RefreshMailFrame(player).mailbox != raw)
            return Error(request, "mail_not_open", "Use mail_list at this physical mailbox first");
        Mail* mail = player->GetMail(mailId);
        Item* item = player->GetMItem(ObjectGuid(original).GetCounter());
        bool attached = mail && std::any_of(mail->items.begin(), mail->items.end(), [original, item](auto const& row)
        {
            return item && row.item_guid == ObjectGuid(original).GetCounter() && row.item_template == item->GetEntry();
        });
        attached = attached && item && item->GetGUID().GetRawValue() == original && item->GetCount() > 0;
        std::string blocked(MailAttachmentUnavailable(mail && mail->receiver == owner.GetCounter(),
            mail && mail->state == MAIL_STATE_DELETED, mail ? mail->deliver_time : 0,
            mail ? mail->expire_time : 0, GameTime::GetGameTime().count(), mail ? mail->COD : 0, attached));
        if (!blocked.empty())
            return Error(request, blocked.c_str(), "Select your current delivered, unexpired, non-COD attachment");
        uint32 entry = item->GetEntry(), count = item->GetCount();
        ItemPosCountVec destination;
        InventoryResult capacity = player->CanStoreItem(NULL_BAG, NULL_SLOT, destination, item, false);
        if (capacity != EQUIP_ERR_OK)
            return Error(request, "mail_capacity", "Normal inventory rules cannot store this attachment");
        auto sourceBefore = MailStacks(player, mail);
        auto inventoryBefore = BankStacks(player, BankRegion::Inventory);
        uint32 money = player->GetMoney();
        MailPacketContext context;
        context.session = held->session.get();
        context.owner = owner;
        context.mail = mailId;
        context.item = ObjectGuid(original).GetCounter();
        MailPacketScope scope(context);
        bool exception = false;
        try
        {
            WorldPacket packet(CMSG_MAIL_TAKE_ITEM, 16);
            packet << ObjectGuid(raw) << mailId << context.item;
            held->session->HandleMailTakeItem(packet);
        }
        catch (...)
        {
            exception = true; // Effects may already have occurred. Never resend this original intent.
        }
        // Full stack merges can delete the old Item*. Resolve only current mail/inventory from this point.
        player = MailPlayer(held, name, owner, map, instance, phase);
        BankTransferProof proof;
        bool removed = false, moneyUnchanged = false;
        std::vector<BankStack> inventoryAfter;
        if (player)
        {
            Mail* after = player->GetMail(mailId);
            removed = after && std::none_of(after->items.begin(), after->items.end(), [original](auto const& row)
            {
                return row.item_guid == ObjectGuid(original).GetCounter();
            }) && !player->GetMItem(ObjectGuid(original).GetCounter());
            inventoryAfter = BankStacks(player, BankRegion::Inventory);
            moneyUnchanged = player->GetMoney() == money;
            proof = VerifyMailTake(sourceBefore, inventoryBefore, MailStacks(player, after), inventoryAfter,
                original, entry, count, removed, context.acknowledged, context.result, context.count,
                moneyUnchanged, exception);
        }
        bool completed = proof.outcome == BankTransferOutcome::Completed;
        bool unchanged = proof.outcome == BankTransferOutcome::Unchanged;
        Json::array stored;
        if (completed)
            for (auto const& addition : proof.stored)
                stored.emplace_back(Json::object{{"item_guid", std::to_string(addition.item.guid)},
                    {"entry", addition.item.entry}, {"count", addition.item.count}, {"added_count", addition.added},
                    {"bag", addition.item.bag}, {"slot", addition.item.slot}});
        Json::object receipt{{"scope", "native_mail_take_item_v1"}, {"request_id", Text(request, "id")},
            {"action_type", type}, {"character", name}, {"target_guid", std::to_string(raw)},
            {"mailbox_guid", std::to_string(raw)}, {"mail_id", mailId},
            {"original_item_guid", std::to_string(original)}, {"item_id", entry}, {"requested_count", count},
            {"status", completed ? "completed" : unchanged ? "failed" : "unknown"}, {"dispatched", true},
            {"pending", false}, {"fenced", !completed && !unchanged}, {"outcome_uncertain", !completed && !unchanged},
            {"transfer_verified", completed},
            {"attachment_removed", player ? Json::value(removed) : Json::value(nullptr)},
            {"acknowledged", context.acknowledged}, {"mail_result", context.acknowledged
                ? Json::value(context.result) : Json::value(nullptr)}, {"money_unchanged", moneyUnchanged},
            {"inventory_count_before", MailInventoryCount(inventoryBefore, entry)},
            {"inventory_count_after", player ? Json::value(MailInventoryCount(inventoryAfter, entry))
                : Json::value(nullptr)}, {"confirmed_count", completed ? Json::value(count)
                : unchanged ? Json::value(0) : Json::value(nullptr)},
            {"stored_items", std::move(stored)}, {"error_code", completed ? "" : unchanged
                ? "mail_transfer_unchanged" : "mail_transfer_unconfirmed"}, {"timestamp", Timestamp()}};
        held->mailRequest = request;
        held->mailReceipt = receipt;
        return Response(request, true, std::move(receipt));
    }

    std::optional<Json::object> KnownMailReceipt(std::string name, std::string const& request)
    {
        if (!normalizePlayerName(name))
            return std::nullopt;
        auto actor = _actors.find(name);
        if (actor != _actors.end() && !request.empty() && Text(actor->second->mailReceipt, "request_id") == request)
            return actor->second->mailReceipt;
        return std::nullopt;
    }

    Json::value CommerceSnapshot(Player* player, bool trainer)
    {
        CommerceMenu menu = CommerceMenuFor(player->GetSession(), trainer);
        if (!menu.source)
            return nullptr;
        Creature* npc = CommerceNpc(player, menu.source, trainer ? UNIT_NPC_FLAG_TRAINER : UNIT_NPC_FLAG_VENDOR);
        bool current = npc && std::chrono::steady_clock::now() - menu.opened < std::chrono::minutes(2);
        Json::object result{{"target_guid", std::to_string(menu.source.GetRawValue())},
            {"name", npc ? npc->GetName() : ""}, {"available", current}, {"page", menu.page}, {"page_size", 24},
            {"revision", menu.revision}, {trainer ? "total_spells" : "total_items", menu.total},
            {"bounded_rows", menu.rows.size()}, {"has_more", (menu.page + 1) * 24 < menu.rows.size()}};
        Json::array rows;
        if (current)
            for (size_t index = size_t(menu.page) * 24; index < menu.rows.size() && rows.size() < 24; ++index)
            {
                Json::object row = menu.rows[index].as_object();
                if (trainer)
                {
                    SpellInfo const* info = sSpellMgr->GetSpellInfo(Unsigned(row, "spell_id"));
                    row["name"] = info ? info->SpellName[0] : "";
                    Json::array learned;
                    if (info)
                        for (auto const& effect : info->Effects)
                            if (effect.IsEffect(SPELL_EFFECT_LEARN_SPELL))
                                learned.emplace_back(effect.TriggerSpell);
                    row["learned_spells"] = std::move(learned);
                    row["affordable"] = player->GetMoney() >= Number(row, "cost");
                }
                else
                {
                    uint32 itemId = Unsigned(row, "item_id");
                    if (ItemTemplate const* info = sObjectMgr->GetItemTemplate(itemId))
                        for (auto const& member : ItemFacts(player, info))
                            if (!row.contains(member.key()))
                                row[member.key()] = member.value();
                    uint32 extended = Unsigned(row, "extended_cost_id");
                    Json::object cost{{"id", extended}, {"honor", 0}, {"arena", 0},
                        {"personal_rating", 0}, {"arena_slot", 0}, {"required_items", Json::array{}}};
                    if (ItemExtendedCostEntry const* entry = sItemExtendedCostStore.LookupEntry(extended))
                    {
                        cost["honor"] = entry->reqhonorpoints;
                        cost["arena"] = entry->reqarenapoints;
                        cost["personal_rating"] = entry->reqpersonalarenarating;
                        cost["arena_slot"] = entry->reqarenaslot;
                        Json::array required;
                        for (uint32 slot = 0; slot < MAX_ITEM_EXTENDED_COST_REQUIREMENTS; ++slot)
                            if (entry->reqitem[slot])
                                required.emplace_back(Json::object{{"item_id", entry->reqitem[slot]},
                                    {"count", entry->reqitemcount[slot]}});
                        cost["required_items"] = std::move(required);
                    }
                    row["extended_cost"] = std::move(cost);
                    row["gold_affordable"] = player->GetMoney() >= Number(row, "price");
                }
                rows.emplace_back(std::move(row));
            }
        result[trainer ? "spells" : "items"] = std::move(rows);
        return result;
    }

    bool OwnsEmoteObserver(Player const* player)
    {
        WorldSession* session = player ? player->GetSession() : nullptr;
        if (!session)
            return false;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto owned = _ownedCharacters.find(session);
        return IsOwnedEmoteObserver(session->IsHeadless(), _ownedSessions.contains(session),
            player->GetGUID().GetRawValue(), owned == _ownedCharacters.end() ? 0 : owned->second.GetRawValue());
    }

    void CaptureTextEmote(Player* sender, uint32 emote, uint32 variant, ObjectGuid target)
    {
        if (!sender || !sEmotesTextStore.LookupEntry(emote))
            return;
        std::vector<ObjectGuid> observers;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _emoteCorrelations.ForgetSender(sender->GetGUID().GetRawValue());
            for (auto const& [session, identity] : _ownedCharacters)
            {
                observers.push_back(identity);
                if (observers.size() >= 32)
                    break;
            }
        }
        std::vector<TextEmoteCorrelation> records;
        for (auto identity : observers)
        {
            Player* observer = ObjectAccessor::GetPlayer(sender->GetMap(), identity);
            if (!observer || !OwnsEmoteObserver(observer) || !observer->HaveAtClient(sender)
                || !observer->CanSeeOrDetect(sender)
                || !observer->IsWithinDistInMap(sender, sWorld->getFloatConfig(CONFIG_LISTEN_RANGE_TEXTEMOTE)))
                continue;
            TextEmoteCorrelation record;
            record.Observer = identity.GetRawValue();
            record.Sender = sender->GetGUID().GetRawValue();
            record.Emote = emote;
            record.Variant = variant;
            Unit* unit = target ? ObjectAccessor::GetUnit(*sender, target) : nullptr;
            // The core can render an empty target name when a nonzero request
            // GUID fails lookup. Only an explicit zero is authoritative untargeted.
            record.HasTarget = bool(target);
            record.TargetKnown = !target;
            if (unit && observer->HaveAtClient(unit) && observer->CanSeeOrDetect(unit)
                && observer->IsWithinDistInMap(unit, 90))
            {
                record.TargetKnown = true;
                record.Target = unit->GetGUID().GetRawValue();
                record.TargetIsPlayer = unit->IsPlayer();
            }
            records.push_back(record);
        }
        // This transient hook context never emits events. Only a matching packet
        // actually delivered to an owned headless session can consume it.
        std::lock_guard<std::mutex> lock(_eventMutex);
        uint64 now = EmoteMilliseconds();
        for (auto const& record : records)
            _emoteCorrelations.Remember(record, now);
    }

    void AnnounceSpeechPacket(WorldSession* session, WorldPacket const& packet) noexcept
    {
        SpeechContext* speech = CurrentSpeech;
        if (!speech || !speech->provenance || speech->announcing
            || (packet.GetOpcode() != SMSG_MESSAGECHAT && packet.GetOpcode() != SMSG_GM_MESSAGECHAT))
            return;
        try
        {
            Json::object event = ChatEvent(packet);
            uint32 chatType = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
            bool channelMatches = chatType == speech->chatType
                || (speech->chatType == CHAT_MSG_PARTY && chatType == CHAT_MSG_PARTY_LEADER);
            if (!channelMatches
                || Number(event, "language", -1) < 0
                || Text(event, "sender_guid") != std::to_string(speech->sender.GetRawValue()))
                return;
            std::string text = Text(event, "text");
            if (text.empty() || text.size() > 255 || event.contains("decode_error"))
                return;
            speech->actualText = text;
            speech->actualChatType = chatType;
            Player* recipient = session ? session->GetPlayer() : nullptr;
            if (!recipient || session->IsHeadless() || session->GetRemoteAddress().empty()
                || speech->recipients.size() >= 64 || speech->recipients.contains(recipient->GetGUID()))
                return;
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                if (_ownedSessions.contains(session))
                    return;
            }
            Player* sender = ObjectAccessor::FindPlayer(speech->sender);
            if (!sender)
                return;
            auto const& metadata = *speech->provenance;
            auto field = [&metadata](char const* key)
            {
                auto const& value = metadata.at(key);
                return value.is_string() ? std::string(value.as_string()) : "-";
            };
            std::string message = "VESPERVOICE\tV1|" + speech->nonce + "|" + std::to_string(speech->sequence)
                + "|5000|" + SpeechHex(speech->sender.GetRawValue(), 16) + "|" + std::to_string(chatType)
                + "|" + std::to_string(text.size()) + "|" + SpeechHex(SpeechChecksum(text), 8)
                + "|" + field("origin") + "|" + field("provider") + "|" + field("model");
            if (message.size() > 255)
                return;
            speech->recipients.insert(recipient->GetGUID());
            WorldPacket announcement;
            ChatHandler::BuildChatPacket(announcement, CHAT_MSG_WHISPER, LANG_ADDON, sender, sender, message);
            // This hook runs before the normal packet enqueues. No event mutex
            // is held, and recursive addon packets cannot announce themselves.
            speech->announcing = true;
            session->SendPacket(&announcement);
            speech->announcing = false;
            ++speech->announced;
        }
        catch (...)
        {
            // A failed diagnostic cannot change the ordinary chat packet/result.
            speech->announcing = false;
        }
    }

    static LootRollFrame NewLootRollFrame(Group* group, Roll const* roll, uint32 map)
    {
        LootRollFrame frame;
        for (uint8 index = 0; index < 4; ++index)
            frame.id += SpeechHex(urand(0, 0xFFFFFFFF), 8);
        frame.group = group->GetGUID();
        frame.item = roll->itemGUID;
        frame.slot = roll->itemSlot;
        frame.map = map;
        frame.entry = roll->itemid;
        frame.count = roll->itemCount;
        frame.property = roll->itemRandomPropId;
        frame.suffix = roll->itemRandomSuffix;
        frame.received = std::chrono::steady_clock::now();
        return frame;
    }

    static WorldObject* LootRollSource(Player* player, Roll const* roll)
    {
        auto* loot = roll->getTarget();
        if (!loot)
            return nullptr;
        return loot->sourceGameObject ? loot->sourceGameObject
            : ObjectAccessor::GetWorldObject(*player, loot->sourceWorldObjectGUID);
    }

    static std::optional<uint32> LootRollRemaining(Player* player, Roll const* roll, LootRollFrame const& frame)
    {
        std::optional<uint32> remaining;
        if (frame.clockKnown)
        {
            auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
                frame.deadline - std::chrono::steady_clock::now()).count();
            remaining = uint32(std::clamp<int64>(milliseconds, 0, std::numeric_limits<uint32>::max()));
        }
        WorldObject* source = LootRollSource(player, roll);
        if (source)
        {
            std::optional<uint32> sourceTime;
            if (Creature* creature = source->ToCreature())
                sourceTime = creature->m_groupLootTimer;
            else if (GameObject* object = source->ToGameObject())
                sourceTime = object->m_groupLootTimer;
            if (sourceTime)
                remaining = remaining ? std::min(*remaining, *sourceTime) : sourceTime;
        }
        return remaining;
    }

    static char const* LootRollNeedBlockReason(ItemTemplate const* item)
    {
        return item ? LootRollNeedItemPolicyError(item->Quality == ITEM_QUALITY_RARE,
            item->Class == ITEM_CLASS_ARMOR, item->SubClass == ITEM_SUBCLASS_ARMOR_CLOTH,
            item->Bonding == BIND_WHEN_PICKED_UP, item->InventoryType == INVTYPE_CLOAK) : nullptr;
    }

    static uint8 LootRollMask(Player* player, Group* group, Roll const* roll, LootRollFrame const& frame)
    {
        uint8 mask = roll->rollVoteMask & ROLL_ALL_TYPE_NO_DISENCHANT;
        if (frame.advertised)
            mask &= frame.mask;
        ItemTemplate const* item = sObjectMgr->GetItemTemplate(roll->itemid);
        if (group->GetLootMethod() == NEED_BEFORE_GREED)
        {
            WorldObject* source = LootRollSource(player, roll);
            bool canNeed = item && LootRollNeedEligible(true, group->isLFGGroup(true), source != nullptr,
                source && player->CanRollForItemInLFG(item, source) == EQUIP_ERR_OK,
                frame.advertised, (frame.mask & ROLL_FLAG_TYPE_NEED) != 0);
            if (!canNeed)
                mask &= ~ROLL_FLAG_TYPE_NEED;
        }
        if (LootRollNeedBlockReason(item))
            mask &= ~ROLL_FLAG_TYPE_NEED;
        if (player->HasPlayerFlag(PLAYER_FLAGS_NO_PLAY_TIME))
            mask &= ROLL_FLAG_TYPE_PASS;
        return mask;
    }

    Json::array LootRollSnapshot(Player* player, uint32& total)
    {
        Json::array result;
        Group* group = player->GetGroup();
        std::set<ObjectGuid> active;
        if (!group)
            return result;
        auto rolls = group->GetRolls();
        for (Roll const* roll : rolls)
            if (roll)
                active.insert(roll->itemGUID);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto& frames = _lootRollFrames[player->GetSession()];
            auto now = std::chrono::steady_clock::now();
            for (auto it = frames.begin(); it != frames.end();)
                if (!active.contains(it->first) && (it->second.resolved
                    || (it->second.clockKnown && now >= it->second.deadline)
                    || now - it->second.received > std::chrono::minutes(5)))
                    it = frames.erase(it);
                else
                    ++it;
        }
        for (Roll const* roll : rolls)
        {
            if (!roll || !roll->getTarget())
                continue;
            auto vote = roll->playerVote.find(player->GetGUID());
            if (vote == roll->playerVote.end() || vote->second == NOT_VALID)
                continue;
            ++total;
            if (result.size() >= 16)
                continue;
            LootRollFrame frame;
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                auto& frames = _lootRollFrames[player->GetSession()];
                auto found = frames.find(roll->itemGUID);
                if (found == frames.end())
                {
                    if (frames.size() >= 64)
                        continue;
                    found = frames.emplace(roll->itemGUID, NewLootRollFrame(group, roll, player->GetMapId())).first;
                }
                frame = found->second;
            }
            if (frame.resolved || !LootRollIdentityMatches(frame.id, frame.id, frame.group.GetRawValue(),
                group->GetGUID().GetRawValue(), frame.item.GetRawValue(), roll->itemGUID.GetRawValue(),
                frame.slot, roll->itemSlot, frame.entry, roll->itemid)
                || frame.property != roll->itemRandomPropId || frame.suffix != roll->itemRandomSuffix
                || frame.count != roll->itemCount)
                continue;
            auto remaining = LootRollRemaining(player, roll, frame);
            bool pending = vote->second == NOT_EMITED_YET && frame.submittedRequest.empty()
                && (!remaining || *remaining > 0);
            uint8 mask = LootRollMask(player, group, roll, frame);
            Json::array choices;
            for (auto const& [choice, flag] : std::initializer_list<std::pair<char const*, uint8>>{
                {"need", ROLL_FLAG_TYPE_NEED}, {"greed", ROLL_FLAG_TYPE_GREED}, {"pass", ROLL_FLAG_TYPE_PASS}})
                if (pending && (mask & flag))
                    choices.emplace_back(choice);
            char const* selected = vote->second == NEED ? "need" : vote->second == GREED ? "greed"
                : vote->second == PASS ? "pass" : vote->second == DISENCHANT ? "disenchant" : nullptr;
            ItemTemplate const* item = sObjectMgr->GetItemTemplate(roll->itemid);
            Json::object row{{"roll_id", frame.id}, {"item_guid", std::to_string(frame.item.GetRawValue())},
                {"group_guid", std::to_string(frame.group.GetRawValue())}, {"map_id", frame.map},
                {"item_slot", frame.slot}, {"item_id", frame.entry}, {"item_name", item ? item->Name1 : ""},
                {"count", frame.count}, {"random_property_id", frame.property}, {"random_suffix_id", frame.suffix},
                {"state", pending ? "pending" : selected ? "voted"
                    : !frame.submittedRequest.empty() ? "vote_unconfirmed" : "expired"},
                {"submitted_request_id", frame.submittedRequest.empty()
                    ? Json::value(nullptr) : Json::value(frame.submittedRequest)},
                {"submitted_choice", frame.submittedChoice.empty()
                    ? Json::value(nullptr) : Json::value(frame.submittedChoice)},
                {"vote", selected ? Json::value(selected) : Json::value(nullptr)},
                {"remaining_ms", remaining ? Json::value(*remaining) : Json::value(nullptr)},
                {"deadline_known", remaining.has_value()}, {"allowed_choices", std::move(choices)},
                {"loot_method", uint32(group->GetLootMethod())},
                {"votes", Json::object{{"need", roll->totalNeed}, {"greed", roll->totalGreed},
                    {"pass", roll->totalPass}, {"eligible", roll->totalPlayersRolling}}}};
            if (char const* reason = LootRollNeedBlockReason(item))
                row["need_disallowed_reason"] = reason;
            if (item)
            {
                Json::object facts = ItemFacts(player, item);
                facts["random_property_id"] = frame.property;
                facts["random_suffix_id"] = frame.suffix;
                facts["random_stats_included"] = frame.property == 0;
                if (frame.property > 0)
                {
                    if (ItemRandomPropertiesEntry const* property
                        = sItemRandomPropertiesStore.LookupEntry(frame.property))
                        facts["random_property_name"] = property->Name[0] ? property->Name[0] : "";
                }
                else if (frame.property < 0)
                    if (ItemRandomSuffixEntry const* suffix
                        = sItemRandomSuffixStore.LookupEntry(uint32(-int64(frame.property))))
                        facts["random_property_name"] = suffix->Name[0] ? suffix->Name[0] : "";
                row["item"] = std::move(facts);
            }
            result.emplace_back(std::move(row));
        }
        return result;
    }

    Json::object CaptureLootRollPacket(WorldSession* session, WorldPacket const& packet)
    {
        Player* player = session->GetPlayer();
        Group* group = player ? player->GetGroup() : nullptr;
        if (!group)
            return {};
        try
        {
            WorldPacket copy(packet);
            ObjectGuid item;
            uint32 slot, entry, suffix;
            int32 property;
            if (packet.GetOpcode() == SMSG_LOOT_START_ROLL)
            {
                if (copy.size() < 37)
                    return {};
                uint32 map, count, countdown;
                uint8 mask;
                copy >> item >> map >> slot >> entry >> suffix >> property >> count >> countdown >> mask;
                std::lock_guard<std::mutex> lock(_eventMutex);
                auto& frames = _lootRollFrames[session];
                auto found = frames.find(item);
                if (found == frames.end())
                {
                    if (frames.size() >= 64)
                        return {};
                    LootRollFrame frame;
                    for (uint8 index = 0; index < 4; ++index)
                        frame.id += SpeechHex(urand(0, 0xFFFFFFFF), 8);
                    frame.group = group->GetGUID();
                    frame.item = item;
                    frame.slot = slot;
                    frame.map = map;
                    frame.entry = entry;
                    frame.count = count;
                    frame.property = property;
                    frame.suffix = suffix;
                    frame.received = std::chrono::steady_clock::now();
                    found = frames.emplace(item, std::move(frame)).first;
                }
                auto& frame = found->second;
                if (frame.group != group->GetGUID() || frame.slot != slot || frame.entry != entry
                    || frame.property != property || frame.suffix != suffix || frame.count != count || frame.resolved)
                    return {};
                auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(countdown);
                frame.deadline = frame.clockKnown ? std::min(frame.deadline, deadline) : deadline;
                frame.clockKnown = true;
                frame.advertised = true;
                frame.mask = mask;
                return {{"type", "loot_roll_started"}, {"roll_id", frame.id}, {"item_id", entry},
                    {"count", count}, {"remaining_ms", countdown}, {"item_guid", std::to_string(item.GetRawValue())}};
            }
            if (packet.GetOpcode() == SMSG_LOOT_ROLL)
            {
                if (copy.size() < 35)
                    return {};
                ObjectGuid voter;
                uint8 number, choice, automatic;
                copy >> item >> slot >> voter >> entry >> suffix >> property >> number >> choice >> automatic;
                LootRollChoice vote = LootRollAcknowledgement(number, choice);
                if (vote == LootRollChoice::Invalid)
                    return {}; // A generated dice number is not a player's vote acknowledgement.
                Json::object event{{"type", "loot_roll_vote"}, {"item_id", entry},
                    {"item_slot", slot}, {"voter_guid", std::to_string(voter.GetRawValue())},
                    {"choice", vote == LootRollChoice::Need ? "need"
                        : vote == LootRollChoice::Greed ? "greed" : "pass"},
                    {"automatic", automatic != 0}, {"roll_id", nullptr}};
                if (item)
                {
                    std::lock_guard<std::mutex> lock(_eventMutex);
                    auto frames = _lootRollFrames.find(session);
                    if (frames != _lootRollFrames.end())
                        if (auto found = frames->second.find(item); found != frames->second.end()
                            && found->second.group == group->GetGUID() && found->second.slot == slot
                            && found->second.entry == entry && found->second.property == property
                            && found->second.suffix == suffix)
                            event["roll_id"] = found->second.id;
                }
                if (CurrentLootRollVote && CurrentLootRollVote->owner == player->GetGUID()
                    && voter == player->GetGUID() && CurrentLootRollVote->slot == slot
                    && CurrentLootRollVote->entry == entry && CurrentLootRollVote->property == property
                    && CurrentLootRollVote->suffix == suffix
                    && (!item || item == CurrentLootRollVote->item))
                {
                    CurrentLootRollVote->acknowledged = vote;
                    event["roll_id"] = CurrentLootRollVote->id;
                }
                return event;
            }
            bool won = packet.GetOpcode() == SMSG_LOOT_ROLL_WON;
            if (copy.size() < (won ? 34u : 24u))
                return {};
            uint32 firstAffix, secondAffix;
            copy >> item >> slot >> entry >> firstAffix >> secondAffix;
            LootRollAffixes affixes = DecodeLootRollResultAffixes(won, firstAffix, secondAffix);
            property = affixes.property;
            suffix = affixes.suffix;
            ObjectGuid winner;
            uint8 number = 0, choice = 0;
            if (won)
                copy >> winner >> number >> choice;
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _lootRollFrames[session].find(item);
            if (found == _lootRollFrames[session].end())
                return {};
            LootRollFrame& frame = found->second;
            if (frame.group != group->GetGUID() || frame.slot != slot || frame.entry != entry
                || frame.property != property || frame.suffix != suffix)
                return {};
            frame.resolved = true;
            if (CurrentLootRollVote && CurrentLootRollVote->owner == player->GetGUID()
                && CurrentLootRollVote->id == frame.id)
                CurrentLootRollVote->resolved = true;
            Json::object result{{"roll_id", frame.id}, {"item_guid", std::to_string(item.GetRawValue())},
                {"item_id", entry}, {"item_slot", slot}, {"count", frame.count}, {"roll_resolved", true},
                {"outcome", won ? "winner_selected" : "all_passed"},
                {"winner_guid", won ? Json::value(std::to_string(winner.GetRawValue())) : Json::value(nullptr)},
                {"won_by_self", won && winner == player->GetGUID()}, {"item_received", nullptr},
                {"timestamp", Timestamp()}};
            if (won)
            {
                result["winning_roll"] = number;
                result["winning_choice"] = choice == ROLL_NEED ? "need" : choice == ROLL_GREED ? "greed"
                    : choice == ROLL_DISENCHANT ? "disenchant" : "unknown";
            }
            _lootRollResults[session] = result;
            result["type"] = "loot_roll_resolved";
            return result;
        }
        catch (std::exception const&)
        {
            return {}; // A malformed diagnostic cannot alter ordinary loot resolution.
        }
    }

    void Packet(WorldSession* session, WorldPacket const& packet)
    {
        AnnounceSpeechPacket(session, packet);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return;
        }
        if (packet.GetOpcode() == SMSG_CHAR_CREATE && packet.size())
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _creationResults[session] = packet[0];
            return;
        }
        Player* player = session->GetPlayer();
        if (!player || !session->IsHeadless())
            return;
        CaptureInnBindPacket(session, packet);
        CaptureResurrectionOffer(session, packet);
        CaptureBankFrame(session, packet);
        CaptureMailPacket(session, packet);
        if (CurrentTaxiPacket && CurrentTaxiPacket->session == session)
        {
            if (packet.GetOpcode() == SMSG_NEW_TAXI_PATH)
                CurrentTaxiPacket->learned = true;
            else if (packet.GetOpcode() == SMSG_SHOWTAXINODES && packet.size() >= 16)
            {
                WorldPacket copy(packet);
                uint32 show;
                copy >> show >> CurrentTaxiPacket->menuSource >> CurrentTaxiPacket->menuNode;
                if (show != 1)
                    CurrentTaxiPacket->menuNode = 0;
            }
            else if (packet.GetOpcode() == SMSG_ACTIVATETAXIREPLY && packet.size() >= 4)
            {
                WorldPacket copy(packet);
                uint32 reply;
                copy >> reply;
                CurrentTaxiPacket->reply = reply;
            }
        }
        CaptureItemUsePacket(session, packet);
        CaptureCookingPacket(session, packet);
        CaptureFeastPacket(session, packet);
        if (CurrentGuardAction && CurrentGuardAction->owner == player->GetGUID())
        {
            // Preserve a normal spell or scripted player gesture instead of
            // overwriting it with the bridge's brief interaction feedback.
            if (packet.GetOpcode() == SMSG_SPELL_START || packet.GetOpcode() == SMSG_SPELL_GO)
                CurrentGuardAction->interactionVisualObserved = true;
            else if (packet.GetOpcode() == SMSG_EMOTE && packet.size() >= 12)
            {
                WorldPacket copy(packet);
                uint32 emote;
                ObjectGuid actor;
                copy >> emote >> actor;
                if (actor == player->GetGUID())
                    CurrentGuardAction->interactionVisualObserved = true;
            }
        }
        Json::object event;
        switch (packet.GetOpcode())
        {
            case SMSG_LOOT_START_ROLL:
            case SMSG_LOOT_ROLL:
            case SMSG_LOOT_ROLL_WON:
            case SMSG_LOOT_ALL_PASSED:
                event = CaptureLootRollPacket(session, packet);
                break;
            case SMSG_TRADE_STATUS:
                CaptureTradeStatus(session, packet);
                return;
            case SMSG_TRADE_STATUS_EXTENDED:
                // Read current TradeData at the next world-thread safe point.
                return;
            case SMSG_TEXT_EMOTE:
                event = TextEmoteEvent(session, packet);
                break;
            case SMSG_MESSAGECHAT:
            case SMSG_GM_MESSAGECHAT:
                event = ChatEvent(packet);
                CaptureAutoRunCommand(session, event);
                CaptureQuestAbandonCommand(session, event);
                CaptureBagReportCommand(session, event);
                CaptureFollowFormationCommand(session, event);
                CaptureProtectionClear(session, event);
                break;
            case MSG_RAID_TARGET_UPDATE:
                CaptureMarkerChange(session, packet);
                return;
            case SMSG_GROUP_INVITE:
                event = CapturePartyInvite(session, packet);
                break;
            case SMSG_GOSSIP_MESSAGE:
                CaptureSpiritHealerFrame(session, packet, true);
                CaptureQuestFrame(session, packet);
                event["type"] = "gossip";
                break;
            case SMSG_SPIRIT_HEALER_CONFIRM:
                CaptureSpiritHealerFrame(session, packet, false);
                event["type"] = "spirit_healer_confirmation";
                break;
            case SMSG_GOSSIP_COMPLETE:
                ClearSpiritHealerFrames(session);
                ClearQuestFrames(session);
                return;
            case SMSG_QUESTGIVER_QUEST_LIST:
                ClearSpiritHealerFrames(session);
                CaptureQuestFrame(session, packet);
                event["type"] = "quest_menu";
                break;
            case SMSG_LIST_INVENTORY:
                ClearSpiritHealerFrames(session);
                CaptureCommerceMenu(session, packet, false);
                return;
            case SMSG_TRAINER_LIST:
                ClearSpiritHealerFrames(session);
                CaptureCommerceMenu(session, packet, true);
                return;
            case SMSG_QUESTGIVER_QUEST_DETAILS:
                ClearSpiritHealerFrames(session);
                CaptureQuestFrame(session, packet);
                event = CaptureSharedQuest(session, packet, false);
                break;
            case SMSG_QUEST_CONFIRM_ACCEPT:
                ClearSpiritHealerFrames(session);
                ClearQuestFrames(session);
                event = CaptureSharedQuest(session, packet, true);
                break;
            case SMSG_QUESTGIVER_OFFER_REWARD:
                ClearSpiritHealerFrames(session);
                CaptureQuestFrame(session, packet);
                event["type"] = "quest_reward";
                break;
            case SMSG_QUESTGIVER_REQUEST_ITEMS:
                ClearSpiritHealerFrames(session);
                CaptureQuestFrame(session, packet);
                event["type"] = "quest_request_items";
                break;
            case SMSG_QUESTGIVER_QUEST_COMPLETE:
                if (packet.size() >= 4)
                {
                    WorldPacket copy(packet);
                    uint32 quest;
                    copy >> quest;
                    {
                        std::lock_guard<std::mutex> lock(_eventMutex);
                        _rewardReceipts[session] = quest;
                        _questMenus.erase(session);
                        _questDialogs.erase(session);
                    }
                    event["type"] = "quest_rewarded";
                    event["quest_id"] = quest;
                }
                break;
            case SMSG_LOOT_RESPONSE:
                CaptureLoot(session, packet);
                event["type"] = "loot_window";
                break;
            case SMSG_INVENTORY_CHANGE_FAILURE:
                event["type"] = "inventory_error";
                break;
            case SMSG_CAST_FAILED:
                event["type"] = "cast_failed";
                break;
            case SMSG_SPELL_GO:
                event["type"] = "spell_go";
                break;
            case SMSG_LEVELUP_INFO:
                event["type"] = "level_up";
                break;
            default:
                return;
        }
        if (event.empty())
            return;
        event["opcode"] = uint32(packet.GetOpcode());
        RecordEvent(session, std::move(event));
    }

    void RecordEvent(WorldSession* session, Json::object event)
    {
        Player* player = session->GetPlayer();
        if (!player || !session->IsHeadless())
            return;
        Json::value recipient = nullptr;
        if (auto value = event.if_contains("journal_recipient_guid"))
        {
            recipient = *value;
            event.erase("journal_recipient_guid");
        }
        event["timestamp"] = Timestamp();
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (!_ownedSessions.contains(session))
            return;
        event["id"] = ++_eventSequence;
        std::string type = Text(event, "type");
        if (type == "chat" || type == "text_emote")
        {
            bool addon = false;
            if (auto language = event.if_contains("language"); language && language->is_int64())
                addon = language->as_int64() == -1 || language->as_int64() == 4294967295LL;
            bool decodeError = false;
            if (auto value = event.if_contains("decode_error"); value && value->is_bool())
                decodeError = value->as_bool();
            auto& journal = _journals[player->GetName()];
            journal.observer = player->GetGUID();
            if (addon)
                ++journal.excludedAddon;
            if (decodeError)
                ++journal.excludedDecodeError;
            if (!addon && !decodeError)
            {
                Json::object payload = event;
                payload.erase("type");
                payload.erase("timestamp");
                payload.erase("id");
                ObjectGuid sender(GuidNumber(event, type == "chat" ? "sender_guid" : "actor_guid"));
                std::string observer = std::to_string(player->GetGUID().GetRawValue());
                payload["direction"] = sender == player->GetGUID() ? "outgoing" : "incoming";
                payload["actor_is_player"] = sender.IsPlayer();
                if (type == "chat")
                {
                    payload["speaker"] = Text(event, "sender");
                    payload["recipient_guid"] = recipient;
                    payload["directed_at_self"] = recipient.is_string()
                        ? Json::value(Text(payload, "recipient_guid") == observer)
                        : Json::value(nullptr);
                }
                else
                {
                    auto target = event.if_contains("target_guid");
                    payload["directed_at_self"] = target && target->is_string()
                        && Text(event, "target_guid_source") == "normal_text_emote_hook"
                        ? Json::value(Text(event, "target_guid") == observer)
                        : Json::value(nullptr);
                }
                JournalAppendLocked(player, type, std::move(payload), sender);
            }
        }
        else if (type == "loot_roll_started" || type == "loot_roll_vote" || type == "loot_roll_resolved"
            || type == "quest_changed" || type == "resurrection_offer_changed"
            || type == "trade_request" || type == "trade_open" || type == "trade_offer_changed"
            || type == "trade_partner_accepted" || type == "trade_acceptance_reset" || type == "trade_complete"
            || type == "trade_cancelled" || type == "trade_error" || type == "trade_closed")
        {
            Json::object payload = event;
            payload.erase("type");
            payload.erase("timestamp");
            payload.erase("id");
            JournalAppendLocked(player, type, std::move(payload));
        }
        auto& queue = _events[player->GetGUID()];
        queue.push_back(std::move(event));
        if (queue.size() > 128)
            queue.pop_front();
    }

    bool CanReceive(WorldSession* session, WorldPacket const& packet)
    {
        if (!session || packet.GetOpcode() != CMSG_PLAYER_LOGIN || packet.size() < 8)
            return true;
        WorldPacket copy(packet);
        ObjectGuid guid;
        copy >> guid;
        bool owned = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            for (auto const& [owner, character] : _ownedCharacters)
                if (owner != session && character == guid)
                {
                    owned = true;
                    break;
                }
        }
        if (!owned)
            return true;
        session->KickPlayer("Character controlled by Presence; detach before logging in");
        return false;
    }

    Player* OwnedPlayer(Unit const* source)
    {
        Player* player = source ? source->GetAffectingPlayer() : nullptr;
        if (!player || player->GetName() != _protectedCharacter || !player->GetSession()
            || !player->GetSession()->IsHeadless())
            return nullptr;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto owned = _ownedCharacters.find(player->GetSession());
        return owned != _ownedCharacters.end() && owned->second == player->GetGUID() ? player : nullptr;
    }

    ProtectionBinding BindingFor(Player const* owner)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = owner ? _protections.find(owner->GetGUID()) : _protections.end();
        return found != _protections.end() ? found->second : ProtectionBinding{};
    }

    ObjectGuid ProtectedGuid(Player const* owner)
    {
        if (!owner || owner->GetName() != _protectedCharacter)
            return ObjectGuid::Empty;
        ProtectionBinding binding = BindingFor(owner);
        if (binding.policy.target)
            return ObjectGuid(binding.policy.target);
        if (binding.policy.protector)
            return ObjectGuid::Empty;
        // Protect immediately during the first map tick; Update durably binds it at the safe point.
        Group const* group = owner ? owner->GetGroup() : nullptr;
        ObjectGuid moon = group ? group->GetTargetIcon(4) : ObjectGuid::Empty;
        return TrustedProtector(owner) && moon.IsCreature() && moon.GetRawValue() != binding.policy.ignoredMoon
            ? moon : ObjectGuid::Empty;
    }

    bool ProtectionUncertain(Player const* owner)
    {
        if (!owner || owner->GetName() != _protectedCharacter)
            return false;
        ProtectionBinding binding = BindingFor(owner);
        return _protectionPersistenceError || (binding.policy.target && binding.recoveredDynamic);
    }

    Unit* ProtectedUnit(Player* owner)
    {
        ProtectionBinding binding = BindingFor(owner);
        if (binding.policy.target && binding.spawn)
        {
            if (owner->GetMapId() != binding.map || owner->GetInstanceId() != binding.instance)
                return nullptr;
            auto matches = owner->GetMap()->GetCreatureBySpawnIdStore().equal_range(binding.spawn);
            for (auto found = matches.first; found != matches.second; ++found)
                if (Creature* creature = found->second; creature && creature->GetEntry() == binding.entry)
                    return creature;
            return nullptr;
        }
        if (binding.recoveredDynamic)
            return nullptr;
        ObjectGuid guid = ProtectedGuid(owner);
        Unit* target = guid ? ObjectAccessor::GetUnit(*owner, guid) : nullptr;
        if (binding.entry && target && (target->GetMapId() != binding.map
            || target->GetInstanceId() != binding.instance || target->GetEntry() != binding.entry))
            return nullptr;
        return target;
    }

    bool BlocksDamage(Unit const* source, Unit const* target)
    {
        Player* owner = OwnedPlayer(source);
        if (!owner || !target)
            return false;
        ProtectionBinding binding = BindingFor(owner);
        if (ProtectionUncertain(owner))
            return true;
        if (binding.policy.target && binding.spawn)
            return target->IsCreature() && target->GetMapId() == binding.map
                && target->GetInstanceId() == binding.instance && target->GetEntry() == binding.entry
                && target->ToCreature()->GetSpawnId() == binding.spawn;
        return ProtectedGuid(owner) == target->GetGUID();
    }

    void CaptureTameAttempt(Spell* spell)
    {
        if (!spell || !spell->GetSpellInfo()->HasEffect(SPELL_EFFECT_TAMECREATURE))
            return;
        Player* tamer = spell->GetCaster()->ToPlayer();
        Group* group = tamer ? tamer->GetGroup() : nullptr;
        ObjectGuid target = spell->m_targets.GetUnitTargetGUID();
        if (!group || !target)
            return;
        bool watched = false;
        for (auto const& member : group->GetMemberSlots())
            if (Player* observer = ObjectAccessor::FindPlayer(member.guid); observer && OwnedPlayer(observer)
                && observer->IsWithinDistInMap(tamer, 90) && observer->CanSeeOrDetect(tamer))
            {
                watched = true;
                break;
            }
        if (!watched)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (_tameAttempts.size() >= MAXRAIDSIZE * 2 && !_tameAttempts.contains(tamer->GetGUID()))
            _tameAttempts.erase(_tameAttempts.begin());
        auto now = std::chrono::steady_clock::now();
        auto old = _tameAttempts.find(tamer->GetGUID());
        uint32 attempts = old != _tameAttempts.end() && old->second.group == group->GetGUID()
            && old->second.target == target && now - old->second.observed < std::chrono::seconds(60)
            ? std::min(old->second.attempts + 1, uint32(1000)) : 1;
        auto phases = old != _tameAttempts.end() && attempts > 1 ? old->second.phases
            : std::deque<std::pair<std::string, std::chrono::steady_clock::time_point>>{};
        phases.emplace_back("attempt", now);
        if (phases.size() > 8)
            phases.pop_front();
        _tameAttempts[tamer->GetGUID()] = {group->GetGUID(), tamer->GetGUID(), target,
            spell->GetSpellInfo()->Id, now, attempts, "attempt", std::move(phases), spell->m_cast_count};
    }

    void NoteTamePhase(Spell* spell, std::string const& phase)
    {
        if (!spell || !spell->GetSpellInfo()->HasEffect(SPELL_EFFECT_TAMECREATURE))
            return;
        auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _tameAttempts.find(spell->GetCaster()->GetGUID());
        if (found == _tameAttempts.end() || found->second.target != spell->m_targets.GetUnitTargetGUID()
            || found->second.spell != spell->GetSpellInfo()->Id || found->second.castCount != spell->m_cast_count
            || found->second.phase == phase)
            return;
        found->second.phase = phase;
        found->second.observed = now;
        found->second.phases.emplace_back(phase, now);
        if (found->second.phases.size() > 8)
            found->second.phases.pop_front();
    }

    bool AreaBenefitsWithheld(Player* owner)
    {
        if (!owner)
            return false;
        if (ProtectedGuid(owner) || ProtectionUncertain(owner))
            return true;
        TameAttempt attempt;
        bool active = false;
        return TameFor(owner, attempt, active);
    }

    bool BlocksBeneficial(Unit const* source, Unit const* target, SpellInfo const* info = nullptr)
    {
        Player* owner = OwnedPlayer(source);
        // A self-targeted persistent area aura can later assist the protected
        // human without passing through the original spell's target filter.
        if (owner && PositiveAreaAura(info) && AreaBenefitsWithheld(owner))
            return true;
        Player const* human = target ? target->ToPlayer() : nullptr;
        Group const* group = owner ? owner->GetGroup() : nullptr;
        ProtectionBinding binding = BindingFor(owner);
        if (owner && human && human != owner && (ProtectionUncertain(owner)
            || (binding.policy.target && binding.policy.protector == human->GetGUID().GetRawValue())))
            return true;
        if (!owner || !human || human == owner || !group || human->GetGroup() != group || OwnedPlayer(human))
            return false;
        if (ProtectedGuid(owner))
            return true;
        TameAttempt attempt;
        bool active = false;
        return TameFor(owner, attempt, active) && attempt.tamer == human->GetGUID();
    }

    bool BlocksSpell(Spell* spell, Unit const* target)
    {
        if (!spell)
            return false;
        SpellInfo const* info = spell->GetSpellInfo();
        Unit* actual = spell->GetCaster()->ToUnit();
        Unit* original = spell->GetOriginalCaster();
        if (PositiveAreaAura(info)
            && (BlocksBeneficial(actual, target, info) || BlocksBeneficial(original, target, info)))
            return true;
        if (!target)
            return false;
        bool reflection = info->HasAura(SPELL_AURA_REFLECT_SPELLS)
            || info->HasAura(SPELL_AURA_REFLECT_SPELLS_SCHOOL);
        Player* receiver = OwnedPlayer(target);
        // This is the protected character declining reflection on itself, not ownership of the buff caster.
        if (reflection && receiver && (ProtectedGuid(receiver) || ProtectionUncertain(receiver)))
            return true;
        if (BlocksDamage(actual, target) || BlocksDamage(original, target))
            return true;
        Player* owner = OwnedPlayer(actual);
        if (!owner)
            owner = OwnedPlayer(original);
        if (owner && ProtectedGuid(owner) && reflection)
            return true;
        return (info->IsPositive() || info->HasEffect(SPELL_EFFECT_HEAL)
            || info->HasEffect(SPELL_EFFECT_HEAL_PCT) || info->HasEffect(SPELL_EFFECT_HEAL_MAX_HEALTH))
            && (BlocksBeneficial(actual, target, info) || BlocksBeneficial(original, target, info));
    }

    void GuardIntervention(Unit const* source, Unit const* target, char const* hook, char const* reason,
        uint32 spell = 0, uint8 castCount = 0, Player* owner = nullptr)
    {
        try
        {
            if (!owner)
                owner = OwnedPlayer(source);
            if (!owner)
                return;
            ProtectionBinding binding = BindingFor(owner);
            ObjectGuid protectedTarget = ProtectedGuid(owner);
            uint64 protector = binding.policy.protector;
            if (!protector)
                protector = TrustedProtector(owner).GetRawValue();
            GuardActionContext* context = CurrentGuardAction;
            bool synchronous = context && context->owner == owner->GetGUID();
            Json::object event{{"type", "moon_guard_intervention"}, {"timestamp", Timestamp()},
                {"attribution", synchronous ? "synchronous_action" : "unattributed_execution"},
                {"owner_guid", std::to_string(owner->GetGUID().GetRawValue())},
                {"source_guid", std::to_string(source ? source->GetGUID().GetRawValue() : 0)},
                {"target_guid", std::to_string(target ? target->GetGUID().GetRawValue() : 0)},
                {"protected_target_guid", std::to_string(protectedTarget.GetRawValue())},
                {"protected_by_guid", std::to_string(protector)}, {"hook", hook},
                {"reason", ProtectionUncertain(owner) ? "protected_state_unavailable" : reason},
                {"spell_id", spell}, {"cast_count", castCount}};
            if (synchronous)
            {
                event["request_id"] = context->request;
                event["observed_sequence"] = context->observedSequence;
                event["action_type"] = context->action;
            }
            std::string key = std::string(hook) + ":" + Text(event, "source_guid") + ":" + Text(event, "target_guid")
                + ":" + Text(event, "protected_target_guid") + ":" + std::to_string(spell);
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(owner->GetSession()))
                return;
            auto& telemetry = _guardTelemetry[owner->GetGUID()];
            if (!telemetry.window.Record(key, std::chrono::steady_clock::now(), synchronous))
                return;
            event["id"] = ++_guardEventSequence;
            event["guard_event_id"] = _guardEventSequence;
            if (synchronous)
            {
                if (context->interventions.size() < 16)
                    context->interventions.push_back(event);
                else
                    ++context->dropped;
            }
            telemetry.events.push_back(std::move(event));
            if (telemetry.events.size() > 64)
                telemetry.events.pop_front();
        }
        catch (std::exception const&)
        {
            // Diagnostics must never change the guard decision or interrupt its enforcement.
        }
    }

    void GuardSpellIntervention(Spell* spell, Unit const* target, char const* hook)
    {
        try
        {
            if (!spell)
                return;
            Unit* actual = spell->GetCaster()->ToUnit();
            Unit* original = spell->GetOriginalCaster();
            Player* owner = OwnedPlayer(actual);
            if (!owner)
                owner = OwnedPlayer(original);
            if (!owner)
                owner = OwnedPlayer(target);
            SpellInfo const* info = spell->GetSpellInfo();
            bool reflection = info->HasAura(SPELL_AURA_REFLECT_SPELLS)
                || info->HasAura(SPELL_AURA_REFLECT_SPELLS_SCHOOL);
            char const* reason = reflection ? "reflection_declined"
                : (BlocksBeneficial(actual, target, info) || BlocksBeneficial(original, target, info))
                    ? "beneficial_intervention_withheld" : "protected_target_effect";
            GuardIntervention(actual ? actual : original, target, hook, reason, info->Id, spell->m_cast_count, owner);
        }
        catch (std::exception const&)
        {
            // Diagnostics must never change the guard decision or interrupt its enforcement.
        }
    }

private:
    ObjectGuid TrustedProtector(Player const* player) const
    {
        Group const* group = player ? player->GetGroup() : nullptr;
        return group && CommandEqual(group->GetLeaderName(), "Aurenne")
            ? group->GetLeaderGUID() : ObjectGuid::Empty;
    }

    void LoadProtection()
    {
        try
        {
            if (!std::filesystem::exists(_protectionFile))
                return;
            if (std::filesystem::file_size(_protectionFile) > 2 * 1024 * 1024)
                throw std::runtime_error("Protection journal exceeds its bounded size");
            std::ifstream input(_protectionFile, std::ios::binary);
            if (!input)
                throw std::runtime_error("Cannot open protection journal");
            std::string line;
            while (std::getline(input, line))
            {
                if (line.empty() || line.size() > 4096)
                    throw std::runtime_error("Invalid protection journal record size");
                auto value = Json::parse(line);
                if (!value.is_object())
                    throw std::runtime_error("Invalid protection journal record");
                auto const& row = value.as_object();
                ProtectionBinding binding;
                if (Unsigned(row, "v") != 1)
                    throw std::runtime_error("Unsupported protection journal version");
                binding.actor = ObjectGuid(GuidNumber(row, "actor_guid"));
                binding.policy.protector = GuidNumber(row, "protected_by_guid");
                binding.policy.target = GuidNumber(row, "protected_target_guid");
                binding.policy.ignoredMoon = GuidNumber(row, "ignored_moon_guid");
                binding.protectorName = Text(row, "protected_by");
                binding.targetName = Text(row, "protected_target_name");
                binding.map = Unsigned(row, "map_id");
                binding.instance = Unsigned(row, "instance_id");
                binding.entry = Unsigned(row, "entry");
                binding.spawn = Unsigned(row, "spawn_id");
                binding.recoveredDynamic = binding.policy.target && !binding.spawn;
                if (!binding.actor.IsPlayer() || (binding.policy.target && (!binding.policy.protector
                    || !ObjectGuid(binding.policy.target).IsCreature()))
                    || (_protections.size() >= 64 && !_protections.contains(binding.actor)))
                    throw std::runtime_error("Invalid or excessive protection bindings");
                _protections[binding.actor] = std::move(binding);
            }
            if (!input.eof())
                throw std::runtime_error("Failed reading protection journal");
        }
        catch (std::exception const& exception)
        {
            _protectionPersistenceError = true;
            LOG_ERROR("module.presence", "Protection persistence unavailable: {}", exception.what());
        }
    }

    bool StoreProtection(ProtectionBinding const& binding)
    {
        if (_protectionPersistenceError)
            return false;
        Json::object row{{"v", 1}, {"actor_guid", std::to_string(binding.actor.GetRawValue())},
            {"protected_by_guid", std::to_string(binding.policy.protector)},
            {"protected_by", binding.protectorName}, {"protected_target_guid", std::to_string(binding.policy.target)},
            {"protected_target_name", binding.targetName},
            {"ignored_moon_guid", std::to_string(binding.policy.ignoredMoon)},
            {"map_id", binding.map}, {"instance_id", binding.instance}, {"entry", binding.entry},
            {"spawn_id", binding.spawn}};
        try
        {
            std::string line = Json::serialize(row) + "\n";
            if (std::filesystem::exists(_protectionFile)
                && std::filesystem::file_size(_protectionFile) + line.size() > 2 * 1024 * 1024)
                throw std::runtime_error("Protection journal is full");
            std::ofstream output(_protectionFile, std::ios::binary | std::ios::app);
            output << line;
            output.flush();
            if (!output)
                throw std::runtime_error("Cannot persist protection transition");
            std::lock_guard<std::mutex> lock(_eventMutex);
            _protections[binding.actor] = binding;
            return true;
        }
        catch (std::exception const& exception)
        {
            _protectionPersistenceError = true;
            LOG_ERROR("module.presence", "Protection persistence failed closed: {}", exception.what());
            return false;
        }
    }

    void DescribeProtectedTarget(Player* player, ProtectionBinding& binding)
    {
        if (!binding.policy.target)
            return;
        Unit* target = ObjectAccessor::GetUnit(*player, ObjectGuid(binding.policy.target));
        if (!target || !target->IsCreature())
            return;
        binding.targetName = target->GetName();
        binding.map = target->GetMapId();
        binding.instance = target->GetInstanceId();
        binding.entry = target->GetEntry();
        binding.spawn = target->ToCreature()->GetSpawnId();
        binding.recoveredDynamic = false;
    }

    void CaptureMarkerChange(WorldSession* session, WorldPacket const& source)
    {
        try
        {
            WorldPacket packet(source);
            uint8 list;
            packet >> list;
            if (list != 0)
                return;
            ObjectGuid setter;
            ObjectGuid target;
            uint8 icon;
            packet >> setter >> icon >> target;
            Player* player = session->GetPlayer();
            Group* group = player ? player->GetGroup() : nullptr;
            if (!setter || !group || icon >= TARGETICONCOUNT || group->GetTargetIcon(icon) != target)
                return;
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto& pending = _markerChanges[session];
            if (pending.size() < 16)
                pending.push_back({setter, group->GetGUID(), icon, target, group->GetTargetIcon(4), false});
        }
        catch (std::exception const&)
        {
            // Malformed packets cannot authorize a release.
        }
    }

    void CaptureProtectionClear(WorldSession* session, Json::object& event)
    {
        if (Text(event, "type") != "chat" || event.if_contains("decode_error"))
            return;
        uint32 chat = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
        if (chat != CHAT_MSG_PARTY && chat != CHAT_MSG_PARTY_LEADER)
            return;
        Player* player = session->GetPlayer();
        std::string text = Text(event, "text");
        std::string_view words(text);
        if (!CommandEqual(CommandWord(words), player->GetName()) || !CommandEqual(CommandWord(words), "clear")
            || !CommandEqual(CommandWord(words), "protection") || !TrimCommand(words).empty())
            return;
        event["type"] = "protection_clear_command";
        Group* group = player->GetGroup();
        ObjectGuid sender(std::stoull(Text(event, "sender_guid")));
        ProtectionBinding binding = BindingFor(player);
        Player* human = ObjectAccessor::FindPlayer(sender);
        if (!binding.policy.target || sender.GetRawValue() != binding.policy.protector
            || !group || !human || human->GetGroup() != group)
        {
            event["status"] = "denied";
            return;
        }
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto& pending = _markerChanges[session];
        if (pending.size() < 16)
        {
            pending.push_back({sender, group->GetGUID(), 4, ObjectGuid::Empty, ObjectGuid::Empty, true});
            event["status"] = "queued";
        }
    }

    void ProcessProtectionChanges(Actor& actor, Player* player)
    {
        if (!OwnedPlayer(player))
            return;
        std::deque<MarkerChange> changes;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            changes.swap(_markerChanges[actor.session.get()]);
        }
        ProtectionBinding binding = BindingFor(player);
        binding.actor = player->GetGUID();
        Group* group = player->GetGroup();
        for (auto const& change : changes)
        {
            Player* human = ObjectAccessor::FindPlayer(change.setter);
            if (!group || group->GetGUID() != change.group || !human || human->GetGroup() != group
                || (binding.policy.protector ? change.setter.GetRawValue() != binding.policy.protector
                    : human->GetName() != "Aurenne"))
                continue;
            ObjectGuid moon = change.clearCommand ? group->GetTargetIcon(4) : change.moon;
            ProtectionBinding next = binding;
            bool movingMoonToPlayer = change.icon == 4 && change.target && !change.target.IsCreature();
            bool changed = change.clearCommand || movingMoonToPlayer
                ? next.policy.ExplicitClear(change.setter.GetRawValue(), moon.GetRawValue())
                : next.policy.ExplicitMarker(change.setter.GetRawValue(), change.icon,
                    change.target.GetRawValue(), moon.GetRawValue());
            if (!changed)
                continue;
            next.protectorName = human->GetName();
            if (next.policy.target != binding.policy.target)
            {
                next.targetName.clear();
                next.map = next.instance = next.entry = next.spawn = 0;
                next.recoveredDynamic = false;
            }
            DescribeProtectedTarget(player, next);
            if (!StoreProtection(next))
                break;
            binding = next;
            RecordEvent(actor.session.get(), {{"type", "protection_binding"}, {"active", bool(binding.policy.target)},
                {"protected_target_guid", std::to_string(binding.policy.target)}, {"explicit_human_change", true}});
            if (change.clearCommand)
            {
                std::string reply = "Cleared your protected-creature instruction. "
                    "Reapply Moon to protect a creature again.";
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                WorldPacket receipt(CMSG_MESSAGECHAT, reply.size() + 9);
                receipt << uint32(CHAT_MSG_PARTY) << uint32(language) << reply;
                actor.session->HandleMessagechatOpcode(receipt);
            }
        }
        if (!binding.policy.protector && !binding.policy.target && group && group->GetTargetIcon(4).IsCreature())
        {
            ProtectionBinding next = binding;
            if (next.policy.ObserveExistingMoon(TrustedProtector(player).GetRawValue(),
                group->GetTargetIcon(4).GetRawValue()))
            {
                next.protectorName = "Aurenne";
                DescribeProtectedTarget(player, next);
                StoreProtection(next);
            }
        }
        binding = BindingFor(player);
        if (binding.policy.target && binding.spawn && player->GetMapId() == binding.map
            && player->GetInstanceId() == binding.instance)
        {
            auto matches = player->GetMap()->GetCreatureBySpawnIdStore().equal_range(binding.spawn);
            for (auto found = matches.first; found != matches.second; ++found)
                if (Creature* creature = found->second; creature && creature->GetEntry() == binding.entry)
                {
                    if (binding.policy.target != creature->GetGUID().GetRawValue())
                    {
                        binding.policy.target = creature->GetGUID().GetRawValue();
                        StoreProtection(binding);
                    }
                    break;
                }
        }
    }

    Json::object ProtectionState(Player* player)
    {
        ProtectionBinding binding = BindingFor(player);
        ObjectGuid target = ProtectedGuid(player);
        Group* group = player->GetGroup();
        Unit* present = target ? ProtectedUnit(player) : nullptr;
        bool identityMatches = !binding.policy.target || (present && !binding.recoveredDynamic
            && present->GetMapId() == binding.map && present->GetInstanceId() == binding.instance
            && present->GetEntry() == binding.entry && (!binding.spawn
                || (present->IsCreature() && present->ToCreature()->GetSpawnId() == binding.spawn)));
        bool visible = present && identityMatches && player->CanSeeOrDetect(present)
            && player->IsWithinDistInMap(present, 90);
        auto actor = _actors.find(player->GetName());
        std::string name = visible ? present->GetName() : binding.targetName;
        std::string mode = target ? "avoid" : "inactive";
        std::string reason = target ? "party_moon_marker" : "";
        if (actor != _actors.end() && actor->second->protectedTarget == target)
        {
            if (name.empty())
                name = actor->second->protectedName;
            mode = actor->second->protectionMode;
            reason = actor->second->protectionReason;
        }
        TameAttempt attempt;
        bool active = false;
        bool recent = TameFor(player, attempt, active);
        uint64 age = recent ? uint64(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - attempt.observed).count()) : 0;
        Json::array phases;
        for (auto const& [phase, observed] : attempt.phases)
            phases.emplace_back(Json::object{{"phase", phase}, {"age_ms", uint64(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - observed).count())}});
        bool uncertain = ProtectionUncertain(player);
        return {{"active", bool(target)}, {"state", uncertain ? "unavailable" : target ? "active" : "inactive"},
            {"source", "persistent_moon_binding"}, {"marker", "moon"}, {"marker_index", 4},
            {"group_guid", group ? std::to_string(group->GetGUID().GetRawValue()) : "0"},
            {"protected_target_guid", std::to_string(target.GetRawValue())}, {"protected_target_name", name},
            {"protected_by_guid", std::to_string(binding.policy.protector)}, {"protected_by", binding.protectorName},
            {"policy", "evade_only"}, {"binding", "persistent"},
            {"persistence_ok", !_protectionPersistenceError.load()},
            {"persistence_error", _protectionPersistenceError ? "protection_journal_unavailable" : ""},
            {"map_id", binding.map}, {"instance_id", binding.instance},
            {"entry", binding.entry}, {"spawn_id", binding.spawn},
            {"identity_status", binding.recoveredDynamic ? "unresolved_dynamic" : binding.spawn ? "database_spawn"
                : binding.policy.target ? "current_session_guid" : "unbound"},
            {"target_present", visible}, {"mode", uncertain ? "blocked_unavailable" : mode},
            {"reason", uncertain ? "protected_state_unavailable" : reason},
            {"party_beneficial_blocked", bool(target) || uncertain},
            {"reflection_disabled", bool(target) || uncertain},
            {"tame_intent", Json::object{{"active", active}, {"recent", recent},
                {"tamer_guid", recent ? std::to_string(attempt.tamer.GetRawValue()) : "0"},
                {"target_guid", recent ? std::to_string(attempt.target.GetRawValue()) : "0"},
                {"spell_id", attempt.spell}, {"age_ms", age}, {"attempt_count", recent ? attempt.attempts : 0},
                {"recent_events", std::move(phases)}, {"phase", active ? "casting" : recent ? attempt.phase : ""}}}};
    }

    void RestorePetReactions(Actor& actor, Player* player)
    {
        for (Unit* controlled : player->m_Controlled)
            if (controlled && controlled->IsCreature() && OwnedPlayer(controlled) == player)
                if (auto found = actor.petReactions.find(controlled->GetGUID()); found != actor.petReactions.end())
                    controlled->ToCreature()->SetReactState(found->second);
        actor.petReactions.clear();
    }

    void StopProtectedActivity(Unit* unit, ObjectGuid protectedTarget)
    {
        Player* owner = OwnedPlayer(unit);
        if (protectedTarget || (owner && ProtectionUncertain(owner)))
        {
            // Cancel only this character's/controlled unit's reflection, never another player's aura or spell.
            bool reflecting = unit->HasAuraType(SPELL_AURA_REFLECT_SPELLS)
                || unit->HasAuraType(SPELL_AURA_REFLECT_SPELLS_SCHOOL);
            unit->RemoveAurasByType(SPELL_AURA_REFLECT_SPELLS);
            unit->RemoveAurasByType(SPELL_AURA_REFLECT_SPELLS_SCHOOL);
            if (reflecting)
                GuardIntervention(unit, unit, "local_reflection_cancel", "reflection_declined");
        }
        if (owner && AreaBenefitsWithheld(owner))
            unit->RemoveOwnedAuras([this, unit, owner](Aura const* aura)
            {
                Unit* caster = aura->GetCaster();
                bool ownedCaster = aura->GetCasterGUID() == owner->GetGUID()
                    || (caster && OwnedPlayer(caster) == owner);
                if (aura->GetOwner() != unit || !ownedCaster || !PositiveAreaAura(aura->GetSpellInfo()))
                    return false;
                GuardIntervention(caster ? caster : owner, unit, "local_party_aura_cancel",
                    "beneficial_intervention_withheld", aura->GetId());
                return true;
            });
        bool attacking = unit->GetVictim() && BlocksDamage(unit, unit->GetVictim());
        if (attacking)
        {
            Unit* victim = unit->GetVictim();
            unit->AttackStop();
            unit->GetMotionMaster()->Clear();
            unit->StopMoving();
            GuardIntervention(unit, victim, "ongoing_melee_cancel", "protected_damage");
        }
        for (uint32 slot = CURRENT_GENERIC_SPELL; slot < CURRENT_MAX_SPELL; ++slot)
            if (Spell* spell = unit->GetCurrentSpell(slot); spell && spell->getState() != SPELL_STATE_FINISHED)
            {
                Unit* target = spell->m_targets.GetUnitTarget();
                Unit* protectedUnit = protectedTarget && owner ? ProtectedUnit(owner) : nullptr;
                bool area = protectedUnit && unit->IsWithinDistInMap(protectedUnit, 90)
                    && !spell->GetSpellInfo()->IsPositive() && spell->GetSpellInfo()->IsTargetingArea();
                if (area || BlocksSpell(spell, target))
                {
                    GuardSpellIntervention(spell, target, "ongoing_cast_cancel");
                    unit->InterruptNonMeleeSpells(true);
                    break;
                }
            }
    }

    bool EscapePath(Player* player, Unit* protectedUnit, Position const& destination)
    {
        float currentDistance = player->GetDistance(protectedUnit);
        if (protectedUnit->GetDistance(destination) < currentDistance + 5 || player->GetDistance(destination) > 25)
            return false;
        PathGenerator path(player);
        path.SetPathLengthLimit(35);
        if (!path.CalculatePath(destination.GetPositionX(), destination.GetPositionY(),
                destination.GetPositionZ(), false)
            || path.GetPathType() != PATHFIND_NORMAL || path.GetPath().size() < 2)
            return false;
        float minimum = std::max(0.0f, currentDistance - 1.0f);
        bool checkedInitialProgress = false;
        for (size_t index = 1; index < path.GetPath().size(); ++index)
        {
            auto const& start = path.GetPath()[index - 1];
            auto const& end = path.GetPath()[index];
            float x = start.x - protectedUnit->GetPositionX();
            float y = start.y - protectedUnit->GetPositionY();
            float vx = end.x - start.x;
            float vy = end.y - start.y;
            float lengthSquared = vx * vx + vy * vy;
            if (lengthSquared < 0.0001f)
                continue;
            float outwardProgress = x * vx + y * vy;
            if (!checkedInitialProgress)
            {
                if (outwardProgress < 0)
                    return false;
                checkedInitialProgress = true;
            }
            // Navigation vertices can both be safe while the segment between them crosses the attacker.
            float fraction = std::clamp(-outwardProgress / lengthSquared, 0.0f, 1.0f);
            float dx = x + fraction * vx;
            float dy = y + fraction * vy;
            if (dx * dx + dy * dy < minimum * minimum)
                return false;
        }
        if (!checkedInitialProgress)
            return false;
        player->GetMotionMaster()->Clear();
        Movement::MoveSplineInit movement(player);
        movement.MovebyPath(path.GetPath());
        movement.SetWalk(false);
        return movement.Launch() > 0;
    }

    void UpdateProtection(Actor& actor, Player* player)
    {
        if (!OwnedPlayer(player))
            return;
        ProcessProtectionChanges(actor, player);
        ObjectGuid target = ProtectedGuid(player);
        Group* group = player->GetGroup();
        ObjectGuid groupGuid = group ? group->GetGUID() : ObjectGuid::Empty;
        if (actor.protectedTarget != target)
        {
            if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path")
            {
                player->GetMotionMaster()->Clear();
                player->StopMoving();
            }
            actor.protectedTarget = target;
            actor.protectedGroup = groupGuid;
            actor.protectedName.clear();
            actor.protectionMode = target ? "avoid" : "inactive";
            actor.protectionReason = target ? "party_moon_marker" : "";
            actor.nextEscape = {};
            if (!target)
                RestorePetReactions(actor, player);
            RecordEvent(actor.session.get(), {{"type", "protection_changed"}, {"active", bool(target)},
                {"protected_target_guid", std::to_string(target.GetRawValue())}, {"marker", "moon"}});
        }
        StopProtectedActivity(player, target);
        std::set<ObjectGuid> controlledGuids;
        for (Unit* controlled : player->m_Controlled)
            if (controlled && OwnedPlayer(controlled) == player)
                controlledGuids.insert(controlled->GetGUID());
        std::erase_if(actor.petReactions, [&controlledGuids](auto const& entry)
        {
            return !controlledGuids.contains(entry.first);
        });
        for (Unit* controlled : player->m_Controlled)
            if (controlled && OwnedPlayer(controlled) == player)
            {
                if (target && controlled->IsCreature())
                {
                    actor.petReactions.try_emplace(controlled->GetGUID(), controlled->ToCreature()->GetReactState());
                    controlled->ToCreature()->SetReactState(REACT_PASSIVE);
                }
                StopProtectedActivity(controlled, target);
            }
        if (ProtectionUncertain(player))
        {
            player->AttackStop();
            player->InterruptNonMeleeSpells(true);
            player->GetMotionMaster()->Clear();
            player->StopMoving();
            actor.protectionMode = "blocked_unavailable";
            actor.protectionReason = "protected_state_unavailable";
            return;
        }
        Unit* protectedUnit = target ? ProtectedUnit(player) : nullptr;
        if (!protectedUnit || !protectedUnit->IsAlive() || !player->IsAlive())
        {
            if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path")
            {
                player->GetMotionMaster()->Clear();
                player->StopMoving();
            }
            actor.protectionMode = target ? "avoid" : "inactive";
            actor.protectionReason = target ? "persistent_protected_target" : "";
            return;
        }
        if (player->CanSeeOrDetect(protectedUnit))
            actor.protectedName = protectedUnit->GetName();
        bool attacking = protectedUnit->GetVictim() == player || player->getAttackers().contains(protectedUnit);
        if (!attacking)
        {
            if (actor.protectionMode == "stopped_no_safe_path"
                || (actor.protectionMode == "evading" && !player->isMoving()))
                actor.protectionMode = "avoid";
            return;
        }
        auto now = std::chrono::steady_clock::now();
        if (now < actor.nextEscape)
            return;
        actor.nextEscape = now + std::chrono::seconds(2);
        if (!actor.motionId.empty())
        {
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "protected_target_escape"}});
            actor.motionId.clear();
        }
        if (player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED) || player->IsInFlight())
        {
            actor.protectionMode = "stopped_no_safe_path";
            actor.protectionReason = "cannot_move";
            return;
        }
        if (actor.protectionMode == "evading" && player->isMoving()
            && player->GetDistance(actor.escapeDestination) > 2)
            return;
        bool escaped = false;
        Position destination;
        uint64 protector = BindingFor(player).policy.protector;
        // Prefer a living nearby human if the entire checked path moves away from the protected attacker.
        if (group)
            for (auto const& member : group->GetMemberSlots())
                if (Player* human = ObjectAccessor::FindPlayer(member.guid); human && human != player
                    && human->GetGUID().GetRawValue() == protector
                    && !OwnedPlayer(human) && human->IsAlive() && player->IsWithinDistInMap(human, 25))
                {
                    destination = human->GetPosition();
                    if (EscapePath(player, protectedUnit, destination))
                    {
                        escaped = true;
                        break;
                    }
                }
        if (!escaped)
        {
            float away = protectedUnit->GetAngle(player);
            for (float offset : {0.0f, 0.6f, -0.6f})
            {
                destination = player->GetFirstCollisionPosition(12.0f, away + offset - player->GetOrientation());
                if (EscapePath(player, protectedUnit, destination))
                {
                    escaped = true;
                    break;
                }
            }
        }
        if (escaped)
        {
            actor.escapeDestination = destination;
            actor.protectionMode = "evading";
            actor.protectionReason = "protected_attacker_normal_path";
        }
        else
        {
            player->GetMotionMaster()->Clear();
            player->StopMoving();
            actor.protectionMode = "stopped_no_safe_path";
            actor.protectionReason = "no_complete_path_away";
        }
    }

    bool TameFor(Player* owner, TameAttempt& result, bool& active)
    {
        Group* group = owner->GetGroup();
        if (!group)
            return false;
        auto now = std::chrono::steady_clock::now();
        for (auto const& member : group->GetMemberSlots())
            if (Player* human = ObjectAccessor::FindPlayer(member.guid); human && human != owner
                && human->GetGroup() == group && human->IsWithinDistInMap(owner, 90)
                && owner->CanSeeOrDetect(human))
                for (uint32 slot = CURRENT_GENERIC_SPELL; slot < CURRENT_MAX_SPELL; ++slot)
                    if (Spell* spell = human->GetCurrentSpell(slot); spell
                        && spell->getState() != SPELL_STATE_FINISHED
                        && spell->GetSpellInfo()->HasEffect(SPELL_EFFECT_TAMECREATURE))
                    {
                        {
                            std::lock_guard<std::mutex> lock(_eventMutex);
                            auto prior = _tameAttempts.find(human->GetGUID());
                            if (prior != _tameAttempts.end()
                                && prior->second.target == spell->m_targets.GetUnitTargetGUID()
                                && prior->second.group == group->GetGUID())
                                result = prior->second;
                        }
                        result.group = group->GetGUID();
                        result.tamer = human->GetGUID();
                        result.target = spell->m_targets.GetUnitTargetGUID();
                        result.spell = spell->GetSpellInfo()->Id;
                        result.observed = now;
                        active = true;
                        return true;
                    }
        std::lock_guard<std::mutex> lock(_eventMutex);
        bool found = false;
        for (auto const& [guid, attempt] : _tameAttempts)
            if (attempt.group == group->GetGUID() && group->IsMember(guid)
                && now - attempt.observed <= std::chrono::seconds(20)
                && (!found || attempt.observed > result.observed))
            {
                result = attempt;
                found = true;
            }
        return found;
    }

    Json::array AllowedNames() const
    {
        Json::array result;
        for (auto const& name : _allowed)
            result.emplace_back(name);
        return result;
    }

    void Remember(std::string const& id, std::string const& encoded, Json::object const& response,
        std::string const& actionType)
    {
        if (_requests.size() >= 512)
        {
            _requests.erase(_requestOrder.front());
            _requestOrder.pop_front();
        }
        _requests.emplace(id, CachedRequest{encoded, response, actionType});
        _requestOrder.push_back(id);
    }

    void Finish(std::string const& id, bool ok, Json::object result)
    {
        auto found = _requests.find(id);
        if (found == _requests.end())
            return;
        found->second.response["ok"] = ok;
        found->second.response["result"] = std::move(result);
        if (!ok)
            found->second.response["error"] = Json::object{
                {"code", "action_failed"}, {"message", "See result for the operation failure"}};
        if (Text(found->second.response, "op") == "action")
            JournalAction(Text(found->second.response, "character"), id,
                found->second.actionType, found->second.response);
    }

    int CreationResult(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _creationResults.find(session);
        return found == _creationResults.end() ? -1 : found->second;
    }

    void RemoveCreationResult(WorldSession* session)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        _creationResults.erase(session);
        _ownedSessions.erase(session);
        if (auto owned = _ownedCharacters.find(session); owned != _ownedCharacters.end())
            _emoteCorrelations.ForgetCharacter(owned->second.GetRawValue());
        _ownedCharacters.erase(session);
        _lootWindows.erase(session);
        _lootRollFrames.erase(session);
        _lootRollReceipts.erase(session);
        _lootRollResults.erase(session);
        _openingLoot.erase(session);
        _itemUses.erase(session);
        _itemUseReceipts.erase(session);
        _feastPending.erase(session);
        _feastReceipts.erase(session);
        _cookingCrafts.erase(session);
        _cookingReceipts.erase(session);
        _cookingBooks.erase(session);
        _cookingBookReceipts.erase(session);
        _rewardReceipts.erase(session);
        _partyInvites.erase(session);
        _tradeFrames.erase(session);
        _questShares.erase(session);
        _questAbandons.erase(session);
        _lastQuestAbandon.erase(session);
        _bagReports.erase(session);
        _lastBagReport.erase(session);
        _followFormationCommands.erase(session);
        _autorunCommands.erase(session);
        _autorunActiveSessions.erase(session);
        _markerChanges.erase(session);
        _bankFrames.erase(session);
        _mailFrames.erase(session);
        _vendorMenus.erase(session);
        _trainerMenus.erase(session);
        _questMenus.erase(session);
        _questDialogs.erase(session);
        _spiritHealerMenus.erase(session);
        _spiritHealerConfirmations.erase(session);
        _spiritRecoveryReceipts.erase(session);
        _resurrectionOffers.erase(session);
        _resurrectionReceipts.erase(session);
    }

    void ClearCosmeticEmote(Actor& actor, Player* player)
    {
        if (!player || !actor.session->IsHeadless() || actor.session->GetPlayer() != player
            || player->GetUInt32Value(UNIT_NPC_EMOTESTATE) != EMOTE_STATE_DANCE)
            return;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(actor.session.get()))
                return;
        }
        // Normal client movement clears this stored loop. Native MotionMaster
        // movement has no client movement packet, so complete that cosmetic step.
        player->ClearEmoteState();
    }

    Json::object TradeOffer(Player* viewer, TradeData* data)
    {
        Json::array items;
        Json::value service = nullptr;
        for (uint8 slot = 0; slot < TRADE_SLOT_COUNT; ++slot)
            if (Item* item = data->GetItem(TradeSlots(slot)))
            {
                Json::object facts = ItemFacts(viewer, item->GetTemplate(), item);
                facts["trade_slot"] = slot;
                facts["owner_guid"] = std::to_string(item->GetOwnerGUID().GetRawValue());
                facts["wrapped"] = item->IsWrapped();
                facts["tradeable_to_recipient"] = item->CanBeTraded(false, true)
                    && !item->IsBindedNotWith(data->GetTrader());
                if (slot == TRADE_SLOT_NONTRADED)
                    service = std::move(facts);
                else
                    items.emplace_back(std::move(facts));
            }
        Item* castItem = data->GetSpellCastItem();
        return {{"items", std::move(items)}, {"money", data->GetMoney()}, {"spell_id", data->GetSpell()},
            {"spell_cast_item_guid", castItem ? std::to_string(castItem->GetGUID().GetRawValue()) : "0"},
            {"nontraded_item", std::move(service)}};
    }

    std::string TradeFingerprint(TradeData* mine, TradeData* theirs)
    {
        Json::array offers;
        for (TradeData* data : {mine, theirs})
        {
            Json::array slots;
            for (uint8 slot = 0; slot < TRADE_SLOT_COUNT; ++slot)
            {
                Json::value value = nullptr;
                if (Item* item = data->GetItem(TradeSlots(slot)))
                {
                    Json::array enchantments;
                    for (uint8 index = 0; index < MAX_ENCHANTMENT_SLOT; ++index)
                        enchantments.emplace_back(item->GetEnchantmentId(EnchantmentSlot(index)));
                    Json::array charges;
                    for (uint8 index = 0; index < MAX_ITEM_PROTO_SPELLS; ++index)
                        charges.emplace_back(item->GetSpellCharges(index));
                    value = Json::object{{"guid", std::to_string(item->GetGUID().GetRawValue())},
                        {"entry", item->GetEntry()}, {"count", item->GetCount()},
                        {"owner", std::to_string(item->GetOwnerGUID().GetRawValue())},
                        {"property", item->GetItemRandomPropertyId()}, {"suffix", item->GetItemSuffixFactor()},
                        {"wrapped", item->IsWrapped()}, {"soulbound", item->IsSoulBound()},
                        {"gift_creator", std::to_string(item->GetGuidValue(ITEM_FIELD_GIFTCREATOR).GetRawValue())},
                        {"creator", std::to_string(item->GetGuidValue(ITEM_FIELD_CREATOR).GetRawValue())},
                        {"charges", std::move(charges)}, {"enchantments", std::move(enchantments)}};
                }
                slots.emplace_back(std::move(value));
            }
            Item* castItem = data->GetSpellCastItem();
            offers.emplace_back(Json::object{{"items", std::move(slots)}, {"money", data->GetMoney()},
                {"spell", data->GetSpell()},
                {"cast_item", castItem ? std::to_string(castItem->GetGUID().GetRawValue()) : "0"}});
        }
        return Json::serialize(offers);
    }

    Json::object TradeInventoryState(Player* player, Player* partner, Json::object const& approved)
    {
        auto inventory = [player, partner, &approved](char const* side)
        {
            Json::array items;
            auto offer = approved.if_contains(side);
            auto rows = offer && offer->is_object() ? offer->as_object().if_contains("items") : nullptr;
            if (rows && rows->is_array())
                for (auto const& row : rows->as_array())
                {
                    if (!row.is_object())
                        continue;
                    auto const& item = row.as_object();
                    ObjectGuid guid(GuidNumber(item, "guid"));
                    uint32 entry = Unsigned(item, "item_id");
                    Item* ownItem = player->GetItemByGuid(guid);
                    Item* partnerItem = partner ? partner->GetItemByGuid(guid) : nullptr;
                    Json::object fact{{"source_guid", Text(item, "guid")}, {"item_id", entry},
                        {"offered_count", Unsigned(item, "count")},
                        {"self_guid_count", ownItem ? ownItem->GetCount() : 0},
                        {"self_entry_count", player->GetItemCount(entry, false)}};
                    fact["partner_guid_count"] = partner
                        ? Json::value(partnerItem ? partnerItem->GetCount() : 0) : Json::value(nullptr);
                    fact["partner_entry_count"] = partner
                        ? Json::value(partner->GetItemCount(entry, false)) : Json::value(nullptr);
                    items.emplace_back(std::move(fact));
                }
            return items;
        };
        return {{"self_money", player->GetMoney()},
            {"partner_money", partner ? Json::value(partner->GetMoney()) : Json::value(nullptr)},
            {"items", inventory("partner_offer")}, {"outgoing_items", inventory("self_offer")},
            {"timestamp", Timestamp()},
            {"count_note", "Stacks may merge and lose their source GUID; entry totals include other copies."}};
    }

    void RefreshTrade(Player* player)
    {
        WorldSession* session = player->GetSession();
        TradeData* mine = player->GetTradeData();
        Player* partner = mine ? mine->GetTrader() : nullptr;
        TradeData* theirs = partner ? partner->GetTradeData() : nullptr;
        bool valid = partner && theirs && theirs->GetTrader() == player;
        std::string fingerprint = valid ? TradeFingerprint(mine, theirs) : "";
        Json::object event;
        bool withdrawConsent = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return;
            auto found = _tradeFrames.find(session);
            if (!valid)
            {
                if (found != _tradeFrames.end() && found->second.active)
                {
                    TradeFrame& frame = found->second;
                    frame.active = false;
                    if (frame.pendingConsent)
                    {
                        frame.receipt["status"] = "ended_unconfirmed";
                        frame.receipt["transfer_completed"] = false;
                        frame.receipt["timestamp"] = Timestamp();
                        frame.pendingConsent = false;
                    }
                    event = {{"type", "trade_closed"}, {"trade_id", std::to_string(frame.id)},
                        {"target_guid", std::to_string(frame.partner.GetRawValue())}};
                }
            }
            else
            {
                TradeFrame& frame = _tradeFrames[session];
                if (!frame.active || frame.partner != partner->GetGUID())
                {
                    Json::object receipt = std::move(frame.receipt);
                    frame = TradeFrame{};
                    frame.id = ++_tradeSequence;
                    frame.partner = partner->GetGUID();
                    frame.active = true;
                    frame.receipt = std::move(receipt);
                }
                if (frame.fingerprint != fingerprint)
                {
                    if (frame.revision == std::numeric_limits<uint32>::max())
                    {
                        frame.id = ++_tradeSequence;
                        frame.revision = 0;
                    }
                    ++frame.revision;
                    frame.fingerprint = std::move(fingerprint);
                    if (frame.pendingConsent)
                    {
                        withdrawConsent = mine->IsAccepted();
                        frame.receipt["status"] = "offer_changed";
                        frame.receipt["transfer_completed"] = false;
                        frame.receipt["timestamp"] = Timestamp();
                        frame.pendingConsent = false;
                    }
                    event = {{"type", "trade_offer_changed"}, {"trade_id", std::to_string(frame.id)},
                        {"revision", frame.revision}, {"target_guid", std::to_string(frame.partner.GetRawValue())}};
                }
                else if (frame.pendingConsent && !mine->IsAccepted())
                {
                    frame.receipt["status"] = "acceptance_withdrawn";
                    frame.receipt["transfer_completed"] = false;
                    frame.receipt["timestamp"] = Timestamp();
                    frame.pendingConsent = false;
                }
            }
        }
        // Item metadata can change without TradeData::SetItem/SetMoney. Revoke
        // previously granted consent through the normal handler in that case.
        if (withdrawConsent && player->GetTradeData() && player->GetTradeData()->IsAccepted())
        {
            WorldPacket packet;
            session->HandleUnacceptTradeOpcode(packet);
        }
        if (!event.empty())
            RecordEvent(session, std::move(event));
    }

    void CaptureTradeStatus(WorldSession* session, WorldPacket const& packet)
    {
        if (packet.size() < 4)
            return;
        WorldPacket copy(packet);
        uint32 status;
        copy >> status;
        ObjectGuid requester;
        uint32 result = 0;
        uint8 targetResult = 0;
        uint32 limited = 0;
        if (status == TRADE_STATUS_BEGIN_TRADE && copy.size() >= 12)
            copy >> requester;
        else if (status == TRADE_STATUS_CLOSE_WINDOW && copy.size() >= 13)
            copy >> result >> targetResult >> limited;
        Player* player = session->GetPlayer();
        Json::object event;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (!_ownedSessions.contains(session))
                return;
            TradeFrame& frame = _tradeFrames[session];
            if (status == TRADE_STATUS_BEGIN_TRADE && requester)
            {
                Json::object receipt = std::move(frame.receipt);
                frame = TradeFrame{};
                frame.id = ++_tradeSequence;
                frame.partner = requester;
                frame.active = true;
                frame.receipt = std::move(receipt);
            }
            bool changed = frame.lastStatus != status || status == TRADE_STATUS_BEGIN_TRADE;
            frame.lastStatus = status;
            ++frame.statusSequence;
            if (status == TRADE_STATUS_OPEN_WINDOW)
                frame.open = true;
            if (status == TRADE_STATUS_CLOSE_WINDOW || status == TRADE_STATUS_TRADE_CANCELED)
                frame.open = false;
            if (status == TRADE_STATUS_CLOSE_WINDOW)
            {
                frame.inventoryResult = result;
                frame.targetResult = targetResult != 0;
                frame.limitedItem = limited;
            }
            if (status == TRADE_STATUS_TRADE_COMPLETE)
            {
                Player* partner = ObjectAccessor::FindPlayer(frame.partner);
                bool attributed = frame.pendingConsent;
                if (!attributed)
                    frame.receipt = {{"trade_id", std::to_string(frame.id)}, {"revision", frame.revision},
                        {"target_guid", std::to_string(frame.partner.GetRawValue())}, {"before", nullptr}};
                Json::object approved;
                if (auto value = frame.receipt.if_contains("approved_offer"); value && value->is_object())
                    approved = value->as_object();
                frame.receipt["after"] = TradeInventoryState(player, partner, approved);
                frame.receipt["status"] = "completed";
                frame.receipt["transfer_completed"] = true;
                frame.receipt["attributed_to_model_accept"] = attributed;
                frame.receipt["source"] = "normal_trade_complete_packet";
                frame.receipt["timestamp"] = Timestamp();
                frame.pendingConsent = false;
                frame.active = false;
            }
            else if (status == TRADE_STATUS_TRADE_CANCELED && frame.pendingConsent)
            {
                frame.receipt["status"] = "cancelled";
                frame.receipt["transfer_completed"] = false;
                frame.receipt["timestamp"] = Timestamp();
                frame.pendingConsent = false;
            }
            char const* type = status == TRADE_STATUS_BEGIN_TRADE ? "trade_request"
                : status == TRADE_STATUS_OPEN_WINDOW ? "trade_open"
                : status == TRADE_STATUS_TRADE_ACCEPT ? "trade_partner_accepted"
                : status == TRADE_STATUS_BACK_TO_TRADE ? "trade_acceptance_reset"
                : status == TRADE_STATUS_TRADE_COMPLETE ? "trade_complete"
                : status == TRADE_STATUS_TRADE_CANCELED ? "trade_cancelled" : "trade_error";
            if (changed || status == TRADE_STATUS_TRADE_COMPLETE || status == TRADE_STATUS_CLOSE_WINDOW)
                event = {{"type", type}, {"trade_id", std::to_string(frame.id)}, {"revision", frame.revision},
                    {"target_guid", std::to_string(frame.partner.GetRawValue())}, {"trade_status", status},
                    {"inventory_result", result}, {"is_target_result", targetResult != 0},
                    {"limited_item_id", limited}};
        }
        if (!event.empty())
            RecordEvent(session, std::move(event));
    }

    bool TradeableCarriedItem(Player* player, Player* partner, Item* item)
    {
        return CarriedItem(player, item) && Player::IsInventoryPos(item->GetPos())
            && !Player::IsEquipmentPos(item->GetPos()) && item->GetCount()
            && item->CanBeTraded(false, true) && !item->IsBindedNotWith(partner);
    }

    std::string TradeModifyReason(Player* player, Player* partner, TradeData* mine, TradeData* theirs)
    {
        if (!player->IsAlive() || !partner->IsAlive())
            return "trader_dead";
        if (!player->IsWithinDistInMap(partner, TRADE_DISTANCE, false))
            return "trader_out_of_range";
        if (player->GetSession()->IsLoggingOut() || partner->GetSession()->IsLoggingOut())
            return "trader_logging_out";
        if (mine->IsInAcceptProcess() || theirs->IsInAcceptProcess())
            return "trade_accept_in_progress";
        return "";
    }

    std::string TradeAcceptReason(Player* player, Player* partner, TradeData* mine, TradeData* theirs,
        bool& receiveOnly, bool& canStore, uint32& inventoryResult, uint32& limited)
    {
        bool service = mine->GetSpell() || theirs->GetSpell() || mine->HasSpellCastItem()
            || theirs->HasSpellCastItem() || mine->GetItem(TRADE_SLOT_NONTRADED)
            || theirs->GetItem(TRADE_SLOT_NONTRADED);
        receiveOnly = !mine->GetMoney() && !service;
        Item* incoming[TRADE_SLOT_TRADED_COUNT] = {};
        bool outgoingItems = false;
        bool hasOffer = theirs->GetMoney() || mine->GetMoney();
        bool incomingTradeable = true;
        bool outgoingTradeable = true;
        for (uint8 slot = 0; slot < TRADE_SLOT_TRADED_COUNT; ++slot)
        {
            if (Item* item = mine->GetItem(TradeSlots(slot)))
            {
                receiveOnly = false;
                outgoingItems = true;
                hasOffer = true;
                outgoingTradeable = outgoingTradeable && TradeableCarriedItem(player, partner, item);
            }
            if (Item* item = theirs->GetItem(TradeSlots(slot)))
            {
                incoming[slot] = item;
                hasOffer = true;
                incomingTradeable = incomingTradeable && item->CanBeTraded(false, true)
                    && !item->IsBindedNotWith(player);
            }
        }
        inventoryResult = uint32(player->CanStoreItems(incoming, TRADE_SLOT_TRADED_COUNT, &limited));
        canStore = inventoryResult == EQUIP_ERR_OK;
        if (service)
            return "trade_services_not_supported";
        if (std::string reason = TradeModifyReason(player, partner, mine, theirs); !reason.empty())
            return reason;
        if (!hasOffer)
            return "empty_trade_offer";
        if (!outgoingTradeable)
            return "outgoing_item_not_tradeable_to_recipient";
        if (!incomingTradeable)
            return "incoming_item_not_tradeable_to_recipient";
        // The normal accept handler accounts for slots vacated by outgoing
        // items. This read-only preflight has not set their in-trade flags.
        if (!canStore && !outgoingItems)
            return "incoming_items_cannot_be_stored";
        if (!player->HasEnoughMoney(mine->GetMoney()))
            return "self_lacks_offered_money";
        if (!partner->HasEnoughMoney(theirs->GetMoney()))
            return "partner_lacks_offered_money";
        if (player->GetMoney() >= MAX_MONEY_AMOUNT - theirs->GetMoney())
            return "recipient_money_cap";
        if (partner->GetMoney() >= MAX_MONEY_AMOUNT - mine->GetMoney())
            return "partner_money_cap";
        return "";
    }

    std::optional<uint32> TradeActionNumber(Json::object const& action, char const* key, uint32 maximum)
    {
        auto value = action.if_contains(key);
        if (!value || (!value->is_uint64() && !value->is_int64())
            || (value->is_int64() && value->as_int64() < 0))
            return std::nullopt;
        uint64 number = value->to_number<uint64>();
        return number <= maximum ? std::optional<uint32>(uint32(number)) : std::nullopt;
    }

    std::optional<uint16> TradeSplitDestination(Player* player, Item* source, uint32 count)
    {
        auto fits = [player, source, count](uint8 bag, uint8 slot)
        {
            if (player->GetItemByPos(bag, slot))
                return false;
            ItemPosCountVec destination;
            uint16 position = (uint16(bag) << 8) | slot;
            return player->CanStoreItem(bag, slot, destination, source->GetEntry(), count, source) == EQUIP_ERR_OK
                && destination.size() == 1 && destination.front().pos == position
                && destination.front().count == count;
        };
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            if (fits(INVENTORY_SLOT_BAG_0, slot))
                return (uint16(INVENTORY_SLOT_BAG_0) << 8) | slot;
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    if (fits(bag, uint8(slot)))
                        return (uint16(bag) << 8) | uint8(slot);
        return std::nullopt;
    }

    Json::value TradeSnapshot(Player* player)
    {
        RefreshTrade(player);
        TradeData* mine = player->GetTradeData();
        Player* partner = mine ? mine->GetTrader() : nullptr;
        TradeData* theirs = partner ? partner->GetTradeData() : nullptr;
        if (!partner || !theirs || theirs->GetTrader() != player)
            return nullptr;
        TradeFrame frame;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _tradeFrames.find(player->GetSession());
            if (found == _tradeFrames.end() || !found->second.active)
                return nullptr;
            frame = found->second;
        }
        bool receiveOnly = false;
        bool canStore = false;
        uint32 inventoryResult = 0;
        uint32 limited = 0;
        std::string reason = TradeAcceptReason(player, partner, mine, theirs,
            receiveOnly, canStore, inventoryResult, limited);
        if (reason.empty() && !frame.open)
            reason = "trade_window_not_open";
        if (reason.empty() && mine->IsAccepted())
            reason = "already_accepted_waiting_for_partner";
        Json::object actions;
        for (auto const& step : {"begin", "accept", "unaccept", "cancel"})
        {
            std::string name(step);
            if ((name == "accept" && !reason.empty()) || (name == "unaccept" && !mine->IsAccepted())
                || (name == "begin" && (frame.open || !player->IsAlive() || !partner->IsAlive()
                    || !player->IsWithinDistInMap(partner, TRADE_DISTANCE, false))))
                continue;
            actions[step] = Json::object{{"type", std::string("trade_") + step},
                {"target_guid", std::to_string(frame.partner.GetRawValue())},
                {"trade_id", std::to_string(frame.id)}, {"trade_revision", frame.revision}};
        }
        std::string modifyReason = TradeModifyReason(player, partner, mine, theirs);
        if (modifyReason.empty() && !frame.open)
            modifyReason = "trade_window_not_open";
        Json::array outgoing;
        if (modifyReason.empty())
        {
            uint8 freeSlot = 0;
            while (freeSlot < TRADE_SLOT_TRADED_COUNT && mine->GetItem(TradeSlots(freeSlot)))
                ++freeSlot;
            if (freeSlot == TRADE_SLOT_TRADED_COUNT)
                freeSlot = 0;
            auto offerAction = [&frame](char const* type)
            {
                return Json::object{{"type", type}, {"trade_id", std::to_string(frame.id)},
                    {"trade_revision", frame.revision},
                    {"target_guid", std::to_string(frame.partner.GetRawValue())}};
            };
            auto candidate = [this, player, partner, mine, freeSlot, &outgoing, &offerAction](Item* item)
            {
                if (!TradeableCarriedItem(player, partner, item) || mine->HasItem(item->GetGUID()))
                    return;
                Json::object facts = ItemFacts(player, item->GetTemplate(), item);
                facts["tradeable_to_recipient"] = true;
                Json::object action = offerAction("trade_offer_item");
                action["item_guid"] = std::to_string(item->GetGUID().GetRawValue());
                action["count"] = item->GetCount();
                action["trade_slot"] = freeSlot;
                facts["offer_action"] = std::move(action);
                outgoing.emplace_back(std::move(facts));
            };
            for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
                candidate(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
            for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
                if (Bag* container = player->GetBagByPos(bag))
                    for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                        candidate(container->GetItemByPos(uint8(slot)));
            Json::object money = offerAction("trade_offer_money");
            money["amount_copper"] = mine->GetMoney();
            actions["offer_money"] = std::move(money);
            Json::array clearItems;
            for (uint8 slot = 0; slot < TRADE_SLOT_TRADED_COUNT; ++slot)
                if (mine->GetItem(TradeSlots(slot)))
                {
                    Json::object clear = offerAction("trade_clear_item");
                    clear["trade_slot"] = slot;
                    clearItems.emplace_back(std::move(clear));
                }
            actions["clear_items"] = std::move(clearItems);
        }
        return Json::object{{"trade_id", std::to_string(frame.id)}, {"revision", frame.revision},
            {"target_guid", std::to_string(frame.partner.GetRawValue())},
            {"partner", Json::object{{"guid", std::to_string(frame.partner.GetRawValue())},
                {"name", partner->GetName()}, {"distance", player->GetDistance(partner)}}},
            {"phase", frame.open ? "open" : "requested"},
            {"self_accepted", mine->IsAccepted()}, {"partner_accepted", theirs->IsAccepted()},
            {"self_offer", TradeOffer(player, mine)}, {"partner_offer", TradeOffer(player, theirs)},
            {"receive_only", receiveOnly}, {"outbound_supported", true}, {"services_supported", false},
            {"outgoing_items", std::move(outgoing)}, {"money_available", player->GetMoney()},
            {"money_max", uint32(MAX_MONEY_AMOUNT)}, {"can_modify_offer", modifyReason.empty()},
            {"modify_blocked_reason", modifyReason}, {"exchange_slots", uint32(TRADE_SLOT_TRADED_COUNT)},
            {"offer_parameter_rules", "Use a fresh fence; count 1..stack count, trade_slot 0..5, money 0..available. "
                "Partial stacks require an empty compatible carried slot; replacing a trade slot is allowed. "
                "Observe after every mutation; offering never accepts or transfers."},
            {"can_store", canStore}, {"storage_check", "advisory_current_inventory; normal_accept_checks_both_sides"},
            {"inventory_result", inventoryResult},
            {"limited_item_id", limited}, {"can_accept", reason.empty()}, {"blocked_reason", reason},
            {"last_trade_status", frame.lastStatus}, {"last_inventory_result", frame.inventoryResult},
            {"last_is_target_result", frame.targetResult}, {"last_limited_item_id", frame.limitedItem},
            {"actions", std::move(actions)}};
    }

    Json::object ChangeTradeOffer(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player, Json::object const& state)
    {
        if (!state.at("can_modify_offer").as_bool())
            return Error(request, "trade_not_modifiable", Text(state, "modify_blocked_reason"));
        TradeData* mine = player->GetTradeData();
        Player* partner = mine->GetTrader();
        std::string type = Text(action, "type");
        std::optional<uint32> slot;
        std::optional<uint32> count;
        std::optional<uint32> money;
        ObjectGuid originalGuid;
        ObjectGuid offeredGuid;
        uint32 beforeCount = 0;
        uint32 itemEntry = 0;
        uint8 sourceBag = 0;
        uint8 sourceSlot = 0;
        std::optional<uint16> splitDestination;
        if (type == "trade_offer_money")
        {
            money = TradeActionNumber(action, "amount_copper", MAX_MONEY_AMOUNT);
            if (!money || !TradeMoneyOffer(*money, player->GetMoney(), MAX_MONEY_AMOUNT))
                return Error(request, "invalid_trade_money", "amount_copper must be an integer within owned funds");
        }
        else
        {
            slot = TradeActionNumber(action, "trade_slot", TRADE_SLOT_TRADED_COUNT - 1);
            if (!slot || !TradeExchangeSlot(*slot))
                return Error(request, "invalid_trade_slot", "trade_slot must be an exchange slot from 0 through 5");
            if (type == "trade_offer_item")
            {
                originalGuid = ObjectGuid(GuidNumber(action, "item_guid"));
                Item* item = player->GetItemByGuid(originalGuid);
                if (!TradeableCarriedItem(player, partner, item))
                    return Error(request, "item_not_tradeable", "Select an owned, unequipped carried tradeable item");
                if (mine->HasItem(originalGuid))
                    return Error(request, "item_already_offered",
                        "Clear its current trade slot before offering it again");
                count = TradeActionNumber(action, "count", std::numeric_limits<uint32>::max());
                if (!count || !TradeOfferQuantity(item->GetCount(), *count))
                    return Error(request, "invalid_trade_count",
                        "count must be an integer from 1 to the current stack count");
                beforeCount = item->GetCount();
                itemEntry = item->GetEntry();
                sourceBag = item->GetBagSlot();
                sourceSlot = item->GetSlot();
                offeredGuid = originalGuid;
                if (*count < beforeCount)
                {
                    splitDestination = TradeSplitDestination(player, item, *count);
                    if (!splitDestination)
                        return Error(request, "no_split_space",
                            "A partial offer needs an empty compatible carried slot");
                }
            }
        }
        ClearCosmeticEmote(actor, player);
        std::string beforeFingerprint = TradeFingerprint(mine, partner->GetTradeData());
        bool splitPerformed = false;
        bool success = true;
        WorldPacket packet;
        if (splitDestination)
        {
            WorldPackets::Item::SplitItem split{WorldPacket(CMSG_SPLIT_ITEM, 8)};
            split.SourceBag = sourceBag;
            split.SourceSlot = sourceSlot;
            split.DestinationBag = uint8(*splitDestination >> 8);
            split.DestinationSlot = uint8(*splitDestination & 255);
            split.Count = *count;
            actor.session->HandleSplitItemOpcode(split);
            Item* original = player->GetItemByGuid(originalGuid);
            Item* offered = player->GetItemByPos(split.DestinationBag, split.DestinationSlot);
            splitPerformed = offered && offered->GetGUID() != originalGuid && offered->GetEntry() == itemEntry
                && offered->GetOwnerGUID() == player->GetGUID();
            success = splitPerformed && original
                && TradeSplitCountsMatch(beforeCount, *count, original->GetCount(), offered->GetCount())
                && TradeableCarriedItem(player, partner, offered);
            if (splitPerformed)
                offeredGuid = offered->GetGUID();
        }
        if (success && type == "trade_offer_item")
        {
            Item* item = player->GetItemByGuid(offeredGuid);
            packet << uint8(*slot) << item->GetBagSlot() << item->GetSlot();
            actor.session->HandleSetTradeItemOpcode(packet);
        }
        else if (type == "trade_offer_money")
        {
            packet << uint32(*money);
            actor.session->HandleSetTradeGoldOpcode(packet);
        }
        else if (type == "trade_clear_item")
        {
            packet << uint8(*slot);
            actor.session->HandleClearTradeItemOpcode(packet);
        }
        mine = player->GetTradeData();
        TradeData* theirs = mine && mine->GetTrader() == partner ? partner->GetTradeData() : nullptr;
        success = success && theirs && theirs->GetTrader() == player;
        if (success && type == "trade_offer_item")
        {
            Item* offered = mine->GetItem(TradeSlots(*slot));
            success = offered && offered->GetGUID() == offeredGuid && offered->GetCount() == *count;
        }
        else if (success && type == "trade_offer_money")
            success = mine->GetMoney() == *money;
        else if (success && type == "trade_clear_item")
            success = !mine->GetItem(TradeSlots(*slot));
        bool changed = success && beforeFingerprint != TradeFingerprint(mine, theirs);
        if (changed && (mine->IsAccepted() || theirs->IsAccepted()))
            success = false;
        // A rejected opcode (especially after splitting) must never retain
        // consent or leave a stale trade fence usable for another split.
        if (!success && player->GetTradeData())
        {
            WorldPacket cancel;
            actor.session->HandleCancelTradeOpcode(cancel);
        }
        Json::value after = TradeSnapshot(player);
        uint32 finalRevision = after.is_object()
            ? Unsigned(after.as_object(), "revision") : Unsigned(state, "revision");
        Json::object result{{"status", success ? "completed" : "failed"}, {"request_id", Text(request, "id")},
            {"outcome", success ? (changed ? "offer_updated" : "offer_unchanged") : "offer_rejected_trade_cancelled"},
            {"trade_id", Text(state, "trade_id")}, {"trade_revision", finalRevision},
            {"previous_trade_revision", Unsigned(state, "revision")}, {"trade_closed", !after.is_object()},
            {"target_guid", Text(state, "target_guid")}, {"transfer_completed", false},
            {"consent_reset", (changed && success) || !after.is_object()}, {"split_performed", splitPerformed},
            {"trade", std::move(after)}, {"source", "normal_trade_offer_handler"}};
        if (slot)
            result["trade_slot"] = *slot;
        if (money)
            result["amount_copper"] = *money;
        if (originalGuid)
        {
            Item* original = player->GetItemByGuid(originalGuid);
            Item* offered = player->GetItemByGuid(offeredGuid);
            result["source_item_guid"] = std::to_string(originalGuid.GetRawValue());
            result["source_count_before"] = beforeCount;
            result["source_count_after"] = original ? original->GetCount() : 0;
            result["offered_item_guid"] = std::to_string(offeredGuid.GetRawValue());
            result["offered_item_count"] = offered ? offered->GetCount() : 0;
            result["offered_count"] = *count;
            result["offered_item_still_owned"] = CarriedItem(player, offered);
        }
        if (!success)
        {
            result["error_code"] = "trade_offer_failed";
            result["reason"] = "Normal handler rejected offer; observe before a new action";
        }
        // Processed failures retain their terminal receipt through transports
        // that treat a protocol-level error as a failed request without result.
        return Response(request, true, std::move(result));
    }

    Json::object RespondToTrade(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        Json::value snapshot = TradeSnapshot(player);
        if (!snapshot.is_object())
            return Error(request, "no_trade", "No current reciprocal trade is available");
        auto const& state = snapshot.as_object();
        auto revision = action.if_contains("trade_revision");
        bool validRevision = revision && ((revision->is_uint64() && revision->as_uint64() > 0)
            || (revision->is_int64() && revision->as_int64() > 0));
        if (Text(action, "target_guid") != Text(state, "target_guid")
            || Text(action, "trade_id") != Text(state, "trade_id") || !validRevision
            || revision->to_number<uint64>() != Unsigned(state, "revision"))
            return Error(request, "trade_changed", "Observe current partner, trade_id and revision before choosing");
        std::string type = Text(action, "type");
        if (type == "trade_offer_item" || type == "trade_offer_money" || type == "trade_clear_item")
            return ChangeTradeOffer(request, action, actor, player, state);
        if (type == "trade_accept" && !state.at("can_accept").as_bool())
            return Error(request, "trade_not_acceptable", Text(state, "blocked_reason"));
        TradeData* mine = player->GetTradeData();
        Player* partner = mine->GetTrader();
        if (type == "trade_begin" && (!player->IsAlive() || !partner->IsAlive()
            || !player->IsWithinDistInMap(partner, TRADE_DISTANCE, false)))
            return Error(request, "cannot_begin_trade", "Opening trade requires living traders in normal trade range");
        ClearCosmeticEmote(actor, player);
        std::string requestId = Text(request, "id");
        uint64 statusSequence = 0;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            statusSequence = _tradeFrames[actor.session.get()].statusSequence;
        }
        if (type == "trade_accept")
        {
            Json::object approved{{"self_offer", state.at("self_offer")}, {"partner_offer", state.at("partner_offer")}};
            Json::object before = TradeInventoryState(player, partner, approved);
            std::lock_guard<std::mutex> lock(_eventMutex);
            TradeFrame& frame = _tradeFrames[actor.session.get()];
            frame.receipt = {{"trade_id", Text(state, "trade_id")}, {"revision", Unsigned(state, "revision")},
                {"target_guid", Text(state, "target_guid")}, {"request_id", requestId},
                {"status", "consent_recorded"}, {"transfer_completed", false},
                {"approved_offer", std::move(approved)}, {"before", std::move(before)}, {"after", nullptr},
                {"timestamp", Timestamp()}, {"source", "normal_trade_accept_handler"}};
            frame.pendingConsent = true;
        }
        WorldPacket packet;
        if (type == "trade_begin")
            actor.session->HandleBeginTradeOpcode(packet);
        else if (type == "trade_accept")
            actor.session->HandleAcceptTradeOpcode(packet);
        else if (type == "trade_unaccept")
            actor.session->HandleUnacceptTradeOpcode(packet);
        else
            actor.session->HandleCancelTradeOpcode(packet);
        bool handlerFailed = false;
        if (type == "trade_accept")
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            TradeFrame const& frame = _tradeFrames[actor.session.get()];
            handlerFailed = frame.statusSequence != statusSequence && frame.lastStatus != TRADE_STATUS_OPEN_WINDOW
                && frame.lastStatus != TRADE_STATUS_TRADE_ACCEPT && frame.lastStatus != TRADE_STATUS_BACK_TO_TRADE
                && frame.lastStatus != TRADE_STATUS_TRADE_COMPLETE;
        }
        // Some normal failure paths retain TradeData or acceptance. A failed
        // request must not leave consent that could commit on a later click.
        if (handlerFailed && player->GetTradeData() && player->GetTradeData()->IsAccepted())
            actor.session->HandleUnacceptTradeOpcode(packet);
        RefreshTrade(player);
        Json::object receipt;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            TradeFrame& frame = _tradeFrames[actor.session.get()];
            if (type == "trade_accept" && Text(frame.receipt, "status") != "completed")
            {
                bool accepted = player->GetTradeData() && player->GetTradeData()->IsAccepted();
                if (!accepted || handlerFailed)
                {
                    frame.receipt["status"] = "failed";
                    frame.receipt["transfer_completed"] = false;
                    frame.receipt["timestamp"] = Timestamp();
                    frame.pendingConsent = false;
                }
            }
            receipt = frame.receipt;
        }
        bool completed = type == "trade_accept" && Text(receipt, "status") == "completed"
            && Text(receipt, "request_id") == requestId;
        if (type == "trade_accept" && !completed && Text(receipt, "status") != "consent_recorded")
        {
            auto failure = Error(request, "trade_accept_failed", "Normal trade handler did not retain acceptance");
            failure["result"] = Json::object{{"request_id", requestId}, {"status", "failed"},
                {"transfer_completed", false}, {"trade_receipt", receipt}};
            return failure;
        }
        std::string outcome = type == "trade_begin" ? "open" : type == "trade_unaccept" ? "acceptance_withdrawn"
            : type == "trade_cancel" ? "cancelled" : completed ? "completed" : "awaiting_partner_acceptance";
        Json::object result{{"status", "completed"}, {"request_id", requestId}, {"outcome", outcome},
            {"trade_id", Text(state, "trade_id")}, {"trade_revision", Unsigned(state, "revision")},
            {"target_guid", Text(state, "target_guid")}, {"transfer_completed", completed},
            {"trade", TradeSnapshot(player)}};
        if (type == "trade_accept")
            result["trade_receipt"] = std::move(receipt);
        return Response(request, true, std::move(result));
    }

    FollowFormation SavedFollowFormation(ObjectGuid actor) const
    {
        auto found = _followFormations.find(actor);
        return found == _followFormations.end() ? FollowFormation::Beside : found->second;
    }

    void LoadFollowFormations()
    {
        try
        {
            std::filesystem::path path(_followFormationFile);
            if (std::filesystem::is_symlink(path))
                throw std::runtime_error("Formation state cannot be a symbolic link");
            if (!std::filesystem::exists(path))
                return;
            if (!std::filesystem::is_regular_file(path)
                || std::filesystem::file_size(path) > FollowFormationMaxBytes)
                throw std::runtime_error("Invalid formation state file");
            std::ifstream input(path, std::ios::binary);
            if (!input)
                throw std::runtime_error("Cannot open formation state file");
            std::string data(FollowFormationMaxBytes + 1, '\0');
            input.read(data.data(), std::streamsize(data.size()));
            if (input.bad() || input.gcount() > std::streamsize(FollowFormationMaxBytes))
                throw std::runtime_error("Cannot read bounded formation state");
            data.resize(std::size_t(input.gcount()));
            auto value = Json::parse(data);
            if (!value.is_object())
                throw std::runtime_error("Invalid formation state object");
            auto const& row = value.as_object();
            auto actors = row.if_contains("actors");
            if (row.size() != 2 || Unsigned(row, "v") != 1 || !actors || !actors->is_array()
                || actors->as_array().size() > FollowFormationMaxActors)
                throw std::runtime_error("Invalid formation state schema");
            std::map<ObjectGuid, FollowFormation> loaded;
            for (auto const& item : actors->as_array())
            {
                if (!item.is_object())
                    throw std::runtime_error("Invalid formation actor record");
                auto const& entry = item.as_object();
                ObjectGuid guid(GuidNumber(entry, "actor_guid"));
                std::string mode = Text(entry, "mode");
                if (entry.size() != 2 || !guid || !guid.IsPlayer() || loaded.contains(guid)
                    || (mode != "beside" && mode != "behind"))
                    throw std::runtime_error("Invalid formation actor identity or mode");
                loaded[guid] = mode == "behind" ? FollowFormation::Behind : FollowFormation::Beside;
            }
            _followFormations = std::move(loaded);
        }
        catch (std::exception const& exception)
        {
            _followFormationStateValid = false;
            _followFormationPersistenceOk = false;
            LOG_ERROR("module.presence", "Follow formation state unavailable: {}", exception.what());
        }
    }

    bool StoreFollowFormation(ObjectGuid actor, FollowFormation mode)
    {
        if (!_followFormationStateValid || !actor || !actor.IsPlayer()
            || (mode != FollowFormation::Beside && mode != FollowFormation::Behind))
            return false;
        std::filesystem::path temporary;
        bool created = false;
        try
        {
            auto saved = _followFormations;
            saved[actor] = mode;
            if (saved.size() > FollowFormationMaxActors)
                throw std::runtime_error("Too many saved formation actors");
            Json::array actors;
            for (auto const& [guid, formation] : saved)
                actors.emplace_back(Json::object{{"actor_guid", std::to_string(guid.GetRawValue())},
                    {"mode", std::string(FollowFormationName(formation))}});
            std::string data = Json::serialize(Json::object{{"v", 1}, {"actors", std::move(actors)}}) + "\n";
            if (data.size() > FollowFormationMaxBytes)
                throw std::runtime_error("Formation state is too large");
            std::filesystem::path path(_followFormationFile);
            if (std::filesystem::is_symlink(path)
                || (std::filesystem::exists(path) && !std::filesystem::is_regular_file(path)))
                throw std::runtime_error("Formation state target is not a regular file");
            temporary = path;
            temporary += "." + _journalEpoch + ".tmp";
            if (std::filesystem::exists(temporary) || std::filesystem::is_symlink(temporary))
                throw std::runtime_error("Formation temporary file already exists");
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output)
                throw std::runtime_error("Cannot create formation temporary file");
            created = true;
            output << data;
            output.flush();
            if (!output)
                throw std::runtime_error("Cannot write formation temporary file");
            output.close();
            if (!output)
                throw std::runtime_error("Cannot close formation temporary file");
            // A sibling rename replaces atomically, including on MSVC. Never remove the old file first.
            std::filesystem::rename(temporary, path);
            created = false;
            _followFormations = std::move(saved);
            _followFormationPersistenceOk = true;
            return true;
        }
        catch (std::exception const& exception)
        {
            if (created)
            {
                std::error_code ignored;
                std::filesystem::remove(temporary, ignored);
            }
            _followFormationPersistenceOk = false;
            LOG_ERROR("module.presence", "Follow formation save failed: {}", exception.what());
            return false;
        }
    }

    std::string FollowFormationRefreshReason(Actor const& actor, Player* player)
    {
        if (actor.phase != "ready" || actor.session->GetPlayer() != player || !actor.session->IsHeadless()
            || !player->IsInWorld() || player->IsDuringRemoveFromWorld() || !player->IsAlive())
            return "character_not_ready";
        if (player->IsBeingTeleported())
            return "teleport_in_progress";
        if (player->m_mover != player || player->GetVehicle() || player->IsInFlight()
            || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT) || !PendingTaxiRequest(player->GetName()).empty())
            return "movement_reserved";
        if (player->IsInCombat() || player->GetVictim() || player->IsNonMeleeSpellCast(false)
            || player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED))
            return "combat_cast_or_immobile";
        if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path"
            || ProtectionUncertain(player))
            return "avoidance_reserved";
        if (!actor.motionId.empty() || !actor.lootId.empty() || !actor.resurrectionRequest.empty()
            || player->GetTradeData())
            return "operation_reserved";
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto session = actor.session.get();
            if (!_ownedSessions.contains(session) || _itemUses.contains(session) || _cookingCrafts.contains(session)
                || _cookingBooks.contains(session) || _openingLoot.contains(session) || _feastPending.contains(session))
                return "operation_reserved";
            if (auto receipt = _itemDestroyReceipts.find(player->GetGUID()); receipt != _itemDestroyReceipts.end()
                && Text(receipt->second, "status") == "unknown")
                return "operation_uncertain";
        }
        TameAttempt attempt;
        bool active = false;
        if (TameFor(player, attempt, active))
            return "tame_reserved";
        if (Transport* transport = player->GetTransport(); transport
            && (!transport->IsInWorld() || !transport->IsInMap(player) || !transport->InSamePhase(player)
                || !transport->GetPassengers().contains(player)
                || !player->HasUnitMovementFlag(MOVEMENTFLAG_ONTRANSPORT)
                || player->m_movementInfo.transport.guid != transport->GetGUID()))
            return "transport_frame_unready";
        auto motion = player->GetMotionMaster();
        auto follow = motion->empty() ? nullptr : dynamic_cast<FollowMovementGenerator<Player>*>(motion->top());
        if (!follow)
            return "not_following";
        if (follow->IsWaitingForTransportTransfer() || !follow->GetTarget())
            return "waiting_for_transport_transfer";
        Unit* target = follow->GetTarget();
        if (!target->IsInWorld() || !target->IsAlive() || target == player || !target->IsInMap(player)
            || !target->InSamePhase(player) || !player->CanSeeOrDetect(target) || !player->IsFriendlyTo(target)
            || !player->IsWithinDistInMap(target, 90) || !player->IsWithinLOSInMap(target))
            return "follow_target_not_ready";
        return {};
    }

    bool RefreshFollowFormation(Actor& actor, Player* player)
    {
        if (!player || actor.session->GetPlayer() != player || actor.phase != "ready")
            return false;
        auto owner = _actors.find(player->GetName());
        if (owner == _actors.end() || owner->second.get() != &actor)
            return false;
        if (!_followFormations.contains(player->GetGUID()))
            return false;
        auto motion = player->GetMotionMaster();
        auto follow = motion->empty() ? nullptr : dynamic_cast<FollowMovementGenerator<Player>*>(motion->top());
        FollowFormation mode = SavedFollowFormation(player->GetGUID());
        if (!follow || FollowFormationAngleMatches(follow->GetFollowAngle(), mode)
            || !FollowFormationRefreshReason(actor, player).empty())
            return false;
        Unit* target = follow->GetTarget();
        float distance = follow->GetFollowRange();
        ClearCosmeticEmote(actor, player);
        motion->MoveFollow(target, distance, FollowFormationAngle(mode), MOTION_SLOT_ACTIVE, true, false);
        return true;
    }

    Json::object FollowFormationSnapshot(Player* player)
    {
        FollowFormation mode = SavedFollowFormation(player->GetGUID());
        auto motion = player->GetMotionMaster();
        auto follow = motion->empty() ? nullptr : dynamic_cast<FollowMovementGenerator<Player>*>(motion->top());
        Json::object result{{"scope", "native_follow_formation_v1"},
            {"mode", std::string(FollowFormationName(mode))}, {"angle_radians", FollowFormationAngle(mode)},
            {"source", _followFormations.contains(player->GetGUID()) ? "saved" : "default"},
            {"persistence_ok", _followFormationPersistenceOk}, {"actual_follow_angle_radians", nullptr},
            {"status", follow ? "deferred" : "not_following"}, {"reason", "not_following"}};
        if (follow)
        {
            float actual = follow->GetFollowAngle();
            if (std::isfinite(actual))
                result["actual_follow_angle_radians"] = actual;
            if (FollowFormationAngleMatches(actual, mode))
            {
                result["status"] = "applied";
                result["reason"] = "follow_angle_matches_preference_not_arrival";
            }
            else
            {
                auto found = _actors.find(player->GetName());
                std::string reason = found == _actors.end() ? "not_owned" :
                    FollowFormationRefreshReason(*found->second, player);
                result["reason"] = reason.empty() ? "awaiting_follow_refresh" : reason;
            }
        }
        return result;
    }

    void CaptureFollowFormationCommand(WorldSession* session, Json::object& event)
    {
        if (Text(event, "type") != "chat" || event.if_contains("decode_error"))
            return;
        uint32 chat = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
        if (chat != CHAT_MSG_PARTY && chat != CHAT_MSG_PARTY_LEADER)
            return;
        Player* player = session->GetPlayer();
        if (!player)
            return;
        auto input = ParseFollowFormationCommand(Text(event, "text"), player->GetName());
        if (!input.addressed)
            return;
        ObjectGuid sender(GuidNumber(event, "sender_guid"));
        if (!sender || sender == player->GetGUID())
            return;
        event["type"] = "follow_formation_command";
        Group* group = player->GetGroup();
        Player* issuer = ObjectAccessor::FindPlayer(sender);
        if (!group || !issuer || !issuer->IsInWorld() || issuer->GetGroup() != group || !group->IsLeader(sender))
        {
            event["status"] = "rejected";
            event["reason"] = "not_party_leader";
            return;
        }
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (!_ownedSessions.contains(session))
            return;
        auto& pending = _followFormationCommands[session];
        if (!pending.empty())
        {
            event["status"] = "queue_full";
            return;
        }
        pending.push_back({sender, group->GetGUID(), player->GetGUID(), player->GetName(), input,
            std::chrono::steady_clock::now()});
        event["status"] = "queued";
    }

    void ProcessFollowFormationCommands(Actor& actor, Player* player)
    {
        std::deque<FollowFormationCommand> commands;
        bool owned = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto pending = _followFormationCommands.find(actor.session.get());
            if (pending == _followFormationCommands.end())
                return;
            commands.swap(pending->second);
            _followFormationCommands.erase(pending);
            owned = _ownedSessions.contains(actor.session.get());
        }
        for (auto const& command : commands)
        {
            Group* group = player->GetGroup();
            Player* sender = ObjectAccessor::FindPlayer(command.sender);
            bool sameParty = group && group->GetGUID() == command.group && sender
                && sender->IsInWorld() && sender->GetGroup() == group;
            bool leader = sameParty && group->IsLeader(command.sender);
            bool sameCharacter = actor.phase == "ready" && actor.session->GetPlayer() == player
                && actor.session->IsHeadless() && player->IsInWorld() && player->GetGUID() == command.character
                && player->GetName() == command.name;
            bool fresh = std::chrono::steady_clock::now() - command.received <= std::chrono::seconds(30);
            bool authorized = FollowFormationAuthorized(owned, sameParty, leader, sameCharacter, fresh);
            std::string reason = "reported";
            if (!authorized)
                reason = "authorization_or_character_changed";
            else if (!command.input.valid)
                reason = "usage";
            else if (!command.input.status && !StoreFollowFormation(player->GetGUID(), command.input.mode))
                reason = "persistence_failed";
            else if (!command.input.status)
                RefreshFollowFormation(actor, player);
            auto state = FollowFormationSnapshot(player);
            std::string line = '[' + player->GetName() + " formation] ";
            if (reason == "usage")
                line += "Use: /p " + player->GetName() + " formation behind, beside, or status.";
            else if (reason == "persistence_failed")
                line += "Could not save; my previous formation remains unchanged.";
            else if (!authorized)
                line += "That request is no longer valid; my current party leader can retry.";
            else
            {
                line += "Formation: " + Text(state, "mode") + " (" + Text(state, "source") + "). ";
                std::string phase = Text(state, "status");
                line += phase == "applied" ? "Selected for my current follow."
                    : phase == "not_following" ? "Ready for my next follow; no active follow."
                    : "Current follow adjustment deferred.";
            }
            bool submitted = false;
            if (sameParty && leader && player->GetGroup() == group && sender->GetGroup() == group)
            {
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                WorldPacket reply(CMSG_MESSAGECHAT, line.size() + 9);
                reply << uint32(CHAT_MSG_PARTY) << uint32(language) << line;
                actor.session->HandleMessagechatOpcode(reply);
                submitted = true;
            }
            RecordEvent(actor.session.get(), {{"type", "follow_formation_result"}, {"source", "server"},
                {"status", authorized && command.input.valid && reason != "persistence_failed"
                    ? "completed" : "rejected"},
                {"reason", reason}, {"reply_submitted", submitted}, {"follow_formation", std::move(state)}});
        }
    }

    void CaptureBagReportCommand(WorldSession* session, Json::object& event)
    {
        if (Text(event, "type") != "chat" || event.if_contains("decode_error"))
            return;
        uint32 chatType = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
        if (chatType != CHAT_MSG_PARTY && chatType != CHAT_MSG_PARTY_LEADER)
            return;
        Player* player = session->GetPlayer();
        if (!player)
            return;
        BagReportInput input = ParseBagReportCommand(Text(event, "text"), player->GetName());
        if (!input.addressed)
            return;
        std::string senderText = Text(event, "sender_guid");
        uint64 senderRaw = 0;
        auto [end, error] = std::from_chars(senderText.data(), senderText.data() + senderText.size(), senderRaw);
        if (error != std::errc() || end != senderText.data() + senderText.size() || !senderRaw)
            return;
        ObjectGuid sender(senderRaw);
        if (sender == player->GetGUID())
            return;
        event["type"] = "bag_report_command";
        event["page"] = input.page;
        event["filter"] = input.questOnly ? "quest" : "all";
        Group* group = player->GetGroup();
        Player* issuer = ObjectAccessor::FindPlayer(sender);
        if (!group || !issuer || !issuer->IsInWorld() || issuer->GetGroup() != group || !group->IsLeader(sender))
        {
            event["status"] = "denied";
            event["reason"] = "not_party_leader";
            return;
        }
        auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (!_ownedSessions.contains(session))
            return;
        auto previous = _lastBagReport.find(session);
        if (previous != _lastBagReport.end() && now - previous->second < std::chrono::seconds(2))
        {
            event["status"] = "rate_limited";
            return;
        }
        auto& pending = _bagReports[session];
        if (!pending.empty())
        {
            event["status"] = "queue_full";
            return;
        }
        _lastBagReport[session] = now;
        pending.push_back({sender, group->GetGUID(), player->GetGUID(), player->GetName(), input, now});
        event["status"] = "queued";
    }

    std::vector<BagReportItem> CarriedBagReportItems(Player* player)
    {
        // Held quest templates retain completed item objectives; HasQuestForItem alone can hide 8/8 items.
        std::set<uint32> heldQuestItems;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 questId = player->GetQuestSlotQuestId(slot))
                if (Quest const* quest = sObjectMgr->GetQuestTemplate(questId))
                {
                    for (uint32 itemId : quest->RequiredItemId)
                        if (itemId)
                            heldQuestItems.insert(itemId);
                    if (quest->GetSrcItemId())
                        heldQuestItems.insert(quest->GetSrcItemId());
                }
        std::vector<BagReportItem> items;
        auto add = [&](Item* item, uint32 bag, uint32 slot)
        {
            if (!item)
                return;
            BagReportItem row;
            row.id = item->GetEntry();
            row.count = item->GetCount();
            row.bag = bag;
            row.slot = slot;
            row.property = item->GetItemRandomPropertyId();
            row.suffix = item->GetItemSuffixFactor();
            row.enchantment = item->GetEnchantmentId(PERM_ENCHANTMENT_SLOT);
            row.level = player->GetLevel();
            for (std::size_t index = 0; index < MAX_GEM_SOCKETS && index < row.gemEnchantments.size(); ++index)
                row.gemEnchantments[index] = item->GetEnchantmentId(
                    EnchantmentSlot(SOCK_ENCHANTMENT_SLOT + uint8(index)));
            ItemTemplate const* info = item->GetTemplate();
            row.questItem = BagReportQuestItem(info && info->Class == ITEM_CLASS_QUEST,
                info && info->StartQuest != 0, heldQuestItems.contains(row.id));
            if (info)
            {
                row.name = info->Name1;
                if (info->Quality < MAX_ITEM_QUALITY)
                {
                    row.color = ItemQualityColors[info->Quality];
                    row.linkAvailable = true;
                }
            }
            char const* suffix = nullptr;
            if (row.property > 0)
            {
                if (ItemRandomPropertiesEntry const* property =
                    sItemRandomPropertiesStore.LookupEntry(uint32(row.property)))
                    suffix = property->Name[0];
            }
            else if (row.property < 0)
                if (ItemRandomSuffixEntry const* property =
                    sItemRandomSuffixStore.LookupEntry(uint32(-int64(row.property))))
                    suffix = property->Name[0];
            if (suffix && *suffix)
                row.name += " " + std::string(suffix);
            else if (row.property)
                row.linkAvailable = false;
            items.push_back(std::move(row));
        };
        // Deliberately exclude equipment, equipped bag objects, bank and keyring.
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            add(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot), 0, slot - INVENTORY_SLOT_ITEM_START + 1);
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    add(container->GetItemByPos(uint8(slot)), bag - INVENTORY_SLOT_BAG_START + 1, slot + 1);
        return items;
    }

    void ProcessBagReportCommands(Actor& actor, Player* player)
    {
        std::deque<BagReportCommand> commands;
        bool owned = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto pending = _bagReports.find(actor.session.get());
            if (pending == _bagReports.end())
                return;
            commands.swap(pending->second);
            _bagReports.erase(pending);
            owned = _ownedSessions.contains(actor.session.get());
        }
        for (BagReportCommand const& command : commands)
        {
            Player* sender = ObjectAccessor::FindPlayer(command.sender);
            Group* group = player->GetGroup();
            bool sameParty = group && group->GetGUID() == command.group && sender
                && sender->IsInWorld() && sender->GetGroup() == group;
            bool leader = sameParty && group->IsLeader(command.sender);
            bool sameCharacter = player->GetGUID() == command.character && player->GetName() == command.name
                && actor.session->IsHeadless() && player->IsInWorld();
            bool fresh = std::chrono::steady_clock::now() - command.received <= std::chrono::seconds(30);
            BagReportPage page;
            std::string reason;
            if (!BagReportAuthorized(owned, sameParty, leader, sameCharacter, fresh))
            {
                reason = !sameParty || !leader ? "not_current_party_leader" : !sameCharacter || !owned
                    ? "character_changed_or_not_ready" : "command_expired";
                page.lines.push_back(BagReportPrefix(player->GetName())
                    + " That request is no longer valid; my current party leader can retry.");
            }
            else
            {
                Json::object capacity = BagCapacity(player);
                page = FormatBagReportPage(CarriedBagReportItems(player),
                    {uint32(Unsigned(capacity, "total_slots")), uint32(Unsigned(capacity, "used_slots")),
                        uint32(Unsigned(capacity, "free_slots")), uint32(Unsigned(capacity, "general_free_slots"))},
                    command.input, player->GetName());
                reason = page.valid ? "reported" : !command.input.valid ? "usage" : "page_out_of_range";
            }
            uint32 submitted = 0;
            for (std::string const& line : page.lines)
            {
                // A party change must never redirect the old party's inventory response to a new audience.
                if (!sameParty || player->GetGroup() != group || sender->GetGroup() != group
                    || !group->IsLeader(command.sender))
                    break;
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                WorldPacket reply(CMSG_MESSAGECHAT, line.size() + 9);
                reply << uint32(CHAT_MSG_PARTY) << uint32(language) << line;
                actor.session->HandleMessagechatOpcode(reply);
                ++submitted;
            }
            if (page.valid && submitted != page.lines.size())
                reason = "party_changed_before_reply";
            RecordEvent(actor.session.get(), {{"type", "bag_report_result"}, {"source", "server"},
                {"sender_guid", std::to_string(command.sender.GetRawValue())},
                {"filter", command.input.questOnly ? "quest" : "all"}, {"page", command.input.page},
                {"total_pages", page.pages}, {"matching_stacks", page.matchingStacks},
                {"listed_stacks", page.listedStacks},
                {"status", page.valid && submitted == page.lines.size() ? "submitted" : "rejected"},
                {"reason", reason}, {"reply_lines_submitted", submitted}});
        }
    }

    void CaptureQuestAbandonCommand(WorldSession* session, Json::object& event)
    {
        if (Text(event, "type") != "chat" || event.if_contains("decode_error"))
            return;
        uint32 chatType = Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE);
        if (chatType != CHAT_MSG_PARTY && chatType != CHAT_MSG_PARTY_LEADER)
            return;
        Player* player = session->GetPlayer();
        QuestAbandonInput input = ParseQuestAbandonCommand(Text(event, "text"), player->GetName());
        if (!input.addressed)
            return;
        ObjectGuid sender(std::stoull(Text(event, "sender_guid")));
        if (!sender || sender == player->GetGUID())
            return;
        std::string key = Text(event, "sender_guid") + ":" + Text(event, "text");
        auto now = std::chrono::steady_clock::now();
        event["type"] = "quest_abandon_command";
        event["quest_id"] = input.quest;
        Group* group = player->GetGroup();
        Player* issuer = ObjectAccessor::FindPlayer(sender);
        if (!group || !issuer || issuer->GetGroup() != group || !group->IsLeader(sender))
        {
            event["status"] = "denied";
            event["reason"] = "not_party_leader";
            return;
        }
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (!_ownedSessions.contains(session))
            return;
        auto previous = _lastQuestAbandon.find(session);
        if (previous != _lastQuestAbandon.end() && previous->second.first == key
            && now - previous->second.second < std::chrono::seconds(2))
        {
            event["status"] = "duplicate";
            return;
        }
        auto& pending = _questAbandons[session];
        if (pending.size() >= 8)
        {
            event["status"] = "queue_full";
            return;
        }
        _lastQuestAbandon[session] = {key, now};
        pending.push_back({sender, group->GetGUID(), player->GetGUID(), player->GetName(), input.quest, now});
        event["status"] = "queued";
    }

    void ProcessQuestAbandonCommands(Actor& actor, Player* player)
    {
        std::deque<QuestAbandonCommand> commands;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto pending = _questAbandons.find(actor.session.get());
            if (pending == _questAbandons.end())
                return;
            commands.swap(pending->second);
            _questAbandons.erase(pending);
        }
        for (QuestAbandonCommand const& command : commands)
        {
            Player* sender = ObjectAccessor::FindPlayer(command.sender);
            Group* group = player->GetGroup();
            bool sameParty = group && group->GetGUID() == command.group && sender
                && sender->IsInWorld() && sender->GetGroup() == group;
            bool authorized = sameParty && group->IsLeader(command.sender);
            bool removed = false;
            std::string reason;
            std::string reply;
            Quest const* quest = sObjectMgr->GetQuestTemplate(command.quest);
            std::string title = quest ? quest->GetTitle() : "Quest";
            if (title.size() > 150)
                title = "Quest";
            std::string label = title + " (" + std::to_string(command.quest) + ")";
            if (!authorized)
            {
                reason = "not_party_leader";
                reply = "Only my current party leader can ask me to drop a quest.";
            }
            else if (player->GetGUID() != command.character || player->GetName() != command.name
                || !actor.session->IsHeadless() || !player->IsInWorld())
            {
                reason = "character_changed_or_not_ready";
                reply = "I cannot drop a quest while my character is unavailable.";
            }
            else if (std::chrono::steady_clock::now() - command.received > std::chrono::seconds(30))
            {
                reason = "command_expired";
                reply = "That quest command expired; please send it again.";
            }
            else if (!command.quest)
            {
                reason = "invalid_quest_reference";
                reply = "Use: " + player->GetName() + " drop quest <quest link or numeric ID>.";
            }
            else if (player->FindQuestSlot(command.quest) >= MAX_QUEST_LOG_SIZE
                || !player->IsActiveQuest(command.quest))
            {
                reason = "not_in_quest_log";
                reply = "I do not have " + label + " in my quest log.";
            }
            else
            {
                WorldPackets::Quest::QuestLogRemoveQuest removal{WorldPacket(CMSG_QUESTLOG_REMOVE_QUEST)};
                removal.Slot = uint8(player->FindQuestSlot(command.quest));
                actor.session->HandleQuestLogRemoveQuest(removal);
                removed = player->FindQuestSlot(command.quest) >= MAX_QUEST_LOG_SIZE
                    && !player->IsActiveQuest(command.quest);
                reason = removed ? "abandoned" : "normal_abandon_rejected";
                reply = removed ? "Dropped " + label + "." : "I could not drop " + label + "; check quest items.";
            }
            bool sent = false;
            if (sameParty && player->GetGroup() == group && sender->GetGroup() == group)
            {
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                WorldPacket receipt(CMSG_MESSAGECHAT, reply.size() + 9);
                receipt << uint32(CHAT_MSG_PARTY) << uint32(language) << reply;
                actor.session->HandleMessagechatOpcode(receipt);
                sent = true;
            }
            RecordEvent(actor.session.get(), {{"type", "quest_abandon_result"}, {"quest_id", command.quest},
                {"sender_guid", std::to_string(command.sender.GetRawValue())}, {"quest_title", title},
                {"status", removed ? "completed" : "rejected"}, {"reason", reason}, {"receipt_submitted", sent}});
        }
    }

    Json::object CaptureSharedQuest(WorldSession* session, WorldPacket const& source, bool confirmation)
    {
        try
        {
            WorldPacket packet(source);
            ObjectGuid giver;
            SharedQuestOffer offer;
            offer.confirmation = confirmation;
            if (confirmation)
            {
                std::string title;
                packet >> offer.quest >> title >> offer.sharer;
            }
            else
            {
                packet >> giver >> offer.sharer >> offer.quest;
                if (!offer.sharer || giver != session->GetPlayer()->GetGUID())
                    return {{"type", "quest_details"}, {"quest_id", offer.quest}};
            }
            if (!offer.sharer || !offer.quest)
                return {{"type", "quest_share_offer"}, {"decode_error", true}};
            offer.received = std::chrono::steady_clock::now();
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                if (!_ownedSessions.contains(session))
                    return {};
                offer.sequence = ++_questShareSequence;
                _questShares[session] = offer;
            }
            return {{"type", "quest_share_offer"}, {"quest_id", offer.quest},
                {"sharer_guid", std::to_string(offer.sharer.GetRawValue())},
                {"share_kind", confirmation ? "party_confirm" : "details"}, {"offer_sequence", offer.sequence}};
        }
        catch (std::exception const&)
        {
            return {{"type", "quest_share_offer"}, {"decode_error", true}};
        }
    }

    void ResolveQuestShare(Actor& actor, Player* player, SharedQuestOffer const& offer, QuestShareMessages result)
    {
        if (player->GetDivider() != offer.sharer)
            return;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto replacement = _questShares.find(actor.session.get());
            if (replacement != _questShares.end() && replacement->second.sequence != offer.sequence)
                return;
        }
        WorldPackets::Quest::QuestPushResultClient response{WorldPacket(MSG_QUEST_PUSH_RESULT)};
        response.PlayerGuid = offer.sharer;
        response.QuestId = offer.quest;
        response.QuestShareMessage = result;
        actor.session->HandleQuestPushResult(response);
        // The normal handler cannot clear a divider whose sharer disconnected.
        // Clear only this consumed offer; never a newly captured replacement.
        if (player->GetDivider() == offer.sharer)
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto replacement = _questShares.find(actor.session.get());
            if (replacement == _questShares.end() || replacement->second.sequence == offer.sequence)
                player->SetDivider();
        }
    }

    void ProcessSharedQuest(Actor& actor, Player* player)
    {
        SharedQuestOffer offer;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto pending = _questShares.find(actor.session.get());
            if (pending == _questShares.end())
                return;
            offer = pending->second;
            _questShares.erase(pending);
        }
        std::string reason;
        QuestShareMessages result = QUEST_PARTY_MSG_CANT_TAKE_QUEST;
        Player* sharer = ObjectAccessor::FindPlayer(offer.sharer);
        Quest const* quest = sObjectMgr->GetQuestTemplate(offer.quest);
        bool accepted = false;
        if (player->GetDivider() != offer.sharer)
            reason = "obsolete_offer";
        else if (std::chrono::steady_clock::now() - offer.received > std::chrono::seconds(30))
        {
            reason = "offer_expired";
            result = QUEST_PARTY_MSG_SHARING_TIMER_EXPIRED;
        }
        else if (!actor.session->IsHeadless() || !player->IsInWorld() || !player->IsAlive()
            || player->IsBeingTeleported())
            reason = "character_not_ready";
        else if (!sharer || !sharer->IsInWorld() || !player->GetGroup()
            || player->GetGroup() != sharer->GetGroup())
        {
            reason = "sharer_not_in_party";
            result = QUEST_PARTY_MSG_NOT_IN_PARTY;
        }
        else if (!player->IsInMap(sharer))
            reason = "sharer_on_different_map";
        else if (!quest)
            reason = "unknown_quest";
        else if (player->GetQuestStatus(offer.quest) == QUEST_STATUS_INCOMPLETE
            || player->GetQuestStatus(offer.quest) == QUEST_STATUS_COMPLETE)
        {
            // Some quests were already added by the core's auto-accept path.
            accepted = true;
            reason = "already_present";
        }
        else if (!player->CanTakeQuest(quest, false))
            reason = "quest_not_eligible";
        else if (!player->CanAddQuest(quest, false))
        {
            // The manual accept handler acknowledges before CanAddQuest.
            // Preflight capacity so the sharer does not receive a false accept.
            reason = "quest_cannot_be_added";
            if (!player->SatisfyQuestLog(false))
            {
                reason = "quest_log_full";
                result = QUEST_PARTY_MSG_LOG_FULL;
            }
        }
        else
        {
            if (offer.confirmation)
            {
                WorldPackets::Quest::QuestConfirmAcceptClient confirmation{WorldPacket(CMSG_QUEST_CONFIRM_ACCEPT)};
                confirmation.QuestId = offer.quest;
                actor.session->HandleQuestConfirmAccept(confirmation);
            }
            else
            {
                WorldPacket acceptance(CMSG_QUESTGIVER_ACCEPT_QUEST, 16);
                acceptance << offer.sharer << offer.quest << uint32(0);
                actor.session->HandleQuestgiverAcceptQuestOpcode(acceptance);
            }
            accepted = player->GetQuestStatus(offer.quest) == QUEST_STATUS_INCOMPLETE
                || player->GetQuestStatus(offer.quest) == QUEST_STATUS_COMPLETE;
            reason = accepted ? "accepted" : "normal_accept_rejected";
            if (!accepted && !player->SatisfyQuestLog(false))
                result = QUEST_PARTY_MSG_LOG_FULL;
        }
        if (accepted)
            result = QUEST_PARTY_MSG_ACCEPT_QUEST;
        ResolveQuestShare(actor, player, offer, result);
        RecordEvent(actor.session.get(), {{"type", "quest_share_result"}, {"quest_id", offer.quest},
            {"sharer_guid", std::to_string(offer.sharer.GetRawValue())},
            {"share_kind", offer.confirmation ? "party_confirm" : "details"}, {"offer_sequence", offer.sequence},
            {"status", accepted ? "accepted" : "rejected"}, {"reason", reason}, {"share_result", uint32(result)},
            {"quest_status", uint32(player->GetQuestStatus(offer.quest))},
            {"divider_cleared", player->GetDivider() != offer.sharer}});
    }

    Json::object Connect(Json::object const& request, std::string const& name, bool create)
    {
        if (Text(request, "account", _accountName) != _accountName)
            return Error(request, "account_not_allowed", "Only the configured PresenceBridge.Account may be used");
        uint32 account = AccountMgr::GetId(_accountName);
        if (!account)
            return Error(request, "account_missing", "Create the dedicated game account before connecting");
        if (sWorldSessionMgr->FindSession(account))
            return Error(request, "account_in_use", "Dedicated game account has an existing client session");
        if (ObjectAccessor::FindPlayerByName(name))
            return Error(request, "character_online", "An online character cannot be taken over");
        auto previous = _actors.find(name);
        if (previous != _actors.end())
        {
            if (previous->second->phase == "created" || previous->second->phase == "failed")
            {
                EndAutoRun(*previous->second, previous->second->session->GetPlayer(), "interrupted", "actor_replaced");
                FinalizeCookingSession(*previous->second, previous->second->session->GetPlayer(), "actor_replaced");
                RemoveCreationResult(previous->second->session.get());
                _actors.erase(previous);
            }
            else
                return Error(request, "busy", "Character already has a pending bridge operation");
        }
        ObjectGuid guid = sCharacterCache->GetCharacterGuidByName(name);
        if (create && guid)
            return Error(request, "character_exists", "Create never overwrites an existing character");
        if (!create && (!guid || sCharacterCache->GetCharacterAccountIdByGuid(guid) != account))
            return Error(request, "character_not_owned", "Character must belong to the dedicated game account");
        WorldPacket createPacket(CMSG_CHAR_CREATE, 64);
        if (create)
            createPacket << name << uint8(Unsigned(request, "race", 1, 255))
                << uint8(Unsigned(request, "class", 5, 255)) << uint8(Unsigned(request, "gender", 0, 1))
                << uint8(Unsigned(request, "skin", 0, 255)) << uint8(Unsigned(request, "face", 0, 255))
                << uint8(Unsigned(request, "hair_style", 0, 255)) << uint8(Unsigned(request, "hair_color", 0, 255))
                << uint8(Unsigned(request, "facial_hair", 0, 255)) << uint8(0);
        auto actor = std::make_shared<Actor>();
        actor->session = std::make_unique<WorldSession>(account, std::string(_accountName), 0, nullptr,
            SEC_PLAYER, EXPANSION_WRATH_OF_THE_LICH_KING, time_t(0), sWorld->GetDefaultDbcLocale(),
            0, false, false, 0);
        actor->pendingId = Text(request, "id");
        actor->loginDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        _actors.emplace(name, actor);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _ownedSessions.insert(actor->session.get());
            if (!create)
                _ownedCharacters.emplace(actor->session.get(), guid);
        }
        if (create)
        {
            actor->phase = "creating";
            actor->session->HandleCharCreateOpcode(createPacket);
        }
        else
        {
            actor->phase = "loading";
            auto holder = std::make_shared<LoginQueryHolder>(account, guid);
            if (!holder->Initialize())
            {
                actor->phase = "failed";
                return Error(request, "login_failed", "Could not initialize character login queries");
            }
            std::weak_ptr<Actor> weakActor(actor);
            actor->session->AddQueryHolderCallback(CharacterDatabase.DelayQueryHolder(holder)).AfterComplete(
                [this, weakActor](SQLQueryHolderBase const& result)
                {
                    auto actor = weakActor.lock();
                    if (!actor)
                        return;
                    if (actor->loginCancelled)
                        return;
                    actor->session->HandlePlayerLoginFromDB(static_cast<LoginQueryHolder const&>(result));
                    bool loaded = actor->session->GetPlayer() && actor->session->GetPlayer()->IsInWorld();
                    actor->phase = loaded ? "ready" : "failed";
                    if (loaded)
                        RefreshQuestLifecycleBaseline(actor->session->GetPlayer());
                    Finish(actor->pendingId, loaded, {{"status", loaded ? "completed" : "failed"},
                        {"attached", loaded}, {"controller", "presence"}});
                });
        }
        return Response(request, true, {{"status", "accepted"}, {"request_id", Text(request, "id")},
            {"phase", actor->phase}});
    }

    Json::object MotionState(Player* player)
    {
        MotionMaster* motion = player->GetMotionMaster();
        auto generator = !motion->empty() ? motion->top() : nullptr;
        uint32 type = generator ? uint32(generator->GetMovementGeneratorType()) : uint32(NULL_MOTION_TYPE);
        Json::object result{{"scope", "native_motion_state_v1"}, {"source", "current_motion_master"},
            {"generator_id", type}, {"generator", type == IDLE_MOTION_TYPE ? "idle" :
                type == FOLLOW_MOTION_TYPE ? "follow" : "other"},
            {"follow_target_guid", nullptr}, {"follow_state", nullptr},
            {"spline_finalized", player->movespline->Finalized()},
            {"follow_unit_state", player->HasUnitState(UNIT_STATE_FOLLOW)}};
        if (auto follow = dynamic_cast<FollowMovementGenerator<Player>*>(generator))
        {
            ObjectGuid target = follow->GetFollowTargetGuid();
            if (target)
                result["follow_target_guid"] = std::to_string(target.GetRawValue());
            result["follow_state"] = follow->IsWaitingForTransportTransfer() ? "waiting_for_transport_transfer" :
                follow->GetTarget() ? "following" : "unknown";
        }
        return result;
    }

    Json::object Observe(Json::object const& request, std::string const& name)
    {
        Player* player = ObjectAccessor::FindPlayerByName(name);
        if (!player || !player->IsInWorld())
        {
            auto actor = _actors.find(name);
            return Error(request, "character_offline",
                actor == _actors.end() ? "Character is offline" : actor->second->phase);
        }
        Json::object self = UnitState(player, 32);
        uint64 sequence = ++_snapshotSequence;
        std::string timestamp = Timestamp();
        self["sequence"] = sequence;
        self["timestamp"] = timestamp;
        self["map_id"] = player->GetMapId();
        self["zone_id"] = player->GetZoneId();
        self["area_id"] = player->GetAreaId();
        self["is_ghost"] = IsReleasedGhost(player);
        self["death_state"] = uint32(player->getDeathState());
        self["class"] = player->getClass();
        self["race"] = player->getRace();
        self["power_type"] = uint32(player->getPowerType());
        self["power"] = player->GetPower(player->getPowerType());
        self["max_power"] = player->GetMaxPower(player->getPowerType());
        self["money"] = player->GetMoney();
        self["moving"] = player->isMoving();
        self["motion_state"] = MotionState(player);
        self["follow_formation"] = FollowFormationSnapshot(player);
        self["in_water"] = player->IsInWater();
        self["underwater"] = player->IsUnderWater();
        self["swimming"] = player->isSwimming();
        self["controller_owned"] = _actors.contains(name) && _actors[name]->session->GetPlayer() == player;
        self["target_guid"] = std::to_string(player->GetTarget().GetRawValue());
        Json::object result{{"self", self}, {"sequence", sequence}, {"timestamp", timestamp}};
        result["home_bind"] = HomeBindSnapshot(player);
        result["movement_geometry"] = ApproachHazardFacts(KnownApproachHazards(player));
        result["recovery"] = RecoverySnapshot(player);
        result["trade"] = TradeSnapshot(player);
        result["item_use"] = ItemUseSnapshot(player);
        result["cooking"] = CookingSnapshot(player);
        result["feast"] = FeastSnapshot(player);
        result["item_destroy"] = ItemDestroySnapshot(player);
        result["quest_lifecycle"] = QuestLifecycleSnapshot(player);
        result["taxi"] = TaxiSnapshot(player);
        result["bank"] = BankSnapshot(player);
        if (auto actor = _actors.find(player->GetName()); actor != _actors.end())
            result["autorun"] = AutoRunSnapshot(*actor->second);
        uint32 rollTotal = 0;
        Json::array rolls = LootRollSnapshot(player, rollTotal);
        result["loot_rolls_coverage"] = Json::object{{"total", rollTotal}, {"included", rolls.size()},
            {"omitted", rollTotal - uint32(rolls.size())}, {"limit", 16}};
        result["loot_rolls"] = std::move(rolls);
        bool itemUsePending = result.at("item_use").as_object().at("pending").is_object();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto trade = _tradeFrames.find(player->GetSession());
            result["trade_receipt"] = trade != _tradeFrames.end() && !trade->second.receipt.empty()
                ? Json::value(trade->second.receipt) : Json::value(nullptr);
            auto vote = _lootRollReceipts.find(player->GetSession());
            result["loot_roll_receipt"] = vote != _lootRollReceipts.end()
                ? Json::value(vote->second) : Json::value(nullptr);
            auto rollResult = _lootRollResults.find(player->GetSession());
            result["loot_roll_result"] = rollResult != _lootRollResults.end()
                ? Json::value(rollResult->second) : Json::value(nullptr);
        }
        result["pending_loot"] = nullptr;
        if (auto found = _actors.find(name); found != _actors.end() && !found->second->lootId.empty())
        {
            Actor const& actor = *found->second;
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                actor.lootDeadline - std::chrono::steady_clock::now()).count();
            result["pending_loot"] = Json::object{{"request_id", actor.lootId},
                {"target_guid", std::to_string(actor.lootTarget.GetRawValue())},
                {"opening_spell_id", actor.lootSpell}, {"status", "opening"},
                {"remaining_ms", std::max<int64>(0, remaining)}};
        }
        result["protection"] = ProtectionState(player);
        result["party_invite"] = Json::value(nullptr);
        PartyInvite invitation;
        if (PendingPartyInvite(player, invitation))
        {
            std::string leader;
            sCharacterCache->GetCharacterNameByGuid(invitation.leader, leader);
            result["party_invite"] = Json::object{{"pending", true},
                {"inviter_guid", std::to_string(invitation.inviter.GetRawValue())}, {"inviter", invitation.name},
                {"leader_guid", std::to_string(invitation.leader.GetRawValue())}, {"leader", leader}};
        }
        result["party"] = Json::value(nullptr);
        if (Group* group = player->GetGroup())
        {
            Json::array members;
            for (auto const& member : group->GetMemberSlots())
            {
                if (members.size() == MAXRAIDSIZE)
                    break;
                Player* online = ObjectAccessor::FindPlayer(member.guid);
                members.push_back(Json::object{{"guid", std::to_string(member.guid.GetRawValue())},
                    {"name", member.name}, {"online", online && online->IsInWorld()}});
            }
            result["party"] = Json::object{{"leader_guid", std::to_string(group->GetLeaderGUID().GetRawValue())},
                {"leader", group->GetLeaderName()}, {"is_raid", group->isRaidGroup()}, {"members", std::move(members)}};
        }
        float radius = float(std::clamp(Number(request, "radius", 60), 1.0, 90.0));
        auto unitCheck = [player, radius](Unit* unit)
        {
            return unit != player && player->IsWithinDistInMap(unit, radius) && player->CanSeeOrDetect(unit);
        };
        std::list<Unit*> units;
        Acore::UnitListSearcher<decltype(unitCheck)> unitSearch(player, units, unitCheck);
        Cell::VisitObjects(player, unitSearch, radius);
        for (auto const& entry : player->GetMap()->GetPlayers())
            if (Player* other = entry.GetSource(); unitCheck(other))
                units.push_back(other);
        units.sort([player](Unit* a, Unit* b) { return player->GetDistance(a) < player->GetDistance(b); });
        Json::array nearby;
        std::set<ObjectGuid> seen;
        std::map<ObjectGuid, Unit*> observedUnits{{player->GetGUID(), player}};
        for (Unit* unit : units)
        {
            if (!seen.insert(unit->GetGUID()).second)
                continue;
            if (nearby.size() == 64)
                break;
            auto state = UnitState(unit);
            state["distance"] = player->GetDistance(unit);
            AddApproachFacts(player, unit, state);
            AddMailFacts(player, unit, state);
            state["friendly"] = player->IsFriendlyTo(unit);
            state["hostile"] = player->IsHostileTo(unit);
            state["attackable"] = player->IsValidAttackTarget(unit);
            state["line_of_sight"] = player->IsWithinLOSInMap(unit);
            state["within_melee_range"] = player->IsWithinMeleeRange(unit);
            state["lootable"] = unit->IsCreature() && player->isAllowedToLoot(unit->ToCreature());
            if (unit->IsCreature() && unit->HasNpcFlag(UNIT_NPC_FLAG_QUESTGIVER) && !player->IsHostileTo(unit))
                for (auto const& field : QuestRelations(player, unit))
                    state[field.key()] = field.value();
            nearby.push_back(std::move(state));
            observedUnits.emplace(unit->GetGUID(), unit);
        }
        result["nearby_units"] = std::move(nearby);
        ReconcileSellGreys(player);
        result["sell_greys"] = SellGreysSnapshot(player, result.at("nearby_units").as_array());
        std::vector<Unit*> combatTargets = ObservedCombatTargets(player, observedUnits);
        auto objectCheck = [player, radius](GameObject* object)
        {
            return player->IsWithinDistInMap(object, radius) && player->CanSeeOrDetect(object);
        };
        std::list<GameObject*> objects;
        Acore::GameObjectListSearcher<decltype(objectCheck)> objectSearch(player, objects, objectCheck);
        Cell::VisitObjects(player, objectSearch, radius);
        objects.sort([player](GameObject* a, GameObject* b)
        {
            return player->GetDistance(a) < player->GetDistance(b);
        });
        Json::array nearbyObjects;
        for (GameObject* object : objects)
        {
            if (nearbyObjects.size() == 64)
                break;
            Json::object state{{"guid", std::to_string(object->GetGUID().GetRawValue())},
                {"name", object->GetName()}, {"entry", object->GetEntry()}, {"position", PositionOf(object)},
                {"distance", player->GetDistance(object)}, {"type", uint32(object->GetGoType())},
                {"is_questgiver", object->GetGoType() == GAMEOBJECT_TYPE_QUESTGIVER}};
            bool chest = object->GetGoType() == GAMEOBJECT_TYPE_CHEST;
            state["is_chest"] = chest;
            state["spawned"] = object->isSpawned();
            state["selectable"] = !object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE);
            state["interact_in_range"] = chest ? object->IsWithinDistInMap(player)
                : NormalGameObjectUseRange(player, object);
            if (!chest)
                state["interaction_state"] = GameObjectInteractionState(player, object);
            state["line_of_sight"] = player->IsWithinLOSInMap(object);
            state["quest_relevant"] = object->ActivateToQuest(player);
            if (auto semantics = ObjectSemantics(object); !semantics.empty())
                state["object_semantics"] = std::move(semantics);
            SpellInfo const* opening = chest ? object->GetSpellForLock(player) : nullptr;
            state["opening_spell_available"] = opening != nullptr;
            if (opening)
            {
                state["opening_spell_id"] = opening->Id;
                state["opening_spell_name"] = std::string(opening->SpellName[0]).substr(0, 64);
                state["opening_cast_time_ms"] = opening->CalcCastTime(player);
            }
            if (object->GetGoType() == GAMEOBJECT_TYPE_QUESTGIVER)
                for (auto const& field : QuestRelations(player, object))
                    state[field.key()] = field.value();
            AddApproachFacts(player, object, state);
            AddMailFacts(player, object, state);
            nearbyObjects.push_back(std::move(state));
        }
        result["nearby_objects"] = std::move(nearbyObjects);
        if (auto mail = MailSnapshot(player, &result))
            result["mail"] = std::move(*mail);
        AddNearbyTransportFacts(player, radius, result);
        Json::array quests;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            uint32 id = player->GetQuestSlotQuestId(slot);
            if (!id)
                continue;
            Quest const* quest = sObjectMgr->GetQuestTemplate(id);
            Json::array objectives;
            Json::array itemObjectives;
            for (uint8 objective = 0; objective < QUEST_OBJECTIVES_COUNT; ++objective)
            {
                int32 target = quest ? quest->RequiredNpcOrGo[objective] : 0;
                objectives.push_back(Json::object{{"index", objective},
                    {"current", player->GetQuestSlotCounter(slot, objective)},
                    {"required", quest ? quest->RequiredNpcOrGoCount[objective] : 0},
                    {"target_entry", target < 0 ? uint32(-int64(target)) : uint32(target)},
                    {"target_type", target < 0 ? "gameobject" : (target > 0 ? "creature" : "none")},
                    {"text", quest ? quest->ObjectiveText[objective] : ""}});
            }
            if (quest)
                for (uint8 objective = 0; objective < QUEST_ITEM_OBJECTIVES_COUNT; ++objective)
                    if (quest->RequiredItemId[objective])
                    {
                        ItemTemplate const* item = sObjectMgr->GetItemTemplate(quest->RequiredItemId[objective]);
                        itemObjectives.push_back(Json::object{{"item_id", quest->RequiredItemId[objective]},
                            {"name", item ? item->Name1 : ""},
                            {"current", player->GetItemCount(quest->RequiredItemId[objective])},
                            {"required", quest->RequiredItemCount[objective]}});
                    }
            quests.push_back(Json::object{{"id", id}, {"title", quest ? quest->GetTitle() : ""},
                {"status", uint32(player->GetQuestStatus(id))},
                {"status_name", QuestStatusName(player->GetQuestStatus(id))},
                {"complete", player->GetQuestStatus(id) == QUEST_STATUS_COMPLETE},
                {"objectives", std::move(objectives)},
                {"item_objectives", std::move(itemObjectives)}, {"details", quest ? quest->GetDetails() : ""},
                {"objective_text", quest ? quest->GetObjectives() : ""}});
            for (auto const& field : QuestCompletionFacts(player, id))
                quests.back().as_object()[field.key()] = field.value();
        }
        result["quests"] = std::move(quests);
        Json::array inventory;
        Json::array equipment;
        Json::array index;
        auto addItem = [&inventory, &equipment, &index, player, itemUsePending](Item* item, uint8 bag, uint8 slot)
        {
            if (!item || inventory.size() >= 200)
                return;
            Json::object facts = ItemFacts(player, item->GetTemplate(), item);
            FenceItemUseFacts(facts, itemUsePending);
            inventory.emplace_back(facts);
            index.emplace_back(Json::object{{"guid", std::to_string(item->GetGUID().GetRawValue())},
                {"entry", item->GetEntry()}, {"name", item->GetTemplate()->Name1}, {"count", item->GetCount()},
                {"bag", bag}, {"slot", slot}, {"equipped", Player::IsEquipmentPos(item->GetPos())},
                {"quality", item->GetTemplate()->Quality}, {"is_quest", item->GetTemplate()->Class == ITEM_CLASS_QUEST
                    || player->HasQuestForItem(item->GetEntry())}});
            if (Player::IsEquipmentPos(item->GetPos()))
            {
                facts["equipment_slot"] = slot;
                equipment.emplace_back(std::move(facts));
            }
        };
        for (uint8 slot = 0; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            addItem(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot), INVENTORY_SLOT_BAG_0, slot);
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    addItem(container->GetItemByPos(uint8(slot)), bag, uint8(slot));
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < INVENTORY_SLOT_BAG_END; ++slot)
            if (!player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                equipment.emplace_back(Json::object{{"equipment_slot", slot},
                    {"slot_name", EquipmentSlotName(slot)}, {"empty", true}});
        std::sort(equipment.begin(), equipment.end(), [](Json::value const& a, Json::value const& b)
        {
            return Unsigned(a.as_object(), "equipment_slot") < Unsigned(b.as_object(), "equipment_slot");
        });
        result["inventory"] = std::move(inventory);
        result["inventory_index"] = std::move(index);
        result["equipment"] = std::move(equipment);
        result["bag_capacity"] = BagCapacity(player);
        result["inspected_item"] = nullptr;
        if (auto actor = _actors.find(name); actor != _actors.end() && actor->second->inspectedItem)
            if (Item* item = player->GetItemByGuid(actor->second->inspectedItem); CarriedItem(player, item))
            {
                Json::object facts = ItemFacts(player, item->GetTemplate(), item);
                FenceItemUseFacts(facts, itemUsePending);
                result["inspected_item"] = std::move(facts);
            }
        result["vendor"] = CommerceSnapshot(player, false);
        result["trainer"] = CommerceSnapshot(player, true);
        Json::array buyback;
        if (auto const& vendor = result.at("vendor"); vendor.is_object()
            && vendor.as_object().at("available").as_bool())
            for (uint32 slot = BUYBACK_SLOT_START; slot < BUYBACK_SLOT_END; ++slot)
                if (Item* item = player->GetItemFromBuyBackSlot(slot))
                {
                    Json::object row = ItemFacts(player, item->GetTemplate(), item);
                    row["buyback_slot"] = slot;
                    row["price"] = player->GetUInt32Value(PLAYER_FIELD_BUYBACK_PRICE_1 + slot - BUYBACK_SLOT_START);
                    buyback.emplace_back(std::move(row));
                }
        result["buyback"] = std::move(buyback);
        Json::array spells;
        Json::array cooldowns;
        std::vector<SpellInfo const*> knownSpells;
        for (auto const& [id, learned] : player->GetSpellMap())
        {
            if (learned->State == PLAYERSPELL_REMOVED || !learned->Active || !player->HasSpell(id))
                continue;
            SpellInfo const* info = sSpellMgr->GetSpellInfo(id);
            if (!info || info->IsPassive())
                continue;
            if (knownSpells.size() == 256)
                break;
            knownSpells.push_back(info);
        }
        std::set<uint32> checkedCombatSpells;
        for (SpellInfo const* info : knownSpells)
        {
            bool healing = HealingSpellEffect(info);
            std::string mode = CombatSpellTargetMode(info);
            if (!player->HasActiveSpell(info->Id) || info->HasEffect(SPELL_EFFECT_DUEL)
                || (info->IsPositive() && !healing) || (mode != "unit" && !(mode == "self" && healing)))
                continue;
            checkedCombatSpells.insert(info->Id);
            if (checkedCombatSpells.size() > 32)
                checkedCombatSpells.erase(std::prev(checkedCombatSpells.end()));
        }
        for (SpellInfo const* info : knownSpells)
        {
            uint32 id = info->Id;
            uint32 delay = player->GetSpellHistory()->GetRemainingCooldown(info);
            Json::object facts{{"id", id}, {"name", info->SpellName[0]}, {"cooldown_ms", delay}};
            if (auto buff = BuffSpellFacts(player, info))
                facts["buff"] = std::move(*buff);
            facts["combat"] = CombatSpellFacts(player, info, combatTargets, checkedCombatSpells.contains(id));
            spells.emplace_back(std::move(facts));
            if (delay)
                cooldowns.push_back(Json::object{{"spell_id", id}, {"remaining_ms", delay}});
        }
        result["spells"] = std::move(spells);
        result["cooldowns"] = std::move(cooldowns);
        Json::array gossip;
        if (player->PlayerTalkClass)
        {
            GossipMenu const& gossipMenu = player->PlayerTalkClass->GetGossipMenu();
            result["gossip"] = Json::object{{"target_guid", std::to_string(gossipMenu.GetSenderGUID().GetRawValue())},
                {"menu_id", gossipMenu.GetMenuId()}};
            for (auto const& [id, item] : player->PlayerTalkClass->GetGossipMenu().GetMenuItems())
                gossip.push_back(Json::object{{"id", id}, {"text", item.Message},
                    {"coded", item.IsCoded}, {"cost", item.BoxMoney}, {"option_id", id},
                    {"option_type", item.OptionType},
                    {"is_spirit_healer", item.OptionType == GOSSIP_OPTION_SPIRITHEALER},
                    {"menu_id", gossipMenu.GetMenuId()},
                    {"target_guid", std::to_string(gossipMenu.GetSenderGUID().GetRawValue())}});
        }
        result["gossip_options"] = std::move(gossip);
        result["available_quests"] = QuestMenuSnapshot(player);
        result["quest_dialog"] = QuestDialogSnapshot(player);
        Json::array events;
        double cursor = Number(request, "since", Number(request, "after_event_id"));
        if (cursor < 0 || cursor > 9007199254740991.0 || std::floor(cursor) != cursor)
            return Error(request, "invalid_cursor", "Event cursor must be an integer from 0 through 2^53-1");
        uint64 since = uint64(cursor);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _events.find(player->GetGUID());
            if (found != _events.end())
                for (auto const& event : found->second)
                    if (event.at("id").to_number<uint64>() > since && events.size() < 64)
                        events.push_back(event);
            result["event_cursor"] = events.empty() ? since : events.back().as_object().at("id").to_number<uint64>();
        }
        result["events"] = std::move(events);
        // Guard telemetry has its own bounded stream and does not become a chat/attention event.
        Json::array guardEvents;
        uint64 guardCursor = 0;
        uint64 guardTotal = 0;
        uint64 guardSuppressed = 0;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _guardTelemetry.find(player->GetGUID());
            if (found != _guardTelemetry.end())
            {
                for (auto const& event : found->second.events)
                    guardEvents.push_back(event);
                guardCursor = found->second.events.empty() ? 0
                    : found->second.events.back().at("id").to_number<uint64>();
                guardTotal = found->second.window.Total();
                guardSuppressed = found->second.window.Suppressed();
            }
        }
        result["guard_interventions"] = std::move(guardEvents);
        result["guard_event_cursor"] = guardCursor;
        result["guard_intervention_total"] = guardTotal;
        result["guard_intervention_suppressed"] = guardSuppressed;
        result["bounds"] = Json::object{{"radius", radius}, {"nearby_units", 64},
            {"nearby_objects", 64}, {"spells", 256}, {"inventory", 200}, {"inventory_index", 200}, {"events", 64},
            {"equipment", 23}, {"vendor_page", 24}, {"trainer_page", 24}, {"trainer_cached_rows", 1024},
            {"quest_menu", 64}, {"quest_choice_rewards", QUEST_REWARD_CHOICES_COUNT},
            {"quest_fixed_rewards", QUEST_REWARDS_COUNT}, {"quest_dialog_text", 4096},
            {"party_members", MAXRAIDSIZE}, {"guard_interventions", 64}, {"loot_rolls", 16}};
        return Response(request, true, std::move(result));
    }

    Json::object CommerceResult(Json::object const& request, Player* player, uint32 before,
        Json::object result)
    {
        uint32 after = player->GetMoney();
        result["money_before"] = before;
        result["money_after"] = after;
        result["spent"] = before > after ? before - after : 0;
        result["received"] = after > before ? after - before : 0;
        result["request_id"] = Text(request, "id");
        return Response(request, true, std::move(result));
    }

    void OpenCommerce(WorldSession* session, ObjectGuid npc, bool trainer)
    {
        if (trainer)
        {
            WorldPackets::NPC::Hello packet{WorldPacket(CMSG_TRAINER_LIST, 8)};
            packet.Unit = npc;
            session->HandleTrainerListOpcode(packet);
        }
        else
        {
            CommerceMenu current = CommerceMenuFor(session, false);
            if (current.source == npc && session->GetCurrentVendor()
                && std::chrono::steady_clock::now() - current.opened < std::chrono::minutes(2))
            {
                // A normal gossip script may have opened a virtual vendor catalog on this NPC.
                session->SendListInventory(npc, session->GetCurrentVendor());
                return;
            }
            WorldPackets::Item::ListInventory packet{WorldPacket(CMSG_LIST_INVENTORY, 8)};
            packet.VendorGuid = npc;
            session->HandleListInventoryOpcode(packet);
        }
    }

    void CaptureInnBindPacket(WorldSession* session, WorldPacket const& packet)
    {
        InnBindPacketContext* context = CurrentInnBindPacket;
        Player* player = session->GetPlayer();
        if (!context || context->session != session || !player || !CurrentGuardAction
            || CurrentGuardAction->action != "gossip_select"
            || !context->protocol.Matches(CurrentGuardAction->owner.GetRawValue(), CurrentGuardAction->request)
            || player->GetGUID().GetRawValue() != context->protocol.owner
            || std::chrono::steady_clock::now() > context->expires)
            return;
        WorldPacket copy(packet);
        if (packet.GetOpcode() == SMSG_BINDER_CONFIRM && packet.size() == 8)
        {
            ObjectGuid target;
            copy >> target;
            context->protocol.Confirm(player->GetGUID().GetRawValue(), CurrentGuardAction->request,
                target.GetRawValue());
        }
        else if (packet.GetOpcode() == SMSG_BINDPOINTUPDATE && packet.size() == 20)
        {
            InnBindPoint observed;
            copy >> observed.x >> observed.y >> observed.z >> observed.map >> observed.area;
            InnBindPoint current{player->m_homebindMapId, player->m_homebindAreaId,
                player->m_homebindX, player->m_homebindY, player->m_homebindZ};
            context->protocol.ObserveUpdate(player->GetGUID().GetRawValue(), CurrentGuardAction->request,
                observed, current);
        }
    }

    Json::object InnBindGossipAction(Json::object const& request, Actor& actor, Player* player,
        ObjectGuid target, uint32 menuId, uint32 optionId, uint32 beforeMoney)
    {
        if (CurrentInnBindPacket || !CommerceNpc(player, target, UNIT_NPC_FLAG_INNKEEPER)
            || player->GetMap()->Instanceable() || !player->PlayerTalkClass->GetGossipMenu().GetItemData(optionId))
            return Error(request, "invalid_innkeeper", "Binding requires the current ordinary innkeeper option");
        uint32 map = player->GetMapId();
        uint32 instance = player->GetInstanceId();
        InnBindPacketContext context{actor.session.get(),
            {player->GetGUID().GetRawValue(), target.GetRawValue(), Text(request, "id")},
            std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        InnBindPacketScope scope(context);
        auto outcome = [&](char const* status, char const* phase, char const* reason)
        {
            Json::object result{{"status", status}, {"phase", phase}, {"operation", "inn_bind"},
                {"target_guid", std::to_string(target.GetRawValue())}, {"menu_id", menuId}, {"option_id", optionId},
                {"confirmation_observed", context.protocol.confirmed},
                {"activation_submitted", context.protocol.activated},
                {"bindpoint_update_observed", context.protocol.updated},
                {"outcome_uncertain", std::string_view(status) == "unknown"},
                {"pending", false}, {"terminal", true}, {"reason", reason}};
            Player* current = actor.session->GetPlayer();
            if (current && current->GetGUID().GetRawValue() == context.protocol.owner)
            {
                result["home_bind"] = HomeBindSnapshot(current);
                return CommerceResult(request, current, beforeMoney, std::move(result));
            }
            result["request_id"] = context.protocol.request;
            result["home_bind"] = nullptr;
            return Response(request, true, std::move(result));
        };
        // Only this exact selected option may produce an activatable confirmation.
        WorldPacket select(CMSG_GOSSIP_SELECT_OPTION, 16);
        select << target << menuId << optionId;
        try
        {
            actor.session->HandleGossipSelectOptionOpcode(select);
            if (!context.protocol.confirmed)
                return outcome("unknown", "confirmation_missing", "inn_bind_confirmation_not_observed");
            Player* current = actor.session->GetPlayer();
            bool eligible = current && current->GetGUID().GetRawValue() == context.protocol.owner
                && current->IsInWorld() && current->IsAlive() && !current->IsBeingTeleported()
                && current->GetMapId() == map && current->GetInstanceId() == instance
                && !current->GetMap()->Instanceable() && CommerceNpc(current, target, UNIT_NPC_FLAG_INNKEEPER)
                && current->PlayerTalkClass;
            if (eligible)
            {
                GossipMenu const& menu = current->PlayerTalkClass->GetGossipMenu();
                GossipMenuItem const* option = menu.GetItem(optionId);
                eligible = !menu.GetSenderGUID() && menu.GetMenuId() == menuId && option && !option->IsCoded
                    && option->OptionType == GOSSIP_OPTION_INNKEEPER && menu.GetItemData(optionId)
                    && std::chrono::steady_clock::now() <= context.expires;
            }
            WorldPacket activate(CMSG_BINDER_ACTIVATE, 8);
            activate << target;
            if (!context.protocol.ReserveActivation(eligible))
                return outcome("unknown", "cancelled_before_activation", "inn_bind_context_changed_or_expired");
            // Reserve immediately before dispatch; packet hooks only observe.
            actor.session->HandleBinderActivateOpcode(activate);
            current = actor.session->GetPlayer();
            if (!context.protocol.updated || !current || current->GetGUID().GetRawValue() != context.protocol.owner)
                return outcome("unknown", "result_unconfirmed", "inn_bind_result_unconfirmed");
            InnBindPoint home{current->m_homebindMapId, current->m_homebindAreaId,
                current->m_homebindX, current->m_homebindY, current->m_homebindZ};
            if (home.map != map || !InnBindPointMatches(context.protocol.updatePoint, home)
                || !MapMgr::IsValidMapCoord(home.map, home.x, home.y, home.z))
                return outcome("unknown", "result_unconfirmed", "inn_bind_current_point_not_verified");
            return outcome("completed", "bindpoint_updated", "");
        }
        catch (...)
        {
            // A dispatched handler may have changed state before throwing. Cache uncertainty under this UUID.
            return outcome("unknown", "handler_exception", "inn_bind_handler_result_unconfirmed");
        }
    }

    void LoadSellGreysReceipts()
    {
        if (_sellGreysFile.empty())
        {
            _sellGreysJournalHealthy = false;
            return;
        }
        std::error_code error;
        bool exists = std::filesystem::exists(_sellGreysFile, error);
        if (error || (exists && (!std::filesystem::is_regular_file(_sellGreysFile, error)
            || std::filesystem::is_symlink(_sellGreysFile, error)
            || std::filesystem::file_size(_sellGreysFile, error) > 268435456 || error)))
        {
            _sellGreysJournalHealthy = false;
            return;
        }
        if (!exists)
            return;
        try
        {
            std::ifstream input(_sellGreysFile);
            std::string line;
            while (std::getline(input, line))
            {
                if (line.empty())
                    continue;
                if (line.size() > 262144)
                    throw std::runtime_error("Sale receipt exceeds bounds");
                Json::object receipt = Json::parse(line).as_object();
                std::string id = Text(receipt, "request_id");
                std::string status = Text(receipt, "status");
                ObjectGuid owner(GuidNumber(receipt, "actor_guid"));
                if (id.empty() || id.size() > 128 || !owner || Text(receipt, "character").empty()
                    || Text(receipt, "scope") != "native_sell_greys_v1"
                    || Text(receipt, "action_type") != "sell_greys"
                    || !receipt.at("attempted_action").is_object()
                    || Text(receipt.at("attempted_action").as_object(), "type") != "sell_greys"
                    || receipt.at("attempted_action").as_object().size() != 2
                    || Text(receipt.at("attempted_action").as_object(), "target_guid")
                        != Text(receipt, "target_guid")
                    || !receipt.at("results").is_array()
                    || receipt.at("results").as_array().size() > SellGreysMaxStacks
                    || (status != "accepted" && status != "unknown" && status != "completed" && status != "failed")
                    || !receipt.at("pending").is_bool() || !receipt.at("outcome_uncertain").is_bool()
                    || (_sellGreysReceipts.size() >= 4096 && !_sellGreysReceipts.contains(id)))
                    throw std::runtime_error("Invalid sale receipt identity");
                for (char const* field : {"partial", "fenced", "executed", "dispatched"})
                    if (!receipt.at(field).is_bool())
                        throw std::runtime_error("Invalid sale receipt flags");
                for (char const* field : {"eligible_stacks", "attempted_stacks", "sold_stacks", "sold_items",
                    "remaining_eligible_stacks", "money_before", "money_after", "received", "results_base"})
                {
                    auto const& value = receipt.at(field);
                    if (!value.is_uint64() && !(value.is_int64() && value.as_int64() >= 0))
                        throw std::runtime_error("Invalid sale receipt counts");
                }
                if (Unsigned(receipt, "attempted_stacks") > SellGreysMaxStacks
                    || Unsigned(receipt, "sold_stacks") > Unsigned(receipt, "attempted_stacks")
                    || Unsigned(receipt, "attempted_stacks") > Unsigned(receipt, "eligible_stacks"))
                    throw std::runtime_error("Sale receipt counts exceed bounds");
                uint64 base = Unsigned(receipt, "results_base", 0, SellGreysMaxStacks);
                auto previous = _sellGreysReceipts.find(id);
                Json::array results;
                if (previous != _sellGreysReceipts.end())
                {
                    if (previous->second.at("attempted_action") != receipt.at("attempted_action")
                        || Text(previous->second, "actor_guid") != Text(receipt, "actor_guid")
                        || Text(previous->second, "character") != Text(receipt, "character"))
                        throw std::runtime_error("Sale receipt identity changed");
                    results = previous->second.at("results").as_array();
                }
                if (base != results.size() || base + receipt.at("results").as_array().size() > SellGreysMaxStacks)
                    throw std::runtime_error("Sale receipt result sequence changed");
                for (auto const& value : receipt.at("results").as_array())
                    results.emplace_back(value);
                receipt["results"] = std::move(results);
                receipt.erase("results_base");
                if (status == "accepted")
                {
                    // No world-thread handler survives a server restart. A dispatch marker
                    // remains uncertain; a saved between-item checkpoint has known partial work.
                    bool dispatch = receipt.if_contains("pending_item") && receipt.at("pending_item").is_object();
                    receipt["status"] = dispatch ? "unknown" : "completed";
                    receipt["pending"] = dispatch;
                    receipt["fenced"] = dispatch;
                    receipt["outcome_uncertain"] = dispatch;
                    receipt["partial"] = true;
                    receipt["reason"] = dispatch ? "interrupted_during_sale" : "interrupted_between_sales";
                }
                _sellGreysReceipts[id] = std::move(receipt);
                _sellGreysLatest[owner] = id;
            }
            if (!input.eof())
                _sellGreysJournalHealthy = false;
        }
        catch (std::exception const&)
        {
            _sellGreysJournalHealthy = false;
        }
    }

    bool PersistSellGreys(Json::object const& receipt)
    {
        if (!_sellGreysJournalHealthy)
            return false;
        try
        {
            Json::object record = receipt;
            std::size_t base = 0;
            auto const& results = receipt.at("results").as_array();
            if (auto previous = _sellGreysReceipts.find(Text(receipt, "request_id"));
                previous != _sellGreysReceipts.end())
            {
                auto const& known = previous->second.at("results").as_array();
                base = known.size();
                if (base > results.size() || !std::equal(known.begin(), known.end(), results.begin()))
                    throw std::runtime_error("Sale result prefix changed");
            }
            Json::array appended;
            for (std::size_t index = base; index < results.size(); ++index)
                appended.emplace_back(results[index]);
            record["results_base"] = base;
            record["results"] = std::move(appended);
            std::string data = Json::serialize(record) + '\n';
            std::error_code error;
            bool exists = std::filesystem::exists(_sellGreysFile, error);
            if (error || data.size() > 262144 || (exists
                && (std::filesystem::is_symlink(_sellGreysFile, error)
                    || !std::filesystem::is_regular_file(_sellGreysFile, error)
                    || std::filesystem::file_size(_sellGreysFile, error) + data.size() > 268435456 || error)))
                throw std::runtime_error("Sale receipt journal unavailable or full");
            std::ofstream output(_sellGreysFile, std::ios::app | std::ios::binary);
            output << data;
            output.flush();
            if (!output)
                throw std::runtime_error("Sale receipt was not saved");
            _sellGreysReceipts[Text(receipt, "request_id")] = receipt;
            _sellGreysLatest[ObjectGuid(GuidNumber(receipt, "actor_guid"))] = Text(receipt, "request_id");
            return true;
        }
        catch (std::exception const&)
        {
            _sellGreysJournalHealthy = false;
            return false;
        }
    }

    std::optional<Json::object> SellGreysReceipt(std::string const& id, std::string const& name)
    {
        auto found = _sellGreysReceipts.find(id);
        if (found == _sellGreysReceipts.end()
            || (!name.empty() && Text(found->second, "character") != name))
            return std::nullopt;
        return found->second;
    }

    std::string PendingSellGreys(Player* player)
    {
        auto latest = _sellGreysLatest.find(player->GetGUID());
        if (latest == _sellGreysLatest.end())
            return "";
        auto found = _sellGreysReceipts.find(latest->second);
        return found != _sellGreysReceipts.end()
            && (Text(found->second, "status") == "unknown" || found->second.at("pending").as_bool())
            ? found->first : "";
    }

    std::optional<std::set<uint32>> ProtectedGreySaleItems(Player* player)
    {
        std::set<uint32> result;
        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            if (uint32 id = player->GetQuestSlotQuestId(slot))
            {
                Quest const* quest = sObjectMgr->GetQuestTemplate(id);
                if (!quest)
                    return std::nullopt;
                for (uint32 item : quest->RequiredItemId)
                    if (item)
                        result.insert(item);
                if (quest->GetSrcItemId())
                    result.insert(quest->GetSrcItemId());
            }
        // Currency items may themselves be poor quality. Preserve every known
        // extended-cost currency, not only the current page of a vendor menu.
        if (!_sellGreysCurrenciesLoaded)
        {
            for (uint32 row = 0; row < sItemExtendedCostStore.GetNumRows(); ++row)
                if (ItemExtendedCostEntry const* cost = sItemExtendedCostStore.LookupEntry(row))
                    for (uint32 item : cost->reqitem)
                        if (item)
                            _sellGreysCurrencies.insert(item);
            _sellGreysCurrenciesLoaded = true;
        }
        result.insert(_sellGreysCurrencies.begin(), _sellGreysCurrencies.end());
        return result;
    }

    bool GreySaleItem(Player* player, Item* item, std::set<uint32> const& protectedItems)
    {
        ItemTemplate const* info = item ? item->GetTemplate() : nullptr;
        if (!info)
            return false;
        return GreySaleEligible({info->Quality, item->GetCount(), info->SellPrice,
            CarriedItem(player, item), Player::IsEquipmentPos(item->GetPos()),
            item->IsBag() || info->Class == ITEM_CLASS_CONTAINER || info->Class == ITEM_CLASS_QUIVER,
            info->Class == ITEM_CLASS_QUEST || info->Bonding == BIND_QUEST_ITEM
                || player->HasQuestForItem(info->ItemId),
            info->StartQuest != 0, protectedItems.contains(info->ItemId), item->IsInTrade(), item->IsWrapped(),
            player->GetLootGUID() == item->GetGUID(), item->IsRefundable()});
    }

    std::vector<std::tuple<ObjectGuid, uint32, uint32>> GreySaleCandidates(Player* player)
    {
        std::vector<std::tuple<ObjectGuid, uint32, uint32>> result;
        auto protectedItems = ProtectedGreySaleItems(player);
        if (!protectedItems)
            return result;
        auto add = [&](Item* item)
        {
            if (GreySaleItem(player, item, *protectedItems))
                result.emplace_back(item->GetGUID(), item->GetEntry(), item->GetCount());
        };
        for (uint8 slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
            add(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
            if (Bag* container = player->GetBagByPos(bag))
                for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                    add(container->GetItemByPos(uint8(slot)));
        return result;
    }

    std::string GreySaleReadiness(Player* player)
    {
        if (!_sellGreysJournalHealthy)
            return "sell_greys_journal_unavailable";
        if (_sellGreysReceipts.size() >= 4096)
            return "sell_greys_receipt_limit";
        if (!player->IsAlive() || player->m_mover != player || player->IsBeingTeleported())
            return "character_not_ready";
        if (player->IsInCombat() || player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty())
            return "combat_or_cast_in_progress";
        if (player->GetTradeData())
            return "trade_active";
        if (!PendingSellGreys(player).empty())
            return "sell_greys_unresolved";
        if (!ProtectedGreySaleItems(player))
            return "quest_requirements_unavailable";
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto session = player->GetSession();
        if (_itemUses.contains(session) || _cookingCrafts.contains(session) || _cookingBooks.contains(session)
            || _openingLoot.contains(session) || _feastPending.contains(session))
            return "inventory_operation_pending";
        if (auto found = _itemDestroyReceipts.find(player->GetGUID()); found != _itemDestroyReceipts.end()
            && Text(found->second, "status") == "unknown")
            return "inventory_operation_uncertain";
        return "";
    }

    Json::object SellGreysSnapshot(Player* player, Json::array const& nearby)
    {
        auto candidates = GreySaleCandidates(player);
        uint64 items = 0;
        for (auto const& row : candidates)
            items += std::get<2>(row);
        std::string reason = GreySaleReadiness(player);
        Json::array vendors;
        for (auto const& value : nearby)
        {
            auto const& unit = value.as_object();
            auto vendor = unit.if_contains("is_vendor");
            if (!vendor || !vendor->is_bool() || !vendor->as_bool())
                continue;
            ObjectGuid target(GuidNumber(unit, "guid"));
            Json::array reasons;
            if (!reason.empty())
                reasons.emplace_back(reason);
            if (!CommerceNpc(player, target, UNIT_NPC_FLAG_VENDOR))
                reasons.emplace_back("vendor_not_in_interaction_range");
            bool ready = reasons.empty();
            Json::object row{{"target_guid", Text(unit, "guid")}, {"name", Text(unit, "name")},
                {"distance", unit.at("distance")}, {"ready", ready}, {"reasons", std::move(reasons)},
                {"next_action", ready ? Json::value(Json::object{{"type", "sell_greys"},
                    {"target_guid", Text(unit, "guid")}}) : Json::value(nullptr)}};
            vendors.emplace_back(std::move(row));
            if (vendors.size() == 8)
                break;
        }
        Json::object result{{"scope", "native_sell_greys_v1"}, {"supported", true},
            {"eligible_stacks", candidates.size()}, {"eligible_items", items},
            {"max_stacks_per_action", SellGreysMaxStacks}, {"journal_healthy", _sellGreysJournalHealthy},
            {"blocked_by_unknown", !PendingSellGreys(player).empty()}, {"vendors", std::move(vendors)},
            {"last_receipt", nullptr}};
        if (auto latest = _sellGreysLatest.find(player->GetGUID()); latest != _sellGreysLatest.end())
            if (auto found = _sellGreysReceipts.find(latest->second); found != _sellGreysReceipts.end())
            {
                result["last_receipt"] = found->second;
            }
        return result;
    }

    GreySaleOutcome GreySalePostcondition(Player* player, Json::object const& pending, Json::object& outcome)
    {
        ObjectGuid source(GuidNumber(pending, "item_guid"));
        uint32 entry = uint32(Unsigned(pending, "item_id"));
        uint32 count = uint32(Unsigned(pending, "requested_count"));
        Item* carried = player->GetItemByGuid(source);
        bool inInventory = CarriedItem(player, carried);
        uint32 after = inInventory ? carried->GetCount() : 0;
        uint32 price = 0;
        bool buyback = false;
        for (uint32 slot = BUYBACK_SLOT_START; slot < BUYBACK_SLOT_END; ++slot)
            if (Item* item = player->GetItemFromBuyBackSlot(slot); item && item->GetGUID() == source
                && item->GetEntry() == entry && item->GetCount() == count)
            {
                buyback = true;
                price = player->GetUInt32Value(PLAYER_FIELD_BUYBACK_PRICE_1 + slot - BUYBACK_SLOT_START);
                break;
            }
        uint32 money = player->GetMoney();
        uint32 beforeMoney = uint32(Unsigned(pending, "money_before"));
        uint32 entryAfter = player->GetItemCount(entry, false);
        auto state = ClassifyGreySale(count, uint32(Unsigned(pending, "count_before")), after,
            uint32(Unsigned(pending, "entry_count_before")), entryAfter, beforeMoney, money,
            inInventory, buyback, price);
        outcome = pending;
        outcome["count_after"] = after;
        outcome["entry_count_after"] = entryAfter;
        outcome["money_after"] = money;
        outcome["status"] = state == GreySaleOutcome::Sold ? "completed"
            : state == GreySaleOutcome::Unchanged ? "failed" : "unknown";
        outcome["sold_count"] = state == GreySaleOutcome::Sold ? Json::value(count)
            : state == GreySaleOutcome::Unchanged ? Json::value(0) : Json::value(nullptr);
        outcome["received"] = state == GreySaleOutcome::Sold ? money - beforeMoney : 0;
        outcome["reason"] = state == GreySaleOutcome::Sold ? "normal_vendor_sale_verified"
            : state == GreySaleOutcome::Unchanged ? "normal_vendor_sale_not_applied" : "sale_outcome_unconfirmed";
        return state;
    }

    void ReconcileSellGreys(Player* player)
    {
        std::string id = PendingSellGreys(player);
        if (id.empty() || !_sellGreysJournalHealthy)
            return;
        Json::object receipt = _sellGreysReceipts.at(id);
        auto pending = receipt.if_contains("pending_item");
        if (!pending || !pending->is_object())
            return;
        Json::object outcome;
        auto state = GreySalePostcondition(player, pending->as_object(), outcome);
        if (state == GreySaleOutcome::Unknown)
            return;
        auto& results = receipt.at("results").as_array();
        uint64 index = Unsigned(pending->as_object(), "result_index", 0, SellGreysMaxStacks);
        if (index > results.size() || index + 1 < results.size())
            return;
        if (index < results.size() && results[index] != outcome)
            return;
        bool append = index == results.size();
        if (append)
            results.emplace_back(outcome);
        if (append && state == GreySaleOutcome::Sold)
        {
            receipt["sold_stacks"] = Unsigned(receipt, "sold_stacks") + 1;
            receipt["sold_items"] = Unsigned(receipt, "sold_items") + Unsigned(outcome, "sold_count");
            receipt["received"] = Unsigned(receipt, "received") + Unsigned(outcome, "received");
            receipt["executed"] = true;
        }
        receipt["pending_item"] = nullptr;
        receipt["status"] = "completed";
        receipt["pending"] = false;
        receipt["fenced"] = false;
        receipt["outcome_uncertain"] = false;
        receipt["partial"] = Unsigned(receipt, "sold_stacks") != Unsigned(receipt, "eligible_stacks");
        receipt["reason"] = "original_partial_batch_reconciled";
        receipt["money_after"] = player->GetMoney();
        receipt["bag_capacity_after"] = BagCapacity(player);
        receipt["remaining_eligible_stacks"] = GreySaleCandidates(player).size();
        PersistSellGreys(receipt);
    }

    Json::object SellGreysAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        std::string id = Text(request, "id");
        std::string targetText = Text(action, "target_guid");
        ObjectGuid target(GuidNumber(action, "target_guid"));
        if (action.size() != 2 || Text(action, "type") != "sell_greys" || !target
            || targetText != std::to_string(target.GetRawValue()))
            return Error(request, "invalid_sell_greys", "Use exactly type and the current vendor target_guid");
        ReconcileSellGreys(player);
        if (auto existing = SellGreysReceipt(id, player->GetName()))
        {
            if (existing->at("attempted_action").as_object() != action
                || GuidNumber(*existing, "actor_guid") != player->GetGUID().GetRawValue())
                return Error(request, "id_conflict", "Original sale UUID has another action identity");
            return Response(request, true, *existing);
        }
        if (std::string reason = GreySaleReadiness(player); !reason.empty())
        {
            auto response = Error(request, reason.c_str(),
                "Observe the current sell_greys readiness and original receipt");
            if (std::string pending = PendingSellGreys(player); !pending.empty())
                response["result"] = _sellGreysReceipts.at(pending);
            return response;
        }
        if (!CommerceNpc(player, target, UNIT_NPC_FLAG_VENDOR))
            return Error(request, "invalid_service_npc", "Use a nearby visible vendor within normal interaction range");
        CommerceMenu menu;
        if (!CommerceMenuCurrent(player, target, false, menu))
        {
            OpenCommerce(actor.session.get(), target, false);
            if (!CommerceMenuCurrent(player, target, false, menu))
                return Error(request, "service_unavailable", "The normal handler did not open this vendor");
        }
        auto candidates = GreySaleCandidates(player);
        ObjectGuid owner = player->GetGUID();
        Json::object receipt{{"scope", "native_sell_greys_v1"}, {"action_type", "sell_greys"},
            {"request_id", id}, {"actor_guid", std::to_string(owner.GetRawValue())},
            {"character", player->GetName()}, {"target_guid", targetText}, {"attempted_action", action},
            {"status", "accepted"}, {"partial", false}, {"pending", true}, {"fenced", true},
            {"outcome_uncertain", false}, {"dispatched", false}, {"executed", false},
            {"eligible_stacks", candidates.size()}, {"attempted_stacks", 0}, {"sold_stacks", 0},
            {"sold_items", 0}, {"remaining_eligible_stacks", candidates.size()},
            {"money_before", player->GetMoney()}, {"money_after", player->GetMoney()}, {"received", 0},
            {"bag_capacity_before", BagCapacity(player)}, {"bag_capacity_after", BagCapacity(player)},
            {"results", Json::array{}}, {"pending_item", nullptr}, {"reason", ""}};
        if (!PersistSellGreys(receipt))
            return Error(request, "sell_greys_journal_unavailable",
                "No sale was dispatched; receipt intent could not be saved");
        bool unknown = false;
        Json::object lastPending;
        try
        {
            for (auto const& [guid, entry, count] : candidates)
            {
                if (Unsigned(receipt, "attempted_stacks") == SellGreysMaxStacks)
                {
                    receipt["reason"] = "batch_stack_limit";
                    break;
                }
                player = actor.session->GetPlayer();
                if (!player || player->GetGUID() != owner || !player->IsInWorld())
                {
                    receipt["reason"] = "actor_changed_before_next_sale";
                    break;
                }
                if (player->IsInCombat() || player->GetTradeData()
                    || !CommerceNpc(player, target, UNIT_NPC_FLAG_VENDOR)
                    || !CommerceMenuCurrent(player, target, false, menu))
                {
                    receipt["reason"] = "vendor_or_actor_changed_before_next_sale";
                    break;
                }
                auto protectedItems = ProtectedGreySaleItems(player);
                Item* item = player->GetItemByGuid(guid);
                if (!protectedItems || !GreySaleItem(player, item, *protectedItems)
                    || item->GetEntry() != entry || item->GetCount() != count)
                {
                    receipt["reason"] = "inventory_changed_before_next_sale";
                    break;
                }
                Json::object pending{{"item_guid", std::to_string(guid.GetRawValue())}, {"item_id", entry},
                    {"requested_count", count}, {"count_before", count},
                    {"entry_count_before", player->GetItemCount(entry, false)}, {"money_before", player->GetMoney()},
                    {"result_index", receipt.at("results").as_array().size()}};
                lastPending = pending;
                receipt["pending_item"] = pending;
                receipt["attempted_stacks"] = Unsigned(receipt, "attempted_stacks") + 1;
                receipt["dispatched"] = true;
                if (!PersistSellGreys(receipt))
                {
                    receipt["attempted_stacks"] = Unsigned(receipt, "attempted_stacks") - 1;
                    receipt["pending_item"] = nullptr;
                    receipt["dispatched"] = Unsigned(receipt, "attempted_stacks") != 0;
                    receipt["reason"] = "receipt_save_failed_before_next_sale";
                    break;
                }
                Json::object outcome;
                GreySaleOutcome state = GreySaleOutcome::Unknown;
                try
                {
                    WorldPackets::Item::SellItem packet{WorldPacket(CMSG_SELL_ITEM, 20)};
                    packet.VendorGuid = target;
                    packet.ItemGuid = guid;
                    packet.Count = count;
                    actor.session->HandleSellItemOpcode(packet);
                    player = actor.session->GetPlayer();
                    if (player && player->GetGUID() == owner && player->IsInWorld())
                        state = GreySalePostcondition(player, pending, outcome);
                }
                catch (...)
                {
                    // The ordinary handler may already have changed inventory or money.
                }
                if (state == GreySaleOutcome::Unknown)
                {
                    unknown = true;
                    receipt["reason"] = "sale_outcome_unconfirmed";
                    break;
                }
                receipt.at("results").as_array().emplace_back(outcome);
                receipt["pending_item"] = nullptr;
                if (state == GreySaleOutcome::Sold)
                {
                    receipt["sold_stacks"] = Unsigned(receipt, "sold_stacks") + 1;
                    receipt["sold_items"] = Unsigned(receipt, "sold_items") + count;
                    receipt["received"] = Unsigned(receipt, "received") + Unsigned(outcome, "received");
                    receipt["executed"] = true;
                }
                else
                    receipt["reason"] = "normal_vendor_sale_not_applied";
                receipt["money_after"] = player->GetMoney();
                receipt["bag_capacity_after"] = BagCapacity(player);
            receipt["remaining_eligible_stacks"] = GreySaleCandidates(player).size();
                if (!PersistSellGreys(receipt))
                {
                    unknown = true;
                    receipt["pending_item"] = pending;
                    receipt["reason"] = "receipt_save_failed_after_sale";
                    break;
                }
                if (state == GreySaleOutcome::Unchanged)
                    break;
            }
        }
        catch (...)
        {
            unknown = true;
            receipt["pending_item"] = lastPending.empty() ? Json::value(nullptr) : Json::value(lastPending);
            receipt["reason"] = "batch_outcome_unconfirmed";
        }
        receipt["status"] = unknown ? "unknown" : "completed";
        receipt["pending"] = unknown;
        receipt["fenced"] = unknown;
        receipt["outcome_uncertain"] = unknown;
        player = actor.session->GetPlayer();
        if (player && player->GetGUID() == owner && player->IsInWorld())
        {
            receipt["money_after"] = player->GetMoney();
            receipt["bag_capacity_after"] = BagCapacity(player);
            receipt["remaining_eligible_stacks"] = GreySaleCandidates(player).size();
        }
        receipt["partial"] = unknown || Unsigned(receipt, "remaining_eligible_stacks") != 0
            || Unsigned(receipt, "sold_stacks") != Unsigned(receipt, "eligible_stacks");
        receipt["coverage"] = Json::object{{"total", candidates.size()},
            {"included", receipt.at("results").as_array().size()}, {"limit", SellGreysMaxStacks}};
        if (!PersistSellGreys(receipt))
        {
            // In-memory evidence still prevents another action in this process;
            // the last saved dispatch marker fences the original after restart.
            bool dispatched = Unsigned(receipt, "attempted_stacks") != 0;
            receipt["status"] = dispatched ? "unknown" : "failed";
            receipt["pending"] = dispatched;
            receipt["fenced"] = dispatched;
            receipt["outcome_uncertain"] = dispatched;
            if (dispatched && receipt.at("pending_item").is_null() && !lastPending.empty())
                receipt["pending_item"] = lastPending;
            receipt["partial"] = true;
            _sellGreysReceipts[id] = receipt;
            _sellGreysLatest[owner] = id;
        }
        return Response(request, true, std::move(receipt));
    }

    std::optional<Json::object> CommerceAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player, std::string const& type)
    {
        bool vendorAction = type == "vendor_list" || type == "vendor_buy" || type == "vendor_sell"
            || type == "vendor_buyback"
            || type == "vendor_repair";
        bool trainerAction = type == "trainer_list" || type == "train_spell";
        bool itemAction = type == "equip_item" || type == "unequip_item" || type == "inspect_item";
        if (!vendorAction && !trainerAction && !itemAction && type != "gossip_select")
            return std::nullopt;
        ObjectGuid target(GuidNumber(action, "target_guid"));
        uint32 beforeMoney = player->GetMoney();
        if (itemAction)
        {
            ObjectGuid itemGuid(GuidNumber(action, "item_guid"));
            Item* item = player->GetItemByGuid(itemGuid);
            if (!CarriedItem(player, item))
                return Error(request, "item_not_carried", "The item must currently be carried by this character");
            uint32 itemId = item->GetEntry();
            if (type == "inspect_item")
            {
                actor.inspectedItem = itemGuid;
                return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
                    {"item_guid", std::to_string(itemGuid.GetRawValue())}, {"item_id", itemId}});
            }
            uint8 oldBag = item->GetBagSlot();
            uint8 oldSlot = item->GetSlot();
            if (type == "unequip_item")
            {
                if (!Player::IsEquipmentPos(item->GetPos()))
                    return Error(request, "item_not_equipped", "Select an equipped item or equipped bag");
                WorldPackets::Item::AutoStoreBagItem packet{WorldPacket(CMSG_AUTOSTORE_BAG_ITEM, 3)};
                packet.SourceBag = oldBag;
                packet.SourceSlot = oldSlot;
                packet.DestinationBag = NULL_BAG;
                actor.session->HandleAutoStoreBagItemOpcode(packet);
            }
            else if (action.if_contains("equipment_slot"))
            {
                uint8 slot = uint8(Unsigned(action, "equipment_slot", 0, INVENTORY_SLOT_BAG_END - 1));
                WorldPackets::Item::AutoEquipItemSlot packet{WorldPacket(CMSG_AUTOEQUIP_ITEM_SLOT, 9)};
                packet.ItemGuid = itemGuid;
                packet.DestinationSlot = slot;
                actor.session->HandleAutoEquipItemSlotOpcode(packet);
            }
            else
            {
                WorldPackets::Item::AutoEquipItem packet{WorldPacket(CMSG_AUTOEQUIP_ITEM, 2)};
                packet.SourceBag = oldBag;
                packet.SourceSlot = oldSlot;
                actor.session->HandleAutoEquipItemOpcode(packet);
            }
            Item* after = player->GetItemByGuid(itemGuid);
            bool carried = CarriedItem(player, after);
            bool equipped = carried && Player::IsEquipmentPos(after->GetPos());
            bool success = carried && (type == "unequip_item" ? !equipped
                : equipped && (!action.if_contains("equipment_slot")
                    || after->GetSlot() == Unsigned(action, "equipment_slot")));
            Json::object result{{"status", success ? "completed" : "failed"},
                {"reason", success ? "" : "normal_inventory_handler_rejected"},
                {"item_guid", std::to_string(itemGuid.GetRawValue())}, {"item_id", itemId},
                {"previous_slot", oldSlot}};
            if (after)
            {
                result["bag"] = after->GetBagSlot();
                result["slot"] = after->GetSlot();
                if (equipped)
                    result["equipment_slot"] = after->GetSlot();
            }
            return CommerceResult(request, player, beforeMoney, std::move(result));
        }
        if (type == "gossip_select")
        {
            Creature* npc = CommerceNpc(player, target, UNIT_NPC_FLAG_NONE);
            if (!npc || !player->PlayerTalkClass)
                return Error(request, "invalid_npc", "Gossip requires a visible nearby interactable creature");
            if (!action.if_contains("menu_id") || !action.if_contains("option_id"))
                return Error(request, "invalid_gossip", "Choose explicit advertised menu_id and option_id values");
            GossipMenu const& menu = player->PlayerTalkClass->GetGossipMenu();
            uint32 menuId = Unsigned(action, "menu_id");
            uint32 optionId = Unsigned(action, "option_id");
            GossipMenuItem const* option = menu.GetItem(optionId);
            if (menu.GetSenderGUID() != target || menu.GetMenuId() != menuId || !option || option->IsCoded)
                return Error(request, "stale_gossip", "Choose a current advertised non-coded gossip option");
            if (option->OptionType == GOSSIP_OPTION_INNKEEPER)
                return InnBindGossipAction(request, actor, player, target, menuId, optionId, beforeMoney);
            WorldPacket packet(CMSG_GOSSIP_SELECT_OPTION, 16);
            packet << target << menuId << optionId;
            actor.session->HandleGossipSelectOptionOpcode(packet);
            return CommerceResult(request, player, beforeMoney, {{"status", "accepted"},
                {"target_guid", std::to_string(target.GetRawValue())}, {"menu_id", menuId}, {"option_id", optionId},
                {"next_menu_id", player->PlayerTalkClass->GetGossipMenu().GetMenuId()}});
        }
        NPCFlags flags = trainerAction ? UNIT_NPC_FLAG_TRAINER
            : type == "vendor_repair" ? UNIT_NPC_FLAG_REPAIR : UNIT_NPC_FLAG_VENDOR;
        Creature* npc = CommerceNpc(player, target, flags);
        if (!npc)
            return Error(request, "invalid_service_npc", "Use a nearby visible NPC offering the requested service");
        if (type == "vendor_list" || type == "trainer_list")
        {
            bool trainer = type == "trainer_list";
            uint64 beforeRevision = CommerceMenuFor(actor.session.get(), trainer).revision;
            OpenCommerce(actor.session.get(), target, trainer);
            CommerceMenu menu = CommerceMenuFor(actor.session.get(), trainer);
            if (menu.source != target || menu.revision == beforeRevision)
                return Error(request, "service_unavailable", "The normal NPC handler did not advertise this service");
            uint32 page = Unsigned(action, "page", 0, 1024);
            if (page && uint64(page) * 24 >= menu.rows.size())
                return Error(request, "invalid_page", "Requested page is beyond the advertised menu");
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                (trainer ? _trainerMenus : _vendorMenus)[actor.session.get()].page = page;
            }
            if (!player->IsBeingTeleported())
                InteractionGesture(actor, player, CommerceNpc(player, target, flags), EMOTE_ONESHOT_TALK);
            return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
                {"target_guid", std::to_string(target.GetRawValue())}, {"page", page},
                {trainer ? "total_spells" : "total_items", menu.total},
                {"visible_count", std::min(size_t(24), menu.rows.size() - size_t(page) * 24)}});
        }
        if (type == "vendor_repair")
        {
            ObjectGuid itemGuid(GuidNumber(action, "item_guid"));
            std::map<ObjectGuid, uint32> damaged;
            auto remember = [&damaged, player, itemGuid](Item* item)
            {
                if (CarriedItem(player, item) && (!itemGuid || item->GetGUID() == itemGuid)
                    && item->GetUInt32Value(ITEM_FIELD_DURABILITY) < item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY))
                    damaged[item->GetGUID()] = item->GetUInt32Value(ITEM_FIELD_DURABILITY);
            };
            if (itemGuid && !CarriedItem(player, player->GetItemByGuid(itemGuid)))
                return Error(request, "item_not_carried", "Repair only carried items, not remote storage");
            for (uint8 slot = 0; slot < INVENTORY_SLOT_ITEM_END; ++slot)
                remember(player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
            for (uint8 bag = INVENTORY_SLOT_BAG_START; bag < INVENTORY_SLOT_BAG_END; ++bag)
                if (Bag* container = player->GetBagByPos(bag))
                    for (uint32 slot = 0; slot < std::min(container->GetBagSize(), uint32(MAX_BAG_SIZE)); ++slot)
                        remember(container->GetItemByPos(uint8(slot)));
            WorldPacket packet(CMSG_REPAIR_ITEM, 17);
            packet << target << itemGuid << uint8(0);
            actor.session->HandleRepairItemOpcode(packet);
            uint32 repaired = 0;
            bool partial = false;
            for (auto const& [guid, durability] : damaged)
                if (Item* item = player->GetItemByGuid(guid); CarriedItem(player, item))
                {
                    if (item->GetUInt32Value(ITEM_FIELD_DURABILITY) > durability)
                        ++repaired;
                    partial = partial || item->GetUInt32Value(ITEM_FIELD_DURABILITY)
                        < item->GetUInt32Value(ITEM_FIELD_MAXDURABILITY);
                }
            return CommerceResult(request, player, beforeMoney, {{"status", repaired || damaged.empty()
                ? "completed" : "failed"}, {"reason", repaired || damaged.empty() ? "" : "repair_not_verified"},
                {"target_guid", std::to_string(target.GetRawValue())},
                {"item_guid", std::to_string(itemGuid.GetRawValue())}, {"repaired", repaired}, {"partial", partial}});
        }
        CommerceMenu menu;
        if (!CommerceMenuCurrent(player, target, trainerAction, menu))
            return Error(request, "menu_not_open", "Open the NPC's current vendor or trainer list first");
        if (type == "vendor_buy")
        {
            uint32 slot = Unsigned(action, "vendor_slot", 0, 255);
            uint32 entry = Unsigned(action, "item_id");
            uint32 count = Unsigned(action, "count", 1, 255);
            if (!slot || !entry || !count)
                return Error(request, "invalid_purchase", "Use an advertised item/slot and 1 through 255 bundles");
            auto row = std::find_if(menu.rows.begin(), menu.rows.end(), [slot, entry](Json::value const& value)
            {
                return Unsigned(value.as_object(), "vendor_slot") == slot
                    && Unsigned(value.as_object(), "item_id") == entry;
            });
            if (row == menu.rows.end())
                return Error(request, "stale_offer", "The vendor slot/item pair was not advertised in this menu");
            uint32 beforeCount = player->GetItemCount(entry, false);
            uint32 expected = 0;
            if (!CommercePurchaseUnits(Unsigned(row->as_object(), "buy_count"), count, expected))
                return Error(request, "invalid_count", "The bundle quantity is outside normal item-count bounds");
            WorldPackets::Item::BuyItem packet{WorldPacket(CMSG_BUY_ITEM, 25)};
            packet.VendorGuid = target;
            packet.Item = entry;
            packet.Slot = slot;
            packet.Count = count;
            actor.session->HandleBuyItemOpcode(packet);
            uint32 afterCount = player->GetItemCount(entry, false);
            uint32 acquired = afterCount > beforeCount ? afterCount - beforeCount : 0;
            bool success = expected && acquired == expected;
            OpenCommerce(actor.session.get(), target, false);
            return CommerceResult(request, player, beforeMoney, {{"status", success ? "completed" : "failed"},
                {"reason", success ? "" : "purchase_not_verified"},
                {"target_guid", std::to_string(target.GetRawValue())},
                {"item_id", entry}, {"bundle_count", count}, {"item_count", acquired}});
        }
        if (type == "vendor_sell")
        {
            ObjectGuid itemGuid(GuidNumber(action, "item_guid"));
            Item* item = player->GetItemByGuid(itemGuid);
            if (!CarriedItem(player, item))
                return Error(request, "item_not_carried", "Select a carried item to sell");
            uint32 count = Unsigned(action, "count", 0, item->GetCount());
            if (!count)
                return Error(request, "invalid_count", "Choose an explicit positive number of items to sell");
            uint32 entry = item->GetEntry();
            uint32 beforeCount = player->GetItemCount(entry, false);
            WorldPackets::Item::SellItem packet{WorldPacket(CMSG_SELL_ITEM, 20)};
            packet.VendorGuid = target;
            packet.ItemGuid = itemGuid;
            packet.Count = count;
            actor.session->HandleSellItemOpcode(packet);
            uint32 afterCount = player->GetItemCount(entry, false);
            uint32 sold = beforeCount > afterCount ? beforeCount - afterCount : 0;
            bool success = sold == count;
            return CommerceResult(request, player, beforeMoney, {{"status", success ? "completed" : "failed"},
                {"reason", success ? "" : "sale_not_verified"}, {"target_guid", std::to_string(target.GetRawValue())},
                {"item_guid", std::to_string(itemGuid.GetRawValue())}, {"item_id", entry}, {"count", sold}});
        }
        if (type == "vendor_buyback")
        {
            ObjectGuid itemGuid(GuidNumber(action, "item_guid"));
            uint32 slot = Unsigned(action, "buyback_slot", 0, BUYBACK_SLOT_END - 1);
            if (slot < BUYBACK_SLOT_START)
                return Error(request, "invalid_buyback_slot", "Choose an advertised buyback slot from 74 through 85");
            Item* item = player->GetItemFromBuyBackSlot(slot);
            if (!item || item->GetGUID() != itemGuid)
                return Error(request, "stale_buyback", "The advertised buyback slot no longer contains that item");
            uint32 entry = item->GetEntry();
            uint32 count = item->GetCount();
            uint32 price = player->GetUInt32Value(PLAYER_FIELD_BUYBACK_PRICE_1 + slot - BUYBACK_SLOT_START);
            uint32 beforeCount = player->GetItemCount(entry, false);
            WorldPackets::Item::BuybackItem packet{WorldPacket(CMSG_BUYBACK_ITEM, 12)};
            packet.VendorGuid = target;
            packet.Slot = slot;
            actor.session->HandleBuybackItem(packet);
            uint32 afterCount = player->GetItemCount(entry, false);
            uint32 restored = afterCount > beforeCount ? afterCount - beforeCount : 0;
            bool success = restored == count && !player->GetItemFromBuyBackSlot(slot)
                && beforeMoney >= player->GetMoney() && beforeMoney - player->GetMoney() == price;
            return CommerceResult(request, player, beforeMoney, {{"status", success ? "completed" : "failed"},
                {"reason", success ? "" : "buyback_not_verified"},
                {"target_guid", std::to_string(target.GetRawValue())},
                {"item_guid", std::to_string(itemGuid.GetRawValue())}, {"item_id", entry}, {"count", restored}});
        }
        uint32 spellId = Unsigned(action, "spell_id", 0, 0x7FFFFFFF);
        auto row = std::find_if(menu.rows.begin(), menu.rows.end(), [spellId](Json::value const& value)
        {
            return Unsigned(value.as_object(), "spell_id") == spellId;
        });
        if (!spellId || row == menu.rows.end())
            return Error(request, "stale_offer", "Select a spell advertised by this trainer");
        std::set<uint32> beforeSpells;
        for (auto const& [id, learned] : player->GetSpellMap())
            if (learned->State != PLAYERSPELL_REMOVED && player->HasSpell(id))
                beforeSpells.insert(id);
        WorldPackets::NPC::TrainerBuySpell packet{WorldPacket(CMSG_TRAINER_BUY_SPELL, 12)};
        packet.TrainerGUID = target;
        packet.SpellID = int32(spellId);
        actor.session->HandleTrainerBuySpellOpcode(packet);
        Json::array learnedSpells;
        uint32 learnedCount = 0;
        for (auto const& [id, learned] : player->GetSpellMap())
            if (learned->State != PLAYERSPELL_REMOVED && player->HasSpell(id) && !beforeSpells.contains(id))
            {
                ++learnedCount;
                if (learnedSpells.size() < 64)
                    learnedSpells.emplace_back(id);
            }
        std::set<uint32> expectedSpells;
        if (SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId))
            for (auto const& effect : info->Effects)
                if (effect.IsEffect(SPELL_EFFECT_LEARN_SPELL) && effect.TriggerSpell)
                    expectedSpells.insert(effect.TriggerSpell);
        if (expectedSpells.empty())
            expectedSpells.insert(spellId);
        bool success = !learnedSpells.empty() && std::all_of(expectedSpells.begin(), expectedSpells.end(),
            [player](uint32 spell) { return player->HasSpell(spell); });
        OpenCommerce(actor.session.get(), target, true);
        return CommerceResult(request, player, beforeMoney, {{"status", success ? "completed" : "failed"},
            {"reason", success ? "" : "training_not_verified"}, {"target_guid", std::to_string(target.GetRawValue())},
            {"spell_id", spellId}, {"learned_spell_count", learnedCount},
            {"learned_spells_truncated", learnedCount > learnedSpells.size()},
            {"learned_spells", std::move(learnedSpells)}});
    }

    void InteractionGesture(Actor& actor, Player* player, WorldObject* source, uint32 emote)
    {
        if (!source || !player->IsAlive() || !player->IsInWorld() || player->isMoving() || player->IsInCombat()
            || player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty()
            || player->HasUnitState(UNIT_STATE_STUNNED | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING)
            || !player->IsWithinDistInMap(source, INTERACTION_DISTANCE) || !player->IsWithinLOSInMap(source)
            || (CurrentGuardAction && CurrentGuardAction->interactionVisualObserved))
            return;
        auto now = std::chrono::steady_clock::now();
        if (now < actor.nextInteractionGesture)
            return;
        ClearCosmeticEmote(actor, player);
        actor.nextInteractionGesture = now + std::chrono::seconds(1);
        // One-shot broadcast only: no text emote, movement, facing, or persistent pose.
        player->HandleEmoteCommand(emote);
    }

    Json::object QuestAction(Json::object const& request, Json::object const& action, Actor& actor,
        Player* player, Object* source, std::string const& type)
    {
        if (!action.if_contains("target_guid") || Text(action, "target_guid").empty())
            return Error(request, "invalid_target", "Quest actions require an explicit advertised target_guid");
        ObjectGuid sourceGuid = source->GetGUID();
        uint32 questId = Unsigned(action, "quest_id");
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!questId || !quest)
            return Error(request, "invalid_quest", "Choose a positive advertised quest_id");
        if (!QuestSource(player, sourceGuid, questId))
            return Error(request, "invalid_questgiver", "Use a nearby questgiver or the current carried quest starter");
        if (source->IsItem() && type != "query_quest" && type != "accept_quest")
            return Error(request, "questgiver_mismatch", "An item starter only supports query and acceptance");
        auto menu = CurrentQuestFrame(actor.session.get(), false);
        // An owned item's exact StartQuest is advertised by its inventory facts;
        // normal item quest opening has no preceding NPC gossip menu.
        bool advertised = source->IsItem() && type == "query_quest" && source->hasQuest(questId);
        if (menu && menu->source == source->GetGUID() && QuestFrameAvailable(player, *menu))
            for (auto const& row : menu->rows)
                if (Unsigned(row.as_object(), "id") == questId)
                    advertised = true;
        if (!advertised)
            return Error(request, "stale_quest_menu", "Interact with this questgiver and choose a current quest first");
        bool starting = source->hasQuest(questId);
        bool involved = source->hasInvolvedQuest(questId);
        if ((type == "query_quest" && !starting && !involved) || (type == "accept_quest" && !starting)
            || (type != "query_quest" && type != "accept_quest" && !involved))
            return Error(request, "questgiver_mismatch", "The current questgiver does not offer this quest operation");
        bool beforeActive = player->IsActiveQuest(questId);
        bool beforeInLog = player->FindQuestSlot(questId) < MAX_QUEST_LOG_SIZE;
        if (type == "accept_quest" && (beforeActive || beforeInLog))
            return Error(request, "quest_already_accepted",
                "This quest is already active; no second acceptance was sent");
        auto dialog = CurrentQuestFrame(actor.session.get(), true);
        bool matching = dialog && dialog->source == source->GetGUID() && dialog->quest == questId
            && QuestFrameAvailable(player, *dialog);
        if (type == "accept_quest" && (!matching || dialog->phase != "details"
            || !dialog->fields.at("activate_accept").as_bool()))
            return Error(request, "quest_not_offered", "Read this questgiver's current accept dialog first");
        if (type == "request_reward" && (!matching || dialog->phase != "request_items"))
            return Error(request, "quest_not_requested", "Open this questgiver's current item turn-in dialog first");
        uint32 reward = 0;
        uint32 chosenItem = 0;
        uint32 chosenCount = 0;
        if (type == "reward_quest")
        {
            if (!matching || dialog->phase != "offer_reward")
                return Error(request, "reward_not_offered", "Open this questgiver's current reward offer first");
            if (!action.if_contains("reward_index"))
                return Error(request, "reward_choice_required", "Choose an explicit advertised reward_index");
            reward = Unsigned(action, "reward_index", 0, QUEST_REWARD_CHOICES_COUNT - 1);
            auto const& choices = dialog->fields.at("choice_rewards").as_array();
            bool valid = choices.empty() && reward == 0 && !quest->GetRewChoiceItemsCount();
            for (auto const& value : choices)
            {
                auto const& row = value.as_object();
                if (Unsigned(row, "reward_index") == reward)
                {
                    chosenItem = Unsigned(row, "item_id");
                    chosenCount = Unsigned(row, "count");
                    valid = chosenItem && chosenItem == quest->RewardChoiceItemId[reward]
                        && chosenCount == quest->RewardChoiceItemCount[reward];
                }
            }
            if (!valid)
                return Error(request, "stale_reward", "The selected reward does not match the current offer");
        }
        uint32 beforeMoney = player->GetMoney();
        uint32 beforeStatus = uint32(player->GetQuestStatus(questId));
        std::map<uint32, uint32> beforeItems;
        if (type == "reward_quest")
        {
            if (chosenItem)
                beforeItems[chosenItem] = player->GetItemCount(chosenItem, false);
            for (uint32 index = 0; index < QUEST_REWARDS_COUNT; ++index)
                if (uint32 item = quest->RewardItemId[index])
                    beforeItems[item] = player->GetItemCount(item, false);
            for (uint32 index = 0; index < QUEST_ITEM_OBJECTIVES_COUNT; ++index)
                if (uint32 item = quest->RequiredItemId[index])
                    beforeItems[item] = player->GetItemCount(item, false);
        }
        uint64 beforeRevision = dialog ? dialog->revision : 0;
        ClearCosmeticEmote(actor, player);
        if (CurrentGuardAction)
            CurrentGuardAction->quest = questId;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _rewardReceipts.erase(actor.session.get());
        }
        if (type == "query_quest")
        {
            WorldPacket packet(CMSG_QUESTGIVER_QUERY_QUEST, 13);
            packet << sourceGuid << questId << uint8(0);
            actor.session->HandleQuestgiverQueryQuestOpcode(packet);
        }
        else if (type == "accept_quest")
        {
            WorldPacket packet(CMSG_QUESTGIVER_ACCEPT_QUEST, 16);
            packet << sourceGuid << questId << uint32(0);
            actor.session->HandleQuestgiverAcceptQuestOpcode(packet);
        }
        else if (type == "complete_quest")
        {
            WorldPacket packet(CMSG_QUESTGIVER_COMPLETE_QUEST, 12);
            packet << sourceGuid << questId;
            actor.session->HandleQuestgiverCompleteQuest(packet);
        }
        else if (type == "request_reward")
        {
            WorldPacket packet(CMSG_QUESTGIVER_REQUEST_REWARD, 12);
            packet << sourceGuid << questId;
            actor.session->HandleQuestgiverRequestRewardOpcode(packet);
        }
        else
        {
            WorldPacket packet(CMSG_QUESTGIVER_CHOOSE_REWARD, 16);
            packet << sourceGuid << questId << reward;
            actor.session->HandleQuestgiverChooseRewardOpcode(packet);
        }
        bool rewardReceipt = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _rewardReceipts.find(actor.session.get());
            rewardReceipt = found != _rewardReceipts.end() && found->second == questId;
        }
        auto after = CurrentQuestFrame(actor.session.get(), true);
        bool freshDialog = after && after->revision != beforeRevision && after->source == sourceGuid
            && after->quest == questId;
        bool afterInLog = player->FindQuestSlot(questId) < MAX_QUEST_LOG_SIZE;
        bool afterActive = player->IsActiveQuest(questId);
        bool accepted = !beforeActive && !beforeInLog && afterActive && afterInLog;
        bool rewardHook = CurrentGuardAction && CurrentGuardAction->quest == questId
            && CurrentGuardAction->questRewarded;
        bool trackingReward = quest->HasFlag(QUEST_FLAGS_TRACKING) && rewardHook
            && player->IsQuestRewarded(questId);
        bool success = type == "reward_quest" ? rewardReceipt && player->IsQuestRewarded(questId)
            : type == "accept_quest" ? accepted || trackingReward
            : type == "request_reward" ? (freshDialog && after->phase == "offer_reward") || trackingReward
            : type == "complete_quest" ? (freshDialog
                && (after->phase == "request_items" || after->phase == "offer_reward")) || trackingReward
            : freshDialog || accepted || trackingReward;
        if (success && sourceGuid.IsCreature() && player->IsInWorld() && !player->IsBeingTeleported())
            InteractionGesture(actor, player, player->GetMap()->GetCreature(sourceGuid), EMOTE_ONESHOT_TALK);
        Json::array changes;
        for (auto const& [item, before] : beforeItems)
        {
            uint32 current = player->GetItemCount(item, false);
            changes.emplace_back(Json::object{{"item_id", item}, {"before", before}, {"after", current},
                {"delta", int64(current) - int64(before)}});
        }
        Json::object result{{"status", success ? "completed" : "failed"},
            {"reason", success ? "" : "normal_quest_handler_did_not_verify_requested_transition"},
            {"target_guid", std::to_string(sourceGuid.GetRawValue())}, {"quest_id", questId},
            {"quest_status_before", beforeStatus}, {"quest_status_after", uint32(player->GetQuestStatus(questId))},
            {"quest_status_name_before", QuestStatusName(QuestStatus(beforeStatus))},
            {"quest_status_name_after", QuestStatusName(player->GetQuestStatus(questId))},
            {"in_log_before", beforeInLog}, {"in_log_after", afterInLog}, {"accepted_quest", accepted},
            {"tracking_quest_rewarded", trackingReward}, {"reward_receipt", rewardReceipt},
            {"quest_reward_hook", rewardHook},
            {"item_changes", std::move(changes)}};
        if (after)
        {
            result["phase_after"] = after->phase;
            result["dialog_quest_id_after"] = after->quest;
        }
        if (type == "reward_quest")
        {
            result["reward_index"] = reward;
            result["chosen_item_id"] = chosenItem;
            result["chosen_item_count"] = chosenCount;
        }
        return CommerceResult(request, player, beforeMoney, std::move(result));
    }

    Json::object FeastIdentity(PendingFeast const& pending)
    {
        Json::object action{{"type", pending.action}};
        action[pending.action == "vehicle_board" ? "target_guid" : "vehicle_guid"]
            = std::to_string(pending.vehicle.GetRawValue());
        if (pending.action == "vehicle_action")
            action["action_slot"] = pending.slot;
        return {{"scope", "pilgrims_feast_v1"}, {"request_id", pending.request},
            {"action_type", pending.action}, {"vehicle_guid", std::to_string(pending.vehicle.GetRawValue())},
            {"action_slot", pending.slot}, {"spell_id", pending.spell}, {"cast_count", pending.count},
            {"attempted_action", std::move(action)}};
    }

    Json::object FeastCurrentChair(Player* player)
    {
        Creature* chair = player->GetVehicleCreatureBase();
        if (!ReviewedFeastChair(chair))
            return {};
        bool controlled = FeastChairControlledBy(player, chair);
        auto seat = chair->GetVehicleKit()->GetSeatForPassenger(player);
        Json::array buttons;
        for (uint8 slot = 2; slot <= 6; ++slot)
            buttons.emplace_back(FeastFoodActionFacts(player, chair, slot));
        bool exit = seat && seat->CanEnterOrExit();
        return {{"guid", std::to_string(chair->GetGUID().GetRawValue())}, {"entry", chair->GetEntry()},
            {"name", chair->GetName()}, {"vehicle_id", 321}, {"controlled_by_self", controlled},
            {"seat_id", seat ? seat->m_ID : 0}, {"can_exit", exit}, {"action_bar", std::move(buttons)},
            {"exit_action", exit ? Json::value(Json::object{{"type", "vehicle_exit"},
                {"vehicle_guid", std::to_string(chair->GetGUID().GetRawValue())}}) : Json::value(nullptr)}};
    }

    Json::object FeastSnapshot(Player* player)
    {
        std::list<Creature*> chairs;
        auto check = [player](Creature* chair)
        {
            return ReviewedFeastChair(chair) && player->CanSeeOrDetect(chair);
        };
        Acore::CreatureListSearcher<decltype(check)> searcher(player, chairs, check);
        Cell::VisitObjects(player, searcher, player->GetVisibilityRange());
        chairs.sort([player](Creature* a, Creature* b)
        {
            return player->GetDistance(a) < player->GetDistance(b);
        });
        Json::array nearby;
        for (Creature* chair : chairs)
            if (nearby.size() < 32)
                nearby.emplace_back(FeastChairFacts(player, chair));
        Json::object result = FeastSample(player);
        result["scope"] = "pilgrims_feast_v1";
        result["nearby_chairs"] = std::move(nearby);
        result["current_chair"] = FeastCurrentChair(player);
        result["coverage"] = Json::object{{"nearby_total", chairs.size()},
            {"included", result.at("nearby_chairs").as_array().size()},
            {"omitted", chairs.size() - result.at("nearby_chairs").as_array().size()}, {"limit", 32}};
        result["pending"] = nullptr;
        result["last_receipt"] = nullptr;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _feastPending.find(player->GetSession()); found != _feastPending.end())
            {
                Json::object pending = FeastIdentity(found->second);
                pending["status"] = found->second.unknown ? "unknown" : "accepted";
                pending["pending"] = true;
                pending["fenced"] = true;
                pending["cast_emitted"] = found->second.go;
                result["pending"] = std::move(pending);
                for (auto& chair : result.at("nearby_chairs").as_array())
                    chair.as_object()["next_action"] = nullptr;
                auto& current = result.at("current_chair").as_object();
                current["exit_action"] = nullptr;
                if (auto bar = current.if_contains("action_bar"))
                    for (auto& button : bar->as_array())
                        button.as_object()["next_action"] = nullptr;
            }
            if (auto found = _feastReceipts.find(player->GetSession()); found != _feastReceipts.end())
                result["last_receipt"] = found->second;
        }
        result["meaning"] = "Five helpings of each food normally produce Spirit of Sharing. "
            "That spell removes helping stacks and grants actual quest credit; zero stacks while Spirit is active "
            "does not mean the feast was lost. Own chair food can be available without a finite serving stock. "
            "Use exact current food buttons. Exit before boarding another chair or handing control back.";
        return result;
    }

    void CaptureFeastPacket(WorldSession* session, WorldPacket const& packet)
    {
        uint32 opcode = packet.GetOpcode();
        if (opcode != SMSG_SPELL_GO && opcode != SMSG_CAST_FAILED && opcode != SMSG_SPELL_FAILURE)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _feastPending.find(session);
        if (found == _feastPending.end() || found->second.action != "vehicle_action")
            return;
        auto& pending = found->second;
        Player* owner = session->GetPlayer();
        Creature* chair = owner ? owner->GetVehicleCreatureBase() : nullptr;
        if (!owner || owner->GetGUID() != pending.owner || !chair || chair->GetGUID() != pending.vehicle
            || !FeastChairControlledBy(owner, chair))
            return;
        try
        {
            WorldPacket copy(packet);
            ObjectGuid source;
            ObjectGuid caster;
            uint8 count;
            uint32 spell;
            if (opcode == SMSG_SPELL_GO)
                copy >> source.ReadAsPacked() >> caster.ReadAsPacked();
            else if (opcode == SMSG_SPELL_FAILURE)
                copy >> caster.ReadAsPacked();
            copy >> count >> spell;
            if (count != pending.count || spell != pending.spell
                || (opcode != SMSG_CAST_FAILED && caster != pending.vehicle)
                || (opcode == SMSG_SPELL_GO && source != pending.vehicle))
                return;
            if (opcode == SMSG_SPELL_GO)
                pending.go = true;
            else
            {
                uint8 failure;
                copy >> failure;
                pending.rejected = true;
                pending.failure = failure;
            }
        }
        catch (std::exception const&)
        {
            // A malformed or unrelated diagnostic cannot authorize a new meal.
        }
    }

    void ApplyFeastCooldown(Actor& actor, Player* player)
    {
        ObjectGuid vehicle;
        uint32 spell = 0;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _feastPending.find(actor.session.get());
            if (found == _feastPending.end() || found->second.action != "vehicle_action"
                || found->second.owner != player->GetGUID() || !found->second.go || found->second.cooldownRecorded)
                return;
            Creature* chair = player->GetVehicleCreatureBase();
            if (!chair || chair->GetGUID() != found->second.vehicle || !FeastChairControlledBy(player, chair))
                return;
            vehicle = found->second.vehicle;
            spell = found->second.spell;
            // Reserve before the normal API sends cooldown packets back through capture.
            found->second.cooldownRecorded = true;
        }
        Creature* chair = ObjectAccessor::GetCreatureOrPetOrVehicle(*player, vehicle);
        SpellInfo const* info = sSpellMgr->GetSpellInfo(spell);
        if (chair && info && FeastChairControlledBy(player, chair) && FeastFoodForSpell(spell))
        {
            // The client normally enforces these vehicle-button timers. This non-client
            // path records the ordinary DBC spell/category timers after its proven GO.
            // SendPacket can reenter capture, so never hold _eventMutex here.
            chair->GetSpellHistory()->StartCooldown(info, 0);
        }
    }

    std::optional<Json::object> ProcessFeastResult(Actor& actor, Player* player, bool handlerReturned = false)
    {
        ApplyFeastCooldown(actor, player);
        PendingFeast pending;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _feastPending.find(actor.session.get());
            if (found == _feastPending.end())
                return std::nullopt;
            pending = found->second;
        }
        Json::object after = FeastSample(player);
        Creature* chair = player->GetVehicleCreatureBase();
        bool boarded = chair && chair->GetGUID() == pending.vehicle && FeastChairControlledBy(player, chair);
        bool exited = !player->GetVehicle() && player->m_mover == player
            && player->GetCharmGUID() != pending.vehicle;
        auto stacks = [](Json::object const& sample, uint32 spell)
        {
            for (auto const& value : sample.at("food_progress").as_array())
            {
                auto const& aura = value.as_object().at("helpings").as_object();
                if (Unsigned(aura, "spell_id") == spell)
                    return Unsigned(aura, "stacks");
            }
            return uint32(0);
        };
        FeastFood const* food = FeastFoodForSpell(pending.spell);
        uint32 helpingBefore = food ? stacks(pending.before, food->helping) : 0;
        uint32 helpingAfter = food ? stacks(after, food->helping) : 0;
        auto const& oldSharing = pending.before.at("spirit_of_sharing").as_object();
        auto const& newSharing = after.at("spirit_of_sharing").as_object();
        bool sharingBefore = oldSharing.at("present").as_bool();
        bool sharingAfter = newSharing.at("present").as_bool();
        bool sharingRefreshed = sharingBefore && sharingAfter
            && newSharing.at("duration_ms").to_number<int64>() > oldSharing.at("duration_ms").to_number<int64>();
        bool effect = pending.go && (helpingAfter > helpingBefore || (!sharingBefore && sharingAfter)
            || (sharingRefreshed && helpingAfter < helpingBefore));
        bool capped = pending.go && helpingBefore == 5 && helpingAfter == 5;
        bool completed = pending.action == "vehicle_board" ? boarded
            : pending.action == "vehicle_exit" ? exited : effect || capped;
        bool rejected = pending.action == "vehicle_action" ? pending.rejected && !pending.go
            : handlerReturned && !completed;
        bool expired = std::chrono::steady_clock::now() - pending.started > std::chrono::seconds(20);
        if (!completed && !rejected && (!expired || pending.unknown))
            return std::nullopt;
        bool unknown = !completed && !rejected;
        Json::object receipt = FeastIdentity(pending);
        receipt["status"] = completed ? "completed" : rejected ? "failed" : "unknown";
        receipt["phase"] = completed ? pending.action == "vehicle_board" ? "boarded"
            : pending.action == "vehicle_exit" ? "exited" : "food_cast_emitted"
            : rejected ? "normal_handler_rejected" : "normal_result_unconfirmed";
        receipt["pending"] = unknown;
        receipt["fenced"] = unknown;
        receipt["outcome_uncertain"] = unknown;
        receipt["dispatched"] = true;
        receipt["boarded"] = boarded;
        receipt["exited"] = exited;
        receipt["self_control_restored"] = exited;
        receipt["cast_emitted"] = pending.go;
        receipt["cast_rejected"] = pending.rejected;
        receipt["failure_code"] = pending.rejected ? Json::value(pending.failure) : Json::value(nullptr);
        receipt["eaten"] = nullptr;
        receipt["before"] = pending.before;
        receipt["after"] = after;
        receipt["current_chair"] = FeastCurrentChair(player);
        receipt["quest_progress_before"] = pending.before.at("quest_objectives");
        receipt["quest_progress_after"] = after.at("quest_objectives");
        if (food)
        {
            receipt["food"] = food->name;
            receipt["food_stack_before"] = helpingBefore;
            receipt["food_stack_after"] = helpingAfter;
            receipt["food_stack_delta"] = int64(helpingAfter) - int64(helpingBefore);
            receipt["additional_helping"] = effect && helpingAfter > helpingBefore;
            receipt["helpings_at_cap"] = capped;
            receipt["sharing_duration_refreshed"] = sharingRefreshed;
            receipt["spirit_of_sharing_before"] = sharingBefore;
            receipt["spirit_of_sharing_after"] = sharingAfter;
            receipt["food_effect_observed"] = effect;
            if (effect)
            {
                receipt["eaten"] = true;
                receipt["phase"] = "helping_or_sharing_observed";
            }
            else if (capped)
                receipt["phase"] = "cast_completed";
            else if (rejected)
                receipt["eaten"] = false;
        }
        receipt["reason"] = unknown ? "inspect_original_vehicle_request_do_not_repeat"
            : rejected ? "normal_vehicle_result_not_observed" : "native_vehicle_result_observed";
        receipt["timestamp"] = Timestamp();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _feastPending.find(actor.session.get());
            if (found == _feastPending.end() || found->second.request != pending.request)
                return std::nullopt;
            _feastReceipts[actor.session.get()] = receipt;
            if (unknown)
                found->second.unknown = true;
            else
                _feastPending.erase(found);
        }
        if (effect && !unknown && player->IsAlive())
            player->HandleEmoteCommand(EMOTE_ONESHOT_EAT);
        Json::object result = receipt;
        result["feast_receipt"] = receipt;
        return Response(Json::object{{"id", pending.request}, {"op", "action"}, {"character", player->GetName()}},
            !rejected, std::move(result));
    }

    void ProcessFeast(Actor& actor, Player* player)
    {
        if (auto response = ProcessFeastResult(actor, player))
            Finish(Text(response->at("result").as_object(), "request_id"), response->at("ok").as_bool(),
                response->at("result").as_object());
    }

    Json::object FeastAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        std::string type = Text(action, "type");
        bool board = type == "vehicle_board";
        bool eat = type == "vehicle_action";
        char const* identity = board ? "target_guid" : "vehicle_guid";
        if ((!board && !eat && type != "vehicle_exit") || action.size() != (eat ? 3 : 2)
            || !action.if_contains(identity) || (eat && !action.if_contains("action_slot")))
            return Error(request, "invalid_feast_action", "Copy an exact current feast chair action");
        std::string raw = Text(action, identity);
        ObjectGuid guid(GuidNumber(action, identity));
        if (!guid || raw != std::to_string(guid.GetRawValue()))
            return Error(request, "invalid_vehicle_guid", "Use a canonical exact feast chair GUID");
        uint32 slot = 0;
        if (eat)
        {
            auto const& value = action.at("action_slot");
            if ((!value.is_int64() && !value.is_uint64()) || (value.is_int64() && value.as_int64() < 2)
                || value.to_number<uint64>() < 2 || value.to_number<uint64>() > 6)
                return Error(request, "invalid_feast_slot", "Only current food buttons 2 through 6 are supported");
            slot = uint32(value.to_number<uint64>());
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto pending = _feastPending.find(actor.session.get()); pending != _feastPending.end())
            {
                auto response = Error(request, "feast_operation_pending", "Inspect the original vehicle request UUID");
                response["result"] = FeastIdentity(pending->second);
                return response;
            }
            if (_itemUses.contains(actor.session.get()) || _cookingCrafts.contains(actor.session.get())
                || _cookingBooks.contains(actor.session.get()) || !actor.lootId.empty())
                return Error(request, "item_operation_pending", "Resolve the original item or loot operation first");
        }
        Creature* chair = ObjectAccessor::GetCreatureOrPetOrVehicle(*player, guid);
        if (!ReviewedFeastChair(chair))
            return Error(request, "unsupported_vehicle", "Only an actual nearby Pilgrim's Bounty chair is supported");
        Json::object facts;
        if (board)
            facts = FeastChairFacts(player, chair);
        else if (eat)
            facts = FeastFoodActionFacts(player, chair, uint8(slot));
        else
        {
            auto seat = player->GetVehicleBase() == chair
                ? chair->GetVehicleKit()->GetSeatForPassenger(player) : nullptr;
            facts = {{"ready", seat && seat->CanEnterOrExit()}};
        }
        if (!facts.at("ready").as_bool())
        {
            auto response = Error(request, "feast_action_not_ready", "Inspect current chair, food and cooldown facts");
            response["result"] = Json::object{{"facts", facts}};
            return response;
        }
        PendingFeast pending;
        pending.request = Text(request, "id");
        pending.action = type;
        pending.owner = player->GetGUID();
        pending.vehicle = guid;
        pending.slot = uint8(slot);
        pending.spell = eat ? chair->m_spells[slot - 1] : 0;
        if (eat && !++actor.nextFeastCastCount)
            ++actor.nextFeastCastCount;
        pending.count = eat ? actor.nextFeastCastCount : 0;
        pending.before = FeastSample(player);
        pending.started = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _feastPending[actor.session.get()] = pending;
        }
        if (board)
        {
            if (!actor.motionId.empty())
                Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_feast_boarding"}});
            actor.motionId.clear();
            ClearCosmeticEmote(actor, player);
            player->GetMotionMaster()->Clear();
            player->StopMoving();
            WorldPacket packet(CMSG_SPELLCLICK, 8);
            packet << guid;
            actor.session->HandleSpellClick(packet);
        }
        else if (eat)
        {
            WorldPacket packet(CMSG_CAST_SPELL, 32);
            packet << pending.count << pending.spell << uint8(0);
            SpellCastTargets targets;
            targets.SetUnitTarget(chair);
            targets.Write(packet);
            actor.session->HandleCastSpellOpcode(packet);
        }
        else
        {
            WorldPacket packet(CMSG_REQUEST_VEHICLE_EXIT, 0);
            actor.session->HandleRequestVehicleExit(packet);
        }
        if (auto response = ProcessFeastResult(actor, player, true))
            return std::move(*response);
        Json::object result = FeastIdentity(pending);
        result["status"] = "accepted";
        result["phase"] = board ? "awaiting_boarding" : eat ? "awaiting_food_cast" : "awaiting_exit";
        result["pending"] = true;
        result["fenced"] = true;
        result["dispatched"] = true;
        result["boarded"] = nullptr;
        result["eaten"] = nullptr;
        result["exited"] = nullptr;
        return Response(request, true, std::move(result));
    }

    void ClearCookingMotion(Actor& actor, Player* player, char const* reason)
    {
        if (!actor.motionId.empty())
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", reason}});
        actor.motionId.clear();
        ClearCosmeticEmote(actor, player);
        player->GetMotionMaster()->Clear();
        player->StopMoving();
    }

    Json::object CraftIdentity(PendingCookingRecipe const& pending)
    {
        Json::object action{{"type", "craft_recipe"}, {"spell_id", pending.spell}};
        if (pending.batchRequested != 1)
            action["count"] = pending.batchRequested;
        return {{"scope", "known_cooking_recipe_v1"}, {"request_id", pending.request},
            {"action_type", "craft_recipe"}, {"spell_id", pending.spell}, {"cast_count", pending.count},
            {"output_item_id", pending.output}, {"expected_output_count", pending.expected},
            {"attempted_action", std::move(action)}, {"batch_requested", pending.batchRequested},
            {"batch_completed", pending.batchCompleted},
            {"batch_remaining", pending.batchRequested - pending.batchCompleted},
            {"batch_confirmed_output_count", pending.confirmedOutput},
            {"expected_output_count_total", uint64(pending.expected) * pending.batchRequested},
            {"batch_stop_requested", pending.stopRequested},
            {"batch_stopped", pending.stopRequested || pending.unknown},
            {"batch_stop_reason", pending.stopReason.empty() ? Json::value(nullptr) : Json::value(pending.stopReason)},
            {"current_cast", Json::object{{"index", std::min(pending.batchCompleted + 1, pending.batchRequested)},
                {"cast_count", pending.betweenCasts ? Json::value(nullptr) : Json::value(pending.count)},
                {"spell_id", pending.spell}, {"pending", !pending.betweenCasts},
                {"dispatched", !pending.betweenCasts}, {"cast_emitted", !pending.betweenCasts && pending.go}}}};
    }

    Json::object CraftSample(Player* player, SpellInfo const* info, uint32 output)
    {
        Json::array reagents;
        if (info)
            for (uint8 index = 0; index < MAX_SPELL_REAGENTS; ++index)
                if (info->Reagent[index] > 0 && info->ReagentCount[index])
                    reagents.emplace_back(Json::object{{"item_id", uint32(info->Reagent[index])},
                        {"count", player->GetItemCount(uint32(info->Reagent[index]), false)}});
        return {{"output_count", player->GetItemCount(output, false)},
            {"skill", player->GetPureSkillValue(SKILL_COOKING)},
            {"reagents", std::move(reagents)}, {"quest_progress", CookingQuestObjectives(player, info)}};
    }

    Json::object CookingSnapshot(Player* player)
    {
        Json::object result{{"scope", "known_cooking_recipe_v1"}, {"skill_id", uint32(SKILL_COOKING)},
            {"known", player->HasSkill(SKILL_COOKING)}, {"value", player->GetSkillValue(SKILL_COOKING)},
            {"base_value", player->GetPureSkillValue(SKILL_COOKING)},
            {"max_value", player->GetPureMaxSkillValue(SKILL_COOKING)},
            {"pending", nullptr}, {"last_receipt", nullptr},
            {"open_item", Json::object{{"pending", nullptr}, {"last_receipt", nullptr}}}};
        bool fenced = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _cookingCrafts.find(player->GetSession()); found != _cookingCrafts.end())
            {
                Json::object pending = CraftIdentity(found->second);
                pending["status"] = found->second.unknown ? "unknown" : "accepted";
                pending["phase"] = found->second.betweenCasts ? "between_casts"
                    : found->second.go ? "awaiting_product_receipt" : "casting";
                pending["pending"] = true;
                pending["fenced"] = true;
                pending["cast_emitted"] = !found->second.betweenCasts && found->second.go;
                result["pending"] = std::move(pending);
                fenced = true;
            }
            if (auto found = _cookingReceipts.find(player->GetSession()); found != _cookingReceipts.end())
                result["last_receipt"] = found->second;
            if (auto found = _cookingBooks.find(player->GetSession()); found != _cookingBooks.end())
            {
                auto& open = result.at("open_item").as_object();
                Json::object pending = CookingBookIdentity(found->second);
                pending["status"] = found->second.unknown ? "unknown" : "accepted";
                pending["phase"] = "awaiting_owned_item_loot";
                pending["pending"] = true;
                pending["fenced"] = true;
                open["pending"] = std::move(pending);
                fenced = true;
            }
            if (auto found = _cookingBookReceipts.find(player->GetSession()); found != _cookingBookReceipts.end())
                result.at("open_item").as_object()["last_receipt"] = found->second;
            fenced = fenced || _itemUses.contains(player->GetSession());
        }
        Json::array recipes;
        std::map<uint32, Json::object> focusCache;
        uint32 total = 0;
        for (auto const& [id, learned] : player->GetSpellMap())
        {
            SpellInfo const* info = sSpellMgr->GetSpellInfo(id);
            if (learned->State == PLAYERSPELL_REMOVED || !learned->Active || !player->HasActiveSpell(id)
                || !info || !info->IsAbilityOfSkillType(SKILL_COOKING)
                || (!info->HasEffect(SPELL_EFFECT_CREATE_ITEM) && !info->HasEffect(SPELL_EFFECT_CREATE_ITEM_2)))
                continue;
            ++total;
            if (recipes.size() >= 256)
                continue;
            if (!focusCache.contains(info->RequiresSpellFocus))
                focusCache.emplace(info->RequiresSpellFocus, CookingFocusFacts(player, info->RequiresSpellFocus));
            Json::object facts = CookingRecipeFacts(player, info, focusCache.at(info->RequiresSpellFocus));
            if (fenced)
            {
                facts["ready"] = false;
                facts["next_action"] = nullptr;
                facts.at("reasons").as_array().emplace_back("cooking_or_item_operation_pending");
            }
            recipes.emplace_back(std::move(facts));
        }
        result["coverage"] = Json::object{{"known_total", total}, {"included", recipes.size()},
            {"omitted", total - recipes.size()}};
        result["recipes"] = std::move(recipes);
        SpellInfo const* fire = sSpellMgr->GetSpellInfo(818);
        bool knownFire = fire && player->HasActiveSpell(818);
        bool fireReady = knownFire && !fenced && player->IsAlive() && !player->isMoving()
            && !player->IsNonMeleeSpellCast(false) && player->SpellQueue.empty()
            && !player->GetTradeData() && !player->GetSpellHistory()->HasCooldown(818)
            && player->CanExecutePendingSpellCastRequest(fire);
        result["campfire"] = Json::object{{"spell_id", 818}, {"known", knownFire}, {"ready", fireReady},
            {"cooldown_ms", knownFire ? player->GetSpellHistory()->GetRemainingCooldown(818) : 0},
            {"existing_cast_action", fireReady ? Json::value(Json::object{{"type", "cast"}, {"spell_id", 818},
                {"target_guid", std::to_string(player->GetGUID().GetRawValue())}}) : Json::value(nullptr)},
            {"meaning", "Basic Campfire uses its ordinary known-spell cast. Stop first; "
                "confirm a real fire focus before cooking."}};
        return result;
    }

    void CaptureCookingPacket(WorldSession* session, WorldPacket const& packet)
    {
        uint32 opcode = packet.GetOpcode();
        if (opcode != SMSG_SPELL_GO && opcode != SMSG_CAST_FAILED && opcode != SMSG_SPELL_FAILURE
            && opcode != SMSG_ITEM_PUSH_RESULT)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _cookingCrafts.find(session);
        if (found == _cookingCrafts.end())
            return;
        auto& pending = found->second;
        if (pending.betweenCasts)
            return;
        try
        {
            WorldPacket copy(packet);
            if (opcode == SMSG_ITEM_PUSH_RESULT)
            {
                ObjectGuid owner;
                uint32 received, created, show, slot, entry, suffix, count, inventory;
                int32 property;
                uint8 bag;
                copy >> owner >> received >> created >> show >> bag >> slot >> entry >> suffix >> property
                    >> count >> inventory;
                if (pending.go && owner == pending.owner && created == 1 && entry == pending.output && count)
                    pending.createdCount = uint32(std::min<uint64>(uint64(pending.createdCount) + count, 0xFFFFFFFF));
                return;
            }
            ObjectGuid source;
            ObjectGuid caster;
            uint8 count;
            uint32 spell;
            if (opcode == SMSG_SPELL_GO)
                copy >> source.ReadAsPacked() >> caster.ReadAsPacked();
            else if (opcode == SMSG_SPELL_FAILURE)
                copy >> caster.ReadAsPacked();
            copy >> count >> spell;
            if (count != pending.count || spell != pending.spell
                || (opcode != SMSG_CAST_FAILED && caster != pending.owner)
                || (opcode == SMSG_SPELL_GO && source != pending.owner))
                return;
            if (opcode == SMSG_SPELL_GO)
                pending.go = true;
            else
            {
                uint8 failure;
                copy >> failure;
                pending.rejected = true;
                pending.failure = failure;
            }
        }
        catch (std::exception const&)
        {
            // Missing or malformed diagnostics never authorize another craft.
        }
    }

    bool CookingBatchSupersededBy(std::string const& type)
    {
        static std::set<std::string> const actions{"stop", "move_to", "follow", "attack", "cast", "loot",
            "interact", "gossip_select", "accept_quest", "complete_quest", "request_reward", "reward_quest",
            "taxi_start", "vehicle_board", "vehicle_action", "vehicle_exit", "trade_begin", "trade_accept",
            "trade_offer_item", "trade_offer_money", "trade_clear_item", "vendor_buy", "vendor_sell", "sell_greys",
            "vendor_repair", "vendor_buyback", "train_spell", "equip_item", "unequip_item", "use_item",
            "open_item", "destroy_item", "resurrection_respond"};
        return actions.contains(type);
    }

    std::optional<Json::object> StopCookingBatch(Actor& actor, Player* player, std::string const& reason)
    {
        uint32 interrupt = 0;
        std::optional<Json::object> stopped;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _cookingCrafts.find(actor.session.get());
            if (found == _cookingCrafts.end() || found->second.batchRequested <= 1)
                return std::nullopt;
            auto& pending = found->second;
            // Latch this before any normal interrupt or replacement action can produce packets.
            pending.stopRequested = true;
            if (pending.stopReason.empty())
                pending.stopReason = reason;
            if (!pending.betweenCasts && !pending.go && player && pending.owner == player->GetGUID())
                interrupt = pending.spell;
            stopped = Json::object{{"request_id", pending.request}, {"spell_id", pending.spell},
                {"batch_requested", pending.batchRequested}, {"further_casts_blocked", true}, {"stop_requested", true}};
        }
        if (interrupt)
            player->InterruptNonMeleeSpells(false, interrupt);
        return stopped;
    }

    Json::array CookingObjectiveDeltas(Json::object const& before, Json::object const& after)
    {
        Json::array result;
        for (auto const& old : before.at("quest_progress").as_array())
            for (auto const& current : after.at("quest_progress").as_array())
                if (old.as_object().at("quest_id") == current.as_object().at("quest_id")
                    && old.as_object().at("index") == current.as_object().at("index"))
                {
                    Json::object change = current.as_object();
                    change["before"] = old.as_object().at("current");
                    change["delta"] = int64(Unsigned(current.as_object(), "current"))
                        - int64(Unsigned(old.as_object(), "current"));
                    result.emplace_back(std::move(change));
                }
        return result;
    }

    void AddCookingBatchProgress(Json::object& receipt, PendingCookingRecipe const& pending,
        Json::object const& after)
    {
        for (auto const& field : CraftIdentity(pending))
            receipt[field.key()] = field.value();
        auto const& before = pending.batchBefore.empty() ? pending.before : pending.batchBefore;
        receipt["batch_before"] = before;
        receipt["batch_after"] = after;
        receipt["batch_quest_objective_deltas"] = CookingObjectiveDeltas(before, after);
        receipt["last_cast"] = pending.lastCast.empty() ? Json::value(nullptr) : Json::value(pending.lastCast);
    }

    void PublishCookingReceipt(Actor& actor, PendingCookingRecipe pending,
        Json::object receipt, bool retain, bool ok)
    {
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _cookingCrafts.find(actor.session.get());
            if (found == _cookingCrafts.end() || found->second.request != pending.request
                || found->second.count != pending.count)
                return;
            if (found->second.stopRequested)
            {
                pending.stopRequested = true;
                pending.stopReason = found->second.stopReason;
                receipt["batch_stop_requested"] = true;
                receipt["batch_stopped"] = true;
                receipt["batch_stop_reason"] = pending.stopReason;
            }
            if (retain)
                found->second = pending;
            else
                _cookingCrafts.erase(found);
            _cookingReceipts[actor.session.get()] = receipt;
        }
        Json::object result = receipt;
        result["craft_receipt"] = std::move(receipt);
        Finish(pending.request, ok, std::move(result));
    }

    void FinishStoppedCookingBatch(Actor& actor, Player* player, PendingCookingRecipe pending,
        std::string const& reason, Json::value readiness = nullptr)
    {
        pending.stopRequested = true;
        if (pending.stopReason.empty())
            pending.stopReason = reason;
        Json::object after = CraftSample(player, sSpellMgr->GetSpellInfo(pending.spell), pending.output);
        Json::object receipt{{"status", "failed"}, {"phase", "batch_stopped"}, {"pending", false},
            {"fenced", false}, {"outcome_uncertain", false}, {"dispatched", pending.batchCompleted != 0},
            {"cast_emitted", false}, {"crafted", false}, {"output_count_delta", nullptr},
            {"reason", pending.stopReason}, {"next_cast_readiness", std::move(readiness)}, {"timestamp", Timestamp()}};
        AddCookingBatchProgress(receipt, pending, after);
        PublishCookingReceipt(actor, pending, std::move(receipt), false, false);
    }

    void DispatchCookingCast(Actor& actor, Player* player, PendingCookingRecipe const& pending)
    {
        WorldPacket packet(CMSG_CAST_SPELL, 32);
        packet << pending.count << pending.spell << uint8(0);
        SpellCastTargets targets;
        targets.SetUnitTarget(player);
        targets.Write(packet);
        actor.session->HandleCastSpellOpcode(packet);
    }

    void AdvanceCookingBatch(Actor& actor, Player* player, PendingCookingRecipe pending)
    {
        if (pending.stopRequested)
        {
            FinishStoppedCookingBatch(actor, player, pending, pending.stopReason);
            return;
        }
        SpellInfo const* info = sSpellMgr->GetSpellInfo(pending.spell);
        CookingRecipe recipe = ReviewedCookingRecipe(info);
        if (!recipe.spell || !player->HasActiveSpell(pending.spell))
        {
            FinishStoppedCookingBatch(actor, player, pending, "recipe_not_known_or_supported");
            return;
        }
        Json::object facts = CookingRecipeFacts(player, info, CookingFocusFacts(player, info->RequiresSpellFocus));
        if (!facts.at("ready").as_bool())
        {
            auto const& reasons = facts.at("reasons").as_array();
            bool timingOnly = !reasons.empty() && std::all_of(reasons.begin(), reasons.end(),
                [](Json::value const& value)
            {
                return value == "spell_in_progress" || value == "spell_cooldown" || value == "global_cooldown"
                    || value == "spell_not_ready";
            });
            if (timingOnly && std::chrono::steady_clock::now() - pending.started < std::chrono::seconds(30))
                return;
            FinishStoppedCookingBatch(actor, player, pending, timingOnly ? "normal_cast_readiness_timeout"
                : "next_cooking_cast_not_ready", facts);
            return;
        }
        if (!++actor.nextCookingCastCount)
            ++actor.nextCookingCastCount;
        pending.count = actor.nextCookingCastCount;
        pending.go = false;
        pending.rejected = false;
        pending.failure = 0;
        pending.createdCount = 0;
        pending.betweenCasts = false;
        pending.before = CraftSample(player, info, pending.output);
        pending.reagentsRequired = !player->CanNoReagentCast(info);
        pending.started = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _cookingCrafts.find(actor.session.get());
            if (found == _cookingCrafts.end() || found->second.request != pending.request
                || found->second.stopRequested || !found->second.betweenCasts)
                return;
            found->second = pending;
        }
        DispatchCookingCast(actor, player, pending);
        Json::object receipt = CraftIdentity(pending);
        receipt["status"] = "accepted";
        receipt["phase"] = "casting";
        receipt["pending"] = true;
        receipt["fenced"] = true;
        receipt["outcome_uncertain"] = false;
        receipt["dispatched"] = true;
        receipt["crafted"] = nullptr;
        receipt["output_count_delta"] = nullptr;
        AddCookingBatchProgress(receipt, pending, pending.before);
        // Do not overwrite synchronous GO/product capture with this pre-dispatch copy.
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _cookingReceipts[actor.session.get()] = receipt;
        }
        Json::object result = receipt;
        result["craft_receipt"] = std::move(receipt);
        Finish(pending.request, true, std::move(result));
    }

    void FinalizeCookingSession(Actor& actor, Player* player, std::string const& reason)
    {
        StopCookingBatch(actor, player, reason);
        if (player)
            ProcessCooking(actor, player); // Consume already verified product or definite normal interruption first.
        std::optional<PendingCookingRecipe> pending;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _cookingCrafts.find(actor.session.get()); found != _cookingCrafts.end())
                pending = found->second;
        }
        if (!pending)
            return;
        pending->stopRequested = true;
        if (pending->stopReason.empty())
            pending->stopReason = reason;
        bool currentSample = player && player->GetGUID() == pending->owner;
        Json::object after;
        if (currentSample)
            after = CraftSample(player, sSpellMgr->GetSpellInfo(pending->spell), pending->output);
        else if (pending->lastCast.if_contains("after"))
            after = pending->lastCast.at("after").as_object();
        else
            after = pending->batchBefore.empty() ? pending->before : pending->batchBefore;
        bool unknown = !pending->betweenCasts;
        pending->unknown = unknown;
        Json::object receipt{{"status", unknown ? "unknown" : "failed"},
            {"phase", unknown ? "session_ended_product_unconfirmed" : "batch_stopped"},
            {"pending", unknown}, {"fenced", unknown}, {"outcome_uncertain", unknown},
            {"dispatched", !pending->betweenCasts || pending->batchCompleted != 0},
            {"cast_emitted", !pending->betweenCasts && pending->go},
            {"crafted", unknown ? Json::value(nullptr) : Json::value(false)},
            {"output_count_delta", nullptr}, {"reason", pending->stopReason},
            {"native_execution_ended", true}, {"further_casts_blocked", true},
            {"batch_after_is_current", currentSample}, {"timestamp", Timestamp()}};
        AddCookingBatchProgress(receipt, *pending, after);
        // Keep the original cached UUID receipt. Session cleanup may remove its per-session map,
        // but an unproven current cast never becomes a definite failure or permission to repeat it.
        PublishCookingReceipt(actor, *pending, std::move(receipt), false, unknown);
    }

    void ProcessCooking(Actor& actor, Player* player)
    {
        std::optional<PendingCookingRecipe> pending;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _cookingCrafts.find(actor.session.get()); found != _cookingCrafts.end())
                pending = found->second;
        }
        if (!pending)
            return;
        if (pending->owner != player->GetGUID())
        {
            if (pending->unknown && pending->stopReason == "craft_actor_changed")
                return;
            pending->stopRequested = true;
            pending->unknown = true;
            pending->stopReason = "craft_actor_changed";
            Json::object receipt = CraftIdentity(*pending);
            receipt["status"] = "unknown";
            receipt["phase"] = "actor_identity_unconfirmed";
            receipt["pending"] = true;
            receipt["fenced"] = true;
            receipt["outcome_uncertain"] = true;
            receipt["crafted"] = nullptr;
            PublishCookingReceipt(actor, *pending, std::move(receipt), true, true);
            return;
        }
        if (pending->batchRequested > 1 && (!player->IsAlive() || player->IsInCombat() || player->isMoving()
            || actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path"
            || ProtectionUncertain(player)))
        {
            StopCookingBatch(actor, player, !player->IsAlive() ? "character_died"
                : player->IsInCombat() ? "combat_started" : player->isMoving() ? "character_moved"
                : "protected_creature_avoidance");
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _cookingCrafts.find(actor.session.get()); found != _cookingCrafts.end())
                pending = found->second;
        }
        if (pending->betweenCasts)
        {
            AdvanceCookingBatch(actor, player, *pending);
            return;
        }
        SpellInfo const* info = sSpellMgr->GetSpellInfo(pending->spell);
        Json::object after = CraftSample(player, info, pending->output);
        int64 delta = int64(Unsigned(after, "output_count")) - int64(Unsigned(pending->before, "output_count"));
        bool reagentProof = true;
        if (pending->reagentsRequired && info)
        {
            std::map<uint32, uint32> required;
            for (uint8 index = 0; index < MAX_SPELL_REAGENTS; ++index)
                if (info->Reagent[index] > 0)
                    required[uint32(info->Reagent[index])] += info->ReagentCount[index];
            for (auto const& [entry, count] : required)
            {
                auto const& before = pending->before.at("reagents").as_array();
                auto old = std::find_if(before.begin(), before.end(), [entry](Json::value const& value)
                {
                    return Unsigned(value.as_object(), "item_id") == entry;
                });
                uint32 current = player->GetItemCount(entry, false);
                reagentProof = reagentProof && old != before.end()
                    && Unsigned(old->as_object(), "count") >= count
                    && Unsigned(old->as_object(), "count") - count == current;
            }
        }
        bool crafted = pending->go && pending->createdCount == pending->expected && delta == pending->expected
            && (!pending->reagentsRequired || reagentProof);
        bool rejected = pending->rejected && !pending->go;
        bool expired = std::chrono::steady_clock::now() - pending->started > std::chrono::seconds(30);
        if (!crafted && !rejected && (!expired || pending->unknown))
            return;
        bool unknown = !crafted && !rejected;
        Json::object receipt = CraftIdentity(*pending);
        receipt["status"] = crafted ? "completed" : rejected ? "failed" : "unknown";
        receipt["phase"] = crafted ? "crafted" : rejected ? "cast_rejected" : "product_unconfirmed";
        receipt["pending"] = unknown;
        receipt["fenced"] = unknown;
        receipt["outcome_uncertain"] = unknown;
        receipt["dispatched"] = true;
        receipt["cast_emitted"] = pending->go;
        receipt["cast_rejected"] = pending->rejected;
        receipt["failure_code"] = pending->rejected ? Json::value(pending->failure) : Json::value(nullptr);
        receipt["crafted"] = crafted ? Json::value(true) : rejected ? Json::value(false) : Json::value(nullptr);
        receipt["output_count_delta"] = delta;
        receipt["created_item_packet_observed"] = pending->createdCount == pending->expected;
        receipt["created_item_count"] = pending->createdCount;
        receipt["normal_reagent_check_required"] = pending->reagentsRequired;
        receipt["reagents_consumed_verified"] = pending->reagentsRequired
            ? Json::value(reagentProof) : Json::value(nullptr);
        receipt["before"] = pending->before;
        receipt["after"] = after;
        receipt["skill_before"] = pending->before.at("skill");
        receipt["skill_after"] = after.at("skill");
        receipt["quest_progress_before"] = pending->before.at("quest_progress");
        receipt["quest_progress_after"] = after.at("quest_progress");
        Json::array objectives;
        for (auto const& old : pending->before.at("quest_progress").as_array())
            for (auto const& current : after.at("quest_progress").as_array())
                if (old.as_object().at("quest_id") == current.as_object().at("quest_id")
                    && old.as_object().at("index") == current.as_object().at("index"))
                {
                    Json::object change = current.as_object();
                    change["before"] = old.as_object().at("current");
                    change["delta"] = int64(Unsigned(current.as_object(), "current"))
                        - int64(Unsigned(old.as_object(), "current"));
                    objectives.emplace_back(std::move(change));
                }
        receipt["quest_objective_deltas"] = std::move(objectives);
        receipt["reason"] = crafted ? "normal_cooking_product_verified"
            : rejected ? "normal_cooking_cast_rejected" : "cooking_product_unconfirmed_do_not_retry";
        receipt["timestamp"] = Timestamp();
        if (crafted)
        {
            receipt.at("current_cast").as_object()["pending"] = false;
            pending->lastCast = receipt;
            ++pending->batchCompleted;
            pending->confirmedOutput += pending->expected;
            pending->betweenCasts = true;
            if (pending->batchCompleted < pending->batchRequested && !pending->stopRequested)
            {
                pending->started = std::chrono::steady_clock::now();
                receipt["status"] = "accepted";
                receipt["phase"] = "between_casts";
                receipt["pending"] = true;
                receipt["fenced"] = true;
                receipt["crafted"] = nullptr;
                receipt["cast_emitted"] = false;
                receipt["output_count_delta"] = nullptr;
                AddCookingBatchProgress(receipt, *pending, after);
                PublishCookingReceipt(actor, *pending, std::move(receipt), true, true);
                return;
            }
            if (pending->batchCompleted < pending->batchRequested)
            {
                receipt["status"] = "failed";
                receipt["phase"] = "batch_stopped";
                receipt["crafted"] = false;
                receipt["reason"] = pending->stopReason;
                rejected = true;
            }
        }
        if (rejected && pending->batchRequested > 1)
        {
            pending->stopRequested = true;
            if (pending->stopReason.empty())
                pending->stopReason = "normal_cooking_cast_rejected";
        }
        if (unknown)
        {
            pending->unknown = true;
            if (pending->batchRequested > 1)
            {
                pending->stopRequested = true;
                if (pending->stopReason.empty())
                    pending->stopReason = "cooking_product_unconfirmed_do_not_retry";
            }
        }
        AddCookingBatchProgress(receipt, *pending, after);
        if (!unknown)
            receipt.at("current_cast").as_object()["pending"] = false;
        PublishCookingReceipt(actor, *pending, std::move(receipt), unknown, !rejected);
    }

    Json::object CraftRecipeAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        auto value = action.if_contains("spell_id");
        auto countValue = action.if_contains("count");
        if (action.size() != (countValue ? 3 : 2) || Text(action, "type") != "craft_recipe" || !value
            || (!value->is_uint64() && !value->is_int64())
            || (value->is_int64() && value->as_int64() <= 0) || !value->to_number<uint64>()
            || value->to_number<uint64>() > 0xFFFFFFFF)
            return Error(request, "invalid_craft_recipe", "Expected type, a known Cooking spell_id and optional count");
        uint32 batchCount = 1;
        if (countValue)
        {
            if ((!countValue->is_int64() && !countValue->is_uint64())
                || (countValue->is_int64() && countValue->as_int64() <= 0)
                || !countValue->to_number<uint64>() || countValue->to_number<uint64>() > 100)
                return Error(request, "invalid_craft_recipe", "count is the number of casts, from 1 through 100");
            batchCount = uint32(countValue->to_number<uint64>());
        }
        uint32 spellId = uint32(value->to_number<uint64>());
        if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path"
            || ProtectionUncertain(player))
            return Error(request, "protection_escape", "Protected creature avoidance owns execution");
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _cookingCrafts.find(actor.session.get()); found != _cookingCrafts.end())
            {
                auto response = Error(request, "cooking_craft_in_progress",
                    "Inspect the original craft UUID; do not repeat it");
                response["result"] = CraftIdentity(found->second);
                return response;
            }
            if (_feastPending.contains(actor.session.get()) || _itemUses.contains(actor.session.get())
                || _cookingBooks.contains(actor.session.get()))
                return Error(request, "item_operation_pending", "Resolve the original item operation before crafting");
        }
        SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId);
        CookingRecipe recipe = ReviewedCookingRecipe(info);
        if (!recipe.spell || !player->HasActiveSpell(spellId))
            return Error(request, "recipe_not_known_or_supported", "Choose a current supported known Cooking recipe");
        Json::object facts = CookingRecipeFacts(player, info, CookingFocusFacts(player, info->RequiresSpellFocus));
        if (!facts.at("ready").as_bool())
        {
            auto response = Error(request, "cooking_recipe_not_ready", "Inspect current Cooking recipe reasons");
            response["result"] = Json::object{{"recipe", std::move(facts)}};
            return response;
        }
        PendingCookingRecipe pending;
        pending.request = Text(request, "id");
        pending.owner = player->GetGUID();
        pending.spell = spellId;
        pending.output = recipe.output;
        pending.expected = recipe.count;
        pending.reagentsRequired = !player->CanNoReagentCast(info);
        if (!++actor.nextCookingCastCount)
            ++actor.nextCookingCastCount;
        pending.count = actor.nextCookingCastCount;
        pending.before = CraftSample(player, info, recipe.output);
        pending.batchBefore = pending.before;
        pending.batchRequested = batchCount;
        pending.started = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _cookingCrafts[actor.session.get()] = pending;
        }
        ClearCookingMotion(actor, player, "superseded_by_crafting");
        DispatchCookingCast(actor, player, pending);
        Json::object result = CraftIdentity(pending);
        result["status"] = "accepted";
        result["phase"] = "casting";
        result["pending"] = true;
        result["fenced"] = true;
        result["outcome_uncertain"] = false;
        result["dispatched"] = true;
        result["crafted"] = nullptr;
        result["output_count_delta"] = nullptr;
        return Response(request, true, std::move(result));
    }

    Json::object CookingBookIdentity(PendingCookingBook const& pending)
    {
        return {{"scope", "cooking_cookbook_open_v1"}, {"request_id", pending.request},
            {"action_type", "open_item"}, {"item_guid", std::to_string(pending.item.GetRawValue())},
            {"item_id", pending.entry}, {"attempted_action", Json::object{{"type", "open_item"},
                {"item_guid", std::to_string(pending.item.GetRawValue())}}}};
    }

    std::optional<Json::object> ProcessCookingBookResult(Actor& actor, Player* player)
    {
        PendingCookingBook pending;
        LootWindow window;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _cookingBooks.find(actor.session.get());
            if (found == _cookingBooks.end() || found->second.unknown)
                return std::nullopt;
            pending = found->second;
            if (auto loot = _lootWindows.find(actor.session.get()); loot != _lootWindows.end())
                window = loot->second;
        }
        bool received = PickupReceiptMatches(pending.request, pending.item.GetRawValue(), window.valid,
            window.openingRequest, window.guid.GetRawValue(), player->GetLootGUID().GetRawValue());
        bool expired = std::chrono::steady_clock::now() - pending.started > std::chrono::seconds(20);
        if (!received && !expired)
            return std::nullopt;
        Json::object receipt = CookingBookIdentity(pending);
        receipt["status"] = "unknown";
        receipt["phase"] = "owned_item_loot_unconfirmed";
        receipt["pending"] = true;
        receipt["fenced"] = true;
        receipt["outcome_uncertain"] = true;
        receipt["opened"] = received ? Json::value(true) : Json::value(nullptr);
        receipt["stored_recipe_items"] = Json::array{};
        if (received)
        {
            try
            {
                Json::object request{{"id", pending.request}, {"op", "action"}, {"character", player->GetName()}};
                Json::object stored = StoreLootWindow(request, actor, pending.item, window);
                bool ok = stored.at("ok").as_bool();
                Json::object result = stored.at("result").as_object();
                Json::array recipes;
                if (auto items = result.if_contains("items"); items && items->is_array())
                    for (auto const& value : items->as_array())
                        if (ItemTemplate const* item = sObjectMgr->GetItemTemplate(
                                Unsigned(value.as_object(), "item_id"));
                            item && item->Class == ITEM_CLASS_RECIPE && item->SubClass == ITEM_SUBCLASS_COOKING_RECIPE)
                            recipes.emplace_back(value);
                receipt["status"] = ok ? "completed" : "failed";
                receipt["phase"] = ok ? "recipe_loot_stored" : "recipe_loot_not_stored";
                receipt["pending"] = false;
                receipt["fenced"] = false;
                receipt["outcome_uncertain"] = false;
                receipt["stored_recipe_items"] = std::move(recipes);
                receipt["loot_result"] = std::move(result);
                receipt["source_item_still_carried"] = CarriedItem(player, player->GetItemByGuid(pending.item));
            }
            catch (std::exception const&)
            {
                // The normal store/release path may already have changed bags.
                // Never repeat it after losing a terminal receipt.
            }
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _cookingBooks.find(actor.session.get());
            if (found == _cookingBooks.end() || found->second.request != pending.request)
                return std::nullopt;
            _cookingBookReceipts[actor.session.get()] = receipt;
            if (Text(receipt, "status") == "unknown")
                found->second.unknown = true;
            else
            {
                _cookingBooks.erase(found);
                _openingLoot.erase(actor.session.get());
            }
        }
        Json::object result = receipt;
        result["open_item_receipt"] = receipt;
        return Response(Json::object{{"id", pending.request}, {"op", "action"}, {"character", player->GetName()}},
            Text(receipt, "status") != "failed", std::move(result));
    }

    void ProcessCookingBook(Actor& actor, Player* player)
    {
        if (auto response = ProcessCookingBookResult(actor, player))
            Finish(Text(response->at("result").as_object(), "request_id"), response->at("ok").as_bool(),
                response->at("result").as_object());
    }

    Json::object OpenCookingBookAction(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        if (action.size() != 2 || Text(action, "type") != "open_item" || !action.if_contains("item_guid"))
            return Error(request, "invalid_open_item", "Expected only type and an exact carried cookbook item_guid");
        std::string text = Text(action, "item_guid");
        if (text.empty() || text.front() == '0')
            return Error(request, "invalid_item_guid", "Use a canonical nonzero decimal item GUID");
        ObjectGuid guid(GuidNumber(action, "item_guid"));
        if (text != std::to_string(guid.GetRawValue()))
            return Error(request, "invalid_item_guid", "Use a canonical nonzero decimal item GUID");
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (_feastPending.contains(actor.session.get()) || _cookingBooks.contains(actor.session.get())
                || _itemUses.contains(actor.session.get())
                || _cookingCrafts.contains(actor.session.get()) || !actor.lootId.empty())
                return Error(request, "item_operation_pending",
                    "Resolve the original item or loot request before opening");
        }
        Item* item = player->GetItemByGuid(guid);
        Json::object state = CookingBookOpenState(player, item);
        if (!state.at("ready").as_bool())
        {
            auto response = Error(request, "cooking_book_not_ready", "Inspect current cookbook open_state reasons");
            response["result"] = Json::object{{"open_state", std::move(state)}};
            return response;
        }
        uint8 bag = item->GetBagSlot();
        uint8 slot = item->GetSlot();
        PendingCookingBook pending;
        pending.request = Text(request, "id");
        pending.owner = player->GetGUID();
        pending.item = guid;
        pending.entry = item->GetEntry();
        pending.started = std::chrono::steady_clock::now();
        if (player->GetLootGUID())
        {
            WorldPacket release(CMSG_LOOT_RELEASE, 8);
            release << player->GetLootGUID();
            actor.session->HandleLootReleaseOpcode(release);
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _lootWindows.erase(actor.session.get());
            _cookingBooks[actor.session.get()] = pending;
            _openingLoot[actor.session.get()] = {pending.request, guid, 0, 0};
        }
        WorldPacket packet(CMSG_OPEN_ITEM, 2);
        packet << bag << slot;
        actor.session->HandleOpenItemOpcode(packet);
        // The normal loot/release path may destroy an emptied cookbook.
        if (auto response = ProcessCookingBookResult(actor, player))
            return std::move(*response);
        Json::object result = CookingBookIdentity(pending);
        result["status"] = "accepted";
        result["phase"] = "awaiting_owned_item_loot";
        result["pending"] = true;
        result["fenced"] = true;
        result["opened"] = nullptr;
        result["stored_recipe_items"] = Json::array{};
        return Response(request, true, std::move(result));
    }

    Json::object ItemUseIdentity(PendingItemUse const& pending)
    {
        Json::object result{{"request_id", pending.request}, {"action_type", "use_item"},
            {"item_guid", std::to_string(pending.item.GetRawValue())}, {"item_id", pending.entry},
            {"spell_id", pending.spell}, {"cast_count", pending.count},
            {"attempted_action", Json::object{{"type", "use_item"},
                {"item_guid", std::to_string(pending.item.GetRawValue())}}}};
        if (pending.questNet)
        {
            result["scope"] = "quest_focus_item_use_v1";
            result["quest_id"] = 9452;
            result["quest_item_id"] = 23614;
            result["focus_guid"] = std::to_string(pending.questFocus.GetRawValue());
            result["cast_may_spawn_hostile"] = true;
        }
        if (pending.learnRecipeSpell)
        {
            result["scope"] = "cooking_recipe_learn_v1";
            result["expected_recipe_spell_id"] = pending.learnRecipeSpell;
        }
        if (pending.homeBind)
        {
            result["scope"] = "self_home_bind_v1";
            result["teleports_to_home_bind"] = true;
            result["home_bind_destination"] = pending.homeBindDestination;
            result["arrived_at_home_bind"] = nullptr;
        }
        return result;
    }

    Json::object ItemUseSnapshot(Player* player)
    {
        Json::object result{{"pending", nullptr}, {"last_receipt", nullptr}};
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (auto found = _itemUses.find(player->GetSession()); found != _itemUses.end())
        {
            Json::object pending = ItemUseIdentity(found->second);
            pending["status"] = found->second.unknown ? "unknown" : "accepted";
            pending["pending"] = true;
            pending["fenced"] = true;
            if (found->second.homeBind)
            {
                pending["cast_emitted"] = found->second.go;
                pending["phase"] = found->second.go ? "awaiting_home_bind_arrival" : "casting";
            }
            result["pending"] = std::move(pending);
        }
        if (auto found = _itemUseReceipts.find(player->GetSession()); found != _itemUseReceipts.end())
            result["last_receipt"] = found->second;
        return result;
    }

    Json::object ItemUseSample(Player* player, ObjectGuid source, uint32 entry, uint32 spell, uint8 slot,
        bool homeBind = false, uint32 learnRecipe = 0, bool questNet = false)
    {
        Item* item = player->GetItemByGuid(source);
        bool carried = CarriedItem(player, item);
        SpellInfo const* info = sSpellMgr->GetSpellInfo(spell);
        Json::object result{{"source_present", carried}, {"source_count", carried ? item->GetCount() : 0},
            {"entry_count", player->GetItemCount(entry, false)},
            {"charges", carried ? Json::value(item->GetSpellCharges(slot)) : Json::value(nullptr)},
            {"cooldown_ms", info ? player->GetSpellHistory()->GetRemainingCooldown(info, entry)
                : player->GetSpellHistory()->GetRemainingCooldown(spell)},
            {"health", player->GetHealth()}, {"max_health", player->GetMaxHealth()},
            {"mana", player->GetPower(POWER_MANA)}, {"max_mana", player->GetMaxPower(POWER_MANA)},
            {"self_aura_present", player->GetAura(spell, player->GetGUID(), source) != nullptr}};
        if (learnRecipe)
            result["recipe_known"] = player->HasSpell(learnRecipe);
        if (questNet)
        {
            result["quest_item_count"] = player->GetItemCount(23614, false);
            result["quest_status"] = uint32(player->GetQuestStatus(9452));
        }
        if (homeBind)
        {
            result["map_id"] = player->GetMapId();
            result["position"] = PositionOf(player);
            result["is_being_teleported"] = player->IsBeingTeleported();
        }
        return result;
    }

    void CaptureItemUsePacket(WorldSession* session, WorldPacket const& packet)
    {
        uint32 opcode = packet.GetOpcode();
        if (opcode != SMSG_SPELL_GO && opcode != SMSG_CAST_FAILED && opcode != SMSG_SPELL_FAILURE
            && opcode != SMSG_INVENTORY_CHANGE_FAILURE)
            return;
        std::lock_guard<std::mutex> lock(_eventMutex);
        auto found = _itemUses.find(session);
        if (found == _itemUses.end())
            return;
        PendingItemUse& pending = found->second;
        try
        {
            WorldPacket copy(packet);
            if (opcode == SMSG_INVENTORY_CHANGE_FAILURE)
            {
                // An inventory error has no cast identity. Attribute it only
                // within the exact synchronous normal-handler invocation.
                if (CurrentGuardAction && CurrentGuardAction->request == pending.request
                    && CurrentGuardAction->owner == pending.owner && !pending.go)
                {
                    uint8 error;
                    copy >> error;
                    if (error != EQUIP_ERR_OK)
                    {
                        pending.rejected = true;
                        pending.failure = error;
                        pending.failureSource = "inventory_error";
                    }
                }
                return;
            }
            ObjectGuid castItem;
            ObjectGuid caster;
            uint8 count;
            uint32 spell;
            if (opcode == SMSG_SPELL_GO)
                copy >> castItem.ReadAsPacked() >> caster.ReadAsPacked();
            else if (opcode == SMSG_SPELL_FAILURE)
                copy >> caster.ReadAsPacked();
            copy >> count >> spell;
            if (!ItemUseCastMatches(pending.owner.GetRawValue(), pending.item.GetRawValue(),
                pending.spell, pending.count, caster.GetRawValue(), castItem.GetRawValue(), spell, count,
                opcode != SMSG_CAST_FAILED, opcode == SMSG_SPELL_GO))
                return;
            if (opcode == SMSG_SPELL_GO)
                pending.go = true;
            else
            {
                uint8 error;
                copy >> error;
                pending.rejected = true;
                pending.failure = error;
                pending.failureSource = opcode == SMSG_CAST_FAILED ? "cast_failed" : "cast_interrupted";
            }
        }
        catch (std::exception const&)
        {
            // A malformed/missing diagnostic can only leave an uncertain
            // outcome. It must never authorize a duplicate consumable use.
        }
    }

    void PlayObservedItemVisual(Player* player, PendingItemUse const& pending, bool auraNew, bool uncertain)
    {
        ItemTemplate const* item = sObjectMgr->GetItemTemplate(pending.entry);
        Aura const* aura = player->GetAura(pending.spell, player->GetGUID(), pending.item);
        ObservedItemVisualFacts facts;
        facts.foodItem = item && item->Class == ITEM_CLASS_CONSUMABLE && item->SubClass == ITEM_SUBCLASS_FOOD;
        facts.castEmitted = pending.go;
        facts.applied = auraNew;
        facts.uncertain = uncertain;
        facts.newMatchingAura = auraNew && aura;
        facts.notSeatedAura = aura && (aura->GetSpellInfo()->AuraInterruptFlags & AURA_INTERRUPT_FLAG_NOT_SEATED);
        facts.healthRegen = aura && aura->HasEffectType(SPELL_AURA_MOD_REGEN);
        facts.manaRegen = aura && aura->HasEffectType(SPELL_AURA_MOD_POWER_REGEN);
        if (uint32 kit = ObservedItemVisualKit(facts); kit && player->IsAlive())
            player->SendPlaySpellVisual(kit);
    }

    void ProcessItemUse(Actor& actor, Player* player)
    {
        std::optional<PendingItemUse> pending;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _itemUses.find(actor.session.get()); found != _itemUses.end())
                pending = found->second;
        }
        if (!pending)
            return;
        bool expired = std::chrono::steady_clock::now() - pending->started > std::chrono::seconds(30);
        ItemUseProgress progress = ItemUseReceiptProgress(pending->go, pending->rejected, expired);
        bool arrived = false;
        if (pending->homeBind)
        {
            auto const& home = pending->homeBindDestination;
            arrived = pending->go && actor.teleportAckSerial > pending->teleportAckSerial
                && !player->IsBeingTeleported() && player->GetMapId() == Unsigned(home, "map_id")
                && player->GetExactDist(float(Number(home, "x")), float(Number(home, "y")),
                    float(Number(home, "z"))) <= 1.0f;
            progress = arrived ? ItemUseProgress::Emitted
                : pending->rejected && !pending->go ? ItemUseProgress::Rejected
                : expired ? ItemUseProgress::Unknown : ItemUseProgress::Waiting;
        }
        bool learnedRecipe = pending->learnRecipeSpell && pending->go && !pending->recipeKnownBefore
            && player->HasSpell(pending->learnRecipeSpell);
        if (pending->learnRecipeSpell)
            progress = learnedRecipe ? ItemUseProgress::Emitted
                : pending->rejected && !pending->go ? ItemUseProgress::Rejected
                : expired ? ItemUseProgress::Unknown : ItemUseProgress::Waiting;
        if (progress == ItemUseProgress::Waiting || (progress == ItemUseProgress::Unknown && pending->unknown))
            return;
        bool uncertain = progress == ItemUseProgress::Unknown;
        Json::object receipt = ItemUseIdentity(*pending);
        Json::object after = ItemUseSample(player, pending->item, pending->entry, pending->spell, pending->slot,
            pending->homeBind, pending->learnRecipeSpell, pending->questNet);
        receipt["status"] = uncertain ? "unknown" : pending->go ? "completed" : "failed";
        receipt["pending"] = uncertain;
        receipt["fenced"] = uncertain;
        receipt["dispatched"] = true;
        receipt["cast_emitted"] = pending->go;
        receipt["cast_rejected"] = pending->rejected;
        receipt["failure_source"] = pending->failureSource;
        receipt["failure_code"] = pending->rejected ? Json::value(pending->failure) : Json::value(nullptr);
        receipt["before"] = pending->before;
        receipt["after"] = after;
        auto delta = [&after, &pending](char const* key)
        {
            return int64(Number(after, key)) - int64(Number(pending->before, key));
        };
        Json::object changes{{"source_count", delta("source_count")}, {"entry_count", delta("entry_count")},
            {"health", delta("health")}, {"mana", delta("mana")},
            {"charges", nullptr}, {"cooldown_ms", delta("cooldown_ms")}};
        if (pending->questNet)
        {
            changes["quest_item_count"] = delta("quest_item_count");
            receipt["quest_item_count_before"] = Unsigned(pending->before, "quest_item_count");
            receipt["quest_item_count_after"] = Unsigned(after, "quest_item_count");
            receipt["quest_status_after"] = Unsigned(after, "quest_status");
            receipt["quest_outcome"] = delta("quest_item_count") > 0
                ? "fish_inventory_increased" : "no_fish_inventory_increase_observed";
            receipt["cast_receipt_is_not_quest_success"] = true;
        }
        bool chargesReduced = false;
        if (after.at("charges").is_int64() && pending->before.at("charges").is_int64())
        {
            int64 beforeCharges = pending->before.at("charges").as_int64();
            int64 afterCharges = after.at("charges").as_int64();
            changes["charges"] = afterCharges - beforeCharges;
            chargesReduced = std::abs(afterCharges) < std::abs(beforeCharges);
        }
        bool auraNew = pending->aura && after.at("self_aura_present").as_bool()
            && !pending->before.at("self_aura_present").as_bool();
        bool countReduced = delta("source_count") < 0 && delta("entry_count") < 0;
        bool inventoryUnchanged = delta("source_count") == 0 && delta("entry_count") == 0 && !chargesReduced;
        receipt["consumed"] = pending->go && (countReduced || chargesReduced) ? Json::value(true)
            : !uncertain && inventoryUnchanged ? Json::value(false) : Json::value(nullptr);
        receipt["applied"] = pending->homeBind
            ? arrived ? Json::value(true) : !uncertain ? Json::value(false) : Json::value(nullptr)
            : pending->learnRecipeSpell
                ? learnedRecipe ? Json::value(true) : !uncertain ? Json::value(false) : Json::value(nullptr)
                : auraNew ? Json::value(true) : Json::value(nullptr);
        if (pending->learnRecipeSpell)
        {
            receipt["learned_recipe"] = learnedRecipe ? Json::value(true)
                : !uncertain ? Json::value(false) : Json::value(nullptr);
            receipt["recipe_known_before"] = pending->recipeKnownBefore;
            receipt["recipe_known_after"] = player->HasSpell(pending->learnRecipeSpell);
            receipt["phase"] = learnedRecipe ? "recipe_learned"
                : uncertain ? "recipe_learning_unconfirmed" : "cast_rejected";
        }
        if (pending->homeBind)
        {
            receipt["arrived_at_home_bind"] = arrived ? Json::value(true)
                : !uncertain ? Json::value(false) : Json::value(nullptr);
            receipt["teleport_ack_observed"] = actor.teleportAckSerial > pending->teleportAckSerial;
            receipt["phase"] = arrived ? "arrived" : uncertain ? "arrival_unconfirmed" : "cast_rejected";
        }
        receipt["restoration_aura_observed"] = auraNew;
        receipt["self_consumable_aura_observed"] = auraNew;
        receipt["changes"] = std::move(changes);
        receipt["effect_attribution"] = "measured_self_state_changes_may_include_other_sources";
        receipt["reason"] = pending->learnRecipeSpell
            ? learnedRecipe ? "normal_cooking_recipe_learned"
                : uncertain ? "recipe_learning_unconfirmed_do_not_retry" : "normal_item_use_rejected"
            : pending->homeBind
            ? arrived ? "normal_hearthstone_arrival_verified"
                : uncertain ? "home_bind_arrival_unconfirmed_do_not_retry" : "normal_item_use_rejected"
            : uncertain ? "missing_correlated_cast_receipt_do_not_retry"
                : pending->go ? "normal_item_spell_emitted" : "normal_item_use_rejected";
        receipt["timestamp"] = Timestamp();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _itemUses.find(actor.session.get());
            if (found == _itemUses.end() || found->second.request != pending->request)
                return;
            _itemUseReceipts[actor.session.get()] = receipt;
            if (uncertain)
                found->second.unknown = true;
            else
                _itemUses.erase(found);
        }
        if (!uncertain)
            PlayObservedItemVisual(player, *pending, auraNew, false);
        Json::object result = receipt;
        result["item_use_receipt"] = receipt;
        // An accepted call with a missing diagnostic is still pending. It is
        // never an ordinary rejected-action envelope that permits a retry.
        Finish(pending->request, pending->go || uncertain, std::move(result));
        if (pending->homeBind && arrived)
            JournalAppend(player, "arrival", {{"request_id", pending->request}, {"action_type", "use_item"},
                {"travel", "hearthstone"}, {"arrived_at_home_bind", true},
                {"home_bind_destination", pending->homeBindDestination}});
    }

    Json::object UseItemAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        if (action.size() != 2 || !action.if_contains("type") || !action.if_contains("item_guid"))
            return Error(request, "invalid_item_use", "Expected only type=use_item and the owned item_guid");
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (_feastPending.contains(actor.session.get()) || _cookingCrafts.contains(actor.session.get())
                || _cookingBooks.contains(actor.session.get()))
                return Error(request, "cooking_operation_pending",
                    "Resolve the original Cooking operation before using an item");
            if (auto found = _itemUses.find(actor.session.get()); found != _itemUses.end())
            {
                auto response = Error(request, "item_use_in_progress",
                    "Monitor the original item-use request; an uncertain outcome must not be retried");
                Json::object result = ItemUseIdentity(found->second);
                result["status"] = found->second.unknown ? "unknown" : "accepted";
                result["pending"] = true;
                response["result"] = std::move(result);
                return response;
            }
        }
        std::string guidText = Text(action, "item_guid");
        if (guidText.empty() || guidText.front() == '0')
            return Error(request, "invalid_item_guid", "item_guid must be a canonical nonzero decimal GUID");
        ObjectGuid guid(GuidNumber(action, "item_guid"));
        if (guidText != std::to_string(guid.GetRawValue()))
            return Error(request, "invalid_item_guid", "item_guid must be a canonical nonzero decimal GUID");
        Item* item = player->GetItemByGuid(guid);
        if (!guid || !CarriedItem(player, item))
            return Error(request, "item_not_carried", "Item must be a currently owned carried inventory instance");
        Json::object state = ItemUseState(player, item);
        if (!state.at("supported").as_bool() || !state.at("ready").as_bool())
        {
            auto response = Error(request, "item_use_unavailable", "Observe the current item use_state reasons");
            response["result"] = Json::object{{"use_state", std::move(state)}};
            return response;
        }
        ConsumableUse use = SelfConsumableUse(item);
        PendingItemUse pending;
        pending.request = Text(request, "id");
        pending.owner = player->GetGUID();
        pending.item = guid;
        pending.entry = item->GetEntry();
        pending.spell = use.spell->Id;
        pending.slot = use.slot;
        pending.aura = use.aura;
        pending.homeBind = use.homeBind;
        pending.questNet = use.questNet;
        if (use.questNet)
            pending.questFocus = ObjectGuid(GuidNumber(state, "focus_guid"));
        pending.learnRecipeSpell = use.learnRecipeSpell;
        pending.recipeKnownBefore = use.learnRecipeSpell && player->HasSpell(use.learnRecipeSpell);
        if (use.homeBind)
        {
            pending.homeBindDestination = state.at("home_bind_destination").as_object();
            pending.teleportAckSerial = actor.teleportAckSerial;
        }
        if (!++actor.nextItemUseCastCount)
            ++actor.nextItemUseCastCount;
        pending.count = actor.nextItemUseCastCount;
        pending.before = ItemUseSample(player, guid, pending.entry, pending.spell, pending.slot,
            use.homeBind, use.learnRecipeSpell, use.questNet);
        pending.started = std::chrono::steady_clock::now();
        // Save scalar identity and the receipt first. The ordinary handler can
        // consume/destroy the item and emit its spell packets synchronously.
        uint8 bag = item->GetBagSlot();
        uint8 slot = item->GetSlot();
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _itemUses[actor.session.get()] = pending;
        }
        if (use.homeBind)
        {
            // A stationary follow generator can resume as soon as its leader
            // moves. The chosen hearth supersedes that old movement intention.
            if (!actor.motionId.empty())
                Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_hearthstone"}});
            actor.motionId.clear();
            player->GetMotionMaster()->Clear();
            player->StopMoving();
        }
        WorldPacket packet(CMSG_USE_ITEM, 40);
        packet << bag << slot << pending.count << pending.spell << guid << uint32(0) << uint8(0);
        SpellCastTargets targets;
        // The reviewed quest spell selects its nearby focus through the normal
        // implicit target search. The caller cannot supply a replacement target.
        if (!use.questNet)
            targets.SetUnitTarget(player);
        targets.Write(packet);
        ClearCosmeticEmote(actor, player);
        actor.session->HandleUseItemOpcode(packet);
        // Do not access item here: normal charge consumption may have deleted it.
        Json::object result = ItemUseIdentity(pending);
        result["status"] = "accepted";
        result["pending"] = true;
        result["dispatched"] = true;
        result["consumed"] = nullptr;
        result["applied"] = nullptr;
        return Response(request, true, std::move(result));
    }

    std::optional<Json::object> ItemDestroyReceipt(std::string const& request)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        for (auto const& entry : _itemDestroyReceipts)
            if (Text(entry.second, "request_id") == request)
                return entry.second;
        return std::nullopt;
    }

    Json::object ItemDestroySnapshot(Player* player)
    {
        Json::object result{{"last_receipt", nullptr}, {"blocked_by_unknown", false}};
        std::lock_guard<std::mutex> lock(_eventMutex);
        if (auto found = _itemDestroyReceipts.find(player->GetGUID()); found != _itemDestroyReceipts.end())
        {
            result["last_receipt"] = found->second;
            result["blocked_by_unknown"] = Text(found->second, "status") == "unknown";
        }
        return result;
    }

    Json::object DestroyItemAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (_feastPending.contains(actor.session.get()) || _cookingCrafts.contains(actor.session.get())
                || _cookingBooks.contains(actor.session.get()))
                return Error(request, "cooking_operation_pending",
                    "Resolve the original Cooking operation before destroying items");
            if (auto use = _itemUses.find(actor.session.get()); use != _itemUses.end())
            {
                auto response = Error(request, "item_use_in_progress",
                    "Resolve the original item-use request before destroying inventory");
                response["result"] = Json::object{{"status", "failed"}, {"dispatched", false},
                    {"outcome_uncertain", false}, {"destroyed", false}, {"destroyed_count", 0},
                    {"blocking_request", Json::object{{"request_id", use->second.request},
                        {"action_type", "use_item"}, {"status", use->second.unknown ? "unknown" : "accepted"},
                        {"pending", true}, {"fenced", true}}}};
                return response;
            }
            if (auto found = _itemDestroyReceipts.find(player->GetGUID()); found != _itemDestroyReceipts.end()
                && Text(found->second, "status") == "unknown")
            {
                if (Text(found->second, "request_id") == Text(request, "id")
                    && found->second.at("attempted_action") == action)
                    return Response(request, true, found->second);
                auto response = Error(request, "item_destroy_unresolved",
                    "Inspect the original destroy request; an uncertain inventory mutation must not be retried");
                response["result"] = found->second;
                return response;
            }
        }
        if (action.size() != 3 || Text(action, "type") != "destroy_item"
            || !action.if_contains("item_guid") || !action.if_contains("count"))
            return Error(request, "invalid_item_destroy", "Expected exactly type, item_guid and a positive count");
        std::string guidText = Text(action, "item_guid");
        if (guidText.empty() || guidText.front() == '0')
            return Error(request, "invalid_item_guid", "item_guid must be a canonical nonzero decimal GUID");
        ObjectGuid guid(GuidNumber(action, "item_guid"));
        if (guidText != std::to_string(guid.GetRawValue()))
            return Error(request, "invalid_item_guid", "item_guid must be a canonical nonzero decimal GUID");
        auto const& countValue = action.at("count");
        uint64 count = countValue.is_uint64() ? countValue.as_uint64()
            : countValue.is_int64() && countValue.as_int64() > 0 ? uint64(countValue.as_int64()) : 0;
        if (!count || count > 0xFFFFFFFF)
            return Error(request, "invalid_count", "Choose an explicit positive uint32 item count");
        Item* item = player->GetItemByGuid(guid);
        Json::object state = ItemDestroyState(player, item);
        if (!state.at("ready").as_bool())
        {
            auto response = Error(request, "item_destroy_unavailable", "Observe the current destroy_state reasons");
            response["result"] = Json::object{{"destroy_state", std::move(state)}};
            return response;
        }
        uint32 beforeCount = item->GetCount();
        if (count > beforeCount)
            return Error(request, "invalid_count", "Count exceeds this exact carried stack");
        if (count < beforeCount && count > 255)
            return Error(request, "partial_count_too_large",
                "Normal partial destruction supports 1-255; use the exact full stack count");
        uint32 entry = item->GetEntry();
        uint32 beforeEntryCount = player->GetItemCount(entry, false);
        uint8 bag = item->GetBagSlot();
        uint8 slot = item->GetSlot();
        Json::object receipt{{"request_id", Text(request, "id")}, {"action_type", "destroy_item"},
            {"item_guid", guidText}, {"item_id", entry}, {"requested_count", count},
            {"character", player->GetName()},
            {"attempted_action", action}, {"status", "unknown"}, {"pending", false}, {"dispatched", true},
            {"fenced", true}, {"outcome_uncertain", true}, {"destroyed", nullptr}, {"destroyed_count", nullptr},
            {"source_count_before", beforeCount}, {"source_count_after", nullptr},
            {"entry_count_before", beforeEntryCount}, {"entry_count_after", nullptr},
            {"normal_recovery_rules", true}, {"reason", "native_destruction_unconfirmed"}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _itemDestroyReceipts[player->GetGUID()] = receipt;
        }
        try
        {
            // Count=0 on the ordinary wire protocol means this exact full
            // stack, including stacks larger than the byte-sized partial count.
            WorldPackets::Item::DestroyItem packet{WorldPacket(CMSG_DESTROYITEM, 6)};
            packet.Bag = bag;
            packet.Slot = slot;
            packet.Count = count == beforeCount ? 0 : uint8(count);
            actor.session->HandleDestroyItemOpcode(packet);
            // The normal handler can destroy the item. Resolve the exact GUID
            // again; never use its former pointer or choose another same-entry stack.
            Item* after = player->GetItemByGuid(guid);
            uint32 afterCount = after ? after->GetCount() : 0;
            uint32 afterEntryCount = player->GetItemCount(entry, false);
            bool expected = (!after || CarriedItem(player, after))
                && afterCount == beforeCount - count && beforeEntryCount >= count
                && afterEntryCount == beforeEntryCount - count;
            bool unchanged = after && CarriedItem(player, after) && afterCount == beforeCount
                && afterEntryCount == beforeEntryCount;
            receipt["source_count_after"] = afterCount;
            receipt["entry_count_after"] = afterEntryCount;
            receipt["status"] = expected ? "completed" : unchanged ? "failed" : "unknown";
            receipt["fenced"] = !expected && !unchanged;
            receipt["outcome_uncertain"] = !expected && !unchanged;
            receipt["destroyed"] = expected ? Json::value(true) : unchanged ? Json::value(false) : Json::value(nullptr);
            receipt["destroyed_count"] = expected ? Json::value(count) : unchanged ? Json::value(0) : Json::value(nullptr);
            receipt["reason"] = expected ? "normal_item_destruction_verified"
                : unchanged ? "native_destruction_not_applied" : "native_destruction_unconfirmed";
        }
        catch (std::exception const&)
        {
            // A handler failure after dispatch may have mutated inventory.
            // Cache an unknown receipt under the original UUID, never invite a retry.
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _itemDestroyReceipts[player->GetGUID()] = receipt;
        }
        bool ok = Text(receipt, "status") != "failed";
        return Response(request, ok, std::move(receipt));
    }

    Json::object LootRollAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        std::string id = Text(action, "roll_id");
        std::string choiceText = Text(action, "choice");
        LootRollChoice choice = ParseLootRollChoice(choiceText);
        if (action.size() != 3 || id.size() != 32 || id.find_first_not_of("0123456789abcdef") != std::string::npos)
            return Error(request, "invalid_loot_roll", "Use exactly type, the observed roll_id, and choice");
        LootRollFrame frame;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto frames = _lootRollFrames.find(actor.session.get());
            if (frames != _lootRollFrames.end())
                for (auto const& [guid, found] : frames->second)
                    if (found.id == id)
                    {
                        frame = found;
                        break;
                    }
        }
        Group* group = player->GetGroup();
        Roll const* current = nullptr;
        if (group)
            for (Roll const* roll : group->GetRolls())
                if (roll && roll->itemGUID == frame.item)
                {
                    current = roll;
                    break;
                }
        bool identity = current && !frame.resolved && current->getTarget()
            && LootRollIdentityMatches(id, frame.id, frame.group.GetRawValue(), group->GetGUID().GetRawValue(),
                frame.item.GetRawValue(), current->itemGUID.GetRawValue(), frame.slot, current->itemSlot,
                frame.entry, current->itemid) && frame.count == current->itemCount
            && frame.property == current->itemRandomPropId && frame.suffix == current->itemRandomSuffix;
        bool member = false, pending = false;
        std::optional<uint32> remaining;
        uint8 mask = 0;
        if (identity)
        {
            auto vote = current->playerVote.find(player->GetGUID());
            member = vote != current->playerVote.end() && vote->second != NOT_VALID;
            pending = member && vote->second == NOT_EMITED_YET;
            remaining = LootRollRemaining(player, current, frame);
            mask = LootRollMask(player, group, current, frame);
        }
        char const* needDisallowedReason = identity
            ? LootRollNeedBlockReason(sObjectMgr->GetItemTemplate(current->itemid)) : nullptr;
        if (char const* error = LootRollVoteError(choice, identity, member, pending, remaining && !*remaining,
            mask, (mask & ROLL_FLAG_TYPE_NEED) != 0, needDisallowedReason))
            return Error(request, error, error == needDisallowedReason
                ? "Need is unavailable for rare bind-on-pickup cloth armor; choose Greed or Pass"
                : "Choose an available option on your current, unvoted group roll");
        if (!frame.submittedRequest.empty())
            return Error(request, "roll_vote_unconfirmed",
                "Read the original vote request; do not submit another vote");
        LootRollVoteContext context{player->GetGUID(), frame.item, frame.id, frame.slot, frame.entry,
            frame.property, frame.suffix};
        LootRollVoteScope scope(context);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto& submitted = _lootRollFrames[actor.session.get()].at(frame.item);
            submitted.submittedRequest = Text(request, "id");
            submitted.submittedChoice = choiceText;
        }
        WorldPacket packet(CMSG_LOOT_ROLL, 13);
        packet << frame.item << frame.slot << uint8(choice);
        actor.session->HandleLootRoll(packet);
        // The normal handler can synchronously resolve and delete the Roll.
        // Never dereference current after dispatch, including for the last voter.
        bool recorded = context.acknowledged == choice;
        if (!recorded && !context.resolved)
            if (Group* afterGroup = player->GetGroup(); afterGroup && afterGroup->GetGUID() == frame.group)
                for (Roll const* after : afterGroup->GetRolls())
                    if (after && after->itemGUID == frame.item)
                    {
                        auto vote = after->playerVote.find(player->GetGUID());
                        recorded = vote != after->playerVote.end() && uint8(vote->second) == uint8(choice);
                        break;
                    }
        Json::object receipt{{"request_id", Text(request, "id")}, {"action_type", "loot_roll"},
            {"roll_id", frame.id}, {"choice", choiceText}, {"item_id", frame.entry},
            {"status", recorded ? "completed" : "unknown"}, {"pending", false}, {"dispatched", true},
            {"fenced", !recorded}, {"vote_recorded", recorded ? Json::value(true) : Json::value(nullptr)},
            {"roll_resolved", context.resolved}, {"item_received", nullptr},
            {"outcome", recorded ? "vote_recorded" : "vote_unconfirmed"}, {"timestamp", Timestamp()}};
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _lootRollReceipts[actor.session.get()] = receipt;
        }
        return Response(request, true, std::move(receipt));
    }

    Json::object Action(Json::object const& request, std::string const& name)
    {
        GuardActionContext context;
        context.request = Text(request, "id");
        if (auto actor = _actors.find(name); actor != _actors.end())
            if (Player* player = actor->second->session->GetPlayer())
                context.owner = player->GetGUID();
        if (auto action = request.if_contains("action"); action && action->is_object())
            if (auto type = action->as_object().if_contains("type"); type && type->is_string())
                context.action = std::string(type->as_string());
        if (auto sequence = request.if_contains("observed_sequence"); sequence && sequence->is_number())
        {
            double value = sequence->to_number<double>();
            if (std::isfinite(value) && value >= 0 && value <= 9007199254740991.0 && std::floor(value) == value)
                context.observedSequence = uint64(value);
        }
        GuardActionScope scope(context);
        Json::object response;
        try
        {
            response = ActionImpl(request, name);
        }
        catch (std::exception const& exception)
        {
            if (context.action == "sell_greys")
            {
                auto receipt = SellGreysReceipt(context.request, name);
                if (!receipt)
                    return Error(request, "invalid_sell_greys", exception.what());
                (*receipt)["status"] = "unknown";
                (*receipt)["pending"] = true;
                (*receipt)["fenced"] = true;
                (*receipt)["outcome_uncertain"] = true;
                (*receipt)["partial"] = true;
                (*receipt)["reason"] = "batch_outcome_unconfirmed";
                PersistSellGreys(*receipt);
                _sellGreysReceipts[context.request] = *receipt;
                response = Response(request, true, *receipt);
            }
            else if (context.action == "resurrection_respond")
            {
                auto receipt = ResurrectionReceipt(context.request);
                response = receipt ? Response(request, Text(*receipt, "status") != "failed", *receipt)
                    : Error(request, "invalid_resurrection_response", exception.what());
            }
            else if (context.action != "taxi_start")
                throw;
            else
            {
                auto paid = _taxiOperations.find(context.request);
                response = paid == _taxiOperations.end()
                    ? Error(request, "invalid_taxi_action", exception.what())
                    : Response(request, Text(paid->second.receipt, "status") != "failed", paid->second.receipt);
            }
        }
        if (context.action == "resurrection_respond")
        {
            auto& result = response.at("result").as_object();
            if (!result.if_contains("operation"))
            {
                auto const& action = request.at("action").as_object();
                result["operation"] = "resurrection_respond";
                result["request_id"] = Text(request, "id");
                for (char const* key : {"resurrection_offer_id", "caster_guid", "choice"})
                    result[key] = action.if_contains(key) ? action.at(key) : Json::value(nullptr);
                result["status"] = "failed";
                result["phase"] = "rejected";
                result["pending"] = false;
                result["terminal"] = true;
                result["recovered"] = false;
                result["declined"] = false;
                result["response_dispatched"] = false;
                Player* player = nullptr;
                if (auto actor = _actors.find(name); actor != _actors.end())
                    player = actor->second->session->GetPlayer();
                result["alive_after"] = player ? Json::value(player->IsAlive()) : Json::value(nullptr);
                result["is_ghost_after"] = player ? Json::value(IsReleasedGhost(player)) : Json::value(nullptr);
                result["reason"] = response.if_contains("error")
                    ? Text(response.at("error").as_object(), "code") : "preflight_rejected";
            }
        }
        if (context.action == "taxi_start")
        {
            auto& result = response.at("result").as_object();
            if (!result.if_contains("operation"))
            {
                auto const& action = request.at("action").as_object();
                result["operation"] = "taxi_start";
                result["request_id"] = Text(request, "id");
                result["target_guid"] = action.if_contains("target_guid")
                    ? action.at("target_guid") : Json::value(nullptr);
                result["taxi_menu_id"] = action.if_contains("taxi_menu_id")
                    ? action.at("taxi_menu_id") : Json::value(nullptr);
                result["destination_node_id"] = action.if_contains("destination_node_id")
                    ? action.at("destination_node_id") : Json::value(nullptr);
                result["status"] = "failed";
                result["phase"] = "rejected";
                result["pending"] = false;
                result["terminal"] = true;
                result["arrived"] = false;
                result["persistent"] = false;
                result["reason"] = response.if_contains("error")
                    ? Text(response.at("error").as_object(), "code") : "preflight_rejected";
            }
        }
        try
        {
            if (!context.interventions.empty() || context.dropped)
            {
                char const* key = response.at("ok").as_bool() ? "result" : "error";
                auto& details = response.at(key).as_object();
                details["guard_interventions"] = std::move(context.interventions);
                details["guard_interventions_truncated"] = context.dropped != 0;
                details["guard_interventions_dropped"] = context.dropped;
            }
        }
        catch (std::exception const&)
        {
            // Diagnostic allocation/formatting cannot change the action's accepted or rejected result.
        }
        return response;
    }

    WorldObject* MatchApproachCenter(Player* player, ApproachPoint const& requested)
    {
        std::vector<WorldObject*> matches;
        auto matchesPoint = [player, requested](WorldObject* object)
        {
            return ApproachSourceEligible(player, object)
                && object->GetExactDist(float(requested.x), float(requested.y), float(requested.z)) <= 0.125f;
        };
        auto unitCheck = [player, &matchesPoint](Unit* unit)
        {
            return unit->IsCreature() && unit->IsAlive() && !unit->isMoving() && !player->IsHostileTo(unit)
                && matchesPoint(unit);
        };
        std::list<Unit*> units;
        Acore::UnitListSearcher<decltype(unitCheck)> unitSearch(player, units, unitCheck);
        Cell::VisitObjects(player, unitSearch, 80.0f);
        for (Unit* unit : units)
            matches.push_back(unit);
        auto objectCheck = [&matchesPoint](GameObject* object)
        {
            uint32 type = object->GetGoType();
            return (type == GAMEOBJECT_TYPE_QUESTGIVER || type == GAMEOBJECT_TYPE_CHEST
                || type == GAMEOBJECT_TYPE_GOOBER || type == GAMEOBJECT_TYPE_MAILBOX)
                && !object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) && matchesPoint(object);
        };
        std::list<GameObject*> objects;
        Acore::GameObjectListSearcher<decltype(objectCheck)> objectSearch(player, objects, objectCheck);
        Cell::VisitObjects(player, objectSearch, 80.0f);
        for (GameObject* object : objects)
            matches.push_back(object);
        return matches.size() == 1 ? matches.front() : nullptr;
    }

    std::vector<Unit*> ApproachNearbyPeople(Player* player, WorldObject* target)
    {
        std::list<Unit*> units;
        auto check = [player, target](Unit* unit)
        {
            return unit != player && unit != target && unit->IsCreature() && unit->IsAlive()
                && !unit->isMoving() && player->IsFriendlyTo(unit) && player->CanSeeOrDetect(unit);
        };
        Acore::UnitListSearcher<decltype(check)> searcher(player, units, check);
        Cell::VisitObjects(player, searcher, 80.0f);
        return {units.begin(), units.end()};
    }

    bool ResolveApproachPath(Player* player, WorldObject* target, ApproachHazards const& hazards,
        Movement::PointsArray& selected, Json::object& geometry)
    {
        if (!ApproachSourceEligible(player, target) || !hazards.complete)
            return false;
        Json::object facts;
        AddApproachFacts(player, target, facts);
        auto details = facts.if_contains("approach_geometry");
        if (!details || !details->is_object())
            return false;
        geometry = details->as_object();
        ApproachPoint center = ApproachPosition(target);
        ApproachPoint origin = ApproachPosition(player);
        double angle = std::atan2(origin.y - center.y, origin.x - center.x);
        if (std::hypot(origin.x - center.x, origin.y - center.y) < 0.01)
            angle = player->GetOrientation() + M_PI;
        double best = std::numeric_limits<double>::infinity();
        auto people = ApproachNearbyPeople(player, target);
        std::array<double, 8> offsets{0, M_PI / 4, -M_PI / 4, M_PI / 2,
            -M_PI / 2, M_PI * 3 / 4, -M_PI * 3 / 4, M_PI};
        uint32 considered = 0;
        GameObject* focus = target->ToGameObject();
        bool focusRange = focus && focus->GetGoType() == GAMEOBJECT_TYPE_SPELL_FOCUS
            && focus->GetGOInfo()->spellFocus.focusId;
        bool gameObjectUse = focus && focus->GetGoType() != GAMEOBJECT_TYPE_CHEST;
        geometry["target_reachability"] = focusRange ? "normal_spell_focus_range"
            : gameObjectUse ? "normal_gameobject_use_range" : "prospective_line_of_sight";
        Json::object rejections{{"candidate_invalid", uint32(0)}, {"path_unavailable", uint32(0)},
            {"endpoint_projection", uint32(0)}, {"target_clearance", uint32(0)},
            {"focus_range", uint32(0)}, {"gameobject_use_range", uint32(0)}, {"target_line_of_sight", uint32(0)},
            {"hazard_path", uint32(0)}, {"nearby_npc_clearance", uint32(0)}};
        auto reject = [&rejections](char const* reason)
        {
            ++rejections.at(reason).as_uint64();
        };
        for (double extra : {0.0, 0.5, 1.0})
        {
            for (double offset : offsets)
            {
                ++considered;
                double bearing = angle + offset;
                double radius = CollisionStandOff(target->GetCollisionRadius(), player->GetCollisionRadius());
                if (GameObject* object = target->ToGameObject())
                {
                    auto box = ApproachObjectBox(object, 0);
                    if (!box)
                        continue;
                    radius = ApproachRayStandOff(*box,
                        {center.x + std::cos(bearing), center.y + std::sin(bearing), center.z},
                        player->GetCollisionRadius());
                }
                if (!std::isfinite(radius))
                {
                    reject("candidate_invalid");
                    continue;
                }
                float x = float(center.x + std::cos(bearing) * (radius + extra));
                float y = float(center.y + std::sin(bearing) * (radius + extra));
                float z = float(center.z);
                if (!Acore::IsValidMapCoord(x, y, z) || player->GetExactDist(x, y, z) > 80)
                {
                    reject("candidate_invalid");
                    continue;
                }
                PathGenerator path(player);
                if (!path.CalculatePath(x, y, z, false) || path.GetPathType() != PATHFIND_NORMAL
                    || path.GetPath().size() < 2)
                {
                    reject("path_unavailable");
                    continue;
                }
                auto const& end = path.GetPath().back();
                if (std::hypot(end.x - x, end.y - y) > 0.5 || std::abs(end.z - z) > 1.0)
                {
                    reject("endpoint_projection");
                    continue;
                }
                if (!ApproachClearance(player, target, {end.x, end.y, end.z}))
                {
                    reject("target_clearance");
                    continue;
                }
                if (focusRange && !ProspectiveSpellFocusRange(player, focus, {end.x, end.y, end.z}))
                {
                    reject("focus_range");
                    continue;
                }
                if (!focusRange)
                {
                    bool usable = gameObjectUse
                        ? ProspectiveGameObjectUseRange(player, target->ToGameObject(), {end.x, end.y, end.z})
                        : ProspectiveApproachLOS(player, target, {end.x, end.y, end.z});
                    if (!usable)
                    {
                        reject(gameObjectUse ? "gameobject_use_range" : "target_line_of_sight");
                        continue;
                    }
                }
                if (!ApproachPathSafe(player, path.GetPath(), hazards))
                {
                    reject("hazard_path");
                    continue;
                }
                bool peopleClear = std::all_of(people.begin(), people.end(), [player, &end](Unit* other)
                {
                    return ApproachOtherPersonClearance(player, other, {end.x, end.y, end.z});
                });
                if (!peopleClear)
                {
                    reject("nearby_npc_clearance");
                    continue;
                }
                double length = 0;
                auto const& points = path.GetPath();
                for (std::size_t index = 1; index < points.size(); ++index)
                    length += std::hypot(std::hypot(points[index].x - points[index - 1].x,
                        points[index].y - points[index - 1].y), points[index].z - points[index - 1].z);
                if (length < best)
                {
                    best = length;
                    selected = points;
                }
            }
            if (!selected.empty())
                break;
        }
        geometry["candidates_considered"] = considered;
        geometry["candidate_rejections"] = std::move(rejections);
        geometry["path_verified"] = !selected.empty();
        geometry["known_fire_coverage_complete"] = hazards.complete;
        geometry["nearby_npc_endpoint_clearance_checked"] = true;
        if (!selected.empty())
            geometry["path_length_yards"] = best;
        return !selected.empty();
    }

    void StopOwnedPointForInteraction(Actor& actor, Player* player, WorldObject* source)
    {
        if (actor.motionId.empty() || !source || !player->movespline
            || player->movespline->GetId() != actor.motionSplineId)
            return;
        bool ready = source->IsGameObject() && source->ToGameObject()->GetGoType() != GAMEOBJECT_TYPE_CHEST
            ? GameObjectInteractionState(player, source->ToGameObject()).at("ready").as_bool()
            : player->IsWithinDistInMap(source, INTERACTION_DISTANCE) && player->IsWithinLOSInMap(source);
        if (!ready)
            return;
        auto type = player->GetMotionMaster()->GetCurrentMovementGeneratorType();
        if (type != ESCORT_MOTION_TYPE && type != POINT_MOTION_TYPE)
            return;
        std::string original = actor.motionId;
        actor.motionId.clear();
        player->GetMotionMaster()->Clear();
        player->StopMoving();
        Finish(original, false, {{"status", "failed"}, {"request_id", original}, {"action_type", "move_to"},
            {"arrived", false}, {"reason", "superseded_by_in_range_interaction"},
            {"actual_position", PositionOf(player)}});
    }

    void CompleteOwnedPointMovement(Actor& actor, Player* player)
    {
        if (actor.motionId.empty() || !player->movespline)
            return;
        if (player->movespline->GetId() != actor.motionSplineId)
        {
            // A speed-triggered escort replan must not replace the hazard-checked path.
            // Other movement kinds, including following and protection escape, stay untouched.
            if (player->GetMotionMaster()->GetCurrentMovementGeneratorType() == ESCORT_MOTION_TYPE)
            {
                player->GetMotionMaster()->Clear();
                player->StopMoving();
            }
            std::string original = actor.motionId;
            actor.motionId.clear();
            Finish(original, false, {{"status", "failed"}, {"request_id", original}, {"action_type", "move_to"},
                {"arrived", false}, {"reason", "movement_spline_superseded"}, {"actual_position", PositionOf(player)}});
            return;
        }
        if (!player->movespline->Finalized())
            return;
        std::string original = actor.motionId;
        double distance = player->GetExactDist(&actor.destination);
        bool arrived = distance <= 0.5;
        bool clearance = true;
        if (actor.motionTarget)
        {
            WorldObject* target = ObjectAccessor::GetWorldObject(*player, actor.motionTarget);
            clearance = ApproachSourceEligible(player, target)
                && ApproachClearance(player, target, ApproachPosition(player));
            if (GameObject* focus = target ? target->ToGameObject() : nullptr)
            {
                if (focus->GetGoType() == GAMEOBJECT_TYPE_SPELL_FOCUS && focus->GetGOInfo()->spellFocus.focusId)
                    clearance = clearance && ProspectiveSpellFocusRange(player, focus, ApproachPosition(player));
                else if (focus->GetGoType() != GAMEOBJECT_TYPE_CHEST)
                    clearance = clearance && ProspectiveGameObjectUseRange(player, focus, ApproachPosition(player));
            }
            for (Unit* other : ApproachNearbyPeople(player, target))
                clearance = clearance && ApproachOtherPersonClearance(player, other, ApproachPosition(player));
            arrived = arrived && clearance;
        }
        // Clear only this operation's spline/point generator. A later follow or
        // protection escape must not be stopped by an obsolete arrival callback.
        bool ownSpline = player->movespline->GetId() == actor.motionSplineId;
        if (ownSpline)
        {
            player->GetMotionMaster()->Clear();
            player->StopMoving();
        }
        else
            arrived = false;
        actor.motionId.clear();
        Json::object result{{"status", arrived ? "completed" : "failed"}, {"request_id", original},
            {"action_type", "move_to"}, {"arrived", arrived},
            {"reason", arrived ? "normal_stopped_arrival" : !ownSpline ? "movement_spline_superseded"
                : !clearance ? "approach_clearance_lost" : "movement_stopped_short"},
            {"requested_destination", actor.motionRequested}, {"destination", ApproachDestination(actor.destination)},
            {"actual_position", PositionOf(player)}, {"distance_to_destination", distance},
            {"spline_finalized", true}, {"own_motion_stopped", ownSpline},
            {"target_clearance_verified", actor.motionTarget ? Json::value(clearance) : Json::value(nullptr)}};
        if (!actor.motionApproach.empty())
            result["approach"] = actor.motionApproach;
        Finish(original, arrived, std::move(result));
        if (arrived)
            JournalAppend(player, "arrival", {{"request_id", original}, {"distance", distance},
                {"source", "normal_stopped_motion_completion"}});
    }

    Json::object MoveToAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        if (action.if_contains("map_id") && Unsigned(action, "map_id") != player->GetMapId())
            return Error(request, "map_mismatch", "move_to cannot move between maps");
        double x = Number(action, "x", player->GetPositionX());
        double y = Number(action, "y", player->GetPositionY());
        double z = Number(action, "z", player->GetPositionZ());
        if (std::abs(x) > 17067 || std::abs(y) > 17067 || std::abs(z) > 17067
            || !Acore::IsValidMapCoord(float(x), float(y), float(z))
            || player->GetExactDist(float(x), float(y), float(z)) > 80)
            return Error(request, "invalid_destination", "Destination must be valid and within 80 yards");
        if (player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED) || player->IsInFlight()
            || player->m_mover != player || player->GetVehicle())
            return Error(request, "cannot_move", "Character cannot move in its current state");
        WorldObject* target = nullptr;
        bool explicitTarget = action.if_contains("target_guid") != nullptr;
        if (explicitTarget)
        {
            std::string raw = Text(action, "target_guid");
            ObjectGuid guid(GuidNumber(action, "target_guid"));
            if (!guid || raw != std::to_string(guid.GetRawValue()))
                return Error(request, "invalid_target", "Approach requires a canonical exact target_guid");
            target = ObjectAccessor::GetWorldObject(*player, guid);
            if (!ApproachSourceEligible(player, target))
                return Error(request, "approach_target_unavailable", "Approach target is not currently visible nearby");
        }
        else
            target = MatchApproachCenter(player, {x, y, z});
        Movement::PointsArray points;
        Json::object geometry;
        if (target)
        {
            ApproachHazards hazards = KnownApproachHazards(player);
            if (!ResolveApproachPath(player, target, hazards, points, geometry))
            {
                auto response = Error(request, "safe_approach_unavailable",
                    "No normal approach candidate met current clearance, height, line-of-sight and known-fire checks");
                response["result"] = Json::object{{"target_guid", std::to_string(target->GetGUID().GetRawValue())},
                    {"approach", geometry}, {"movement_geometry", ApproachHazardFacts(hazards)}};
                return response;
            }
            geometry["binding"] = explicitTarget ? "explicit_target_guid" : "unique_observed_center_compatibility";
        }
        else
        {
            PathGenerator path(player);
            if (!path.CalculatePath(float(x), float(y), float(z), false) || path.GetPathType() != PATHFIND_NORMAL
                || path.GetPath().size() < 2)
                return Error(request, "no_path",
                    "No complete normal navigation path; direct-line fallback is disabled");
            points = path.GetPath();
        }
        auto const end = points.back();
        if (!actor.motionId.empty())
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded"}});
        actor.motionId = Text(request, "id");
        actor.motionAsGhost = IsReleasedGhost(player);
        actor.motionTarget = target ? target->GetGUID() : ObjectGuid::Empty;
        actor.motionRequested = Json::object{{"map_id", player->GetMapId()}, {"x", x}, {"y", y}, {"z", z}};
        actor.motionApproach = geometry;
        actor.destination.Relocate(end.x, end.y, end.z);
        actor.motionDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
        ClearCosmeticEmote(actor, player);
        player->GetMotionMaster()->Clear();
        // Escort movement copies this validated path. A midpoint prevents its
        // two-point shortcut from asking navigation to calculate a different path.
        if (points.size() == 2)
            points.insert(points.begin() + 1, (points.front() + points.back()) * 0.5f);
        player->GetMotionMaster()->MoveSplinePath(&points, FORCED_MOVEMENT_NONE);
        actor.motionSplineId = player->movespline->GetId();
        return Response(request, true, {{"status", "accepted"}, {"request_id", Text(request, "id")},
            {"requested_destination", actor.motionRequested}, {"destination", ApproachDestination(actor.destination)},
            {"approach", geometry}, {"validated_path_executed", true}});
    }

    Json::object ActionImpl(Json::object const& request, std::string const& name)
    {
        auto actorEntry = _actors.find(name);
        if (actorEntry == _actors.end() || actorEntry->second->phase != "ready")
            return Error(request, "not_attached", "Actions require a bridge-owned independent character");
        Actor& actor = *actorEntry->second;
        Player* player = actor.session->GetPlayer();
        if (!player || !player->IsInWorld() || player->IsBeingTeleported())
            return Error(request, "not_ready", "Character is not ready for actions");
        auto actionValue = request.if_contains("action");
        if (!actionValue || !actionValue->is_object())
            return Error(request, "invalid_action", "action must be an object");
        auto const& action = actionValue->as_object();
        std::string type = Text(action, "type");
        std::string id = Text(request, "id");
        ReconcileSellGreys(player);
        static std::set<std::string> const inventoryActions{"sell_greys", "vendor_sell", "vendor_buy",
            "vendor_buyback", "vendor_repair", "trade_accept", "trade_offer_item", "trade_offer_money",
            "trade_clear_item", "bank_deposit", "bank_withdraw", "mail_take_item", "loot", "equip_item",
            "unequip_item", "use_item", "open_item", "destroy_item", "craft_recipe", "accept_quest", "reward_quest"};
        if (std::string pending = PendingSellGreys(player); !pending.empty() && inventoryActions.contains(type))
        {
            if (pending == id && type == "sell_greys")
            {
                if (_sellGreysReceipts.at(pending).at("attempted_action").as_object() != action)
                    return Error(request, "id_conflict", "Original sale UUID has another action identity");
                return Response(request, true, _sellGreysReceipts.at(pending));
            }
            auto response = Error(request, "sell_greys_unresolved", "Inspect the original bulk-sale receipt first");
            response["result"] = _sellGreysReceipts.at(pending);
            return response;
        }
        auto const& run = actor.autorun;
        if ((!run.requestId.empty() && id == run.requestId)
            || (!run.lastRequestId.empty() && id == run.lastRequestId))
        {
            auto const& signature = id == run.requestId ? run.actionSignature : run.lastActionSignature;
            if (type != "autorun" || Json::serialize(action) != signature)
                return Error(request, "request_id_reused", "An autorun request ID cannot authorize a different action");
            if (auto result = KnownAutoRunReceipt(name, id))
                return Response(request, true, *result);
        }
        if (run.active && !AutoRunMechanicalAllowed(type))
            return Error(request, "autorun_execution_reserved", "Stop the held forward input before other mechanics");
        std::optional<Json::object> cookingBatchStop;
        if (CookingBatchSupersededBy(type))
            cookingBatchStop = StopCookingBatch(actor, player, "superseded_by_" + type);
        if (type == "loot_roll")
            return LootRollAction(request, action, actor, player);
        if (type == "taxi_list" || type == "taxi_start")
            return TaxiAction(request, action, actor, player);
        if (type == "resurrection_respond")
            return ResurrectionResponseAction(request, action, actor, player);
        if (!actor.resurrectionRequest.empty() && type != "say" && type != "emote")
            return Error(request, "resurrection_response_pending", "Native recovery is awaiting its normal completion");
        if (type != "say" && type != "emote"
            && (player->IsInFlight() || player->HasUnitFlag(UNIT_FLAG_TAXI_FLIGHT)
                || !PendingTaxiRequest(name).empty()))
            return Error(request, "taxi_execution_reserved",
                "Native flight or its unresolved paid request owns movement; observe the original request");
        if (type == "stop" || type == "move_to" || type == "target"
            || (action.if_contains("target_guid")
                && GuidNumber(action, "target_guid") != player->GetTarget().GetRawValue()))
            ClearSpiritHealerFrames(actor.session.get());
        if (!actor.lootId.empty() && SupersedesPickup(type))
        {
            if (type == "loot" && GuidNumber(action, "target_guid") == actor.lootTarget.GetRawValue())
            {
                auto response = Error(request, "loot_in_progress",
                    "Monitor the original opening request; do not recast");
                response["result"] = Json::object{{"request_id", actor.lootId}, {"status", "accepted"},
                    {"pending", true}, {"operation", "open_loot"}};
                return response;
            }
            CancelOpeningLoot(actor, "superseded_by_" + type);
        }
        if (type == "stop")
        {
            EndAutoRun(actor, player, "stopped", "stopped_by_request", true);
            ClearCosmeticEmote(actor, player);
            player->AttackStop();
            player->InterruptNonMeleeSpells(false);
            if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path")
            {
                Json::object result{{"status", "completed"}, {"request_id", id}, {"protection_escape_preserved", true}};
                if (cookingBatchStop)
                    result["cooking_batch_stop"] = *cookingBatchStop;
                return Response(request, true, std::move(result));
            }
            player->GetMotionMaster()->Clear();
            player->StopMoving();
            if (!actor.motionId.empty())
                Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "cancelled"}});
            actor.motionId.clear();
            Json::object result{{"status", "completed"}, {"request_id", id}};
            if (cookingBatchStop)
                result["cooking_batch_stop"] = *cookingBatchStop;
            return Response(request, true, std::move(result));
        }
        if (type == "party_accept" || type == "party_decline")
            return RespondToPartyInvite(request, action, actor, player);
        if (type == "trade_begin" || type == "trade_accept" || type == "trade_unaccept" || type == "trade_cancel"
            || type == "trade_offer_item" || type == "trade_offer_money" || type == "trade_clear_item")
            return RespondToTrade(request, action, actor, player);
        if ((actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path"
            || ProtectionUncertain(player)) && (type == "attack" || type == "move_to" || type == "follow"))
        {
            GuardIntervention(player, nullptr, "action_gate", "avoidance_execution_reserved");
            return Error(request, "protection_escape",
                "Protected creature avoidance is active; no health override applies");
        }
        if (type == "reclaim_corpse")
            return ReclaimCorpseAction(request, action, actor, player);
        if (type == "spirit_healer_activate"
            || (!player->IsAlive() && (type == "interact" || type == "gossip_select")))
            return SpiritHealerAction(request, action, actor, player, type);
        if (!player->IsAlive() && !(type == "move_to" && IsReleasedGhost(player)))
            return Error(request, "dead", "Character is dead; no automatic revive or other GM shortcut is applied");
        if (type == "vehicle_board" || type == "vehicle_action" || type == "vehicle_exit")
        {
            if (type != "vehicle_exit" && (actor.protectionMode == "evading"
                || actor.protectionMode == "stopped_no_safe_path" || ProtectionUncertain(player)))
                return Error(request, "protection_escape", "Protected creature avoidance owns execution");
            return FeastAction(request, action, actor, player);
        }
        if (type == "craft_recipe")
            return CraftRecipeAction(request, action, actor, player);
        if (type == "open_item")
            return OpenCookingBookAction(request, action, actor, player);
        if (type == "use_item")
            return UseItemAction(request, action, actor, player);
        if (type == "destroy_item")
            return DestroyItemAction(request, action, actor, player);
        if (type == "interact" || type == "gossip_select" || type == "query_quest" || type == "accept_quest"
            || type == "complete_quest" || type == "request_reward" || type == "reward_quest"
            || type == "vendor_list" || type == "vendor_buy" || type == "vendor_sell" || type == "sell_greys"
            || type == "vendor_repair"
            || type == "vendor_buyback" || type == "trainer_list" || type == "train_spell"
            || type == "bank_list" || type == "bank_deposit" || type == "bank_withdraw")
            StopOwnedPointForInteraction(actor, player,
                ObjectAccessor::GetWorldObject(*player, ObjectGuid(GuidNumber(action, "target_guid"))));
        if (type == "mail_list" || type == "mail_take_item")
        {
            ClearCosmeticEmote(actor, player);
            return MailAction(request, action, actor, player);
        }
        if (type == "bank_list" || type == "bank_deposit" || type == "bank_withdraw")
        {
            ClearCosmeticEmote(actor, player);
            return BankAction(request, action, actor, player, type);
        }
        if (type == "sell_greys")
        {
            ClearCosmeticEmote(actor, player);
            return SellGreysAction(request, action, actor, player);
        }
        if (auto commerce = CommerceAction(request, action, actor, player, type))
        {
            ClearCosmeticEmote(actor, player);
            return std::move(*commerce);
        }
        if (type == "emote" && action.if_contains("emote"))
            return NamedEmoteAction(request, action, actor, player);
        if (type == "say" || type == "emote")
        {
            if (type == "emote" && action.if_contains("target_guid"))
                return Error(request, "invalid_emote", "Custom emote text has no target; use a named emote");
            std::string text = Text(action, "text");
            if (text.empty() || text.size() > 255 || text.find_first_of("\r\n") != std::string::npos)
                return Error(request, "invalid_text", "Text must contain 1-255 bytes without line breaks");
            if (type == "say")
            {
                std::string channel = Text(action, "channel", "say");
                if (channel != "say" && channel != "party")
                    return Error(request, "invalid_channel", "Chat channel must be say or party");
                Language language = player->GetTeamId() == TEAM_ALLIANCE ? LANG_COMMON : LANG_ORCISH;
                SpeechContext speech;
                speech.sender = player->GetGUID();
                speech.chatType = channel == "party" ? CHAT_MSG_PARTY : CHAT_MSG_SAY;
                speech.provenance = SpeechProvenance(request);
                if (speech.provenance)
                {
                    if (!++_speechSequence)
                        ++_speechSequence;
                    speech.sequence = _speechSequence;
                    speech.nonce = SpeechHex((uint64(urand(0, 0xFFFFFFFF)) << 32) | urand(0, 0xFFFFFFFF), 16);
                }
                SpeechScope speechScope(speech);
                if (channel == "party")
                {
                    Group* group = player->GetOriginalGroup();
                    if (!group)
                        group = player->GetGroup();
                    if (!group || group->isBGGroup())
                        return Error(request, "not_grouped", "Party chat requires a current normal group");
                    uint64 before;
                    {
                        std::lock_guard<std::mutex> lock(_eventMutex);
                        before = _eventSequence;
                    }
                    WorldPacket chat(CMSG_MESSAGECHAT, text.size() + 9);
                    chat << uint32(CHAT_MSG_PARTY) << uint32(language) << text;
                    actor.session->HandleMessagechatOpcode(chat);
                    bool delivered = false;
                    std::string sender = std::to_string(player->GetGUID().GetRawValue());
                    {
                        std::lock_guard<std::mutex> lock(_eventMutex);
                        auto queue = _events.find(player->GetGUID());
                        if (queue != _events.end())
                            for (auto const& event : queue->second)
                                if (event.at("id").to_number<uint64>() > before && Text(event, "type") == "chat"
                                    && Unsigned(event, "chat_type", MAX_CHAT_MSG_TYPE) == CHAT_MSG_PARTY
                                    && Text(event, "sender_guid") == sender)
                                {
                                    delivered = true;
                                    break;
                                }
                    }
                    if (!delivered)
                        return Error(request, "chat_not_sent", "Normal party chat handler did not send the message");
                }
                else
                    player->Say(text, language);
                return Response(request, true, {{"status", "completed"}, {"request_id", id}, {"channel", channel},
                    {"speech_provenance", SpeechReceipt(speech)}});
            }
            player->TextEmote(text);
            return Response(request, true, {{"status", "completed"}, {"request_id", id}});
        }
        if (type == "autorun")
            return StartAutoRun(request, action, actor, player);
        if (type == "move_to")
            return MoveToAction(request, action, actor, player);
        ObjectGuid guid = player->GetTarget();
        std::string guidText = Text(action, "target_guid");
        if (!guidText.empty())
        {
            if (guidText.find_first_not_of("0123456789") != std::string::npos)
                return Error(request, "invalid_target", "target_guid must be an unsigned decimal string");
            size_t consumed = 0;
            uint64 raw = std::stoull(guidText, &consumed, 10);
            if (consumed != guidText.size())
                return Error(request, "invalid_target", "target_guid must be an unsigned decimal string");
            guid = ObjectGuid(raw);
        }
        if (type == "target" && !guid)
        {
            player->SetSelection(ObjectGuid::Empty);
            return Response(request, true, {{"status", "completed"}, {"target_guid", "0"}});
        }
        if (guid.IsItem() && (type == "query_quest" || type == "accept_quest"))
        {
            Object* source = QuestSource(player, guid, Unsigned(action, "quest_id"));
            if (!source)
                return Error(request, "invalid_quest_item", "Use an owned carried item with its exact StartQuest");
            return QuestAction(request, action, actor, player, source, type);
        }
        WorldObject* object = guid ? ObjectAccessor::GetWorldObject(*player, guid) : nullptr;
        if (type == "cast" && guidText.empty() && !guid)
            object = player;
        if (!object || !player->CanSeeOrDetect(object) || !player->IsWithinDistInMap(object, 90))
            return Error(request, "invalid_target", "Target must be currently visible on the same map within 90 yards");
        Unit* unit = object->ToUnit();
        if (type == "target")
        {
            player->SetSelection(guid);
            return Response(request, true, {{"status", "completed"},
                {"target_guid", std::to_string(guid.GetRawValue())}});
        }
        if (type == "follow")
        {
            if (!unit || unit == player || !player->IsFriendlyTo(unit) || !player->IsWithinLOSInMap(unit)
                || player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED))
                return Error(request, "invalid_target",
                    "Follow requires a visible friendly unit and a mobile character");
            if (!actor.motionId.empty())
                Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded"}});
            actor.motionId.clear();
            float distance = float(std::clamp(Number(action, "distance", 3), 1.0, 20.0));
            float angle = FollowFormationAngle(SavedFollowFormation(player->GetGUID()));
            ClearCosmeticEmote(actor, player);
            player->GetMotionMaster()->MoveFollow(unit, distance, angle, MOTION_SLOT_ACTIVE, true, false);
            return Response(request, true, {{"status", "accepted"}, {"request_id", id}, {"persistent", true},
                {"follow_distance", distance}, {"follow_angle", angle},
                {"follow_formation", std::string(FollowFormationName(SavedFollowFormation(player->GetGUID())))}});
        }
        if (type == "attack")
        {
            if (unit && BlocksDamage(player, unit))
            {
                GuardIntervention(player, unit, "action_attack", "protected_target_effect");
                return Error(request, "protected_target",
                    "The persistent Moon instruction forbids attacking this creature");
            }
            if (actor.protectionMode == "evading" || actor.protectionMode == "stopped_no_safe_path")
            {
                GuardIntervention(player, unit, "action_attack", "avoidance_execution_reserved");
                return Error(request, "protection_escape",
                    "Protected attacker avoidance is active; no health override applies");
            }
            if (!unit || !player->IsValidAttackTarget(unit) || !player->IsWithinLOSInMap(unit))
                return Error(request, "invalid_target", "Unit is not a legal visible attack target");
            ClearCosmeticEmote(actor, player);
            player->SetSelection(guid);
            player->SetFacingToObject(unit);
            WorldPacket packet(CMSG_ATTACKSWING, 8);
            packet << guid;
            actor.session->HandleAttackSwingOpcode(packet);
            bool active = player->GetVictim() == unit;
            if (active)
            {
                if (!actor.motionId.empty())
                    Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_attack"}});
                actor.motionId.clear();
                if (!player->HasUnitState(UNIT_STATE_ROOT | UNIT_STATE_STUNNED) && !player->IsInFlight())
                {
                    player->GetMotionMaster()->Clear();
                    player->GetMotionMaster()->MoveChase(unit);
                }
            }
            return active ? Response(request, true, {{"status", "accepted"}, {"request_id", id}})
                : Error(request, "attack_rejected", "Normal attack handler rejected the target");
        }
        if (type == "cast")
        {
            uint32 spell = Unsigned(action, "spell_id");
            SpellInfo const* info = sSpellMgr->GetSpellInfo(spell);
            if (!unit || !info || info->IsPassive() || !player->HasActiveSpell(spell))
                return Error(request, "unknown_spell", "Character must know an active unit-targeted spell");
            if (info->IsAbilityOfSkillType(SKILL_COOKING)
                && (info->HasEffect(SPELL_EFFECT_CREATE_ITEM) || info->HasEffect(SPELL_EFFECT_CREATE_ITEM_2)))
            {
                auto response = Error(request, "use_craft_recipe",
                    "Use craft_recipe for one verified normal Cooking cast");
                response["result"] = Json::object{{"next_action", ReviewedCookingRecipe(info).spell
                    ? Json::value(Json::object{{"type", "craft_recipe"}, {"spell_id", spell}}) : Json::value(nullptr)}};
                return response;
            }
            bool blockedDamage = BlocksDamage(player, unit);
            if (blockedDamage
                || ((info->IsPositive() || info->HasEffect(SPELL_EFFECT_HEAL)
                    || info->HasEffect(SPELL_EFFECT_HEAL_PCT) || info->HasEffect(SPELL_EFFECT_HEAL_MAX_HEALTH))
                    && BlocksBeneficial(player, unit, info)))
            {
                GuardIntervention(player, unit, "action_cast",
                    blockedDamage ? "protected_target_effect" : "beneficial_intervention_withheld", spell);
                return Error(request, "protected_target",
                    "Moon protection or observed taming forbids this intervention");
            }
            if (spell == 818 && unit == player && player->HasActiveSpell(818))
                ClearCookingMotion(actor, player, "superseded_by_campfire");
            else
                ClearCosmeticEmote(actor, player);
            SpellCastResult cast = player->CastSpell(unit, spell, false);
            if (cast != SPELL_CAST_OK)
                return Error(request, "cast_rejected",
                    "Normal spell validation rejected cast, code " + std::to_string(cast));
            return Response(request, true, {{"status", "accepted"}, {"request_id", id}, {"spell_id", spell}});
        }
        if (type == "loot")
        {
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                if (_cookingBooks.contains(actor.session.get()))
                    return Error(request, "cooking_book_pending", "Resolve the original cookbook loot UUID first");
            }
            return Loot(request, actor, object);
        }
        if (type == "query_quest" || type == "accept_quest" || type == "complete_quest"
            || type == "request_reward" || type == "reward_quest")
            return QuestAction(request, action, actor, player, object, type);
        if (type == "interact")
        {
            if (GameObject* gameObject = object->ToGameObject())
                return InteractGameObject(request, actor, player, gameObject);
            if (!player->IsWithinDistInMap(object, INTERACTION_DISTANCE) || !player->IsWithinLOSInMap(object))
                return Error(request, "out_of_range",
                    "NPC interaction requires normal interaction distance and line of sight");
            if (Creature* creature = object->ToCreature())
            {
                if (!player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP | UNIT_NPC_FLAG_QUESTGIVER))
                    return Error(request, "cannot_interact", "NPC cannot be interacted with normally");
                WorldPacket packet(CMSG_GOSSIP_HELLO, 8);
                packet << creature->GetGUID();
                auto beforeMenu = CurrentQuestFrame(actor.session.get(), false);
                auto beforeDialog = CurrentQuestFrame(actor.session.get(), true);
                ClearCosmeticEmote(actor, player);
                actor.session->HandleGossipHelloOpcode(packet);
                auto afterMenu = CurrentQuestFrame(actor.session.get(), false);
                auto afterDialog = CurrentQuestFrame(actor.session.get(), true);
                bool ready = player->IsInWorld() && !player->IsBeingTeleported()
                    && player->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_GOSSIP | UNIT_NPC_FLAG_QUESTGIVER);
                bool freshMenu = ready && afterMenu && afterMenu->source == guid
                    && (!beforeMenu || afterMenu->revision != beforeMenu->revision);
                bool freshDialog = ready && afterDialog && afterDialog->source == guid
                    && (!beforeDialog || afterDialog->revision != beforeDialog->revision);
                if (freshMenu || freshDialog)
                    InteractionGesture(actor, player, player->GetMap()->GetCreature(guid), EMOTE_ONESHOT_TALK);
            }
            else
                return Error(request, "cannot_interact", "Target is not an NPC or game object");
            return Response(request, true, {{"status", "accepted"}, {"request_id", id}});
        }
        return Error(request, "unsupported_action", "Action type is not supported");
    }

    Json::object InteractGameObject(Json::object const& request, Actor& actor, Player* player, GameObject* object)
    {
        ObjectGuid guid = object->GetGUID();
        if (object->GetGoType() == GAMEOBJECT_TYPE_CHEST)
        {
            auto response = Error(request, "use_loot", "A chest requires its normal opening cast; use the loot action");
            response["result"] = Json::object{{"optional_loot_action", Json::object{
                {"type", "loot"}, {"target_guid", std::to_string(guid.GetRawValue())}}}};
            return response;
        }
        auto state = GameObjectInteractionState(player, object);
        if (!state.at("ready").as_bool())
        {
            auto const& reasons = state.at("reasons").as_array();
            std::string reason(reasons.front().as_string());
            auto response = Error(request, reason.c_str(), "Normal gameobject-use prechecks are not ready");
            response["result"] = Json::object{{"interaction_state", std::move(state)}};
            return response;
        }
        WorldPacket packet(CMSG_GAMEOBJ_USE, 8);
        packet << guid;
        ClearCosmeticEmote(actor, player);
        actor.session->HandleGameObjectUseOpcode(packet);
        // Scripts may teleport/remove either object during Use. Keep only pre-dispatch copied identity and facts.
        return Response(request, true, {{"status", "accepted"}, {"request_id", Text(request, "id")},
            {"action_type", "interact"}, {"target_guid", std::to_string(guid.GetRawValue())},
            {"handler_dispatched", true}, {"completion_verified", false}, {"interaction_state", std::move(state)}});
    }

    Json::object CapturePartyInvite(WorldSession* session, WorldPacket const& source)
    {
        try
        {
            WorldPacket packet(source);
            uint8 pending;
            std::string name;
            packet >> pending >> name;
            if (!pending)
                return {};
            Player* player = session->GetPlayer();
            Group* group = player ? player->GetGroupInvite() : nullptr;
            ObjectGuid inviter = sCharacterCache->GetCharacterGuidByName(name);
            if (!group || !inviter.IsPlayer() || inviter == player->GetGUID())
                return {};
            PartyInvite invitation{inviter, group->GetLeaderGUID(), group->GetGUID(), name};
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                _partyInvites[session] = invitation;
            }
            return {{"type", "party_invite"}, {"inviter_guid", std::to_string(inviter.GetRawValue())},
                {"inviter", name}, {"pending", true}};
        }
        catch (std::exception const&)
        {
            return {};
        }
    }

    bool PendingPartyInvite(Player* player, PartyInvite& invitation)
    {
        Group* group = player->GetGroupInvite();
        if (!group || group->GetInvited(player->GetGUID()) != player)
            return false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _partyInvites.find(player->GetSession());
            if (found == _partyInvites.end())
                return false;
            invitation = found->second;
        }
        // Never apply an old decision to a different, subsequently received invitation.
        bool current = invitation.group ? invitation.group == group->GetGUID()
            : invitation.leader == group->GetLeaderGUID();
        if (current)
            invitation.leader = group->GetLeaderGUID();
        return current;
    }

    Json::object RespondToPartyInvite(Json::object const& request, Json::object const& action,
        Actor& actor, Player* player)
    {
        std::string expected = Text(action, "inviter_guid");
        if (expected.empty() || expected.size() > 20 || expected.find_first_not_of("0123456789") != std::string::npos)
            return Error(request, "invalid_inviter", "inviter_guid must be a nonzero unsigned decimal player GUID");
        ObjectGuid inviter;
        try
        {
            inviter = ObjectGuid(std::stoull(expected));
        }
        catch (std::exception const&)
        {
            return Error(request, "invalid_inviter", "inviter_guid exceeds the unsigned 64-bit range");
        }
        if (!inviter.IsPlayer())
            return Error(request, "invalid_inviter", "inviter_guid must identify a player");
        PartyInvite invitation;
        if (!PendingPartyInvite(player, invitation))
            return Error(request, "no_party_invite", "No received party invitation is currently pending");
        if (inviter != invitation.inviter)
            return Error(request, "party_invite_changed",
                "Pending invitation is from a different player; observe again");
        Group* pending = player->GetGroupInvite();
        ObjectGuid pendingGroup = pending->GetGUID();
        ObjectGuid pendingLeader = pending->GetLeaderGUID();
        bool accept = Text(action, "type") == "party_accept";
        WorldPacket packet(accept ? CMSG_GROUP_ACCEPT : CMSG_GROUP_DECLINE, 4);
        if (accept)
        {
            packet << uint32(0);
            actor.session->HandleGroupAcceptOpcode(packet);
            Group* joined = player->GetGroup();
            if (!joined || !joined->IsMember(player->GetGUID()) || (pendingGroup
                ? joined->GetGUID() != pendingGroup : joined->GetLeaderGUID() != pendingLeader))
                return Error(request, "party_rejected", "Normal group handler did not accept this invitation");
        }
        else
        {
            actor.session->HandleGroupDeclineOpcode(packet);
            if (player->GetGroupInvite())
                return Error(request, "party_rejected", "Normal group handler did not decline this invitation");
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _partyInvites.erase(actor.session.get());
        }
        return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
            {"joined", accept}, {"inviter_guid", expected}});
    }

    void CaptureLoot(WorldSession* session, WorldPacket const& source)
    {
        LootWindow window;
        try
        {
            WorldPacket packet(source);
            uint8 type;
            packet >> window.guid >> type;
            if (type)
            {
                packet >> window.gold >> window.visibleSlots;
                for (uint16 index = 0; index < window.visibleSlots; ++index)
                {
                    LootSlot slot{};
                    uint32 ignored;
                    uint8 permission;
                    packet >> slot.slot >> slot.item >> slot.count >> ignored >> ignored >> ignored >> permission;
                    if (permission == LOOT_SLOT_TYPE_ALLOW_LOOT || permission == LOOT_SLOT_TYPE_OWNER)
                        window.allowed.push_back(slot);
                }
                window.valid = true;
            }
        }
        catch (std::exception const&)
        {
            window.valid = false;
        }
        std::optional<OpeningLoot> opening;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _openingLoot.find(session); found != _openingLoot.end())
                opening = found->second;
        }
        if (opening && window.valid && opening->target == window.guid)
        {
            Player* player = session->GetPlayer();
            Spell* spell = player ? player->GetCurrentSpell(CURRENT_GENERIC_SPELL) : nullptr;
            bool matching = spell && PickupCastMatches(opening->target.GetRawValue(), opening->spell, opening->count,
                spell->m_targets.GetGOTargetGUID().GetRawValue(), spell->GetSpellInfo()->Id, spell->m_cast_count);
            bool synchronous = CurrentGuardAction && player && CurrentGuardAction->owner == player->GetGUID()
                && CurrentGuardAction->request == opening->request
                && (CurrentGuardAction->action == "loot" || CurrentGuardAction->action == "open_item");
            bool ownedBook = false;
            {
                std::lock_guard<std::mutex> lock(_eventMutex);
                if (auto book = _cookingBooks.find(session); book != _cookingBooks.end())
                    ownedBook = player && book->second.owner == player->GetGUID()
                        && book->second.request == opening->request && book->second.item == window.guid;
            }
            if (matching || synchronous || ownedBook)
                window.openingRequest = opening->request;
        }
        std::lock_guard<std::mutex> lock(_eventMutex);
        _lootWindows[session] = std::move(window);
    }

    Json::object Loot(Json::object const& request, Actor& actor, WorldObject* object)
    {
        Player* player = actor.session->GetPlayer();
        if (GameObject* chest = object->ToGameObject())
            return OpenChestLoot(request, actor, player, chest);
        Creature* creature = object->ToCreature();
        if (!creature || creature->IsAlive() || !player->isAllowedToLoot(creature))
            return Error(request, "not_lootable", "Corpse is not normally lootable by this character");
        if (!player->IsWithinDistInMap(creature, INTERACTION_DISTANCE) || !player->IsWithinLOSInMap(creature))
            return Error(request, "out_of_range", "Loot requires normal interaction range and line of sight");
        ObjectGuid guid = creature->GetGUID();
        if (player->GetLootGUID())
        {
            WorldPacket release(CMSG_LOOT_RELEASE, 8);
            release << player->GetLootGUID();
            actor.session->HandleLootReleaseOpcode(release);
        }
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _lootWindows.erase(actor.session.get());
        }
        WorldPacket open(CMSG_LOOT, 8);
        open << guid;
        ClearCosmeticEmote(actor, player);
        actor.session->HandleLootOpcode(open);
        LootWindow window;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto found = _lootWindows.find(actor.session.get());
            if (found != _lootWindows.end())
                window = found->second;
        }
        if (!window.valid || window.guid != guid || player->GetLootGUID() != guid)
            return Error(request, "loot_rejected", "Normal loot handler did not open this corpse");
        if (player->IsInWorld() && !player->IsBeingTeleported())
            InteractionGesture(actor, player, player->GetMap()->GetCreature(guid), EMOTE_ONESHOT_LOOT);
        return StoreLootWindow(request, actor, guid, window);
    }

    bool ChestSourceUsable(Player* player, GameObject* chest)
    {
        // Normal opening spell validation is authoritative; generic object LOS is diagnostic only.
        return chest && chest->GetGoType() == GAMEOBJECT_TYPE_CHEST && chest->isSpawned()
            && !chest->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) && player->HaveAtClient(chest)
            && player->CanSeeOrDetect(chest) && chest->IsWithinDistInMap(player);
    }

    bool MatchingOpeningCast(Actor const& actor, Player* player)
    {
        Spell* spell = player ? player->GetCurrentSpell(CURRENT_GENERIC_SPELL) : nullptr;
        return spell && PickupCastMatches(actor.lootTarget.GetRawValue(), actor.lootSpell, actor.lootCastCount,
            spell->m_targets.GetGOTargetGUID().GetRawValue(), spell->GetSpellInfo()->Id, spell->m_cast_count);
    }

    void ClearOpeningLoot(Actor& actor)
    {
        std::lock_guard<std::mutex> lock(_eventMutex);
        _openingLoot.erase(actor.session.get());
        actor.lootId.clear();
        actor.lootTarget.Clear();
        actor.lootSpell = 0;
        actor.lootCastCount = 0;
    }

    void CancelOpeningLoot(Actor& actor, std::string const& reason)
    {
        if (actor.lootId.empty())
            return;
        std::string id = actor.lootId;
        ObjectGuid target = actor.lootTarget;
        uint32 spell = actor.lootSpell;
        Player* player = actor.session->GetPlayer();
        bool casting = MatchingOpeningCast(actor, player);
        ClearOpeningLoot(actor);
        if (casting)
            player->InterruptNonMeleeSpells(false);
        if (player && player->GetLootGUID() == target)
        {
            WorldPacket release(CMSG_LOOT_RELEASE, 8);
            release << target;
            actor.session->HandleLootReleaseOpcode(release);
        }
        Finish(id, false, {{"status", "failed"}, {"request_id", id}, {"reason", reason},
            {"target_guid", std::to_string(target.GetRawValue())}, {"opening_spell_id", spell},
            {"operation", "open_loot"}, {"pending", false}});
    }

    void ProcessOpeningLoot(Actor& actor, Player* player)
    {
        if (actor.lootId.empty())
            return;
        GameObject* chest = player->GetMap()->GetGameObject(actor.lootTarget);
        LootWindow window;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _lootWindows.find(actor.session.get()); found != _lootWindows.end())
                window = found->second;
        }
        bool receipt = PickupReceiptMatches(actor.lootId, actor.lootTarget.GetRawValue(), window.valid,
            window.openingRequest, window.guid.GetRawValue(), player->GetLootGUID().GetRawValue());
        bool expired = std::chrono::steady_clock::now() > actor.lootDeadline;
        bool usable = ChestSourceUsable(player, chest);
        PickupProgress progress = ChestPickupProgress(player->IsAlive(), usable, expired,
            receipt, MatchingOpeningCast(actor, player));
        if (progress == PickupProgress::Waiting)
            return;
        if (progress == PickupProgress::Failed)
        {
            CancelOpeningLoot(actor, expired ? "opening_timeout" : !player->IsAlive() ? "opening_death"
                : !usable ? "opening_source_unavailable" : "opening_interrupted_or_rejected");
            return;
        }
        std::string id = actor.lootId;
        ObjectGuid target = actor.lootTarget;
        uint32 spell = actor.lootSpell;
        ClearOpeningLoot(actor);
        Json::object request{{"id", id}, {"op", "action"}, {"character", player->GetName()}};
        Json::object response = StoreLootWindow(request, actor, target, window);
        bool ok = response.at("ok").as_bool();
        Json::object result = response.at("result").as_object();
        result["status"] = ok ? "completed" : "failed";
        result["request_id"] = id;
        result["target_guid"] = std::to_string(target.GetRawValue());
        result["opening_spell_id"] = spell;
        result["operation"] = "open_loot";
        result["pending"] = false;
        if (!ok)
            result["reason"] = Text(response.at("error").as_object(), "code", "loot_not_stored");
        Finish(id, ok, std::move(result));
    }

    Json::object OpenChestLoot(Json::object const& request, Actor& actor, Player* player, GameObject* chest)
    {
        if (chest->GetGoType() != GAMEOBJECT_TYPE_CHEST)
            return Error(request, "unsupported_loot_source", "Loot supports creature corpses and ordinary chests");
        if (!ChestSourceUsable(player, chest))
            return Error(request, "chest_unavailable",
                "Chest must be spawned, selectable, visible and in normal range");
        SpellInfo const* opening = chest->GetSpellForLock(player);
        if (!opening || !opening->HasEffect(SPELL_EFFECT_OPEN_LOCK))
            return Error(request, "opening_unavailable",
                "No normal opening spell is available for this chest and character");
        if (player->IsNonMeleeSpellCast(false) || !player->SpellQueue.empty()
            || !player->CanExecutePendingSpellCastRequest(opening))
            return Error(request, "opening_not_ready", "Wait for the current spell or cooldown before opening");
        if (!actor.motionId.empty())
        {
            Finish(actor.motionId, false, {{"status", "failed"}, {"reason", "superseded_by_loot"}});
            actor.motionId.clear();
        }
        // Standing still is execution of this chosen pickup, not a new follow policy.
        ClearCosmeticEmote(actor, player);
        player->GetMotionMaster()->Clear();
        player->StopMoving();
        if (player->GetLootGUID())
        {
            WorldPacket release(CMSG_LOOT_RELEASE, 8);
            release << player->GetLootGUID();
            actor.session->HandleLootReleaseOpcode(release);
        }
        actor.lootId = Text(request, "id");
        actor.lootTarget = chest->GetGUID();
        actor.lootSpell = opening->Id;
        if (++actor.nextLootCastCount == 0)
            ++actor.nextLootCastCount;
        actor.lootCastCount = actor.nextLootCastCount;
        actor.lootDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            _lootWindows.erase(actor.session.get());
            _openingLoot[actor.session.get()] = {actor.lootId, actor.lootTarget, actor.lootSpell, actor.lootCastCount};
        }
        WorldPacket cast(CMSG_CAST_SPELL, 32);
        cast << actor.lootCastCount << opening->Id << uint8(0);
        SpellCastTargets targets;
        targets.SetGOTarget(chest);
        targets.Write(cast);
        actor.session->HandleCastSpellOpcode(cast);
        LootWindow window;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            if (auto found = _lootWindows.find(actor.session.get()); found != _lootWindows.end())
                window = found->second;
        }
        if (PickupReceiptMatches(actor.lootId, actor.lootTarget.GetRawValue(), window.valid,
            window.openingRequest, window.guid.GetRawValue(), player->GetLootGUID().GetRawValue()))
        {
            ObjectGuid target = actor.lootTarget;
            ClearOpeningLoot(actor);
            return StoreLootWindow(request, actor, target, window);
        }
        if (!MatchingOpeningCast(actor, player))
        {
            CancelOpeningLoot(actor, "opening_rejected");
            auto response = Error(request, "opening_rejected",
                "The normal spell handler rejected or interrupted opening");
            response["result"] = Json::object{{"status", "failed"}, {"request_id", Text(request, "id")},
                {"reason", "opening_rejected"}, {"target_guid", std::to_string(chest->GetGUID().GetRawValue())},
                {"opening_spell_id", opening->Id}, {"operation", "open_loot"}, {"pending", false}};
            return response;
        }
        return Response(request, true, {{"status", "accepted"}, {"request_id", actor.lootId},
            {"target_guid", std::to_string(actor.lootTarget.GetRawValue())}, {"opening_spell_id", actor.lootSpell},
            {"pending", true}, {"operation", "open_loot"}, {"timeout_ms", 20000}, {"movement_suspended", true}});
    }

    Json::object StoreLootWindow(Json::object const& request, Actor& actor, ObjectGuid guid, LootWindow const& window)
    {
        Player* player = actor.session->GetPlayer();
        uint32 moneyBefore = player->GetMoney();
        if (window.gold)
        {
            WorldPacket money(CMSG_LOOT_MONEY, 0);
            actor.session->HandleLootMoneyOpcode(money);
        }
        uint32 moneyAfter = player->GetMoney();
        uint32 gained = moneyAfter > moneyBefore ? moneyAfter - moneyBefore : 0;
        Json::array acquired;
        uint32 skipped = window.visibleSlots - uint32(window.allowed.size());
        // Slots come from the same response a real client receives. Reserved/rolled
        // items are excluded; the normal handler revalidates every allowed slot.
        for (auto const& slot : window.allowed)
        {
            if (player->GetLootGUID() != guid)
            {
                ++skipped;
                continue;
            }
            uint32 before = player->GetItemCount(slot.item);
            WorldPacket take(CMSG_AUTOSTORE_LOOT_ITEM, 1);
            take << slot.slot;
            actor.session->HandleAutostoreLootItemOpcode(take);
            uint32 after = player->GetItemCount(slot.item);
            uint32 stored = StoredPickupCount(before, after);
            if (stored)
                acquired.push_back(Json::object{{"item_id", slot.item}, {"count", stored}});
            else
                ++skipped;
        }
        if (player->GetLootGUID() == guid)
        {
            WorldPacket release(CMSG_LOOT_RELEASE, 8);
            release << guid;
            actor.session->HandleLootReleaseOpcode(release);
        }
        if (acquired.empty() && gained == 0)
            return Error(request, "loot_not_stored",
                "No money or permitted items could be stored under normal loot rules");
        return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
            {"items", std::move(acquired)}, {"copper", gained}, {"skipped_slots", skipped}, {"partial", skipped > 0}});
    }

    Json::object NamedEmoteAction(Json::object const& request, Json::object const& action, Actor& actor, Player* player)
    {
        auto text = action.if_contains("text");
        if (text && !text->is_null() && (!text->is_string() || !text->as_string().empty()))
            return Error(request, "invalid_emote", "Choose a named emote or custom text, not both");
        uint32 emote = OrdinaryEmoteIdByName(Text(action, "emote"));
        EmotesTextEntry const* entry = emote ? sEmotesTextStore.LookupEntry(emote) : nullptr;
        if (!entry)
            return Error(request, "unsupported_emote", "The named ordinary emote is not supported");
        ObjectGuid target(GuidNumber(action, "target_guid"));
        if (target)
        {
            Unit* unit = ObjectAccessor::GetUnit(*player, target);
            if (!unit || !player->HaveAtClient(unit) || !player->CanSeeOrDetect(unit)
                || !player->IsWithinDistInMap(unit, 90))
                return Error(request, "emote_target_not_visible",
                    "Named emote target must be currently visible nearby");
        }
        uint64 before;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            before = _eventSequence;
        }
        // Explicit zero remains untargeted. Do not change selection, follow or combat intent.
        uint32 constexpr variant = 1;
        WorldPacket packet(CMSG_TEXT_EMOTE, 16);
        packet << emote << variant << target;
        actor.session->HandleTextEmoteOpcode(packet);
        bool delivered = false;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            auto queue = _events.find(player->GetGUID());
            if (queue != _events.end())
                for (auto const& event : queue->second)
                    if (event.at("id").to_number<uint64>() > before && Text(event, "type") == "text_emote"
                        && Text(event, "actor_guid") == std::to_string(player->GetGUID().GetRawValue())
                        && Unsigned(event, "emote_id") == emote && Unsigned(event, "emote_variant") == variant
                        && event.at("target_guid").is_string()
                        && Text(event, "target_guid") == std::to_string(target.GetRawValue()))
                    {
                        delivered = true;
                        break;
                    }
        }
        if (!delivered)
            return Error(request, "emote_not_sent", "The normal emote handler did not deliver a matching receipt");
        return Response(request, true, {{"status", "completed"}, {"request_id", Text(request, "id")},
            {"emote", std::string(OrdinaryEmoteNameById(emote))}, {"emote_id", emote}, {"animation_id", entry->textid},
            {"target_guid", std::to_string(target.GetRawValue())}});
    }

    Json::object TextEmoteEvent(WorldSession* session, WorldPacket const& packet)
    {
        auto frame = DecodeTextEmote(std::span<std::uint8_t const>(packet.contents(), packet.size()));
        if (!frame)
            return {};
        ObjectGuid sender(frame->Sender);
        if (!sender.IsPlayer() || !sEmotesTextStore.LookupEntry(frame->Emote))
            return {};
        Player* observer = session->GetPlayer();
        if (!observer)
            return {};
        std::optional<TextEmoteCorrelation> correlation;
        {
            std::lock_guard<std::mutex> lock(_eventMutex);
            correlation = _emoteCorrelations.Take(observer->GetGUID().GetRawValue(), *frame, EmoteMilliseconds());
        }
        if (correlation && correlation->TargetKnown && correlation->HasTarget)
        {
            Unit* target = ObjectAccessor::GetUnit(*observer, ObjectGuid(correlation->Target));
            if (!target || !observer->HaveAtClient(target) || !observer->CanSeeOrDetect(target)
                || !observer->IsWithinDistInMap(target, 90)
                || target->GetNameForLocaleIdx(session->GetSessionDbLocaleIndex()) != frame->TargetName)
                correlation.reset();
        }
        std::string actorName;
        sCharacterCache->GetCharacterNameByGuid(sender, actorName);
        std::string_view name = OrdinaryEmoteNameById(frame->Emote);
        Json::object event{{"type", "text_emote"}, {"actor_guid", std::to_string(frame->Sender)},
            {"actor_name", actorName}, {"actor_is_player", true},
            {"direction", sender == observer->GetGUID() ? "outgoing" : "incoming"},
            {"emote_id", frame->Emote}, {"emote_name", nullptr}, {"emote_variant", frame->Variant},
            {"target_guid", nullptr}, {"target_name", frame->TargetName}, {"target_is_player", nullptr},
            {"explicit_target", nullptr}, {"target_guid_source", "packet_has_no_guid"}};
        if (!name.empty())
            event["emote_name"] = std::string(name);
        if (correlation)
        {
            event["explicit_target"] = correlation->HasTarget;
            if (correlation->TargetKnown)
            {
                event["target_guid"] = std::to_string(correlation->Target);
                event["target_is_player"] = correlation->TargetIsPlayer;
                event["target_guid_source"] = "normal_text_emote_hook";
            }
        }
        return event;
    }

    Json::object ChatEvent(WorldPacket const& source)
    {
        try
        {
            WorldPacket packet(source);
            uint8 type;
            int32 language;
            ObjectGuid sender;
            ObjectGuid receiver;
            uint32 ignored;
            std::string senderName;
            std::string receiverName;
            std::string message;
            packet >> type >> language >> sender >> ignored;
            switch (type)
            {
                case CHAT_MSG_MONSTER_SAY:
                case CHAT_MSG_MONSTER_PARTY:
                case CHAT_MSG_MONSTER_YELL:
                case CHAT_MSG_MONSTER_WHISPER:
                case CHAT_MSG_MONSTER_EMOTE:
                case CHAT_MSG_RAID_BOSS_EMOTE:
                case CHAT_MSG_RAID_BOSS_WHISPER:
                case CHAT_MSG_BATTLENET:
                    packet >> ignored >> senderName >> receiver;
                    if (receiver && !receiver.IsPlayer() && !receiver.IsPet())
                        packet >> ignored >> receiverName;
                    break;
                case CHAT_MSG_WHISPER_FOREIGN:
                    packet >> ignored >> senderName >> receiver;
                    break;
                case CHAT_MSG_BG_SYSTEM_NEUTRAL:
                case CHAT_MSG_BG_SYSTEM_ALLIANCE:
                case CHAT_MSG_BG_SYSTEM_HORDE:
                    packet >> receiver;
                    if (receiver && !receiver.IsPlayer())
                        packet >> ignored >> receiverName;
                    break;
                case CHAT_MSG_ACHIEVEMENT:
                case CHAT_MSG_GUILD_ACHIEVEMENT:
                    packet >> receiver;
                    break;
                default:
                    if (source.GetOpcode() == SMSG_GM_MESSAGECHAT)
                        packet >> ignored >> senderName;
                    if (type == CHAT_MSG_CHANNEL)
                        packet >> receiverName;
                    packet >> receiver;
                    break;
            }
            packet >> ignored >> message;
            if (senderName.empty() && sender.IsPlayer())
                sCharacterCache->GetCharacterNameByGuid(sender, senderName);
            return {{"type", "chat"}, {"chat_type", type}, {"language", language},
                {"sender_guid", std::to_string(sender.GetRawValue())}, {"sender", senderName},
                {"text", message.substr(0, 1024)}, {"gm_message", source.GetOpcode() == SMSG_GM_MESSAGECHAT},
                {"journal_recipient_guid", std::to_string(receiver.GetRawValue())}};
        }
        catch (std::exception const&)
        {
            return {{"type", "chat"}, {"text", ""}, {"decode_error", true}};
        }
    }

    std::string _accountName = "PRESENCE";
    std::set<std::string> _allowed{"Vesper", "Acoreprobe"};
    std::map<std::string, std::shared_ptr<Actor>> _actors;
    std::map<std::string, CachedRequest> _requests;
    std::deque<std::string> _requestOrder;
    std::map<std::string, Json::object> _sellGreysReceipts;
    std::map<ObjectGuid, std::string> _sellGreysLatest;
    std::set<uint32> _sellGreysCurrencies;
    std::string _sellGreysFile;
    bool _sellGreysLoaded = false;
    bool _sellGreysCurrenciesLoaded = false;
    bool _sellGreysJournalHealthy = true;
    std::map<std::string, TaxiOperation> _taxiOperations;
    std::string _taxiFile;
    bool _taxiLoaded = false;
    bool _taxiJournalHealthy = true;
    std::mutex _eventMutex;
    std::map<WorldSession*, int> _creationResults;
    std::set<WorldSession*> _ownedSessions;
    std::map<WorldSession*, ObjectGuid> _ownedCharacters;
    TextEmoteCorrelations _emoteCorrelations;
    std::map<WorldSession*, LootWindow> _lootWindows;
    std::map<WorldSession*, std::map<ObjectGuid, LootRollFrame>> _lootRollFrames;
    std::map<WorldSession*, Json::object> _lootRollReceipts;
    std::map<WorldSession*, Json::object> _lootRollResults;
    std::map<WorldSession*, OpeningLoot> _openingLoot;
    std::map<WorldSession*, PendingItemUse> _itemUses;
    std::map<WorldSession*, Json::object> _itemUseReceipts;
    std::map<WorldSession*, PendingFeast> _feastPending;
    std::map<WorldSession*, Json::object> _feastReceipts;
    std::map<WorldSession*, PendingCookingRecipe> _cookingCrafts;
    std::map<WorldSession*, Json::object> _cookingReceipts;
    std::map<WorldSession*, PendingCookingBook> _cookingBooks;
    std::map<WorldSession*, Json::object> _cookingBookReceipts;
    std::map<ObjectGuid, Json::object> _itemDestroyReceipts;
    std::map<WorldSession*, uint32> _rewardReceipts;
    std::map<ObjectGuid, QuestLifecycleFrame> _questLifecycle;
    uint64 _questLifecycleSequence = 0;
    std::map<WorldSession*, std::deque<AutoRunCommand>> _autorunCommands;
    std::set<WorldSession*> _autorunActiveSessions;
    uint64 _autorunCommandSequence = 0;
    std::map<WorldSession*, MailFrame> _mailFrames;
    uint64 _mailFrameSequence = 0;
    std::map<WorldSession*, BankFrame> _bankFrames;
    uint64 _bankFrameSequence = 0;
    std::map<WorldSession*, CommerceMenu> _vendorMenus;
    std::map<WorldSession*, CommerceMenu> _trainerMenus;
    std::map<WorldSession*, QuestFrame> _questMenus;
    std::map<WorldSession*, QuestFrame> _questDialogs;
    std::deque<QuestLootQuery> _questLootQueries;
    std::map<ObjectGuid, std::chrono::steady_clock::time_point> _questLootThrottle;
    std::map<QuestLootSource, QuestLootGeneration> _questLootGenerations;
    std::map<WorldSession*, SpiritHealerFrame> _spiritHealerMenus;
    std::map<WorldSession*, SpiritHealerFrame> _spiritHealerConfirmations;
    std::map<WorldSession*, Json::object> _spiritRecoveryReceipts;
    std::map<WorldSession*, ResurrectionOfferFrame> _resurrectionOffers;
    std::map<WorldSession*, Json::object> _resurrectionReceipts;
    std::map<WorldSession*, PartyInvite> _partyInvites;
    std::map<WorldSession*, TradeFrame> _tradeFrames;
    std::map<WorldSession*, SharedQuestOffer> _questShares;
    std::map<WorldSession*, std::deque<QuestAbandonCommand>> _questAbandons;
    std::map<WorldSession*, std::pair<std::string, std::chrono::steady_clock::time_point>> _lastQuestAbandon;
    std::map<WorldSession*, std::deque<BagReportCommand>> _bagReports;
    std::map<WorldSession*, std::chrono::steady_clock::time_point> _lastBagReport;
    std::map<WorldSession*, std::deque<FollowFormationCommand>> _followFormationCommands;
    std::map<ObjectGuid, FollowFormation> _followFormations;
    bool _followFormationsLoaded = false;
    bool _followFormationStateValid = true;
    bool _followFormationPersistenceOk = true;
    std::string _followFormationFile;

    std::map<ObjectGuid, TameAttempt> _tameAttempts;
    std::map<ObjectGuid, ProtectionBinding> _protections;
    std::map<WorldSession*, std::deque<MarkerChange>> _markerChanges;
    bool _protectionLoaded = false;
    std::atomic_bool _protectionPersistenceError = false;
    std::string _protectionFile;
    std::string _protectedCharacter = "Vesper";
    std::map<ObjectGuid, std::deque<Json::object>> _events;
    std::map<std::string, NativeJournal> _journals;
    std::string _journalEpoch = []
    {
        std::ostringstream result;
        result << std::hex << std::setfill('0');
        for (uint8 index = 0; index < 4; ++index)
            result << std::setw(8) << urand(0, std::numeric_limits<uint32>::max());
        return result.str();
    }();
    std::map<ObjectGuid, GuardTelemetry> _guardTelemetry;
    uint64 _eventSequence = 0;
    uint64 _guardEventSequence = 0;
    uint64 _snapshotSequence = 0;
    uint64 _questShareSequence = 0;
    uint64 _commerceSequence = 0;
    uint64 _questFrameSequence = 0;
    uint64 _tradeSequence = (uint64(urand(1, 0x7FFFFFFF)) << 32) | urand(0, 0xFFFFFFFF);
    uint32 _speechSequence = 0;
};

class Commands : public CommandScript
{
public:
    Commands() : CommandScript("presence_bridge_commands") { }

    Acore::ChatCommands::ChatCommandTable GetCommands() const override
    {
        using namespace Acore::ChatCommands;
        static ChatCommandTable subcommands = {{"request", HandleRequest, SEC_ADMINISTRATOR, Console::Yes}};
        static ChatCommandTable commands = {{"presence", subcommands}};
        return commands;
    }

    static bool HandleRequest(ChatHandler* handler, char const* encoded)
    {
        Json::object response;
        if (!handler->IsConsole())
            response = Bridge::Instance().Error({}, "console_only", "Use the authenticated local RA console");
        else
            response = Bridge::Instance().Request(encoded ? encoded : "");
        handler->SendSysMessage("PRESENCE_JSON:" + Json::serialize(response));
        return true;
    }
};

class World : public WorldScript
{
public:
    World() : WorldScript("presence_bridge_world", {
        WORLDHOOK_ON_AFTER_CONFIG_LOAD, WORLDHOOK_ON_UPDATE, WORLDHOOK_ON_SHUTDOWN}) { }

    void OnAfterConfigLoad(bool /*reload*/) override { Bridge::Instance().Configure(); }
    void OnUpdate(uint32 /*diff*/) override { Bridge::Instance().Update(); }
    void OnShutdown() override { Bridge::Instance().Shutdown(); }
};

class Packets : public ServerScript
{
public:
    Packets() : ServerScript("presence_bridge_packets", {
        SERVERHOOK_ON_PACKET_SENT, SERVERHOOK_CAN_PACKET_RECEIVE}) { }
    bool CanPacketReceive(WorldSession* session, WorldPacket const& packet) override
    {
        return Bridge::Instance().CanReceive(session, packet);
    }
    void OnPacketSent(WorldSession* session, WorldPacket const& packet) override
    {
        Bridge::Instance().Packet(session, packet);
    }
};

class QuestReceipts : public PlayerScript
{
public:
    QuestReceipts() : PlayerScript("presence_bridge_quest_receipts", {
        PLAYERHOOK_ON_PLAYER_COMPLETE_QUEST, PLAYERHOOK_ON_PLAYER_QUEST_ACCEPT, PLAYERHOOK_ON_QUEST_ABANDON}) { }

    void OnPlayerQuestAccept(Player* player, Quest const* quest) override
    {
        Bridge::Instance().QuestAccepted(player, quest);
    }

    void OnPlayerQuestAbandon(Player* player, uint32 quest) override
    {
        Bridge::Instance().QuestAbandoned(player, quest);
    }

    void OnPlayerCompleteQuest(Player* player, Quest const* quest) override
    {
        // This core invokes the hook after RewardQuest, including unannounced tracking rewards.
        Bridge::Instance().QuestRewarded(player, quest);
    }
};

class RecoveryLifecycle : public PlayerScript
{
public:
    RecoveryLifecycle() : PlayerScript("presence_bridge_recovery_lifecycle", {
        PLAYERHOOK_ON_PLAYER_JUST_DIED, PLAYERHOOK_ON_PLAYER_RELEASED_GHOST,
        PLAYERHOOK_ON_PLAYER_RESURRECT, PLAYERHOOK_ON_LOGOUT}) { }

    void OnPlayerJustDied(Player* player) override { Bridge::Instance().ClearSpiritRecovery(player); }
    void OnPlayerReleasedGhost(Player* player) override { Bridge::Instance().ClearSpiritRecovery(player); }
    void OnPlayerResurrect(Player* player, float /*restorePercent*/, bool& /*applySickness*/) override
    {
        Bridge::Instance().ClearSpiritRecovery(player);
    }
    void OnPlayerLogout(Player* player) override { Bridge::Instance().ClearSpiritRecovery(player); }
};

class QuestLootHints : public PlayerScript
{
public:
    QuestLootHints() : PlayerScript("presence_bridge_quest_loot_hints", {
        PLAYERHOOK_CAN_PLAYER_USE_PRIVATE_CHAT, PLAYERHOOK_ON_CREATURE_KILL_CREDIT, PLAYERHOOK_ON_LOOT_ITEM}) { }

    bool OnPlayerCanUseChat(Player* sender, uint32 type, uint32 language, std::string& message,
        Player* receiver) override
    {
        return !Bridge::Instance().QueueQuestLootQuery(sender, receiver, type, language, message);
    }

    void OnPlayerCreatureKillCredit(Player* player, Creature* creature) override
    {
        Bridge::Instance().ObserveQuestLootGeneration(player, creature);
    }

    void OnPlayerLootItem(Player* player, Item* item, uint32 /*count*/, ObjectGuid source) override
    {
        Bridge::Instance().ObserveQuestLootCollection(player, item, source);
    }
};

class QuestLootSources : public AllCreatureScript
{
public:
    QuestLootSources() : AllCreatureScript("presence_bridge_quest_loot_sources") { }

    void OnCreatureAddWorld(Creature* creature) override { Bridge::Instance().ForgetQuestLootGeneration(creature); }
    void OnCreatureRemoveWorld(Creature* creature) override { Bridge::Instance().ForgetQuestLootGeneration(creature); }
};

class TextEmotes : public PlayerScript
{
public:
    TextEmotes() : PlayerScript("presence_bridge_text_emotes", {PLAYERHOOK_ON_TEXT_EMOTE}) { }

    void OnPlayerTextEmote(Player* player, uint32 textEmote, uint32 variant, ObjectGuid target) override
    {
        Bridge::Instance().CaptureTextEmote(player, textEmote, variant, target);
    }
};

class ProtectionUnits : public UnitScript
{
public:
    ProtectionUnits() : UnitScript("presence_bridge_protection_units", true, {
        UNITHOOK_ON_DAMAGE, UNITHOOK_MODIFY_MELEE_DAMAGE, UNITHOOK_MODIFY_SPELL_DAMAGE_TAKEN,
        UNITHOOK_MODIFY_PERIODIC_DAMAGE_AURAS_TICK, UNITHOOK_MODIFY_HEAL_RECEIVED}) { }

    void OnDamage(Unit* attacker, Unit* victim, uint32& damage) override
    {
        if (Bridge::Instance().BlocksDamage(attacker, victim))
        {
            bool changed = damage != 0;
            damage = 0;
            if (changed)
                Bridge::Instance().GuardIntervention(attacker, victim, "damage", "protected_damage");
        }
    }

    void ModifyMeleeDamage(Unit* target, Unit* attacker, uint32& damage) override
    {
        if (Bridge::Instance().BlocksDamage(attacker, target))
        {
            bool changed = damage != 0;
            damage = 0;
            if (changed)
                Bridge::Instance().GuardIntervention(attacker, target, "melee_damage", "protected_damage");
        }
    }

    void ModifySpellDamageTaken(Unit* target, Unit* attacker, int32& damage, SpellInfo const* info) override
    {
        if (Bridge::Instance().BlocksDamage(attacker, target))
        {
            bool changed = damage != 0;
            damage = 0;
            if (changed)
                Bridge::Instance().GuardIntervention(attacker, target, "spell_damage", "protected_damage",
                    info ? info->Id : 0);
        }
    }

    void ModifyPeriodicDamageAurasTick(Unit* target, Unit* attacker, uint32& damage, SpellInfo const* info) override
    {
        // This core also calls this hook for periodic healing/leech delivery.
        if (Bridge::Instance().BlocksDamage(attacker, target)
            || (info && info->IsPositive() && Bridge::Instance().BlocksBeneficial(attacker, target)))
        {
            bool changed = damage != 0;
            damage = 0;
            if (changed)
                Bridge::Instance().GuardIntervention(attacker, target, "periodic_effect", "periodic_effect_withheld",
                    info ? info->Id : 0);
        }
    }

    void ModifyHealReceived(Unit* source, Unit* target, uint32& heal, SpellInfo const* info) override
    {
        // Unit::HealBySpell passes the healing source first, then HealInfo::GetTarget().
        if (Bridge::Instance().BlocksBeneficial(source, target))
        {
            bool changed = heal != 0;
            heal = 0;
            if (changed)
                Bridge::Instance().GuardIntervention(source, target, "heal", "beneficial_intervention_withheld",
                    info ? info->Id : 0);
        }
    }
};

class ProtectionSpells : public AllSpellScript
{
public:
    ProtectionSpells() : AllSpellScript("presence_bridge_protection_spells", {
        ALLSPELLHOOK_CAN_PREPARE, ALLSPELLHOOK_ON_SPELL_CHECK_CAST, ALLSPELLHOOK_ON_SCALE_AURA_UNIT_ADD,
        ALLSPELLHOOK_ON_CAST_CANCEL, ALLSPELLHOOK_ON_CAST}) { }

    bool CanPrepare(Spell* spell, SpellCastTargets const* targets, AuraEffect const* /*trigger*/) override
    {
        Bridge::Instance().CaptureTameAttempt(spell);
        Unit* target = targets ? targets->GetUnitTarget() : nullptr;
        bool blocked = Bridge::Instance().BlocksSpell(spell, target);
        if (blocked)
            Bridge::Instance().GuardSpellIntervention(spell, target, "spell_prepare");
        return !blocked;
    }

    void OnSpellCheckCast(Spell* spell, bool /*strict*/, SpellCastResult& result) override
    {
        if (Bridge::Instance().BlocksSpell(spell, spell->m_targets.GetUnitTarget()))
        {
            result = SPELL_FAILED_BAD_TARGETS;
            Bridge::Instance().GuardSpellIntervention(spell, spell->m_targets.GetUnitTarget(), "spell_check");
        }
    }

    void OnSpellCastCancel(Spell* spell, Unit* /*caster*/, SpellInfo const* /*info*/, bool /*bySelf*/) override
    {
        Bridge::Instance().NoteTamePhase(spell, "cancelled");
    }

    void OnSpellCast(Spell* spell, Unit* /*caster*/, SpellInfo const* /*info*/, bool /*skipCheck*/) override
    {
        Bridge::Instance().NoteTamePhase(spell, "executed");
    }

    void OnScaleAuraUnitAdd(Spell* spell, Unit* target, uint32 /*effectMask*/, bool /*checkIfValid*/,
        bool /*implicit*/, uint8 /*auraScaleMask*/, TargetInfo& targetInfo) override
    {
        // Despite the hook's name, Spell::AddUnitTarget invokes it for every unit-targeted effect.
        // Remove only this protected target, including implicit AoE, taunt, stun and periodic effects.
        if (Bridge::Instance().BlocksSpell(spell, target))
        {
            bool changed = targetInfo.effectMask != 0 || targetInfo.damage != 0
                || targetInfo.damageBeforeTakenMods != 0;
            targetInfo.effectMask = 0;
            targetInfo.processed = true;
            targetInfo.damage = 0;
            targetInfo.damageBeforeTakenMods = 0;
            if (changed)
                Bridge::Instance().GuardSpellIntervention(spell, target, "spell_target_filter");
        }
    }
};
}

void AddPresenceCatchupXpScripts();

void Addmod_presence_bridgeScripts()
{
    new Presence::Commands();
    new Presence::World();
    new Presence::Packets();
    new Presence::TextEmotes();
    new Presence::QuestReceipts();
    new Presence::RecoveryLifecycle();
    new Presence::QuestLootHints();
    new Presence::QuestLootSources();
    new Presence::ProtectionUnits();
    new Presence::ProtectionSpells();
    AddPresenceCatchupXpScripts();
}

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

#include <aml-psdk/game_sa/Events.h>
#include <aml-psdk/game_sa/base/Timer.h>
#include <aml-psdk/game_sa/entity/Entity.h>
#include <aml-psdk/game_sa/entity/Ped.h>
#include <aml-psdk/game_sa/entity/PlayerPed.h>
#include <aml-psdk/game_sa/entity/Vehicle.h>
#include <aml-psdk/game_sa/entity/PedDamageResponseCalculator.h>
#include <aml-psdk/game_sa/enum/PedEnums.h>
#include <aml-psdk/game_sa/enum/CarMission.h>
#include <aml-psdk/game_sa/other/Pools.h>
#include <aml-psdk/game_sa/other/Wanted.h>
#include <aml-psdk/game_sa/utils/OpcodeCaller.h>

MYMODCFGNAME(net.owendisifredicia.extendedpolicelite, ExtendedPoliceLite, 0.1.1, Owen, ExtendedPoliceLite)

namespace {
constexpr int kMaxDefenders = 96;
constexpr uint32_t kDefenseWindowMs = 12000;
constexpr float kPoliceHelpRadius = 65.0f;
constexpr float kAttackerRadius = 100.0f;
constexpr int kMaxInterceptors = 4;

int g_attackerRef = -1;
uint32_t g_defenseUntil = 0;
uint32_t g_lastDefenseScan = 0;
int g_defenders[kMaxDefenders]{};
int g_defenderCount = 0;
bool g_savedRoadblockChance = false;
uint16_t g_originalRoadblockChance = 0;
uint32_t g_lastPursuitTune = 0;
uint32_t g_lastInterceptionScan = 0;

float DistanceSquared(const CVector& a, const CVector& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

bool IsAlive(CPed* ped) {
    return ped && ped->GetHealth() > 0.0f &&
        ped->m_ePedState != PEDSTATE_DEAD &&
        ped->m_ePedState != PEDSTATE_DIE &&
        ped->m_ePedState != PEDSTATE_DIE_BY_STEALTH;
}

bool IsPolice(CPed* ped) {
    return ped && !ped->IsPlayer() &&
        static_cast<ePedType>(ped->m_nPedType) == PED_TYPE_COP;
}

bool WasAlreadyAssigned(int ref) {
    for (int i = 0; i < g_defenderCount; ++i)
        if (g_defenders[i] == ref) return true;
    return false;
}

void RememberDefender(int ref) {
    if (g_defenderCount < kMaxDefenders)
        g_defenders[g_defenderCount++] = ref;
}

void OnPedDamage(CPedDamageResponseCalculator* calculator, CPed* victim,
                 CPedDamageResponse& response, bool /*speak*/) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("FairDefense", true, "FAIR_POLICE")) return;
    if (!calculator || !victim || !victim->IsPlayer() || !response.m_bAffectsPed) return;

    const CEntity* inflictor = calculator->m_pInflictor;
    if (!inflictor || !inflictor->IsPed()) return;

    CPed* attacker = static_cast<CPed*>(const_cast<CEntity*>(inflictor));
    if (!IsAlive(attacker) || attacker->IsPlayer()) return;

    const int ref = CPools::GetPedRef(attacker);
    if (ref < 0) return;

    // Only NPC damage against CJ starts/refreshes this protection window.
    // CJ's retaliation is ignored, so police retain the original aggressor.
    g_attackerRef = ref;
    g_defenseUntil = CTimer::GetTimeMS() +
        static_cast<uint32_t>(std::max(2000, std::min(
            cfg->GetInt("DefenseWindowMs", static_cast<int>(kDefenseWindowMs), "FAIR_POLICE"), 30000)));
    g_defenderCount = 0;
    logger->Info("Fair defense triggered: attacker ref=%d", ref);
}

void ProcessFairDefense(uint32_t now) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("FairDefense", true, "FAIR_POLICE")) return;
    if (g_attackerRef < 0 || static_cast<int32_t>(g_defenseUntil - now) <= 0) {
        g_attackerRef = -1;
        g_defenderCount = 0;
        return;
    }
    if (static_cast<uint32_t>(now - g_lastDefenseScan) < 500) return;
    g_lastDefenseScan = now;

    CPed* player = FindPlayerPed(0);
    CPed* attacker = CPools::GetPed(g_attackerRef);
    CPedPool* pool = CPools::ms_pPedPool;
    if (!IsAlive(player) || !IsAlive(attacker) || !pool ||
        !pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0) {
        g_attackerRef = -1;
        g_defenderCount = 0;
        return;
    }

    const float playerRadius = cfg->GetFloat("PoliceHelpRadius", kPoliceHelpRadius, "FAIR_POLICE");
    const float attackerRadius = cfg->GetFloat("AttackerRadius", kAttackerRadius, "FAIR_POLICE");
    const float playerRadiusSq = playerRadius * playerRadius;
    const float attackerRadiusSq = attackerRadius * attackerRadius;

    for (int i = 0; i < pool->m_nSize; ++i) {
        CPed* cop = pool->GetAt(i);
        if (!IsAlive(cop) || !IsPolice(cop) || cop->bInVehicle) continue;

        const int copRef = CPools::GetPedRef(cop);
        if (copRef < 0 || WasAlreadyAssigned(copRef)) continue;
        if (DistanceSquared(cop->GetPosition(), player->GetPosition()) > playerRadiusSq) continue;
        if (DistanceSquared(cop->GetPosition(), attacker->GetPosition()) > attackerRadiusSq) continue;

        Command<TASK_KILL_CHAR_ON_FOOT>(copRef, g_attackerRef);
        RememberDefender(copRef);
        logger->Info("Police assists player: cop=%d attacker=%d", copRef, g_attackerRef);
    }
}

bool IsBlockingMission(eCarMission mission) {
    return mission == MISSION_BLOCKPLAYER_FARAWAY ||
           mission == MISSION_BLOCKPLAYER_CLOSE ||
           mission == MISSION_BLOCKPLAYER_HANDBRAKESTOP ||
           mission == MISSION_RAMPLAYER_FARAWAY ||
           mission == MISSION_RAMPLAYER_CLOSE;
}

void ProcessTacticalInterception(uint32_t now, CPedPool* pool, CPed* player) {
    if (!cfg->GetBool("TacticalInterception", true, "PURSUIT") ||
        !player || !player->bInVehicle || !pool) return;

    const uint32_t cooldown = static_cast<uint32_t>(std::max(
        1500, std::min(cfg->GetInt("InterceptionCooldownMs", 4500, "PURSUIT"), 15000)));
    if (static_cast<uint32_t>(now - g_lastInterceptionScan) < cooldown) return;
    g_lastInterceptionScan = now;

    const float radius = std::max(80.0f, std::min(
        cfg->GetFloat("InterceptionRadius", 350.0f, "PURSUIT"), 700.0f));
    const float radiusSq = radius * radius;
    const int desired = std::max(1, std::min(
        cfg->GetInt("InterceptionCars", 2, "PURSUIT"), kMaxInterceptors));

    CPed* selected[kMaxInterceptors]{};
    float selectedDist[kMaxInterceptors]{};
    for (int i = 0; i < desired; ++i) selectedDist[i] = radiusSq;

    int alreadyIntercepting = 0;
    for (int i = 0; i < pool->m_nSize; ++i) {
        CPed* cop = pool->GetAt(i);
        if (!IsAlive(cop) || !IsPolice(cop) || !cop->bInVehicle ||
            !cop->m_pVehicle || cop->m_pVehicle->m_pDriver != cop) continue;

        CVehicle* vehicle = cop->m_pVehicle;
        if (!vehicle->bIsLawEnforcer) continue;
        const float dist = DistanceSquared(vehicle->GetPosition(), player->m_pVehicle->GetPosition());
        if (dist > radiusSq) continue;

        if (IsBlockingMission(vehicle->m_autoPilot.m_nCarMission)) {
            vehicle->m_autoPilot.m_nCarDrivingStyle = DRIVINGSTYLE_PLOUGH_THROUGH;
            vehicle->bMadDriver = true;
            ++alreadyIntercepting;
            continue;
        }

        for (int slot = 0; slot < desired; ++slot) {
            if (dist < selectedDist[slot]) {
                for (int move = desired - 1; move > slot; --move) {
                    selected[move] = selected[move - 1];
                    selectedDist[move] = selectedDist[move - 1];
                }
                selected[slot] = cop;
                selectedDist[slot] = dist;
                break;
            }
        }
    }

    const int remainingSlots = std::max(0, desired - std::min(desired, alreadyIntercepting));
    for (int i = 0; i < remainingSlots; ++i) {
        CPed* cop = selected[i];
        if (!cop || !cop->m_pVehicle) continue;
        CVehicle* vehicle = cop->m_pVehicle;

        // Native GTA pursuit mission: the car AI navigates toward CJ and
        // transitions into BLOCKPLAYER_CLOSE when it reaches its intercept
        // distance. This is the game's own tactical blocking behavior.
        vehicle->m_autoPilot.m_nCarDrivingStyle = DRIVINGSTYLE_PLOUGH_THROUGH;
        vehicle->m_autoPilot.m_nCarMission = MISSION_BLOCKPLAYER_FARAWAY;
        vehicle->bMadDriver = true;
        logger->Info("Police interceptor assigned: cop=%d distance=%.1f", CPools::GetPedRef(cop),
                     std::sqrt(selectedDist[i]));
    }
}

void ProcessPursuitTuning(uint32_t now) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("AggressivePursuit", true, "PURSUIT")) {
        CWanted* wanted = FindPlayerWanted(0);
        if (wanted && g_savedRoadblockChance) {
            wanted->m_nChanceOnRoadBlock = g_originalRoadblockChance;
            g_savedRoadblockChance = false;
        }
        return;
    }
    if (static_cast<uint32_t>(now - g_lastPursuitTune) < 500) return;
    g_lastPursuitTune = now;

    CWanted* wanted = FindPlayerWanted(0);
    if (!wanted) return;

    const bool inPursuit = wanted->GetWantedLevel() != WANTED_CLEAN;
    if (inPursuit) {
        if (!g_savedRoadblockChance) {
            g_originalRoadblockChance = wanted->m_nChanceOnRoadBlock;
            g_savedRoadblockChance = true;
        }
        wanted->m_nChanceOnRoadBlock = static_cast<uint16_t>(std::max(0, std::min(
            cfg->GetInt("RoadblockChance", 70, "PURSUIT"), 100)));

        CPedPool* pool = CPools::ms_pPedPool;
        if (!pool || !pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0) return;

        CPed* player = FindPlayerPed(0);
        if (!IsAlive(player) || !player->bInVehicle || !player->m_pVehicle) return;

        const float radius = cfg->GetFloat("PursuitRadius", 275.0f, "PURSUIT");
        const float radiusSq = radius * radius;
        for (int i = 0; i < pool->m_nSize; ++i) {
            CPed* cop = pool->GetAt(i);
            if (!IsAlive(cop) || !IsPolice(cop) || !cop->bInVehicle ||
                !cop->m_pVehicle || cop->m_pVehicle->m_pDriver != cop) continue;
            if (DistanceSquared(cop->GetPosition(), player->GetPosition()) > radiusSq) continue;
            cop->m_pVehicle->bMadDriver = true;
        }

        ProcessTacticalInterception(now, pool, player);
    } else if (g_savedRoadblockChance) {
        wanted->m_nChanceOnRoadBlock = g_originalRoadblockChance;
        g_savedRoadblockChance = false;
    }
}
} // namespace

ON_MOD_LOAD() {
    logger->SetTag("ExtendedPoliceLite");
    cfg->Init();
    logger->Info("ExtendedPoliceLite 0.1.1 loaded");

    Events::pedDamageResponseEvent += OnPedDamage;
    Events::gameProcessEvent += []() {
        if (!cfg->GetBool("Enabled", true, "GENERAL")) return;
        const uint32_t now = CTimer::GetTimeMS();
        ProcessFairDefense(now);
        ProcessPursuitTuning(now);
    };
}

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

MYMODCFGNAME(net.owendisifredicia.extendedpolicelite, ExtendedPoliceLite, 0.3.5, Owen, ExtendedPoliceLite)

namespace {
constexpr int kMaxDefenders = 96;
constexpr uint32_t kDefenseWindowMs = 12000;
constexpr uint32_t kCombatTaskRefreshMs = 2500;
constexpr uint32_t kAimThreatWindowMs = 3500;
constexpr float kPoliceHelpRadius = 65.0f;
constexpr float kAttackerRadius = 100.0f;
constexpr int kMaxInterceptors = 10;
constexpr int kSelfDefenseSlots = 8;

struct SelfDefenseRecord { int aggressorRef = -1; uint32_t expiresAt = 0; };
SelfDefenseRecord g_selfDefenseRecords[kSelfDefenseSlots]{};
bool g_pendingSelfDefenseWanted = false;
uint32_t g_pendingSelfDefenseWantedAt = 0;

int g_attackerRef = -1;
int g_victimRef = -1;
uint32_t g_defenseUntil = 0;
uint32_t g_lastDefenseScan = 0;
int g_defenders[kMaxDefenders]{};
uint32_t g_defenderRefreshAt[kMaxDefenders]{};
int g_defenderCount = 0;
uint32_t g_lastAimThreatScan = 0;
bool g_savedWantedSettings = false;
uint16_t g_originalRoadblockChance = 0;
uint8_t g_originalMaxCops = 0;
uint8_t g_originalMaxCopVehicles = 0;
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

int FindDefenderSlot(int ref) {
    for (int i = 0; i < g_defenderCount; ++i)
        if (g_defenders[i] == ref) return i;
    return -1;
}

void RememberDefender(int ref, uint32_t now) {
    if (g_defenderCount >= kMaxDefenders) return;
    g_defenders[g_defenderCount] = ref;
    g_defenderRefreshAt[g_defenderCount] = now;
    ++g_defenderCount;
}

void AssignCombatTask(CPed* cop, int copRef, uint32_t now) {
    if (!IsAlive(cop) || !IsPolice(cop) || cop->bInVehicle) return;
    cop->bFleeWhenStanding = false;
    cop->bDontFight = false;
    cop->bStopAndShoot = true;

    // Police already carry their service pistol in vanilla GTA. Select that
    // existing weapon before issuing the combat task; do not grant ammo or
    // add a weapon. If a ped genuinely has no pistol, leave its inventory
    // untouched rather than manufacturing one.
    if (cop->DoWeHaveWeaponAvailable(WEAPONTYPE_PISTOL))
        cop->SetCurrentWeapon(WEAPONTYPE_PISTOL);

    Command<TASK_KILL_CHAR_ON_FOOT>(copRef, g_attackerRef);
    const int slot = FindDefenderSlot(copRef);
    if (slot < 0) RememberDefender(copRef, now);
    else g_defenderRefreshAt[slot] = now;
}

void PollPlayerWeaponThreat(uint32_t now) {
    if (static_cast<uint32_t>(now - g_lastAimThreatScan) < 150) return;
    g_lastAimThreatScan = now;

    CPed* player = FindPlayerPed(0);
    if (!IsAlive(player) || !player->bIsAimingGun || !player->m_pTargetedObject ||
        !player->m_pTargetedObject->IsPed()) return;

    CPed* target = static_cast<CPed*>(player->m_pTargetedObject);
    if (!IsAlive(target) || !IsPolice(target)) return;

    const int playerRef = CPools::GetPedRef(player);
    const int targetRef = CPools::GetPedRef(target);
    if (playerRef < 0 || targetRef < 0) return;

    CPed* currentAttacker = g_attackerRef >= 0 ? CPools::GetPed(g_attackerRef) : nullptr;
    const bool active = IsAlive(currentAttacker) &&
        static_cast<int32_t>(g_defenseUntil - now) > 0;
    if (active && g_attackerRef != playerRef) return;

    if (!active) {
        g_attackerRef = playerRef;
        g_victimRef = targetRef;
        g_defenderCount = 0;
        logger->Info("Police threat response: player aiming at cop=%d", targetRef);
    }
    g_defenseUntil = now + kAimThreatWindowMs;
}

void OnWeaponFire(CWeapon* /*weapon*/, CEntity* owner, CVector* /*start*/,
                  CVector* /*barrel*/, CEntity* target, CVector* /*targetPos*/,
                  CVector* /*driveByPos*/) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("FairDefense", true, "FAIR_POLICE")) return;
    if (!owner || !owner->IsPed() || !target || !target->IsPed()) return;

    CPed* shooter = static_cast<CPed*>(owner);
    CPed* victim = static_cast<CPed*>(target);
    if (!IsAlive(shooter) || IsPolice(shooter) ||
        !IsAlive(victim) || victim == shooter) return;

    const int shooterRef = CPools::GetPedRef(shooter);
    const int victimRef = CPools::GetPedRef(victim);
    if (shooterRef < 0 || victimRef < 0) return;

    const uint32_t now = CTimer::GetTimeMS();
    CPed* currentShooter = g_attackerRef >= 0 ? CPools::GetPed(g_attackerRef) : nullptr;
    const bool incidentActive = IsAlive(currentShooter) &&
        static_cast<int32_t>(g_defenseUntil - now) > 0;

    // Keep the first shooter locked for this incident. A later offender
    // cannot replace the target while the first offender is still active.
    if (incidentActive && shooterRef != g_attackerRef) return;
    if (!incidentActive) {
        g_attackerRef = shooterRef;
        g_victimRef = victimRef;
        g_defenderCount = 0;
        logger->Info("Crime response triggered by first shooter: shooter=%d victim=%d",
                     shooterRef, victimRef);
    }

    const int windowMs = std::max(5000, std::min(
        cfg->GetInt("DefenseWindowMs", 30000, "FAIR_POLICE"), 60000));
    g_defenseUntil = now + static_cast<uint32_t>(windowMs);
    return;
}

void ProcessFairDefense(uint32_t now) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("FairDefense", true, "FAIR_POLICE")) return;

    if (g_attackerRef < 0 || static_cast<int32_t>(g_defenseUntil - now) <= 0) {
        g_attackerRef = -1;
        g_victimRef = -1;
        g_defenderCount = 0;
        return;
    }
    if (static_cast<uint32_t>(now - g_lastDefenseScan) < 500) return;
    g_lastDefenseScan = now;

    CPed* attacker = CPools::GetPed(g_attackerRef);
    CPed* victim = g_victimRef >= 0 ? CPools::GetPed(g_victimRef) : nullptr;
    CPedPool* pool = CPools::ms_pPedPool;
    if (!IsAlive(attacker) || !pool || !pool->m_pObjects ||
        !pool->m_byteMap || pool->m_nSize <= 0) {
        g_attackerRef = -1;
        g_victimRef = -1;
        g_defenderCount = 0;
        return;
    }

    // Reassert combat for officers already recruited into this incident.
    // GTA can replace a scripted task with ambient wandering; refresh only
    // periodically so we do not restart the combat task every frame.
    for (int i = 0; i < g_defenderCount; ) {
        CPed* cop = CPools::GetPed(g_defenders[i]);
        if (!IsAlive(cop) || !IsPolice(cop) || cop->bInVehicle) {
            for (int j = i + 1; j < g_defenderCount; ++j) {
                g_defenders[j - 1] = g_defenders[j];
                g_defenderRefreshAt[j - 1] = g_defenderRefreshAt[j];
            }
            --g_defenderCount;
            continue;
        }
        if (static_cast<uint32_t>(now - g_defenderRefreshAt[i]) >= kCombatTaskRefreshMs)
            AssignCombatTask(cop, g_defenders[i], now);
        ++i;
    }

    const float victimRadius = cfg->GetFloat("PoliceHelpRadius", kPoliceHelpRadius, "FAIR_POLICE");
    const float shooterRadius = cfg->GetFloat("AttackerRadius", kAttackerRadius, "FAIR_POLICE");
    const float victimRadiusSq = victimRadius * victimRadius;
    const float shooterRadiusSq = shooterRadius * shooterRadius;

    for (int i = 0; i < pool->m_nSize; ++i) {
        CPed* cop = pool->GetAt(i);
        if (!IsAlive(cop) || !IsPolice(cop) || cop->bInVehicle) continue;

        const int copRef = CPools::GetPedRef(cop);
        if (copRef < 0) continue;

        const bool nearVictim = IsAlive(victim) &&
            DistanceSquared(cop->GetPosition(), victim->GetPosition()) <= victimRadiusSq;
        const bool nearShooter =
            DistanceSquared(cop->GetPosition(), attacker->GetPosition()) <= shooterRadiusSq;
        if (!nearVictim && !nearShooter) continue;

        // Preserve the officer's native weapon inventory. Never grant or
        // switch weapons; only establish the combat task and no-flee flags.
        attacker->bWantedByPolice = true;
        if (FindDefenderSlot(copRef) < 0) {
            AssignCombatTask(cop, copRef, now);
            logger->Info("Police combat assigned: cop=%d locked offender=%d",
                         copRef, g_attackerRef);
        }
    }
}

void RecordAggressor(CPed* aggressor, uint32_t now) {
    if (!IsAlive(aggressor) || aggressor->IsPlayer()) return;
    const int ref = CPools::GetPedRef(aggressor);
    if (ref < 0) return;
    int slot = -1;
    for (int i = 0; i < kSelfDefenseSlots; ++i) {
        if (g_selfDefenseRecords[i].aggressorRef == ref) { slot = i; break; }
        if (slot < 0 && (g_selfDefenseRecords[i].aggressorRef < 0 ||
            static_cast<int32_t>(g_selfDefenseRecords[i].expiresAt - now) <= 0)) slot = i;
    }
    if (slot < 0) slot = 0;
    g_selfDefenseRecords[slot].aggressorRef = ref;
    const uint32_t windowMs = static_cast<uint32_t>(std::max(1000, std::min(
        cfg->GetInt("SelfDefenseWindowMs", 10000, "SELF_DEFENSE"), 20000)));
    g_selfDefenseRecords[slot].expiresAt = now + windowMs;
}

void OnPedDamageResponse(CPedDamageResponseCalculator* calculator, CPed* ped,
                         CPedDamageResponse& /*response*/, bool /*speak*/) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("SelfDefenseWantedProtection", true, "SELF_DEFENSE") ||
        !calculator || !ped) return;
    CPed* player = FindPlayerPed(0);
    if (!IsAlive(player)) return;
    // Only damage actually received from an NPC opens the self-defense window.
    if (ped == player && calculator->m_pInflictor && calculator->m_pInflictor->IsPed()) {
        CPed* aggressor = static_cast<CPed*>(const_cast<CEntity*>(calculator->m_pInflictor));
        if (aggressor != player && IsAlive(aggressor))
            RecordAggressor(aggressor, CTimer::GetTimeMS());
    }
}

bool IsSelfDefenseCrime(eCrimeType crimeType) {
    return crimeType == CRIME_HIT_PED || crimeType == CRIME_HIT_COP ||
           crimeType == CRIME_SHOOT_PED || crimeType == CRIME_SHOOT_COP ||
           crimeType == CRIME_STAB_PED || crimeType == CRIME_STAB_COP;
}

bool IsRecentAggressorCrime(uptr crimeId, uint32_t now) {
    if (!crimeId) return false;
    for (int i = 0; i < kSelfDefenseSlots; ++i) {
        SelfDefenseRecord& record = g_selfDefenseRecords[i];
        if (record.aggressorRef < 0) continue;
        if (static_cast<int32_t>(record.expiresAt - now) <= 0) {
            record.aggressorRef = -1;
            continue;
        }
        CPed* aggressor = CPools::GetPed(record.aggressorRef);
        if (!IsAlive(aggressor)) { record.aggressorRef = -1; continue; }
        // EventList passes the CPools ped reference as the crime ID key,
        // not the raw CPed address. Compare the same pool reference that
        // was recorded when the NPC damaged the player.
        if (static_cast<uptr>(CPools::GetPedRef(aggressor)) == crimeId) return true;
    }
    return false;
}

DECL_HOOK(bool, AddCrimeToQ, CWanted* wanted, eCrimeType crimeType,
          uptr crimeId, CVector const& position, bool alreadyReported,
          bool policeDontReallyCare) {
    if (cfg->GetBool("Enabled", true, "GENERAL") &&
        cfg->GetBool("SelfDefenseWantedProtection", true, "SELF_DEFENSE") &&
        IsSelfDefenseCrime(crimeType) &&
        IsRecentAggressorCrime(crimeId, CTimer::GetTimeMS())) {
        // Some assault events immediately call CPlayerPed::SetWantedLevelNoDrop
        // after RegisterCrime_Immediately. The queue hook alone cannot stop
        // that direct wanted-level assignment, so arm a one-shot, short-lived
        // suppression for the matching follow-up call.
        g_pendingSelfDefenseWanted = true;
        g_pendingSelfDefenseWantedAt = CTimer::GetTimeMS();
        logger->Info("Self-defense crime suppressed: type=%d crimeId=%u",
                     static_cast<int>(crimeType), static_cast<unsigned>(crimeId));
        return true;
    }
    return AddCrimeToQ(wanted, crimeType, crimeId, position,
                       alreadyReported, policeDontReallyCare);
}

DECL_HOOK(void, PlayerSetWantedLevelNoDrop, CPlayerPed* player, int newLevel) {
    const uint32_t now = CTimer::GetTimeMS();
    if (g_pendingSelfDefenseWanted && player == FindPlayerPed(0) &&
        static_cast<uint32_t>(now - g_pendingSelfDefenseWantedAt) <= 250) {
        g_pendingSelfDefenseWanted = false;
        logger->Info("Self-defense wanted level suppressed: requested=%d", newLevel);
        return;
    }
    if (g_pendingSelfDefenseWanted &&
        static_cast<uint32_t>(now - g_pendingSelfDefenseWantedAt) > 250)
        g_pendingSelfDefenseWanted = false;
    PlayerSetWantedLevelNoDrop(player, newLevel);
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
        1500, std::min(cfg->GetInt("InterceptionCooldownMs", 3000, "PURSUIT"), 15000)));
    if (static_cast<uint32_t>(now - g_lastInterceptionScan) < cooldown) return;
    g_lastInterceptionScan = now;

    const float radius = std::max(80.0f, std::min(
        cfg->GetFloat("InterceptionRadius", 550.0f, "PURSUIT"), 700.0f));
    const float radiusSq = radius * radius;
    const int desired = std::max(1, std::min(
        cfg->GetInt("InterceptionVehicles", 6, "PURSUIT"), kMaxInterceptors));
    const int blockerCount = std::max(1, std::min(
        cfg->GetInt("BlockerVehicles", 2, "PURSUIT"), desired));
    const bool closePursuitEnabled = cfg->GetBool("ClosePursuit", true, "PURSUIT");
    const int closePursuitVehicles = closePursuitEnabled ? std::max(0, std::min(
        cfg->GetInt("ClosePursuitVehicles", 1, "PURSUIT"), desired)) : 0;
    const int cruiseSpeed = std::max(40, std::min(
        cfg->GetInt("PoliceCruiseSpeed", 105, "PURSUIT"), 180));
    const float speedMultiplier = std::max(1.0f, std::min(
        cfg->GetFloat("PoliceSpeedMultiplier", 1.55f, "PURSUIT"), 2.0f));
    const int speedScale = std::max(1000, std::min(
        cfg->GetInt("PoliceSpeedScale", 1400, "PURSUIT"), 2000));

    CPed* selected[kMaxInterceptors]{};
    float selectedDist[kMaxInterceptors]{};
    for (int i = 0; i < desired; ++i) selectedDist[i] = radiusSq;

    int alreadyIntercepting = 0;
    int closePursuitAssigned = 0;
    CPed* nearestUnassignedCloseCar = nullptr;
    float nearestUnassignedCloseCarDist = radiusSq;
    for (int i = 0; i < pool->m_nSize; ++i) {
        CPed* cop = pool->GetAt(i);
        if (!IsAlive(cop) || !IsPolice(cop) || !cop->bInVehicle ||
            !cop->m_pVehicle || cop->m_pVehicle->m_pDriver != cop) continue;

        CVehicle* vehicle = cop->m_pVehicle;
        if ((!vehicle->bIsLawEnforcer && !vehicle->bCreatedAsPoliceVehicle) ||
            (!vehicle->IsAutomobile() && !vehicle->IsBike())) continue;
        const float dist = DistanceSquared(vehicle->GetPosition(), player->m_pVehicle->GetPosition());
        if (dist > radiusSq) continue;

        const bool alreadyOnInterception =
            IsBlockingMission(vehicle->m_autoPilot.m_nCarMission);
        if (vehicle->IsAutomobile() && !alreadyOnInterception &&
            dist < nearestUnassignedCloseCarDist) {
            nearestUnassignedCloseCar = cop;
            nearestUnassignedCloseCarDist = dist;
        }

        if (alreadyOnInterception) {
            // Promote existing police automobiles to the dedicated close-
            // pursuit role up to the user-configured count.
            if (vehicle->IsAutomobile() &&
                closePursuitAssigned < closePursuitVehicles) {
                // Do not reset RAMPLAYER_CLOSE on every scan. GTA switches
                // FARAWAY to CLOSE itself when the police car reaches CJ.
                const eCarMission mission = vehicle->m_autoPilot.m_nCarMission;
                if (mission != MISSION_RAMPLAYER_FARAWAY &&
                    mission != MISSION_RAMPLAYER_CLOSE) {
                    vehicle->m_autoPilot.m_nCarMission = MISSION_RAMPLAYER_FARAWAY;
                }
                ++closePursuitAssigned;
            }
            vehicle->m_autoPilot.m_nCarDrivingStyle = DRIVINGSTYLE_PLOUGH_THROUGH;
            vehicle->m_autoPilot.m_nCruiseSpeed = static_cast<unsigned char>(cruiseSpeed);
            vehicle->m_autoPilot.m_nSpeedScaleFactor = speedScale;
            vehicle->m_autoPilot.m_fSpeedMult = speedMultiplier;
            vehicle->m_autoPilot.m_pTargetCar = player->m_pVehicle;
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

        // Native GTA pursuit missions handle the approach and close-range phase.
        // RAMPLAYER_FARAWAY transitions to RAMPLAYER_CLOSE at GTA's native
        // switch distance; BLOCKPLAYER_FARAWAY similarly becomes BLOCKPLAYER_CLOSE.
        vehicle->m_autoPilot.m_nCarDrivingStyle = DRIVINGSTYLE_PLOUGH_THROUGH;
        vehicle->m_autoPilot.m_nCruiseSpeed = static_cast<unsigned char>(cruiseSpeed);
        vehicle->m_autoPilot.m_nSpeedScaleFactor = speedScale;
        vehicle->m_autoPilot.m_fSpeedMult = speedMultiplier;
        vehicle->m_autoPilot.m_pTargetCar = player->m_pVehicle;
        // If an existing pursuit unit did not already claim the close-chase
        // role, reserve the nearest newly selected police automobile for it.
        const bool closeChaser = vehicle->IsAutomobile() &&
            closePursuitAssigned < closePursuitVehicles;
        if (closeChaser) ++closePursuitAssigned;
        vehicle->m_autoPilot.m_nCarMission =
            (closeChaser || vehicle->IsBike() || i >= blockerCount)
                ? MISSION_RAMPLAYER_FARAWAY : MISSION_BLOCKPLAYER_FARAWAY;
        vehicle->bMadDriver = true;
        logger->Info("Police interceptor assigned: cop=%d distance=%.1f", CPools::GetPedRef(cop),
                     std::sqrt(selectedDist[i]));
    }

    // A full interception quota made up of motorcycles must not prevent a
    // police car from taking the dedicated close-pursuit role. This extra
    // assignment is limited to the configured close-pursuit car count.
    if (closePursuitAssigned < closePursuitVehicles && nearestUnassignedCloseCar &&
        nearestUnassignedCloseCar->m_pVehicle) {
        CVehicle* vehicle = nearestUnassignedCloseCar->m_pVehicle;
        vehicle->m_autoPilot.m_nCarDrivingStyle = DRIVINGSTYLE_PLOUGH_THROUGH;
        vehicle->m_autoPilot.m_nCruiseSpeed = static_cast<unsigned char>(cruiseSpeed);
        vehicle->m_autoPilot.m_nSpeedScaleFactor = speedScale;
        vehicle->m_autoPilot.m_fSpeedMult = speedMultiplier;
        vehicle->m_autoPilot.m_pTargetCar = player->m_pVehicle;
        vehicle->m_autoPilot.m_nCarMission = MISSION_RAMPLAYER_FARAWAY;
        vehicle->bMadDriver = true;
        ++closePursuitAssigned;
        logger->Info("Dedicated close pursuit car assigned: cop=%d distance=%.1f",
                     CPools::GetPedRef(nearestUnassignedCloseCar),
                     std::sqrt(nearestUnassignedCloseCarDist));
    }
}

void RestoreWantedSettings(CWanted* wanted) {
    if (!wanted || !g_savedWantedSettings) return;
    wanted->m_nChanceOnRoadBlock = g_originalRoadblockChance;
    wanted->m_nMaxCopsInPursuit = g_originalMaxCops;
    wanted->m_nMaxCopCarsInPursuit = g_originalMaxCopVehicles;
    g_savedWantedSettings = false;
}

void ProcessPursuitTuning(uint32_t now) {
    if (!cfg->GetBool("Enabled", true, "GENERAL") ||
        !cfg->GetBool("AggressivePursuit", true, "PURSUIT")) {
        CWanted* wanted = FindPlayerWanted(0);
        RestoreWantedSettings(wanted);
        return;
    }
    if (static_cast<uint32_t>(now - g_lastPursuitTune) < 500) return;
    g_lastPursuitTune = now;

    CWanted* wanted = FindPlayerWanted(0);
    if (!wanted) return;

    const bool inPursuit = wanted->GetWantedLevel() != WANTED_CLEAN;
    if (inPursuit) {
        if (!g_savedWantedSettings) {
            g_originalRoadblockChance = wanted->m_nChanceOnRoadBlock;
            g_originalMaxCops = wanted->m_nMaxCopsInPursuit;
            g_originalMaxCopVehicles = wanted->m_nMaxCopCarsInPursuit;
            g_savedWantedSettings = true;
        }
        wanted->m_nChanceOnRoadBlock = static_cast<uint16_t>(std::max(0, std::min(
            cfg->GetInt("RoadblockChance", 85, "PURSUIT"), 100)));
        wanted->m_nMaxCopsInPursuit = static_cast<uint8_t>(std::max(1, std::min(
            cfg->GetInt("MaxCopsInPursuit", 10, "PURSUIT"), 10)));
        wanted->m_nMaxCopCarsInPursuit = static_cast<uint8_t>(std::max(1, std::min(
            cfg->GetInt("MaxCopVehiclesInPursuit", 8, "PURSUIT"), 10)));

        CPedPool* pool = CPools::ms_pPedPool;
        if (!pool || !pool->m_pObjects || !pool->m_byteMap || pool->m_nSize <= 0) return;

        CPed* player = FindPlayerPed(0);
        if (!IsAlive(player) || !player->bInVehicle || !player->m_pVehicle) return;

        const float radius = cfg->GetFloat("PursuitRadius", 500.0f, "PURSUIT");
        const float radiusSq = radius * radius;
        for (int i = 0; i < pool->m_nSize; ++i) {
            CPed* cop = pool->GetAt(i);
            if (!IsAlive(cop) || !IsPolice(cop) || !cop->bInVehicle ||
                !cop->m_pVehicle || cop->m_pVehicle->m_pDriver != cop) continue;
            if (DistanceSquared(cop->GetPosition(), player->GetPosition()) > radiusSq) continue;
            CVehicle* policeVehicle = cop->m_pVehicle;
            policeVehicle->bMadDriver = true;
            policeVehicle->m_autoPilot.m_nCruiseSpeed = static_cast<unsigned char>(
                std::max(40, std::min(cfg->GetInt("PoliceCruiseSpeed", 105, "PURSUIT"), 180)));
            policeVehicle->m_autoPilot.m_nSpeedScaleFactor = std::max(1000, std::min(
                cfg->GetInt("PoliceSpeedScale", 1400, "PURSUIT"), 2000));
            policeVehicle->m_autoPilot.m_fSpeedMult = std::max(1.0f, std::min(
                cfg->GetFloat("PoliceSpeedMultiplier", 1.55f, "PURSUIT"), 2.0f));
            policeVehicle->m_autoPilot.m_pTargetCar = player->m_pVehicle;
        }

        ProcessTacticalInterception(now, pool, player);
    } else {
        RestoreWantedSettings(wanted);
    }
}
} // namespace

ON_MOD_LOAD() {
    logger->SetTag("ExtendedPoliceLite");
    cfg->Init();
    logger->Info("ExtendedPoliceLite 0.3.5 loaded");

    Events::weaponFireEvent += OnWeaponFire;
    Events::pedDamageResponseEvent += OnPedDamageResponse;
    HOOKSYM(AddCrimeToQ, GetMainLibrary(), "_ZN7CWanted11AddCrimeToQE10eCrimeTypeyRK7CVectorbb");
    HOOKSYM(PlayerSetWantedLevelNoDrop, GetMainLibrary(), "_ZN10CPlayerPed20SetWantedLevelNoDropEi");
    Events::gameProcessEvent += []() {
        if (!cfg->GetBool("Enabled", true, "GENERAL")) return;
        const uint32_t now = CTimer::GetTimeMS();
        PollPlayerWeaponThreat(now);
        ProcessFairDefense(now);
        ProcessPursuitTuning(now);
    };
}

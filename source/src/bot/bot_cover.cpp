// ============================================================================
// bot_cover.cpp - Cover System V2: exposure evaluation and spot selection.
//
// Works against the cover database built by CBotRoster::BuildCoverDatabase
// (see bot_roster.cpp). The 12-sector bitmasks there drive both the "am I
// exposed right now" check and the scored search for a better spot.
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "tier0/dbg.h"
#include "interface.h"
#include "eiface.h"
#include "edict.h"
#include "dlls/iplayerinfo.h"
#include "engine/iserverplugin.h"
#include "convar.h"
#include "in_buttons.h"
#include "bot.h"
#include "nav.h"
#include "objective.h"
#include "profile.h"
#include "dm_compat.h"
#include "bot_internal.h"
#include "tactical_geometry_math.h"

// ---- externs this TU needs (same pattern as bot.cpp / objective.cpp) -------
extern IVEngineServer       *engine;
extern IPlayerInfoManager   *playerinfomanager;
extern CGlobalVars          *gpGlobals;
extern CfgVar                insbot_cover_search_radius;
extern CfgVar                insbot_cover_max_reach;
extern CfgVar                insbot_cover_tier_weight;
extern CfgVar                insbot_cover_dist_weight;
extern CfgVar                insbot_cover_advance_penalty;
extern CfgVar                insbot_cover_min_score;
extern CfgVar                insbot_cover_formation_bonus;
extern CfgVar                insbot_cover_height_bonus;
extern CfgVar                insbot_cover_max_up_z;
extern CfgVar                insbot_intel_time;
extern CfgVar                insbot_debug;

bool CInsBot::IsPositionExposed(const Vector &myPos, const Vector &threatPos) const
{
    INSPROF_SCOPE(INSPROF_COVER_EXPOSED);
    if (!g_Bots.m_coverPoints || g_Bots.CoverCount() <= 0) return true;

    const float searchR = 75.0f;
    const float searchRSq = searchR * searchR;
    const bool  ducked = (m_lastButtons & IN_DUCK) != 0;

    // Fast path: m_coverPoints is sorted by spatial grid cell, so each cell
    // slice [start, end) is contiguous in memory with zero indirection.
    if (g_Bots.m_coverGridStart && g_Bots.m_coverGridW > 0 && g_Bots.m_coverGridH > 0)
    {
        int cx0 = g_Bots.CoverGridCellX(myPos.x - searchR);
        int cx1 = g_Bots.CoverGridCellX(myPos.x + searchR);
        int cy0 = g_Bots.CoverGridCellY(myPos.y - searchR);
        int cy1 = g_Bots.CoverGridCellY(myPos.y + searchR);
        const CoverPoint *pts = g_Bots.m_coverPoints;
        for (int cy = cy0; cy <= cy1; cy++)
        {
            int rowBase = cy * g_Bots.m_coverGridW;
            for (int cx = cx0; cx <= cx1; cx++)
            {
                int c = rowBase + cx;
                for (int k = g_Bots.m_coverGridStart[c], end = g_Bots.m_coverGridStart[c + 1];
                     k < end; k++)
                {
                    const CoverPoint &cp = pts[k];
                    float dz = cp.pos.z - myPos.z;
                    if (dz > COVER_MAX_Z_DIFF || dz < -COVER_MAX_Z_DIFF) continue;
                    float dx = cp.pos.x - myPos.x;
                    float dy = cp.pos.y - myPos.y;
                    if (dx * dx + dy * dy > searchRSq) continue;
                    if (CoverPointBlocks(cp, threatPos, ducked)) return false;
                }
            }
        }
        return true;
    }

    // Fallback when grid index is absent.
    const CoverPoint *pts = g_Bots.m_coverPoints;
    const int n = g_Bots.CoverCount();
    for (int ci = 0; ci < n; ci++)
    {
        const CoverPoint &cp = pts[ci];
        float dz = cp.pos.z - myPos.z;
        if (dz > COVER_MAX_Z_DIFF || dz < -COVER_MAX_Z_DIFF) continue;
        float dx = cp.pos.x - myPos.x;
        float dy = cp.pos.y - myPos.y;
        if (dx * dx + dy * dy > searchRSq) continue;
        if (CoverPointBlocks(cp, threatPos, ducked)) return false;
    }
    return true; // no protective cover point within 75u on this floor
}

float CInsBot::EvaluateCover(const CoverPoint &cp, const Vector &threatPos, bool preferShootOver) const
{
    int sec = CoverSectorFor(cp.pos, threatPos);
    bool standBlocks  = CoverMaskHas(cp.blockMask, sec);
    bool crouchBlocks = CoverMaskHas(cp.crouchMask, sec);
    return tactical_geo::CoverProtectionScore(standBlocks, crouchBlocks, preferShootOver);
}

bool CInsBot::ChooseCoverSpot(const Vector &primaryThreat, Vector &outSpot, int &outTier, bool *outIsLow, float maxDistOverride, bool aggressiveMode, bool hurtMode)
{
    INSPROF_SCOPE(INSPROF_COVER_CHOOSE);
    if (!g_Bots.m_coverPoints || g_Bots.CoverCount() <= 0) return false;

    Vector pos = m_info ? m_info->GetAbsOrigin() : Vector(0,0,0);
    float now = Now();
    int myTeam = m_info ? m_info->GetTeamIndex() : 0;

    // ---- gather threats (bounded to 5 total) ----
    Vector threats[5];
    int threatCount = 0;
    if (primaryThreat.x != 0.0f || primaryThreat.y != 0.0f)
        threats[threatCount++] = primaryThreat;

    float searchR = insbot_cover_search_radius.GetFloat();
    if (searchR < 100.0f) searchR = 100.0f;
    if (myTeam >= 1 && myTeam <= 2)
    {
        float intelTime = insbot_intel_time.GetFloat();
        float maxIntelSq = (searchR * 2.5f) * (searchR * 2.5f);
        for (int i = 1; i <= gpGlobals->maxClients && threatCount < 5; i++)
        {
            if (!g_Intel[myTeam].enemy[i].valid) continue;
            if (!IntelEnemyIsLive(myTeam, i)) continue;
            Vector ip = g_Intel[myTeam].enemy[i].pos;
            if (now - g_Intel[myTeam].enemy[i].time > intelTime) continue;
            bool isPrimary = (ip.x == primaryThreat.x && ip.y == primaryThreat.y);
            if (isPrimary) continue;
            float dSq = (ip - pos).LengthSqr();
            if (dSq > maxIntelSq) continue;
            bool dup = false;
            for (int t = 0; t < threatCount; t++)
                if (threats[t].x == ip.x && threats[t].y == ip.y) { dup = true; break; }
            if (!dup) threats[threatCount++] = ip;
        }
    }

    // ---- score candidates within search radius ----
    float maxReach = insbot_cover_max_reach.GetFloat();
    float effR = (searchR < maxReach) ? searchR : maxReach;
    if (maxDistOverride > 0.0f && maxDistOverride < effR) effR = maxDistOverride;
    if (effR <= 0.0f) return false;
    float effRSq = effR * effR;
    float tierW = insbot_cover_tier_weight.GetFloat();
    float distW = insbot_cover_dist_weight.GetFloat();
    float advP = insbot_cover_advance_penalty.GetFloat();
    float minScore = insbot_cover_min_score.GetFloat();
    float formBonus = insbot_cover_formation_bonus.GetFloat();
    float heightBonusMax = insbot_cover_height_bonus.GetFloat();
    if (heightBonusMax < 0.0f) heightBonusMax = 0.0f;
    float maxUpZ = insbot_cover_max_up_z.GetFloat();
    if (maxUpZ < COVER_MAX_Z_DIFF) maxUpZ = COVER_MAX_Z_DIFF;
    if (maxUpZ > 240.0f) maxUpZ = 240.0f;

    // Hoist squad leader position outside the candidate loop.
    bool hasLeaderPos = false;
    Vector leaderPos(0, 0, 0);
    float distLeaderToMeSq = 0.0f;
    if (IsSquadFollower() && m_squadLeaderIndex >= 1 && m_squadLeaderIndex <= gpGlobals->maxClients)
    {
        if (g_FramePlayerTick == gpGlobals->tickcount && g_FramePlayers[m_squadLeaderIndex].connected)
        {
            leaderPos = g_FramePlayers[m_squadLeaderIndex].origin;
            float lx = pos.x - leaderPos.x, ly = pos.y - leaderPos.y;
            distLeaderToMeSq = lx * lx + ly * ly;
            hasLeaderPos = true;
        }
        else
        {
            edict_t *le = engine->PEntityOfEntIndex(m_squadLeaderIndex);
            IPlayerInfo *lpi2 = (le && !le->IsFree()) ? playerinfomanager->GetPlayerInfo(le) : 0;
            if (lpi2)
            {
                leaderPos = lpi2->GetAbsOrigin();
                float lx = pos.x - leaderPos.x, ly = pos.y - leaderPos.y;
                distLeaderToMeSq = lx * lx + ly * ly;
                hasLeaderPos = true;
            }
        }
    }

    const int myRosterIdx = (int)(this - g_Bots.m_bots);
    const int myOwnedIdx = m_ownedCoverIdx;

    // Collect active cover spots held by other alive bots AND live positions of
    // nearby teammates (including human players and non-cover bots) once per
    // query so bots spread apart instead of picking an already-occupied spot.
    Vector occPos[128];
    int occCount = 0;
    const float maxOccRSq = (effR + 64.0f) * (effR + 64.0f);
    for (int s = 0; s < 64; ++s)
    {
        if (s == myRosterIdx) continue;
        const CInsBot &ob = g_Bots.m_bots[s];
        if (!ob.m_inUse || ob.m_ownedCoverIdx < 0 || !ob.m_info || ob.m_info->IsDead()) continue;
        const CoverPoint *ocp = g_Bots.CoverAt(ob.m_ownedCoverIdx);
        if (!ocp) continue;
        float odz = ocp->pos.z - pos.z;
        if (odz > maxUpZ + 64.0f || odz < -(COVER_MAX_Z_DIFF + 64.0f)) continue;
        float odx = ocp->pos.x - pos.x, ody = ocp->pos.y - pos.y;
        if (odx * odx + ody * ody <= maxOccRSq)
            occPos[occCount++] = ocp->pos;
    }
    const int coverOccCount = occCount;
    if (myTeam >= 1 && myTeam <= 2 && !DMCompat_IsFFA())
    {
        auto addLiveTeammate = [&](const Vector &tp)
        {
            if (occCount >= 128) return;
            float odz = tp.z - pos.z;
            if (odz > maxUpZ + 64.0f || odz < -(COVER_MAX_Z_DIFF + 64.0f)) return;
            float odx = tp.x - pos.x, ody = tp.y - pos.y;
            if (odx * odx + ody * ody > maxOccRSq) return;
            // Avoid double-penalizing a bot already standing on its owned cover spot.
            for (int k = 0; k < coverOccCount; ++k)
            {
                float ddz = tp.z - occPos[k].z;
                if (ddz > 64.0f || ddz < -64.0f) continue;
                float ddx = tp.x - occPos[k].x, ddy = tp.y - occPos[k].y;
                if (ddx * ddx + ddy * ddy <= 24.0f * 24.0f) return;
            }
            occPos[occCount++] = tp;
        };

        if (g_FramePlayerTick == gpGlobals->tickcount && g_FramePlayerMax > 0)
        {
            for (int i = 1; i <= g_FramePlayerMax && i < 66; ++i)
            {
                const FramePlayerSnap &fp = g_FramePlayers[i];
                if (!fp.valid || !fp.alive || fp.edict == m_edict) continue;
                if (fp.team != myTeam) continue;
                addLiveTeammate(fp.origin);
            }
        }
        else if (engine && playerinfomanager && gpGlobals)
        {
            int maxC = gpGlobals->maxClients;
            if (maxC > 65) maxC = 65;
            for (int i = 1; i <= maxC; ++i)
            {
                edict_t *pe = engine->PEntityOfEntIndex(i);
                if (!pe || pe == m_edict || pe->IsFree()) continue;
                IPlayerInfo *ppi = playerinfomanager->GetPlayerInfo(pe);
                if (!ppi || !ppi->IsConnected() || !ppi->IsPlayer()
                    || ppi->IsObserver() || ppi->IsDead())
                    continue;
                if (ppi->GetTeamIndex() != myTeam) continue;
                addLiveTeammate(ppi->GetAbsOrigin());
            }
        }
    }

    // O(1) nav component check rejects disconnected islands/rooftops immediately.
    int myArea = -1;
    int myComp = -1;
    if (g_NavMesh.IsLoaded())
    {
        myArea = CurrentArea(pos);
        if (myArea >= 0) myComp = g_NavMesh.ComponentForArea(myArea);
    }
    // Only allow upward floor/berm climbs when we can verify same nav component.
    const float effMaxUpZ = (myComp >= 0) ? maxUpZ : COVER_MAX_Z_DIFF;

    const bool hasPrimary = (primaryThreat.x != 0.0f || primaryThreat.y != 0.0f || primaryThreat.z != 0.0f);
    const float effMaxDownZ = hasPrimary
        ? tactical_geo::CoverEffectiveDownZ(pos.z, primaryThreat.z, aggressiveMode, hurtMode, COVER_MAX_Z_DIFF)
        : COVER_MAX_Z_DIFF;
    const float myT = hasPrimary ? xyd(pos, primaryThreat) : 0.0f;
    const float advThresh = myT - 48.0f;
    const float advThreshSq = (hasPrimary && advThresh > 0.0f) ? (advThresh * advThresh) : -1.0f;
    const float kHysteresisBonus = 25.0f;
    const float kCrowdRejectSq = 32.0f * 32.0f;
    const float kCrowdPenaltySq = 48.0f * 48.0f;
    const float kCrowdPenalty = 50.0f;
    const float maxElevBonus = (hasPrimary && heightBonusMax > 0.0f)
                             ? (heightBonusMax * (aggressiveMode ? 1.15f : 0.75f))
                             : 0.0f;
    const float maxGeoBonus = (hasPrimary && aggressiveMode)
                            ? (tactical_geo::kCoverLowSillBonus + tactical_geo::kCoverLateralFlankBonus)
                            : 0.0f;
    const float maxExtraBonus = ((tierW > 0.0f) ? (tierW * 3.0f) : 0.0f)
                              + ((hasLeaderPos && formBonus > 0.0f) ? formBonus : 0.0f)
                              + kHysteresisBonus + maxElevBonus + maxGeoBonus;

    float bestScore = minScore;
    int bestIdx = -1;
    float bestDist = 0.0f;
    const CoverPoint *pts = g_Bots.m_coverPoints;

    auto scoreCandidate = [&](int ci)
    {
        const CoverPoint &cp = pts[ci];
        const Vector &candPos = cp.pos;

        // Asymmetric vertical gate: tight downward drops (72u), upward climbs
        // up to effMaxUpZ (default 160u) when on the same nav component so bots
        // can take nearby stairs/ramps/berms for high ground.
        float dz = candPos.z - pos.z;
        if (!tactical_geo::CoverZDeltaAllowed(dz, effMaxDownZ, effMaxUpZ)) return;

        float dx = candPos.x - pos.x;
        float dy = candPos.y - pos.y;
        float dSq = dx * dx + dy * dy + dz * dz;
        if (dSq > effRSq) return;

        if (myComp >= 0)
        {
            if (cp.areaIdx >= 0)
            {
                int cComp = g_NavMesh.ComponentForArea(cp.areaIdx);
                if (cComp >= 0 && cComp != myComp) return;
            }
            else if (dz > COVER_MAX_Z_DIFF)
            {
                return;
            }
        }

        if (CoverAvoidActive(m_avoidCoverIdx, m_avoidCoverUntil, COVER_AVOID_SLOTS, ci, now))
            return;

        int ownerSlot = g_Bots.CoverOwnerSlot(ci);
        if (ownerSlot >= 0 && ownerSlot != myRosterIdx)
        {
            CInsBot *owner = (ownerSlot < 64) ? &g_Bots.m_bots[ownerSlot] : 0;
            bool aliveAndUsed = owner && owner->m_inUse && owner->m_info && !owner->m_info->IsDead();
            if (aliveAndUsed) return;
        }

        float worst;
        if (threatCount == 0)
        {
            worst = 0.0f;
        }
        else
        {
            worst = 1e30f;
            for (int ti = 0; ti < threatCount; ++ti)
            {
                bool preferShootOver = aggressiveMode && (ti == 0);
                float sc = EvaluateCover(cp, threats[ti], preferShootOver);
                if (sc < worst)
                {
                    worst = sc;
                    if (worst + maxExtraBonus <= bestScore) return;
                }
            }
        }

        if (advThreshSq > 0.0f)
        {
            float tx = candPos.x - primaryThreat.x;
            float ty = candPos.y - primaryThreat.y;
            if (tx * tx + ty * ty < advThreshSq) worst -= advP;
        }
        worst += tierW * (float)cp.tier;
        if (cp.isLowOnly && !aggressiveMode) worst -= 15.0f;
        if (ci == myOwnedIdx) worst += kHysteresisBonus;
        if (hasLeaderPos)
        {
            float lx = candPos.x - leaderPos.x;
            float ly = candPos.y - leaderPos.y;
            if (lx * lx + ly * ly < distLeaderToMeSq)
                worst += formBonus;
        }
        if (hasPrimary)
        {
            worst += tactical_geo::CoverElevationBonus(
                pos.z, candPos.z, primaryThreat.z, heightBonusMax, aggressiveMode);
            if (aggressiveMode)
            {
                int primarySec = CoverSectorFor(candPos, primaryThreat);
                worst += tactical_geo::CoverFiringGeometryBonus(
                    true, cp.isLowOnly != 0, cp.blockMask, cp.crouchMask,
                    primarySec, COVER_SECTORS,
                    pos.x, pos.y, candPos.x, candPos.y,
                    primaryThreat.x, primaryThreat.y);
            }
        }

        // Upper-bound prune BEFORE sqrtf and de-crowding loop.
        if (worst <= bestScore) return;

        float dMeCand = sqrtf(dSq);
        float climbExtra = (dz > 24.0f) ? (dz * 0.45f) : 0.0f;
        worst -= distW * (dMeCand + climbExtra);
        if (worst <= bestScore) return;

        // De-crowd: avoid stacking on adjacent sample points next to another bot.
        if (occCount > 0)
        {
            for (int oi = 0; oi < occCount; ++oi)
            {
                float oz = candPos.z - occPos[oi].z;
                if (oz > 64.0f || oz < -64.0f) continue;
                float ox = candPos.x - occPos[oi].x;
                float oy = candPos.y - occPos[oi].y;
                float odSq = ox * ox + oy * oy;
                if (odSq < kCrowdRejectSq) return;
                if (odSq < kCrowdPenaltySq)
                {
                    worst -= kCrowdPenalty;
                    if (worst <= bestScore) return;
                }
            }
        }

        if (worst > bestScore) { bestScore = worst; bestIdx = ci; bestDist = dMeCand; }
    };

    if (g_Bots.m_coverGridStart && g_Bots.m_coverGridW > 0 && g_Bots.m_coverGridH > 0)
    {
        int x0 = g_Bots.CoverGridCellX(pos.x - effR);
        int x1 = g_Bots.CoverGridCellX(pos.x + effR);
        int y0 = g_Bots.CoverGridCellY(pos.y - effR);
        int y1 = g_Bots.CoverGridCellY(pos.y + effR);
        for (int gy = y0; gy <= y1; gy++)
        {
            int rowBase = gy * g_Bots.m_coverGridW;
            for (int gx = x0; gx <= x1; gx++)
            {
                int cell = rowBase + gx;
                for (int ci = g_Bots.m_coverGridStart[cell], end = g_Bots.m_coverGridStart[cell + 1];
                     ci < end; ++ci)
                    scoreCandidate(ci);
            }
        }
    }
    else
    {
        const int n = g_Bots.CoverCount();
        for (int ci = 0; ci < n; ++ci)
            scoreCandidate(ci);
    }

    if (bestIdx < 0) return false;

    const CoverPoint *bp = g_Bots.CoverAt(bestIdx);
    if (!bp) return false;

    // On elevated geometry (roof/balcony), reject a cover spot on an adjacent
    // roof whose nav path requires dropping off the current roof and climbing
    // back up.
    if (hasPrimary && !hurtMode
        && tactical_geo::HasHighGroundOverThreat(pos.z, primaryThreat.z)
        && myArea >= 0 && bp->areaIdx >= 0 && bp->areaIdx != myArea
        && g_NavMesh.IsLoaded())
    {
        int cPath[64];
        bool trunc = false;
        int cLen = g_NavMesh.BuildPath(myArea, bp->areaIdx, cPath, 64, 0, &trunc);
        if (cLen <= 0 || trunc) return false;
        float pathZ[64];
        for (int k = 0; k < cLen; k++)
        {
            const NavAreaData *pa = g_NavMesh.Area(cPath[k]);
            pathZ[k] = pa ? pa->center.z : pos.z;
        }
        if (tactical_geo::PathDropsOffHighGround(pos.z, pathZ, cLen, 48.0f))
            return false;
    }

    if (!g_Bots.m_coverOwnerSlot || !g_Bots.m_coverOwnedSince) return false;

    outSpot = bp->pos;
    outTier = bp->tier;
    bool chosenIsLow = (bp->isLowOnly != 0);
    if (!chosenIsLow && hasPrimary)
    {
        int primarySec = CoverSectorFor(bp->pos, primaryThreat);
        if (!CoverMaskHas(bp->blockMask, primarySec)
            && CoverMaskHas(bp->crouchMask, primarySec))
        {
            chosenIsLow = true;
        }
    }
    if (outIsLow) *outIsLow = chosenIsLow;

    if (bestIdx != m_ownedCoverIdx)
    {
        g_Bots.ReleaseCoverOwnership(myRosterIdx);   // release any previously held spot
        g_Bots.m_coverOwnerSlot[bestIdx] = (short)myRosterIdx;
        g_Bots.m_coverOwnedSince[bestIdx] = now;
        m_ownedCoverIdx = bestIdx;
    }

    if (insbot_debug.GetBool()) BotDbg("[insbots] %s COVER chose idx=%d tier=%d low=%u score=%.1f dist=%.0f dz=%.0f elev=%.0f agg=%d\n",
        m_name, bestIdx, outTier, bp->isLowOnly, bestScore, bestDist,
        bp->pos.z - pos.z, hasPrimary ? (bp->pos.z - primaryThreat.z) : 0.0f,
        aggressiveMode ? 1 : 0);
    return true;
}

void CInsBot::AbandonCoverSpot(float now, bool blacklist, float cooldown)
{
    if (blacklist && m_ownedCoverIdx >= 0 && cooldown > 0.0f)
    {
        CoverAvoidAdd(m_avoidCoverIdx, m_avoidCoverUntil, COVER_AVOID_SLOTS,
                      m_ownedCoverIdx, now + cooldown, now);
    }
    if (m_ownedCoverIdx >= 0)
        g_Bots.ReleaseCoverOwnership((int)(this - g_Bots.m_bots));
    m_haveCover = false;
    m_haveSquadCoverSpot = false;
    m_chosenCoverTier = 0;
    m_chosenCoverIsLow = false;
    m_coverPeekUntil = 0.0f;
    m_coverNextPeek = 0.0f;
    m_coverShelterUntil = 0.0f;
    m_coverShelterDefensive = false;
    m_coverUntil = 0.0f;
    m_nextSquadCoverPick = 0.0f;
}

void CInsBot::OnArrivedAtCover(const Vector &pos)
{
    // Clear any leftover en-route unstuck wiggle so arrival is not immediately
    // overridden by a forced jump/strafe away from cover.
    m_unstuckUntil = 0.0f;

    // If a stale generic (non-doorway, non-ladder) body-recovery session was
    // armed before the bot switched into cover, cancel it once we are safely
    // standing clear of other hulls so a delayed teleport does not yank us out.
    if ((m_bodyNoCollideActive || m_bodyNoCollideEscalating)
        && !m_bodyNoCollideDoorway && !m_bodyNoCollideLadder
        && !SpawnHullOverlapsPlayer(pos))
    {
        ResetBodyNoCollideRecovery();
        m_stuckSince = 0.0f;
        m_stuckStage = 0;
        m_haveRescueLink = false;
    }
}

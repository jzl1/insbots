// ============================================================================
// bot_cover.cpp - Cover System V2: exposure evaluation and spot selection.
//
// Works against the cover database built by CBotRoster::BuildCoverDatabase
// (see bot_roster.cpp). The 8-sector masks there drive both the "am I exposed
// right now" check and the scored search for a better spot.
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
#include "bot_internal.h"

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
extern CfgVar                insbot_intel_time;
extern CfgVar                insbot_debug;

bool CInsBot::IsPositionExposed(const Vector &myPos, const Vector &threatPos) const
{
    if (!g_Bots.m_coverPoints || g_Bots.CoverCount() <= 0) return true;

    const float searchR = 75.0f;
    const bool  ducked = (m_lastButtons & IN_DUCK) != 0;

    // Fast path: only the grid cells the probe disc overlaps. The cell range is
    // derived from the disc itself, so this visits exactly the candidate set the
    // linear scan would - just without touching the rest of the database.
    if (g_Bots.m_coverGridCells)
    {
        int cx0 = g_Bots.CoverGridCellX(myPos.x - searchR);
        int cx1 = g_Bots.CoverGridCellX(myPos.x + searchR);
        int cy0 = g_Bots.CoverGridCellY(myPos.y - searchR);
        int cy1 = g_Bots.CoverGridCellY(myPos.y + searchR);
        for (int cy = cy0; cy <= cy1; cy++)
            for (int cx = cx0; cx <= cx1; cx++)
            {
                int c = cy * g_Bots.m_coverGridW + cx;
                for (int k = g_Bots.m_coverGridStart[c];
                     k < g_Bots.m_coverGridStart[c + 1]; k++)
                {
                    const CoverPoint *cp = g_Bots.CoverAt(g_Bots.m_coverGridCells[k]);
                    if (!cp) continue;
                    if (xyd(cp->pos, myPos) > searchR) continue;
                    if (CoverPointBlocks(*cp, threatPos, ducked)) return false;
                }
            }
        return true;
    }

    // Fallback: the index is absent (empty database, or a build that failed to
    // allocate). Behaviour is identical, only slower.
    for (int ci = 0; ci < g_Bots.CoverCount(); ci++)
    {
        const CoverPoint *cp = g_Bots.CoverAt(ci);
        if (!cp) continue;
        if (xyd(cp->pos, myPos) > searchR) continue;

        // If a nearby point blocks this bearing while standing, or if it is low
        // cover and the bot is already ducked, the bot is not exposed in the open.
        if (CoverPointBlocks(*cp, threatPos, ducked))
            return false;
    }
    return true; // no protective cover point within 75u
}

float CInsBot::EvaluateCover(const CoverPoint &cp, const Vector &threatPos) const
{
    int sec = CoverSectorFor(cp.pos, threatPos);

    float s = 0.0f;
    if (cp.blockMask[sec]) s += 100.0f;         // full standing protection
    else if (cp.crouchMask[sec]) s += 55.0f;    // protects if we duck behind it
    else                     s -= 60.0f;        // exposed from this bearing
    return s;
}

bool CInsBot::ChooseCoverSpot(const Vector &primaryThreat, Vector &outSpot, int &outTier, bool *outIsLow)
{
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
    if (effR <= 0.0f) return false;
    float effRSq = effR * effR;
    float tierW = insbot_cover_tier_weight.GetFloat();
    float distW = insbot_cover_dist_weight.GetFloat();
    float advP = insbot_cover_advance_penalty.GetFloat();
    float minScore = insbot_cover_min_score.GetFloat();
    float formBonus = insbot_cover_formation_bonus.GetFloat();

    // Hoist squad leader position outside the candidate loop.
    bool hasLeaderPos = false;
    Vector leaderPos(0, 0, 0);
    float distLeaderToMe = 0.0f;
    if (IsSquadFollower() && m_squadLeaderIndex >= 1 && m_squadLeaderIndex <= gpGlobals->maxClients)
    {
        if (g_FramePlayerTick == gpGlobals->tickcount && g_FramePlayers[m_squadLeaderIndex].connected)
        {
            leaderPos = g_FramePlayers[m_squadLeaderIndex].origin;
            distLeaderToMe = xyd(pos, leaderPos);
            hasLeaderPos = true;
        }
        else
        {
            edict_t *le = engine->PEntityOfEntIndex(m_squadLeaderIndex);
            IPlayerInfo *lpi2 = (le && !le->IsFree()) ? playerinfomanager->GetPlayerInfo(le) : 0;
            if (lpi2)
            {
                leaderPos = lpi2->GetAbsOrigin();
                distLeaderToMe = xyd(pos, leaderPos);
                hasLeaderPos = true;
            }
        }
    }

    bool hasPrimary = (primaryThreat.x != 0.0f || primaryThreat.y != 0.0f || primaryThreat.z != 0.0f);
    float myT = xyd(pos, primaryThreat);
    float bestScore = minScore;
    int bestIdx = -1;
    float bestDist = 0.0f;
    int myRosterIdx = (int)(this - g_Bots.m_bots);

    auto scoreCandidate = [&](int ci)
    {
        const CoverPoint *cp = g_Bots.CoverAt(ci);
        if (!cp) return;

        Vector candPos = cp->pos;
        float dSq = (candPos - pos).LengthSqr();
        if (dSq > effRSq) return;

        int ownerSlot = g_Bots.CoverOwnerSlot(ci);
        if (ownerSlot >= 0 && ownerSlot != myRosterIdx)
        {
            CInsBot *owner = (ownerSlot < 64) ? &g_Bots.m_bots[ownerSlot] : 0;
            bool aliveAndUsed = owner && owner->m_inUse && owner->m_info && !owner->m_info->IsDead();
            if (aliveAndUsed) return;
        }

        float worst = 1e30f;
        for (int ti = 0; ti < threatCount; ++ti)
        {
            float sc = EvaluateCover(*cp, threats[ti]);
            if (sc < worst) worst = sc;
        }
        if (threatCount == 0) worst = 0.0f;

        if (hasPrimary)
        {
            float dT = xyd(candPos, primaryThreat);
            if (dT < myT - 48.0f) worst -= advP;
        }
        float dMeCand = sqrtf(dSq);
        worst -= distW * dMeCand;
        worst += tierW * cp->tier;
        if (cp->isLowOnly) worst -= 15.0f;
        if (hasLeaderPos)
        {
            if (xyd(candPos, leaderPos) < distLeaderToMe)
                worst += formBonus;
        }

        if (worst > bestScore) { bestScore = worst; bestIdx = ci; bestDist = dMeCand; }
    };

    if (g_Bots.m_coverGridCells && g_Bots.m_coverGridStart
        && g_Bots.m_coverGridW > 0 && g_Bots.m_coverGridH > 0)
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
                for (int k = g_Bots.m_coverGridStart[cell]; k < g_Bots.m_coverGridStart[cell + 1]; k++)
                    scoreCandidate(g_Bots.m_coverGridCells[k]);
            }
        }
    }
    else
    {
        for (int ci = 0; ci < g_Bots.CoverCount(); ++ci)
            scoreCandidate(ci);
    }

    if (bestIdx < 0) return false;

    const CoverPoint *bp = g_Bots.CoverAt(bestIdx);
    if (!bp) return false;

    if (!g_Bots.m_coverOwnerSlot || !g_Bots.m_coverOwnedSince) return false;

    outSpot = bp->pos;
    outTier = bp->tier;
    if (outIsLow) *outIsLow = (bp->isLowOnly != 0);

    g_Bots.ReleaseCoverOwnership(myRosterIdx);   // release any previously held spot
    g_Bots.m_coverOwnerSlot[bestIdx] = (short)myRosterIdx;
    g_Bots.m_coverOwnedSince[bestIdx] = now;
    m_ownedCoverIdx = bestIdx;

    if (insbot_debug.GetBool()) BotDbg("[insbots] %s COVER chose idx=%d tier=%d low=%u score=%.1f dist=%.0f\n",
        m_name, bestIdx, outTier, bp->isLowOnly, bestScore, bestDist);
    return true;
}

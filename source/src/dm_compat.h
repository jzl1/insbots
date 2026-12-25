// ============================================================================
// dm_compat.h - Deathmatch (TDM / FFA) compatibility layer for insbots.
//
// Pure policy helpers & the combat-hotspot ring buffer live inline here so
// they compile cleanly into standalone host-native unit tests without the
// HL2SDK. Runtime engine glue (dynamic INSDM_State001 sync & nav-mesh roam
// selection) lives in dm_compat.cpp.
// ============================================================================
#pragma once

#include <math.h>
#include <string.h>
#include "ins_dm_api.h"

// ---- Pure host-testable DM/FFA policy helpers ------------------------------

inline bool DM_StrEqNoCase(const char *a, const char *b)
{
    if (!a || !b) return false;
    while (*a && *b)
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return false;
        a++; b++;
    }
    return *a == 0 && *b == 0;
}

inline int DM_ClampMode(int mode)
{
    if (mode == INSDM_STATE_MODE_TDM || mode == INSDM_STATE_MODE_FFA)
        return mode;
    return INSDM_STATE_MODE_OFF;
}

// Resolve effective mode from `insbot_dm_mode` CfgVar string + ins_dm bridge.
// Accepted values: "auto", "0"/"off", "1"/"tdm", "2"/"ffa".
inline int DM_ResolveMode(const char *cfgVal, int bridgeMode)
{
    if (!cfgVal || !cfgVal[0] || DM_StrEqNoCase(cfgVal, "auto"))
        return DM_ClampMode(bridgeMode);
    if (DM_StrEqNoCase(cfgVal, "0") || DM_StrEqNoCase(cfgVal, "off"))
        return INSDM_STATE_MODE_OFF;
    if (DM_StrEqNoCase(cfgVal, "1") || DM_StrEqNoCase(cfgVal, "tdm"))
        return INSDM_STATE_MODE_TDM;
    if (DM_StrEqNoCase(cfgVal, "2") || DM_StrEqNoCase(cfgVal, "ffa"))
        return INSDM_STATE_MODE_FFA;
    return DM_ClampMode(bridgeMode);
}

inline bool DM_IsActive(int mode)
{
    return mode == INSDM_STATE_MODE_TDM || mode == INSDM_STATE_MODE_FFA;
}

inline bool DM_IsFFA(int mode)
{
    return mode == INSDM_STATE_MODE_FFA;
}

inline bool DM_IsHostile(int mode, int selfEntIdx, int selfTeam,
                         int otherEntIdx, int otherTeam)
{
    if (otherEntIdx <= 0 || otherEntIdx == selfEntIdx) return false;
    if (selfTeam <= 0 || selfTeam >= 3) return false;
    if (otherTeam <= 0 || otherTeam >= 3) return false;
    if (mode == INSDM_STATE_MODE_FFA)
        return true;
    return otherTeam != selfTeam;
}

inline bool DM_IsFriendly(int mode, int selfEntIdx, int selfTeam,
                          int otherEntIdx, int otherTeam)
{
    if (mode == INSDM_STATE_MODE_FFA) return false;
    if (otherEntIdx <= 0 || otherEntIdx == selfEntIdx) return false;
    if (selfTeam <= 0 || selfTeam >= 3) return false;
    return otherTeam == selfTeam;
}

inline bool DM_SquadsAllowed(int mode, bool dmSquadsCfg)
{
    if (mode == INSDM_STATE_MODE_FFA) return false;
    if (mode == INSDM_STATE_MODE_TDM) return dmSquadsCfg;
    return true;
}

inline bool DM_TeamIntelAllowed(int mode)
{
    return mode != INSDM_STATE_MODE_FFA;
}

inline bool DM_ObjectivesAllowed(int mode, bool objectivesCfg)
{
    return !DM_IsActive(mode) && objectivesCfg;
}

inline bool DM_ShouldHoldForIntermission(int mode, int phase)
{
    return DM_IsActive(mode) && phase == INSDM_STATE_PHASE_ENDED;
}

inline bool DM_ExplosivesAllowed(int mode, bool bridgeConnected, bool bridgeAllowExplosives)
{
    if (DM_IsActive(mode) && bridgeConnected)
        return bridgeAllowExplosives;
    return true;
}

inline bool DM_ShouldSyncKillRefill(int mode, bool bridgeConnected, bool bridgeRefillOnKill)
{
    if (!DM_IsActive(mode)) return false;
    return !bridgeConnected || bridgeRefillOnKill;
}

// Huge squared-distance penalty applied to spawn-protected enemies during
// target scoring so any unprotected visible enemy always outranks them, while
// a lone protected enemy can still be tracked (with fire held until clear).
inline float DM_ApplySpawnProtectionScorePenalty(float scoreDistSq, bool isProtected)
{
    if (!isProtected) return scoreDistSq;
    return scoreDistSq + 400000000.0f; // +(20000u)^2
}

// ---- Decaying Combat-Hotspot Ring Buffer (pure, zero-allocation) -----------
#define DM_HOTSPOT_MAX 24

struct DMHotspot
{
    float x, y, z;
    float time;
    bool  valid;
};

struct DMHotspotRing
{
    DMHotspot items[DM_HOTSPOT_MAX];
    int       writeCursor;

    void Reset()
    {
        memset(items, 0, sizeof(items));
        writeCursor = 0;
    }

    // Record a kill/gunfire position. Coalesces into an existing nearby
    // active hotspot (<= 220u) so one busy room does not overwrite the ring.
    void Record(float x, float y, float z, float now, float coalesceDist = 220.0f)
    {
        float coalSq = coalesceDist * coalesceDist;
        for (int i = 0; i < DM_HOTSPOT_MAX; i++)
        {
            if (!items[i].valid) continue;
            float dx = items[i].x - x;
            float dy = items[i].y - y;
            float dz = items[i].z - z;
            if (dx * dx + dy * dy <= coalSq && fabsf(dz) <= 160.0f)
            {
                items[i].x = items[i].x * 0.5f + x * 0.5f;
                items[i].y = items[i].y * 0.5f + y * 0.5f;
                items[i].z = items[i].z * 0.5f + z * 0.5f;
                items[i].time = now;
                return;
            }
        }

        // Prefer an unused slot; otherwise evict the oldest timestamp.
        int slot = -1;
        float oldestTime = 3.4e38f;
        for (int i = 0; i < DM_HOTSPOT_MAX; i++)
        {
            if (!items[i].valid)
            {
                slot = i;
                break;
            }
            if (items[i].time < oldestTime)
            {
                oldestTime = items[i].time;
                slot = i;
            }
        }
        if (slot < 0)
            slot = writeCursor % DM_HOTSPOT_MAX;

        items[slot].x = x;
        items[slot].y = y;
        items[slot].z = z;
        items[slot].time = now;
        items[slot].valid = true;
        writeCursor = (slot + 1) % DM_HOTSPOT_MAX;
    }

    int CountLive(float now, float ttlSec) const
    {
        int n = 0;
        for (int i = 0; i < DM_HOTSPOT_MAX; i++)
        {
            if (items[i].valid && (now - items[i].time) <= ttlSec && now >= items[i].time - 0.1f)
                n++;
        }
        return n;
    }

    // Choose a combat hotspot for a roaming bot, adding a deterministic
    // per-bot flank offset so teammates/competitors fan out around fights.
    bool PickTarget(float now, float ttlSec,
                    float botX, float botY, float botZ,
                    int botOrdinal, unsigned int randVal,
                    float &outX, float &outY, float &outZ) const
    {
        (void)botZ;
        int best = -1;
        float bestScore = -1.0e30f;

        for (int i = 0; i < DM_HOTSPOT_MAX; i++)
        {
            if (!items[i].valid) continue;
            float age = now - items[i].time;
            if (age < -0.1f || age > ttlSec) continue;
            if (age < 0.0f) age = 0.0f;

            float dx = items[i].x - botX;
            float dy = items[i].y - botY;
            float dist = sqrtf(dx * dx + dy * dy);
            // Skip hotspots right on top of the bot (already in that room)
            if (dist < 250.0f) continue;

            // Freshness (0..100)
            float freshness = (ttlSec > 0.01f) ? (1.0f - age / ttlSec) * 100.0f : 50.0f;

            // Distance preference: ideal band 500..2000u
            float distScore = 0.0f;
            if (dist < 500.0f)
                distScore = -((500.0f - dist) * 0.08f);
            else if (dist <= 2000.0f)
                distScore = 40.0f - fabsf(dist - 1100.0f) * 0.02f;
            else
                distScore = 20.0f - (dist - 2000.0f) * 0.025f;

            // Per-bot deterministic + random jitter so bots split across multiple fights
            unsigned int h = ((unsigned int)(botOrdinal * 73 + i * 199) ^ randVal) * 2654435761u;
            float jitter = (float)((h >> 16) % 45);

            float score = freshness + distScore + jitter;
            if (score > bestScore)
            {
                bestScore = score;
                best = i;
            }
        }

        if (best < 0) return false;

        // Apply a 140..280u flank offset around the hotspot center so bots
        // approach from varied angles rather than stacking on one exact point.
        unsigned int fh = ((unsigned int)(botOrdinal * 31 + best * 17) ^ (randVal >> 3)) * 2654435761u;
        float angle = (float)((fh >> 16) % 360) * (3.14159265f / 180.0f);
        float radius = 140.0f + (float)((fh >> 8) % 140);

        outX = items[best].x + cosf(angle) * radius;
        outY = items[best].y + sinf(angle) * radius;
        outZ = items[best].z;
        return true;
    }
};

// ---- Runtime engine interface (implemented in dm_compat.cpp) ---------------
#ifndef TESTING_NATIVE
#include "vector.h"

void DMCompat_FrameSync(int maxClients);
void DMCompat_OnLevelInit();
void DMCompat_OnLevelShutdown();

int  DMCompat_GetMode();
int  DMCompat_GetPhase();
bool DMCompat_IsBridgeConnected();
bool DMCompat_IsActive();
bool DMCompat_IsFFA();
bool DMCompat_IsHostile(int selfEntIdx, int selfTeam, int otherEntIdx, int otherTeam);
bool DMCompat_IsFriendly(int selfEntIdx, int selfTeam, int otherEntIdx, int otherTeam);
bool DMCompat_SquadsAllowed();
bool DMCompat_TeamIntelAllowed();
bool DMCompat_ObjectivesAllowed(bool objectivesCfg);
bool DMCompat_ShouldHoldForIntermission();
bool DMCompat_ExplosivesAllowed();
bool DMCompat_ShouldSyncKillRefill();
bool DMCompat_IsSpawnProtected(int entIndex);

void DMCompat_RecordHotspot(const Vector &pos, float now);
int  DMCompat_PickRoamArea(const Vector &pos, int startArea, int ordinal, float now);
#endif

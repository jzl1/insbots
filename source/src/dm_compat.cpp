// ============================================================================
// dm_compat.cpp - Runtime ins_dm bridge (INSDM_State001), mode transition
//                 bookkeeping, and DM combat-hotspot .nav roam selection.
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifdef _LINUX
#include <dlfcn.h>
#include <link.h>
#else
extern "C" {
    __declspec(dllimport) void * __stdcall GetModuleHandleA(const char *lpModuleName);
    __declspec(dllimport) void * __stdcall GetProcAddress(void *hModule, const char *lpProcName);
}
#endif

#include "tier0/dbg.h"
#include "interface.h"
#include "eiface.h"
#include "edict.h"
#include "bot.h"
#include "nav.h"
#include "cfgvar.h"
#include "dm_compat.h"

extern CfgVar       insbot_dm_mode;
extern CfgVar       insbot_dm_squads;
extern CfgVar       insbot_debug;
extern CGlobalVars *gpGlobals;
extern bool         g_RoundFrozen;

struct DMCompatRuntime
{
    bool          bridgeConnected;
    int           mode;
    int           lastLoggedMode;
    int           phase;
    bool          allowExplosives;
    bool          refillOnKill;
    unsigned char spawnProtected[66];
    DMHotspotRing hotspots;
};

static DMCompatRuntime s_dm = {
    false,
    INSDM_STATE_MODE_OFF,
    -1,
    INSDM_STATE_PHASE_IDLE,
    true,
    false,
    { 0 },
    {}
};

typedef void *(*InsDMCreateInterfaceFn)(const char *pName, int *pReturnCode);

#ifdef _LINUX
struct InsDMLinuxFindCtx
{
    char path[512];
    bool found;
};

static bool EndsWithNoCase(const char *str, const char *suffix)
{
    if (!str || !suffix) return false;
    size_t sl = strlen(str);
    size_t sufl = strlen(suffix);
    if (sl < sufl) return false;
    return strcasecmp(str + (sl - sufl), suffix) == 0;
}

static int FindInsDMPhdrCallback(struct dl_phdr_info *info, size_t /*size*/, void *data)
{
    InsDMLinuxFindCtx *ctx = (InsDMLinuxFindCtx *)data;
    if (!info || !info->dlpi_name || !info->dlpi_name[0])
        return 0;
    if (EndsWithNoCase(info->dlpi_name, "ins_dm_i486.so")
        || EndsWithNoCase(info->dlpi_name, "ins_dm.so"))
    {
        snprintf(ctx->path, sizeof(ctx->path), "%s", info->dlpi_name);
        ctx->path[sizeof(ctx->path) - 1] = 0;
        ctx->found = true;
        return 1;
    }
    return 0;
}
#endif

static float s_nextBridgeProbeTime = 0.0f;
static bool  s_lastSquadsAllowed = true;
#ifdef _LINUX
static char  s_cachedInsDMPath[512] = "";
#endif

static void PollInsDMBridge(int maxClients, int &outBridgeMode)
{
    outBridgeMode = INSDM_STATE_MODE_OFF;
    const char *cfgVal = insbot_dm_mode.GetString();
    if (cfgVal && (DM_StrEqNoCase(cfgVal, "0") || DM_StrEqNoCase(cfgVal, "off")))
    {
        s_dm.bridgeConnected = false;
        s_dm.phase = INSDM_STATE_PHASE_IDLE;
        s_dm.allowExplosives = true;
        s_dm.refillOnKill = false;
        memset(s_dm.spawnProtected, 0, sizeof(s_dm.spawnProtected));
        return;
    }

    float now = gpGlobals ? gpGlobals->curtime : 0.0f;
    if (!s_dm.bridgeConnected)
    {
        if (now > 0.0f && now < s_nextBridgeProbeTime && (s_nextBridgeProbeTime - now) <= 2.0f)
            return;
        s_nextBridgeProbeTime = now + 1.0f;
    }

    s_dm.bridgeConnected = false;
    s_dm.phase = INSDM_STATE_PHASE_IDLE;
    s_dm.allowExplosives = true;
    s_dm.refillOnKill = false;
    memset(s_dm.spawnProtected, 0, sizeof(s_dm.spawnProtected));

    InsDMCreateInterfaceFn pCreateInterface = NULL;
#ifdef _LINUX
    void *dlHandle = NULL;
    if (s_cachedInsDMPath[0])
    {
        dlHandle = dlopen(s_cachedInsDMPath, RTLD_NOLOAD | RTLD_LAZY);
        if (!dlHandle)
            s_cachedInsDMPath[0] = 0;
    }
    if (!dlHandle)
    {
        InsDMLinuxFindCtx findCtx;
        findCtx.path[0] = 0;
        findCtx.found = false;
        dl_iterate_phdr(FindInsDMPhdrCallback, &findCtx);
        if (findCtx.found)
        {
            strncpy(s_cachedInsDMPath, findCtx.path, sizeof(s_cachedInsDMPath) - 1);
            s_cachedInsDMPath[sizeof(s_cachedInsDMPath) - 1] = 0;
            dlHandle = dlopen(s_cachedInsDMPath, RTLD_NOLOAD | RTLD_LAZY);
        }
    }
    if (dlHandle)
        pCreateInterface = (InsDMCreateInterfaceFn)dlsym(dlHandle, "CreateInterface");
#else
    void *hMod = GetModuleHandleA("ins_dm.dll");
    if (hMod)
        pCreateInterface = (InsDMCreateInterfaceFn)GetProcAddress(hMod, "CreateInterface");
#endif

    if (pCreateInterface)
    {
        int rc = IFACE_FAILED;
        const InsDMStateV1 *api = (const InsDMStateV1 *)pCreateInterface(INSDM_STATE_INTERFACE_VERSION, &rc);
        if (api && rc == IFACE_OK
            && api->version == INSDM_STATE_ABI_VERSION
            && api->size >= (int)sizeof(InsDMStateV1)
            && api->GetMode && api->GetMatchPhase
            && api->GetAllowExplosives && api->GetRefillOnKill
            && api->IsSpawnProtected)
        {
            s_dm.bridgeConnected = true;
            outBridgeMode = DM_ClampMode(api->GetMode());
            s_dm.phase = api->GetMatchPhase();
            s_dm.allowExplosives = (api->GetAllowExplosives() != 0);
            s_dm.refillOnKill = (api->GetRefillOnKill() != 0);

            int limit = maxClients;
            if (limit > 65) limit = 65;
            if (limit < 0) limit = 0;
            for (int i = 1; i <= limit; i++)
                s_dm.spawnProtected[i] = api->IsSpawnProtected(i) ? 1 : 0;
        }
    }

#ifdef _LINUX
    if (dlHandle)
        dlclose(dlHandle);
#endif
}

static const char *ModeLabel(int mode)
{
    if (mode == INSDM_STATE_MODE_TDM) return "TDM";
    if (mode == INSDM_STATE_MODE_FFA) return "FFA";
    return "OFF";
}

void DMCompat_FrameSync(int maxClients)
{
    int bridgeMode = INSDM_STATE_MODE_OFF;
    PollInsDMBridge(maxClients, bridgeMode);

    int prevMode = s_dm.mode;
    int newMode = DM_ResolveMode(insbot_dm_mode.GetString(), bridgeMode);
    s_dm.mode = newMode;

    // Never let a stale round_end / map-start freeze hold DM bots when ins_dm
    // reports an active warmup or live match.
    if (DM_IsActive(newMode) && s_dm.bridgeConnected
        && (s_dm.phase == INSDM_STATE_PHASE_WARMUP || s_dm.phase == INSDM_STATE_PHASE_LIVE))
    {
        g_RoundFrozen = false;
    }

    if (newMode != prevMode || s_dm.lastLoggedMode != newMode)
    {
        s_dm.lastLoggedMode = newMode;
        if (DM_IsActive(newMode) || prevMode != INSDM_STATE_MODE_OFF)
        {
            Msg("[insbots] DM mode -> %s (cfg='%s', ins_dm=%s, explosives=%d, refill=%d)\n",
                ModeLabel(newMode),
                insbot_dm_mode.GetString(),
                s_dm.bridgeConnected ? "connected" : "none",
                s_dm.allowExplosives ? 1 : 0,
                s_dm.refillOnKill ? 1 : 0);
        }

        // Transition cleanup: clear objective/sniper/capture state when entering DM,
        // and immediately disband human squads whenever squads are disallowed (FFA).
        if (DM_IsActive(newMode))
        {
            g_Bots.ResetSniperCaches();
            for (int i = 0; i < 64; i++)
            {
                if (!g_Bots.m_bots[i].m_inUse) continue;
                g_Bots.m_bots[i].ResetDMObjectiveState();
            }
        }
        if (!DMCompat_SquadsAllowed())
        {
            g_Bots.ResetPlayerSquads();
        }
    }

    bool squadsAllowed = DMCompat_SquadsAllowed();
    if (!squadsAllowed && s_lastSquadsAllowed)
    {
        // Guard against runtime dm_squads 1 -> 0 toggle in TDM
        g_Bots.ResetPlayerSquads();
    }
    s_lastSquadsAllowed = squadsAllowed;
}

void DMCompat_OnLevelInit()
{
    s_dm.hotspots.Reset();
    memset(s_dm.spawnProtected, 0, sizeof(s_dm.spawnProtected));
    s_dm.lastLoggedMode = -1;
    s_nextBridgeProbeTime = 0.0f;
    s_lastSquadsAllowed = true;
}

void DMCompat_OnLevelShutdown()
{
    s_dm.hotspots.Reset();
    memset(s_dm.spawnProtected, 0, sizeof(s_dm.spawnProtected));
    s_dm.mode = INSDM_STATE_MODE_OFF;
    s_dm.bridgeConnected = false;
    s_dm.phase = INSDM_STATE_PHASE_IDLE;
    s_nextBridgeProbeTime = 0.0f;
    s_lastSquadsAllowed = true;
}

int DMCompat_GetMode() { return s_dm.mode; }
int DMCompat_GetPhase() { return s_dm.phase; }
bool DMCompat_IsBridgeConnected() { return s_dm.bridgeConnected; }
bool DMCompat_IsActive() { return DM_IsActive(s_dm.mode); }
bool DMCompat_IsFFA() { return DM_IsFFA(s_dm.mode); }

bool DMCompat_IsHostile(int selfEntIdx, int selfTeam, int otherEntIdx, int otherTeam)
{
    return DM_IsHostile(s_dm.mode, selfEntIdx, selfTeam, otherEntIdx, otherTeam);
}

bool DMCompat_IsFriendly(int selfEntIdx, int selfTeam, int otherEntIdx, int otherTeam)
{
    return DM_IsFriendly(s_dm.mode, selfEntIdx, selfTeam, otherEntIdx, otherTeam);
}

bool DMCompat_SquadsAllowed()
{
    return DM_SquadsAllowed(s_dm.mode, insbot_dm_squads.GetBool());
}

bool DMCompat_TeamIntelAllowed()
{
    return DM_TeamIntelAllowed(s_dm.mode);
}

bool DMCompat_ObjectivesAllowed(bool objectivesCfg)
{
    return DM_ObjectivesAllowed(s_dm.mode, objectivesCfg);
}

bool DMCompat_ShouldHoldForIntermission()
{
    return DM_ShouldHoldForIntermission(s_dm.mode, s_dm.phase);
}

bool DMCompat_ExplosivesAllowed()
{
    return DM_ExplosivesAllowed(s_dm.mode, s_dm.bridgeConnected, s_dm.allowExplosives);
}

bool DMCompat_ShouldSyncKillRefill()
{
    return DM_ShouldSyncKillRefill(s_dm.mode, s_dm.bridgeConnected, s_dm.refillOnKill);
}

bool DMCompat_IsSpawnProtected(int entIndex)
{
    if (!s_dm.bridgeConnected || !DM_IsActive(s_dm.mode))
        return false;
    if (entIndex < 1 || entIndex > 65)
        return false;
    return s_dm.spawnProtected[entIndex] != 0;
}

void DMCompat_RecordHotspot(const Vector &pos, float now)
{
    if (!DM_IsActive(s_dm.mode)) return;
    if (pos.x * pos.x + pos.y * pos.y + pos.z * pos.z < 1.0f) return;
    s_dm.hotspots.Record(pos.x, pos.y, pos.z, now);
}

int DMCompat_PickRoamArea(const Vector &pos, int startArea, int ordinal, float now)
{
    if (!g_NavMesh.IsLoaded()) return -1;

    // 75% of the time when recent combat hotspots exist, bias toward a
    // reachable nav area near a recent kill/sighting (with flank spread).
    unsigned int r = (unsigned int)rand();
    if ((r % 100) < 75)
    {
        float hx = 0.0f, hy = 0.0f, hz = 0.0f;
        if (s_dm.hotspots.PickTarget(now, 18.0f, pos.x, pos.y, pos.z, ordinal, r, hx, hy, hz))
        {
            Vector target(hx, hy, hz);
            int area = (startArea >= 0)
                     ? g_NavMesh.FindClosestReachableArea(startArea, target)
                     : g_NavMesh.FindNearestArea(target);
            if (area >= 0 && area != startArea)
                return area;
        }
    }

    // Quiet map / flank fallback: sample up to 8 random areas and prefer a
    // reachable mid-range area (600..2200u) so bots stay active across the map.
    int bestArea = -1;
    float bestScore = -1.0e30f;
    for (int tries = 0; tries < 8; tries++)
    {
        int cand = g_NavMesh.RandomArea();
        const NavAreaData *da = g_NavMesh.Area(cand);
        if (!da) continue;

        int reach = (startArea >= 0)
                  ? g_NavMesh.FindClosestReachableArea(startArea, da->center)
                  : cand;
        const NavAreaData *ra = g_NavMesh.Area(reach);
        if (!ra || reach == startArea) continue;

        float dx = ra->center.x - pos.x;
        float dy = ra->center.y - pos.y;
        float dist = sqrtf(dx * dx + dy * dy);
        float score = 0.0f;
        if (dist >= 600.0f && dist <= 2200.0f)
            score = 100.0f - fabsf(dist - 1300.0f) * 0.03f;
        else if (dist < 600.0f)
            score = dist * 0.05f;
        else
            score = 60.0f - (dist - 2200.0f) * 0.02f;

        if (score > bestScore)
        {
            bestScore = score;
            bestArea = reach;
        }
    }

    if (bestArea >= 0)
        return bestArea;
    return g_NavMesh.RandomArea();
}

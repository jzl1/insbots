// ============================================================================
// bot_perceive.cpp - hearing, shared intel, smoke tracking, enemy acquisition.
//
// The perception layer. Bots write what they see into the shared per-team
// intel table; teammates read it to react. Footstep speed is sampled once per
// frame here (IPlayerInfo exposes no velocity getter) and every bot reads the
// cached value.
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "tier0/dbg.h"
#include "interface.h"
#include "eiface.h"
#include "edict.h"
#include "server_class.h"
#include "iservernetworkable.h"
#include "dlls/iplayerinfo.h"
#include "engine/iserverplugin.h"
#include "engine/IEngineTrace.h"
#include "gametrace.h"
#include "bspflags.h"
#include "const.h"
#include "convar.h"
#include "string_t.h"
#include "in_buttons.h"
#include "bot.h"
#include "nav.h"
#include "objective.h"
#include "profile.h"
#include "bot_internal.h"
#include "turret.h"
#include "iserverentity.h"
#include "engine/ivmodelinfo.h"
#include "studio.h"
#include "vehicle_target_math.h"
#include "hitbox_aim_math.h"
#include "linux_offsets.h"
#include "dm_compat.h"

// ---- externs this TU needs (same pattern as bot.cpp / objective.cpp) -------
extern IVEngineServer       *engine;
extern IEngineTrace         *enginetrace;
extern IVModelInfo          *modelinfo;
extern IPlayerInfoManager   *playerinfomanager;
extern CGlobalVars          *gpGlobals;
extern int                   s_offset_m_nHitboxSet;
extern CfgVar                insbot_hitbox_aim;
extern CfgVar                insbot_hear;
extern CfgVar                insbot_hear_range;
extern CfgVar                insbot_hear_speed;
extern CfgVar                insbot_hear_timeout;
extern CfgVar                insbot_hear_cooldown;
extern CfgVar                insbot_detect;
extern CfgVar                insbot_fov;
extern CfgVar                insbot_vis_range;
extern CfgVar                insbot_target_vehicles;
extern CfgVar                insbot_debug;
extern CfgVar                insbot_close_range;
extern CfgVar                insbot_crouch_eye_height;
extern CfgVar                insbot_objectives;
extern CfgVar                insbot_intel_time;

Vector g_SmokeGrenades[64];
int g_NumSmokeGrenades = 0;
static float s_nextSmokeScanTime = 0.0f;

TeamIntel g_Intel[3];

void Smoke_ResetCache()
{
    g_NumSmokeGrenades = 0;
    s_nextSmokeScanTime = 0.0f;
}

void UpdateSmokeGrenades()
{
    if (!gpGlobals || !engine) return;
    float now = gpGlobals->curtime;
    if (now >= 0.0f && now < s_nextSmokeScanTime && (s_nextSmokeScanTime - now) <= 1.0f)
        return;
    s_nextSmokeScanTime = now + 0.20f;   // 5 Hz (smoke blooms ~1.5s, lasts ~15-20s)

    g_NumSmokeGrenades = 0;
    for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
    {
        edict_t *e = engine->PEntityOfEntIndex(i);
        if (!e || e->IsFree()) continue;

        const char *cls = e->GetClassName();
        if (!cls || (!strstr(cls, "Smoke") && !strstr(cls, "smoke")))
        {
            IServerUnknown *unk0 = e->GetUnknown();
            IServerNetworkable *net0 = unk0 ? unk0->GetNetworkable() : 0;
            cls = net0 ? net0->GetClassName() : 0;
            if (!cls || (!strstr(cls, "Smoke") && !strstr(cls, "smoke")))
                continue;
        }

        IServerUnknown *unk = e->GetUnknown();
        if (!unk) continue;
        ICollideable *col = unk->GetCollideable();
        if (col && g_NumSmokeGrenades < 64)
        {
            g_SmokeGrenades[g_NumSmokeGrenades++] = col->GetCollisionOrigin();
        }
    }
}

void IntelReport(int team, int enemyIdx, const Vector &pos, float now)
{
    if (!DMCompat_TeamIntelAllowed()) return;
    if (team < 1 || team > 2 || enemyIdx < 1 || enemyIdx > 65) return;
    g_Intel[team].enemy[enemyIdx].pos = pos;
    g_Intel[team].enemy[enemyIdx].time = now;
    g_Intel[team].enemy[enemyIdx].valid = true;
}

bool IntelEnemyIsLive(int team, int enemyIdx)
{
    if (!DMCompat_TeamIntelAllowed()) return false;
    if (team < 1 || team > 2 || enemyIdx < 1 || enemyIdx > 65
        || !engine || !playerinfomanager)
        return false;
    edict_t *enemyEdict = engine->PEntityOfEntIndex(enemyIdx);
    IPlayerInfo *enemyInfo = (enemyEdict && !enemyEdict->IsFree())
                           ? playerinfomanager->GetPlayerInfo(enemyEdict) : 0;
    return enemyInfo && enemyInfo->IsConnected() && !enemyInfo->IsDead()
        && !enemyInfo->IsObserver() && !enemyInfo->IsHLTV()
        && enemyInfo->GetTeamIndex() > 0 && enemyInfo->GetTeamIndex() != team;
}

// freshest actionable sighting for a team; returns enemy index or 0
int IntelFreshest(int team, float now, float maxAge, const Vector &listenerPos,
                         float maxRange, Vector &outPos)
{
    if (!DMCompat_TeamIntelAllowed()) return 0;
    if (team < 1 || team > 2) return 0;
    int best = 0; float bestT = -1;
    for (int i = 1; i <= 65; i++)
    {
        Sighting &s = g_Intel[team].enemy[i];
        if (!s.valid) continue;
        // A last-known position is useful only while the referenced player is
        // still a living enemy.  Without this validation, a confirmed kill
        // remained actionable until intel_time expired and pulled teammates
        // toward the corpse's last position.
        if (!IntelEnemyIsLive(team, i))
        {
            s.valid = false;
            continue;
        }
        if (now - s.time > maxAge) { s.valid = false; continue; }
        if (maxRange > 0.0f)
        {
            float dx = s.pos.x - listenerPos.x, dy = s.pos.y - listenerPos.y;
            if (dx * dx + dy * dy > maxRange * maxRange) continue;
        }
        if (s.time > bestT) { bestT = s.time; best = i; outPos = s.pos; }
    }
    return best;
}

void IntelReset() { memset(g_Intel, 0, sizeof(g_Intel)); }

// ---------------- hearing / footstep investigation ----------------
// This SDK's IPlayerInfo exposes no velocity getter, so a moving enemy's
// horizontal speed is estimated once per player per server frame. Every bot
// then reads the same cached value; listeners must not consume one another's
// origin samples.
static Vector s_hearLastOrigin[66];
static float  s_hearLastTime[66];
float  s_hearSpeed[66];
static int    s_hearUserId[66];
static bool   s_hearHasLast[66];
static float  s_hearFrameTime = -1.0f;
// Door traces need to ignore every client entity. Build this list alongside
// the once-per-frame hearing sample rather than scanning all client edicts for
// every bot's DoorAhead call (which becomes very expensive at a 30-bot quota).
IHandleEntity *s_tracePlayerHandles[66];
int s_tracePlayerHandleCount = 0;
FramePlayerSnap g_FramePlayers[66];
int g_FramePlayerMax = 0;
int g_FramePlayerTick = -1;

static void HearingClearSlot(int idx)
{
    if (idx < 1 || idx > 65) return;
    s_hearLastOrigin[idx] = Vector(0, 0, 0);
    s_hearLastTime[idx] = 0.0f;
    s_hearSpeed[idx] = 0.0f;
    s_hearUserId[idx] = 0;
    s_hearHasLast[idx] = false;
    memset(&g_FramePlayers[idx], 0, sizeof(g_FramePlayers[idx]));
    g_FramePlayers[idx].botSlot = -1;
}

void HearingReset()
{
    for (int i = 1; i <= 65; i++) HearingClearSlot(i);
    s_hearFrameTime = -1.0f;
    s_tracePlayerHandleCount = 0;
    g_FramePlayerMax = 0;
    g_FramePlayerTick = -1;
}

void HearingFrameUpdate()
{
    INSPROF_SCOPE(INSPROF_HEARING);
    if (!gpGlobals || !engine || !playerinfomanager) return;

    float now = gpGlobals->curtime;
    if (s_hearFrameTime >= 0.0f)
    {
        if (now < s_hearFrameTime) HearingReset();       // map/time restart
        else if (now == s_hearFrameTime) return;          // duplicate GameFrame
    }
    s_hearFrameTime = now;
    g_FramePlayerTick = gpGlobals->tickcount;

    int maxClients = gpGlobals->maxClients;
    if (maxClients > 65) maxClients = 65;
    g_FramePlayerMax = maxClients;
    s_tracePlayerHandleCount = 0;
    for (int i = 1; i <= maxClients; i++)
    {
        FramePlayerSnap &snap = g_FramePlayers[i];
        snap.valid = false;
        snap.connected = false;
        snap.alive = false;
        snap.isBot = false;
        snap.team = 0;
        snap.botSlot = (i <= 64) ? (int)g_Bots.m_edictToBot[i] : -1;
        snap.edict = 0;
        snap.info = 0;
        snap.baseEnt = 0;
        snap.handle = 0;
        snap.speed = 0.0f;

        edict_t *e = engine->PEntityOfEntIndex(i);
        if (e && !e->IsFree())
        {
            snap.edict = e;
            IServerUnknown *unk = e->GetUnknown();
            if (unk)
            {
                snap.baseEnt = unk->GetBaseEntity();
                snap.handle = (IHandleEntity *)unk;
                if (s_tracePlayerHandleCount < 66)
                    s_tracePlayerHandles[s_tracePlayerHandleCount++] = (IHandleEntity *)unk;
            }
        }
        IPlayerInfo *pi = (e && !e->IsFree()) ? playerinfomanager->GetPlayerInfo(e) : 0;
        snap.info = pi;
        if (!pi || !pi->IsConnected() || !pi->IsPlayer() || pi->IsHLTV()
            || pi->IsObserver() || pi->IsDead() || pi->GetTeamIndex() <= 0
            || pi->GetHealth() <= 0)
        {
            if (pi && pi->IsConnected())
            {
                snap.connected = true;
                snap.isBot = pi->IsFakeClient();
                snap.team = pi->GetTeamIndex();
            }
            s_hearLastOrigin[i] = Vector(0, 0, 0);
            s_hearLastTime[i] = 0.0f;
            s_hearSpeed[i] = 0.0f;
            s_hearUserId[i] = 0;
            s_hearHasLast[i] = false;
            continue;
        }

        Vector p = pi->GetAbsOrigin();
        snap.connected = true;
        snap.alive = true;
        snap.isBot = pi->IsFakeClient();
        snap.team = pi->GetTeamIndex();
        snap.origin = p;
        snap.mins = pi->GetPlayerMins();
        snap.maxs = pi->GetPlayerMaxs();

        if (p.x * p.x + p.y * p.y + p.z * p.z < 1.0f)
        {
            s_hearLastOrigin[i] = Vector(0, 0, 0);
            s_hearLastTime[i] = 0.0f;
            s_hearSpeed[i] = 0.0f;
            s_hearUserId[i] = 0;
            s_hearHasLast[i] = false;
            continue;
        }
        snap.valid = true;

        int userId = pi->GetUserID();
        if (!s_hearHasLast[i] || s_hearUserId[i] != userId)
        {
            s_hearLastOrigin[i] = p;
            s_hearLastTime[i] = now;
            s_hearSpeed[i] = 0.0f;
            s_hearUserId[i] = userId;
            s_hearHasLast[i] = true;
            continue;
        }

        float dt = now - s_hearLastTime[i];
        if (dt <= 0.0f)
        {
            s_hearLastOrigin[i] = p;
            s_hearLastTime[i] = now;
            s_hearSpeed[i] = 0.0f;
            continue;
        }

        float dx = p.x - s_hearLastOrigin[i].x;
        float dy = p.y - s_hearLastOrigin[i].y;
        float dist = sqrtf(dx * dx + dy * dy);
        s_hearSpeed[i] = (dist > 400.0f) ? 0.0f : dist / dt;
        snap.speed = s_hearSpeed[i];
        s_hearLastOrigin[i] = p;
        s_hearLastTime[i] = now;
    }

    for (int i = maxClients + 1; i <= 65; i++) HearingClearSlot(i);
}

// Find the nearest audible enemy footstep source; returns true and outPos if any.
bool CInsBot::ScanHearableEnemy(const Vector &pos, Vector &outPos)
{
    if (!insbot_hear.GetBool()) return false;
    if (!insbot_detect.GetBool()) return false;   // detection disabled
    float range = insbot_hear_range.GetFloat();
    float minSpeed = insbot_hear_speed.GetFloat();

    int best = 0;
    float bestDistSq = range * range;

    int selfIdx = engine ? engine->IndexOfEdict(m_edict) : 0;
    int myTeam = m_info ? m_info->GetTeamIndex() : 0;
    int maxClients = gpGlobals->maxClients;
    if (maxClients > 65) maxClients = 65;
    for (int i = 1; i <= maxClients; i++)
    {
        if (!s_hearHasLast[i]) continue;
        const FramePlayerSnap &snap = g_FramePlayers[i];
        if (!snap.valid || !snap.edict || snap.edict == m_edict) continue;
        if (!DMCompat_IsHostile(selfIdx, myTeam, i, snap.team)) continue;

        float speed = s_hearSpeed[i];
        if (speed < minSpeed) continue;

        const Vector &p = snap.origin;
        if (p.x > -48.0f && p.x < 48.0f && p.y > -48.0f && p.y < 48.0f && p.z > -48.0f && p.z < 48.0f)
            continue;
        float dx = p.x - pos.x, dy = p.y - pos.y, dz = p.z - pos.z;
        float distSq = dx * dx + dy * dy + dz * dz;
        if (distSq > range * range) continue;

        // walking is only audible up close; sprinting carries further
        float effRange = range * (0.35f + 0.65f * (speed < 300.0f ? speed / 300.0f : 1.0f));
        if (distSq > effRange * effRange) continue;

        if (distSq < bestDistSq)
        {
            bestDistSq = distSq;
            best = i;
            outPos = p;
        }
    }
    return best != 0;
}

// Investigate the last heard footstep origin; returns true if movement was
// consumed this frame. Only runs while not actively engaging a target.
bool CInsBot::UpdateHearing(float now, const Vector &pos, float &fwd, float &side, int &buttons, QAngle &view)
{
    INSPROF_SCOPE(INSPROF_UPDATEHEARING);
    if (!insbot_hear.GetBool() || !insbot_detect.GetBool())
    {
        m_hearUntil = 0; m_nextHearTime = 0;   // detection disabled: no investigations
        return false;
    }
    if (m_enemyIndex) return false;   // actively engaging: combat path drives us

    if (m_hearUntil > now)
    {
        // refresh the source while it is still audible, otherwise walk to the
        // last known origin
        Vector live;
        if (ScanHearableEnemy(pos, live))
        {
            m_hearTarget = live;
            m_hearUntil = now + insbot_hear_timeout.GetFloat();
        }
        Vector hd = m_hearTarget - pos;
        if (sqrtf(hd.x * hd.x + hd.y * hd.y) < 120.0f)
        {
            m_hearUntil = 0;          // arrived: stop the hunt, sweep visually
            return false;
        }
        MoveToward(m_hearTarget, fwd, side, buttons, view);
        return true;
    }

    if (now < m_nextHearTime) return false;

    Vector origin;
    if (!ScanHearableEnemy(pos, origin)) return false;

    m_hearTarget = origin;
    m_hearUntil = now + insbot_hear_timeout.GetFloat();
    m_nextHearTime = now + insbot_hear_cooldown.GetFloat();
    MoveToward(origin, fwd, side, buttons, view);
    return true;
}

// Build a small set of points inside the target's current player hull. The
// old single chest point could be below the top of a low wall when the ray
// descended from the bot's eye over a long distance. Keep the chest first so
// open-space aim remains unchanged, then try the upper torso and head for
// targets that are visible over partial cover. A live maxs height keeps the
// points honest when the enemy is crouched or prone.
#ifdef _WIN32
typedef void (__thiscall *InsGetBoneTransformFn)(void *, int, matrix3x4_t *);
#else
typedef void (*InsGetBoneTransformFn)(void *, int, matrix3x4_t *);
#endif

// Resolve up to 3 world-space hitbox centers on target in priority order:
//   Chest (Spine1, INS group 3) -> Head (group 1) -> Lower Torso (Spine, group 4).
// Uses CBaseAnimating::GetBoneTransform() (backed by the engine's 0.1s per-entity
// CBoneCache) and validates every output matrix/point before accepting it.
// Returns 0 on any failure so BuildEnemyTargetPoints() falls back cleanly to
// the legacy hull Z-offsets.
struct HitboxModelCacheEntry
{
    bool valid;
    int modelIndex;
    const studiohdr_t *hdr;
    int hitboxSet;
    int count;
    int bone[INS_HITBOX_AIM_MAX_POINTS];
    float bbmin[INS_HITBOX_AIM_MAX_POINTS][3];
    float bbmax[INS_HITBOX_AIM_MAX_POINTS][3];
};
static HitboxModelCacheEntry s_hitboxModelCache[16];
static int s_hitboxModelCacheNext = 0;

struct TargetPointsTickCacheEntry
{
    int tick;
    bool hitboxMode;
    Vector origin;
    int count;
    Vector points[INS_HITBOX_AIM_MAX_POINTS];
};
static TargetPointsTickCacheEntry s_targetPtsCache[66];
static bool s_loggedHitboxOk = false;

void HitboxAim_ResetCaches()
{
    memset(s_hitboxModelCache, 0, sizeof(s_hitboxModelCache));
    s_hitboxModelCacheNext = 0;
    for (int i = 0; i < 66; i++) s_targetPtsCache[i].tick = -1;
    s_loggedHitboxOk = false;
}

static const HitboxModelCacheEntry *LookupHitboxModelTemplate(int modelIndex,
                                                              const studiohdr_t *hdr,
                                                              int hitboxSet)
{
    for (int i = 0; i < 16; i++)
    {
        if (s_hitboxModelCache[i].valid
            && s_hitboxModelCache[i].modelIndex == modelIndex
            && s_hitboxModelCache[i].hdr == hdr
            && s_hitboxModelCache[i].hitboxSet == hitboxSet)
            return &s_hitboxModelCache[i];
    }

    const mstudiohitboxset_t *set = hdr->pHitboxSet(hitboxSet);
    int nBoxes = (set && set->numhitboxes > 0) ? set->numhitboxes : 0;
    if (nBoxes > 64) nBoxes = 64;

    HitboxModelCacheEntry &slot = s_hitboxModelCache[s_hitboxModelCacheNext & 15];
    s_hitboxModelCacheNext = (s_hitboxModelCacheNext + 1) & 15;
    slot.valid = true;
    slot.modelIndex = modelIndex;
    slot.hdr = hdr;
    slot.hitboxSet = hitboxSet;
    slot.count = 0;

    if (nBoxes > 0)
    {
        InsHitboxDesc descs[64];
        for (int i = 0; i < nBoxes; i++)
        {
            const mstudiobbox_t *hb = set->pHitbox(i);
            descs[i].bone = hb->bone;
            descs[i].group = hb->group;
            descs[i].bbmin[0] = hb->bbmin.x;
            descs[i].bbmin[1] = hb->bbmin.y;
            descs[i].bbmin[2] = hb->bbmin.z;
            descs[i].bbmax[0] = hb->bbmax.x;
            descs[i].bbmax[1] = hb->bbmax.y;
            descs[i].bbmax[2] = hb->bbmax.z;
            descs[i].boneName = (hb->bone >= 0 && hb->bone < hdr->numbones)
                              ? hdr->pBone(hb->bone)->pszName() : 0;
        }
        int selIdx[INS_HITBOX_AIM_MAX_POINTS];
        int selCount = InsSelectAimHitboxes(descs, nBoxes, selIdx);
        for (int i = 0; i < selCount && i < INS_HITBOX_AIM_MAX_POINTS; i++)
        {
            const InsHitboxDesc &d = descs[selIdx[i]];
            if (d.bone < 0 || d.bone >= hdr->numbones) continue;
            int out = slot.count++;
            slot.bone[out] = d.bone;
            slot.bbmin[out][0] = d.bbmin[0]; slot.bbmin[out][1] = d.bbmin[1]; slot.bbmin[out][2] = d.bbmin[2];
            slot.bbmax[out][0] = d.bbmax[0]; slot.bbmax[out][1] = d.bbmax[1]; slot.bbmax[out][2] = d.bbmax[2];
        }
    }
    return &slot;
}

static int BuildHitboxTargetPoints(edict_t *target, const Vector &origin,
                                   Vector *points, int maxPoints)
{
    if (!insbot_hitbox_aim.GetBool() || !modelinfo || !target || !points || maxPoints <= 0)
        return 0;

    IServerUnknown *unk = target->GetUnknown();
    void *baseEnt = unk ? unk->GetBaseEntity() : 0;
    IServerEntity *se = target->GetIServerEntity();
    if (!baseEnt || !se) return 0;

    int modelIndex = se->GetModelIndex();
    const model_t *mod = modelinfo->GetModel(modelIndex);
    if (!mod) return 0;
    const studiohdr_t *hdr = modelinfo->GetStudiomodel(mod);
    if (!hdr || hdr->numbones <= 0 || hdr->numhitboxsets <= 0) return 0;

    int hitboxSet = 0;
    if (s_offset_m_nHitboxSet >= 0)
    {
        int rawSet = *(const int *)((const char *)baseEnt + s_offset_m_nHitboxSet);
        if (rawSet >= 0 && rawSet < hdr->numhitboxsets)
            hitboxSet = rawSet;
    }

    const HitboxModelCacheEntry *tmpl = LookupHitboxModelTemplate(modelIndex, hdr, hitboxSet);
    if (!tmpl || tmpl->count <= 0) return 0;

    void **vtable = *(void ***)baseEnt;
    if (!vtable) return 0;
#ifdef _LINUX
    const int boneSlot = INS_LINUX_GET_BONE_TRANSFORM_SLOT;
#else
    const int boneSlot = INSBOTS_WIN_GET_BONE_TRANSFORM_SLOT;
#endif
    InsGetBoneTransformFn getBoneTransform = (InsGetBoneTransformFn)vtable[boneSlot];
    if (!getBoneTransform) return 0;

    const float originArr[3] = { origin.x, origin.y, origin.z };
    float emitted[INS_HITBOX_AIM_MAX_POINTS][3];
    int count = 0;

    for (int i = 0; i < tmpl->count && count < maxPoints && count < INS_HITBOX_AIM_MAX_POINTS; i++)
    {
        int bone = tmpl->bone[i];
        if (bone < 0 || bone >= hdr->numbones) continue;

        matrix3x4_t boneMat;
        InsInitBoneMatrixSentinel(boneMat.m_flMatVal);
        getBoneTransform(baseEnt, bone, &boneMat);

        float worldPt[3];
        if (!InsTransformHitboxCenter(tmpl->bbmin[i], tmpl->bbmax[i], boneMat.m_flMatVal, worldPt))
            continue;
        if (!InsHitboxPointIsValid(worldPt, originArr))
            continue;
        if (InsHitboxPointIsDuplicate(worldPt, emitted, count))
            continue;

        emitted[count][0] = worldPt[0];
        emitted[count][1] = worldPt[1];
        emitted[count][2] = worldPt[2];
        points[count] = Vector(worldPt[0], worldPt[1], worldPt[2]);
        count++;
    }

    if (count > 0 && !s_loggedHitboxOk)
    {
        s_loggedHitboxOk = true;
        Msg("[insbots] Hitbox aim active (set=%d, points=%d, first=(%.1f,%.1f,%.1f), origin=(%.1f,%.1f,%.1f))\n",
            hitboxSet, count,
            points[0].x, points[0].y, points[0].z,
            origin.x, origin.y, origin.z);
    }

    return count;
}

static int BuildEnemyTargetPoints(edict_t *target, const Vector &origin,
                                  Vector *points, int maxPoints)
{
    if (!points || maxPoints <= 0) return 0;

    int entIdx = (engine && target) ? engine->IndexOfEdict(target) : 0;
    bool hitboxOn = insbot_hitbox_aim.GetBool();
    int tick = gpGlobals ? gpGlobals->tickcount : -1;
    if (entIdx >= 1 && entIdx <= 65 && tick >= 0)
    {
        const TargetPointsTickCacheEntry &ce = s_targetPtsCache[entIdx];
        if (ce.tick == tick && ce.hitboxMode == hitboxOn
            && ce.origin.x == origin.x && ce.origin.y == origin.y && ce.origin.z == origin.z)
        {
            int n = (ce.count < maxPoints) ? ce.count : maxPoints;
            for (int i = 0; i < n; i++) points[i] = ce.points[i];
            return n;
        }
    }

    Vector resolved[INS_HITBOX_AIM_MAX_POINTS];
    int resolvedCount = BuildHitboxTargetPoints(target, origin, resolved, INS_HITBOX_AIM_MAX_POINTS);
    if (resolvedCount <= 0)
    {
        float top = 72.0f; // standing INS player hull height
        if (target && playerinfomanager)
        {
            IPlayerInfo *pi = playerinfomanager->GetPlayerInfo(target);
            if (pi)
            {
                float h = pi->GetPlayerMaxs().z;
                if (h >= 16.0f && h <= 96.0f)
                    top = h;
            }
        }
        float heights[3];
        heights[0] = top * 0.625f;
        heights[1] = top * 0.80f;
        heights[2] = top - 8.0f;
        for (int i = 0; i < 3; i++)
        {
            float h = heights[i];
            if (h < 8.0f || h > top) continue;
            bool duplicate = false;
            for (int j = 0; j < resolvedCount; j++)
            {
                if (fabsf(resolved[j].z - (origin.z + h)) < 1.0f)
                {
                    duplicate = true;
                    break;
                }
            }
            if (duplicate) continue;
            resolved[resolvedCount] = origin;
            resolved[resolvedCount].z += h;
            resolvedCount++;
        }
    }

    if (entIdx >= 1 && entIdx <= 65 && tick >= 0)
    {
        TargetPointsTickCacheEntry &ce = s_targetPtsCache[entIdx];
        ce.tick = tick;
        ce.hitboxMode = hitboxOn;
        ce.origin = origin;
        ce.count = resolvedCount;
        for (int i = 0; i < resolvedCount; i++) ce.points[i] = resolved[i];
    }

    int n = (resolvedCount < maxPoints) ? resolvedCount : maxPoints;
    for (int i = 0; i < n; i++) points[i] = resolved[i];
    return n;
}

bool CInsBot::IsVisible(const Vector &from, const Vector &to, edict_t *target) const
{
    Ray_t ray;
    ray.Init(from, to);
    CTraceFilterSkipSelf filter(EdictHandleEntity(m_edict));
    trace_t tr;
    // Glass uses CONTENTS_WINDOW. Humans can visually acquire targets through
    // it, so omit that content from the bot sight trace while retaining solid,
    // moveable and debris blockers. The actual weapon trace still belongs to
    // the game, allowing breakable glass to absorb/break from the first shots.
    const unsigned int sightMask = MASK_SHOT & ~(CONTENTS_HITBOX | CONTENTS_WINDOW);
    enginetrace->TraceRay(ray, sightMask, &filter, &tr);
    if (tr.fraction >= 0.98f)
        return true;
    if (target)
    {
        IServerUnknown *unk = target->GetUnknown();
        if (unk && tr.m_pEnt == unk->GetBaseEntity())
            return true;
    }
    return false;
}

bool CInsBot::FindVisibleTargetPoint(edict_t *target, const Vector &origin,
                                     Vector &out) const
{
    Vector points[3];
    int count = BuildEnemyTargetPoints(target, origin, points, 3);
    Vector from = EyePos();
    for (int i = 0; i < count; i++)
    {
        if (IsVisible(from, points[i], target))
        {
            out = points[i];
            return true;
        }
    }
    return false;
}

// Immediate this-frame LOS gate for firing: trace the selected firing stance
// from the bot's eye approximation to targetPt right now.
bool CInsBot::LineGoesThroughSmoke(const Vector &from, const Vector &to) const
{
    return ::LineGoesThroughSmoke( from, to );
}

// Free-function form of the same test, for consumers that are not a CInsBot
// (the Humvee auto-turret). The member above delegates here so there is exactly
// one 140u threshold and one loop in the binary.
bool LineGoesThroughSmoke(const Vector &from, const Vector &to)
{
    const float kSmokeRadSq = 140.0f * 140.0f;
    for (int k = 0; k < g_NumSmokeGrenades; k++)
    {
        if (DistanceToLineSegmentSq(g_SmokeGrenades[k], from, to) < kSmokeRadSq)
            return true;
    }
    return false;
}

bool CInsBot::IsTeammateInLineOfFire(const Vector &from, const Vector &to) const
{
    if (DMCompat_IsFFA()) return false;
    Ray_t ray;
    ray.Init(from, to);
    CTraceFilterSkipSelf filter(EdictHandleEntity(m_edict));
    trace_t tr;
    enginetrace->TraceRay(ray, MASK_SHOT, &filter, &tr);
    if (tr.fraction >= 1.0f || !tr.m_pEnt)
        return false;

    IServerUnknown *unk = (IServerUnknown *)tr.m_pEnt;
    if (!unk) return false;
    IServerNetworkable *net = unk->GetNetworkable();
    if (!net) return false;
    edict_t *e = net->GetEdict();
    if (!e || e->IsFree()) return false;

    int index = engine->IndexOfEdict(e);

    // ---- friendly player: unchanged ----
    if (index >= 1 && index <= gpGlobals->maxClients)
    {
        IPlayerInfo *pi = playerinfomanager->GetPlayerInfo(e);
        return pi && pi->GetTeamIndex() == m_info->GetTeamIndex();
    }

    // ---- friendly VEHICLE: the case the client-only test missed ----
    // A Humvee is a non-client edict, so the branch above never saw it and a
    // bot would fire straight into a teammate's truck.
    //
    // The target vehicle itself is NOT a blocker. When this trace lands on the
    // truck the bot is deliberately engaging, that is the shot, not an abort.
    if (index == m_vehicleEnemyIndex) return false;

    if (g_Turrets.VehicleIsHumvee(index))
    {
        // Ownership is latched: an own-team truck blocks the shot even after
        // its driver dies, and a truck the enemy hijacked still counts as
        // ours. This is the same source ValidVehicleEnemy uses, so the two can
        // never disagree about who owns a truck.
        int ownerTeam = g_Turrets.VehicleOwnerTeam(index);
        if (ownerTeam > 0 && ownerTeam < 3
            && ownerTeam == m_info->GetTeamIndex())
            return true;

        // An UNOWNED truck (never boarded) is not a teammate's, so it does not
        // block. It also cannot be a target - ValidVehicleEnemy rejects it -
        // so a bot shooting past it is fine.
    }

    return false;
}

bool CInsBot::CanShootNow(edict_t *enemy, const Vector &targetPt,
                          bool crouched) const
{
    Ray_t ray; ray.Init(FireEyePos(crouched), targetPt);
    CTraceFilterSkipSelf filter(EdictHandleEntity(m_edict));
    trace_t tr;
    // Match IsVisible: a target acquired through glass must pass this final
    // firing gate too. Engine ballistics still decide whether a shot breaks,
    // penetrates or stops on the particular glass surface.
    const unsigned int fireMask = MASK_SHOT & ~(CONTENTS_HITBOX | CONTENTS_WINDOW);
    enginetrace->TraceRay(ray, fireMask, &filter, &tr);
    if (tr.fraction >= 0.985f) return true;
    if (enemy)
    {
        IServerUnknown *unk = enemy->GetUnknown();
        if (unk && tr.m_pEnt == unk->GetBaseEntity()) return true;
    }
    return false;
}

bool CInsBot::FindShootableTargetPoint(edict_t *target, const Vector &origin,
                                       bool crouched, Vector &out) const
{
    Vector points[3];
    int count = BuildEnemyTargetPoints(target, origin, points, 3);
    for (int i = 0; i < count; i++)
    {
        if (CanShootNow(target, points[i], crouched))
        {
            out = points[i];
            return true;
        }
    }
    return false;
}

// Final stance-aware fire gate. Movement and combat can independently request
// IN_DUCK, so the random combat crouch check alone is not enough: validate the
// exact attack+duck command after all movement/recovery helpers have run.
void CInsBot::ValidateCrouchedFire(int &buttons, float now)
{
    if (!(buttons & IN_ATTACK) || !(buttons & IN_DUCK) || !m_firing
        || m_nadeState != 0 || !m_enemyIndex)
        return;

    bool randomCrouch = now < m_crouchFireUntil;

    if (!ValidEnemy(m_enemyIndex))
    {
        buttons &= ~IN_ATTACK;
        m_firing = false;
        m_crouchFireUntil = 0.0f;
        return;
    }

    edict_t *enemy = engine->PEntityOfEntIndex(m_enemyIndex);
    IPlayerInfo *pi = enemy ? playerinfomanager->GetPlayerInfo(enemy) : 0;
    if (!pi)
    {
        buttons &= ~IN_ATTACK;
        m_firing = false;
        m_crouchFireUntil = 0.0f;
        return;
    }

    Vector targetOrigin = pi->GetAbsOrigin();
    Vector target;
    if (FindShootableTargetPoint(enemy, targetOrigin, true, target)) return;

    // Crouching is opportunistic. If the same shot is clear while upright,
    // release duck and preserve the shot. If neither stance is clear, retain
    // ducking when it was requested by movement/cover but never fire blind.
    bool standingClear = FindShootableTargetPoint(enemy, targetOrigin,
                                                  false, target);
    m_crouchFireUntil = 0.0f;
    if (standingClear)
    {
        buttons &= ~IN_DUCK;
        if (insbot_debug.GetBool())
            BotDbg("[insbots] %s crouch fire denied (%s); standing shot preserved\n",
                   m_name, randomCrouch ? "combat roll" : "other crouch request");
    }
    else
    {
        buttons &= ~IN_ATTACK;
        m_firing = false;
        if (insbot_debug.GetBool())
            BotDbg("[insbots] %s fire denied from crouched and standing stances (%s)\n",
                   m_name, randomCrouch ? "combat roll" : "other crouch request");
    }
}

// strict per-frame validity: must be a live enemy player still in the game
bool CInsBot::ValidEnemy(int idx) const
{
    if (idx < 1 || idx > gpGlobals->maxClients) return false;
    edict_t *e = engine->PEntityOfEntIndex(idx);
    if (!e || e->IsFree() || e == m_edict) return false;
    IPlayerInfo *pi = playerinfomanager->GetPlayerInfo(e);
    if (!pi || !pi->IsConnected() || !pi->IsPlayer()) return false;
    if (pi->IsDead() || pi->IsObserver() || pi->IsHLTV()) return false;
    int t = pi->GetTeamIndex();
    int selfIdx = engine->IndexOfEdict(m_edict);
    if (!DMCompat_IsHostile(selfIdx, m_info->GetTeamIndex(), idx, t)) return false;
    if (pi->GetHealth() <= 0) return false;

    // reject entities sitting at/near the world origin - these are fake clients
    // that connected but never got a squad slot (they pile up at 0,0,0). Targeting
    // them is the "ghost" bug: bots shooting at an invisible stack at origin.
    Vector p = pi->GetAbsOrigin();
    if (p.x > -48.0f && p.x < 48.0f && p.y > -48.0f && p.y < 48.0f && p.z > -48.0f && p.z < 48.0f)
        return false;

    return true;
}

// scan for closest visible enemy player; returns entity index or 0
int CInsBot::FindEnemy()
{
    INSPROF_SCOPE(INSPROF_VISION);
    if (!insbot_detect.GetBool()) return 0;   // detection disabled
    int myTeam = m_info->GetTeamIndex();
    Vector myEye = EyePos();

    // facing direction for FOV test
    float yawRad = m_curAngles.y * (3.14159265f / 180.0f);
    Vector fwd(cosf(yawRad), sinf(yawRad), 0);

    float cosFov = cosf(insbot_fov.GetFloat() * 0.5f * (3.14159265f / 180.0f));
    CombatProfile *combat = CombatForWeapon((const WeaponProfile *)m_wp);
    float maxRange = CombatValue(combat->detectRange, insbot_vis_range);
    if (maxRange < 1.0f) return 0;

    int best = 0;
    float bestDist = maxRange * maxRange;
    float bestScore = 3.4e38f;
    int selfIdx = engine ? engine->IndexOfEdict(m_edict) : 0;
    int maxClients = gpGlobals->maxClients;
    if (maxClients > 65) maxClients = 65;
    bool useSnap = (g_FramePlayerTick == gpGlobals->tickcount);

    for (int i = 1; i <= maxClients; i++)
    {
        edict_t *e = 0;
        Vector pos;
        if (useSnap)
        {
            const FramePlayerSnap &snap = g_FramePlayers[i];
            if (!snap.valid || !snap.edict || snap.edict == m_edict) continue;
            if (!DMCompat_IsHostile(selfIdx, myTeam, i, snap.team)) continue;
            pos = snap.origin;
            if (pos.x > -48.0f && pos.x < 48.0f && pos.y > -48.0f && pos.y < 48.0f && pos.z > -48.0f && pos.z < 48.0f)
                continue;
            e = snap.edict;
        }
        else
        {
            if (!ValidEnemy(i)) continue;
            e = engine->PEntityOfEntIndex(i);
            IPlayerInfo *pi = playerinfomanager->GetPlayerInfo(e);
            if (!pi) continue;
            pos = pi->GetAbsOrigin();
        }
        Vector chest = pos; chest.z += 45.0f;
        Vector d = chest - myEye;
        float distSq = d.x * d.x + d.y * d.y + d.z * d.z;
        if (distSq > bestDist) continue;

        float scoreDistSq = distSq;
        if (i == m_enemyIndex) {
            scoreDistSq *= 0.64f; // Give current target a 20% distance advantage (0.8^2)
        }
        scoreDistSq = DM_ApplySpawnProtectionScorePenalty(scoreDistSq, DMCompat_IsSpawnProtected(i));

        if (scoreDistSq > bestScore) continue;

        // Horizontal 2D FOV check (avoids shrinking cone for elevated targets).
        if (i != m_enemyIndex)
        {
            float xyLenSq = d.x * d.x + d.y * d.y;
            if (xyLenSq > 1.0f && distSq > 250.0f * 250.0f)
            {
                float dot = (d.x * fwd.x + d.y * fwd.y) / sqrtf(xyLenSq);
                if (dot < cosFov)
                    continue;
            }
        }

        if (g_NumSmokeGrenades > 0 && ::LineGoesThroughSmoke(myEye, chest)) continue;

        Vector visiblePoint;
        if (!FindVisibleTargetPoint(e, pos, visiblePoint)) continue;
        if (g_NumSmokeGrenades > 0 && ::LineGoesThroughSmoke(myEye, visiblePoint)) continue;

        float now = gpGlobals ? gpGlobals->curtime : 0.0f;
        IntelReport(myTeam, i, pos, now);
        if (DMCompat_IsActive())
            DMCompat_RecordHotspot(pos, now);

        bestScore = scoreDistSq;
        best = i;
    }

    if (best != 0)
    {
        if (IsSquadFollower())
        {
            float now = gpGlobals ? gpGlobals->curtime : 0.0f;
            Vector bpos = (useSnap && g_FramePlayers[best].valid)
                        ? g_FramePlayers[best].origin : myEye;
            if (!useSnap)
            {
                edict_t *be = engine->PEntityOfEntIndex(best);
                IPlayerInfo *bpi = be ? playerinfomanager->GetPlayerInfo(be) : 0;
                if (bpi) bpos = bpi->GetAbsOrigin();
            }
            g_Bots.ReportSquadThreat(m_squadLeaderIndex, best, bpos, now);
        }
        return best;
    }

    if (IsSquadFollower())
    {
        float now = gpGlobals ? gpGlobals->curtime : 0.0f;
        for (int i = 1; i <= maxClients; i++)
        {
            edict_t *e = 0;
            Vector pos;
            if (useSnap)
            {
                const FramePlayerSnap &snap = g_FramePlayers[i];
                if (!snap.valid || !snap.edict || snap.edict == m_edict) continue;
                if (!DMCompat_IsHostile(selfIdx, myTeam, i, snap.team)) continue;
                pos = snap.origin;
                if (pos.x > -48.0f && pos.x < 48.0f && pos.y > -48.0f && pos.y < 48.0f && pos.z > -48.0f && pos.z < 48.0f)
                    continue;
                e = snap.edict;
            }
            else
            {
                if (!ValidEnemy(i)) continue;
                e = engine->PEntityOfEntIndex(i);
                IPlayerInfo *pi = playerinfomanager ? playerinfomanager->GetPlayerInfo(e) : 0;
                if (!pi) continue;
                pos = pi->GetAbsOrigin();
            }
            if (!g_Bots.IsSquadContact(m_squadLeaderIndex, i, now)) continue;

            Vector chest = pos; chest.z += 45.0f;
            Vector d = chest - myEye;
            float distSq = d.x * d.x + d.y * d.y + d.z * d.z;

            if (distSq > bestDist) continue;
            if (g_NumSmokeGrenades > 0 && ::LineGoesThroughSmoke(myEye, chest)) continue;

            Vector visiblePoint;
            if (!FindVisibleTargetPoint(e, pos, visiblePoint)) continue;
            if (g_NumSmokeGrenades > 0 && ::LineGoesThroughSmoke(myEye, visiblePoint)) continue;

            bestDist = distSq;
            best = i;
        }
    }

    return best;
}

// ===========================================================================
// Anti-vehicle threat channel.
//
// A Humvee is a non-client edict. It can never satisfy ValidEnemy() (which
// rejects idx > maxClients outright), and it must never be handed to any
// client-index sink. This channel is therefore fully parallel to m_enemyIndex.
//
// Hostility comes from the truck's LATCHED OWNER TEAM in the turret registry,
// not from the live driver. CTurret::Arm latches once on first boarding and
// never re-latches (turret.h:4-6), and that is the intended model: a truck
// whose driver died stays hostile and keeps being engaged, and a truck the
// enemy hijacked keeps its original owner rather than flipping hostile.
//
// The live driver is consulted for exactly one thing: a teammate sitting in
// the hull vetoes the shot.
// ===========================================================================

// Strict per-frame validity for a vehicle target.
bool CInsBot::ValidVehicleEnemy(int idx) const
{
    if (idx <= 0) return false;
    if (!gpGlobals || !m_info) return false;
    if (idx <= gpGlobals->maxClients) return false;   // a vehicle is never a client

    edict_t *e = engine->PEntityOfEntIndex(idx);
    if (!e || e->IsFree() || e == m_edict) return false;

    // Class and model, through the registry's own predicate so the class string
    // and the model tail live in exactly one place.
    if (!g_Turrets.VehicleIsHumvee(idx)) return false;

    // Ownership is LATCHED and comes from the turret registry, not the driver.
    // A truck whose driver died is still hostile and must stay engaged; a truck
    // hijacked by the enemy keeps its original owner and stays friendly.
    // VehicleOwnerTeam returns 0 for anything unregistered, which is how the
    // wreck (turret removed) and never-boarded cases fail closed.
    int ownerTeam = g_Turrets.VehicleOwnerTeam(idx);
    if (!ownerTeam) return false;

    // The one live-driver fact that still matters: never shoot into a hull with
    // a teammate sitting inside it.
    int driverTeam = g_Turrets.VehicleDriverTeam(idx);
    bool friendlyAboard = !DMCompat_IsFFA()
                       && (driverTeam > 0 && driverTeam == m_info->GetTeamIndex());

    // InsVehicleEngageable is the HOST-TESTED rule; this call is what makes it
    // load-bearing rather than documentation.
    if (!DMCompat_IsFFA() && !InsVehicleEngageable(ownerTeam, m_info->GetTeamIndex(), friendlyAboard))
        return false;

    // Reject a hull sitting at/near the world origin, the same "ghost" guard
    // ValidEnemy applies to players that connected but never got a squad slot.
    Vector p = g_Turrets.VehicleOrigin(idx);
    if (p.x > -48.0f && p.x < 48.0f && p.y > -48.0f && p.y < 48.0f
        && p.z > -48.0f && p.z < 48.0f)
        return false;

    return true;
}

// Candidate aim points for a vehicle, in priority order. Point 0 is the
// measured hull aim point; see vehicle_target_math.h for why it is NOT the
// bounding-box center.
bool CInsBot::BuildVehicleTargetPoints(edict_t *vehicle, Vector *points,
                                       int maxPoints) const
{
    if (!vehicle || !points || maxPoints <= 0) return false;
    int idx = engine->IndexOfEdict(vehicle);
    if (idx <= 0) return false;

    Vector origin = g_Turrets.VehicleOrigin(idx);
    if (origin.x == 0.0f && origin.y == 0.0f && origin.z == 0.0f) return false;

    // Forward = the vehicle's yaw direction, flattened to XY. The hull aim
    // point is height-only, so the vehicle's pitch and roll must not leak into
    // the point positions.
    QAngle angles;
    IServerUnknown *unk = vehicle->GetUnknown();
    if (!unk) return false;
    ICollideable *col = unk->GetCollideable();
    if (!col) return false;
    angles = col->GetCollisionAngles();

    float yawRad = angles.y * (3.14159265f / 180.0f);
    float fx = cosf(yawRad);
    float fy = sinf(yawRad);

    float raw[3][3];
    int count = InsVehicleBuildTargetPoints(origin.x, origin.y, origin.z,
                                            fx, fy, raw);
    if (count > maxPoints) count = maxPoints;
    for (int i = 0; i < count; i++)
        points[i] = Vector(raw[i][0], raw[i][1], raw[i][2]);
    return count > 0;
}

// Immediate this-frame shootability gate, the vehicle twin of
// FindShootableTargetPoint. Tries each candidate point in priority order and
// returns the first the trace reaches.
bool CInsBot::FindShootableVehiclePoint(edict_t *vehicle, bool crouched,
                                        Vector &out) const
{
    if (!vehicle) return false;

    Vector points[INS_VEHICLE_TARGET_POINTS];
    if (!BuildVehicleTargetPoints(vehicle, points, INS_VEHICLE_TARGET_POINTS))
        return false;

    for (int i = 0; i < INS_VEHICLE_TARGET_POINTS; i++)
    {
        if (CanShootNow(vehicle, points[i], crouched))
        {
            out = points[i];
            return true;
        }
    }
    return false;
}

// Scan the registry's vehicle cache for the closest visible hostile Humvee.
// Returns an ENTITY index, which callers must keep in m_vehicleEnemyIndex and
// never hand to a client-index sink.
int CInsBot::FindVehicleEnemy()
{
    if (!insbot_target_vehicles.GetInt()) return 0;
    if (!engine || !gpGlobals || !m_info) return 0;

    int myTeam = m_info->GetTeamIndex();
    if (myTeam <= 0 || myTeam >= 3) return 0;

    Vector myEye = EyePos();

    // Range inherits the held weapon class's own engage range, exactly as the
    // infantry scan does (bot_perceive.cpp:600-601). There is deliberately no
    // separate vehicle range setting: an RPG gunner engages a truck as far as
    // the RPG class is configured to engage, a rifleman as far as the rifle is.
    // That keeps one tuning surface instead of two that can disagree.
    const WeaponProfile *heldProfile = (const WeaponProfile *)m_wp;
    if (!heldProfile) heldProfile = &s_wpDefault;
    CombatProfile *combat = CombatForWeapon(heldProfile);
    float maxRange = CombatValue(combat->engageRange, insbot_vis_range);
    if (maxRange <= 0.0f) return 0;

    int best = 0;
    float bestDistSq = maxRange * maxRange;

    int vehicles = g_Turrets.VehicleCount();
    for (int slot = 0; slot < vehicles; slot++)
    {
        int idx = g_Turrets.VehicleEntIndex(slot);
        if (!idx) continue;
        if (!ValidVehicleEnemy(idx)) continue;

        edict_t *e = engine->PEntityOfEntIndex(idx);
        if (!e || e->IsFree()) continue;

        Vector origin = g_Turrets.VehicleOrigin(idx);
        Vector aim = origin;
        aim.z += INS_VEHICLE_AIM_HEIGHT;

        Vector d = aim - myEye;
        float distSq = d.x * d.x + d.y * d.y + d.z * d.z;

        // Gate on true distance BEFORE applying target-retention hysteresis so
        // an already-held vehicle cannot stay acquired 25% past maxRange.
        if (!InsVehicleInRange(distSq, maxRange)) continue;

        // Give the currently held vehicle the same 20% distance advantage the
        // infantry scan gives its current target (bot_perceive.cpp:620), so a
        // bot does not flip between two trucks every scan.
        float scoreDistSq = distSq;
        if (idx == m_vehicleEnemyIndex) scoreDistSq *= 0.64f;
        if (scoreDistSq > bestDistSq) continue;

        if (g_NumSmokeGrenades > 0 && ::LineGoesThroughSmoke(myEye, aim)) continue;
        if (!IsVisible(myEye, aim, e)) continue;

        bestDistSq = scoreDistSq;
        best = idx;
    }

    return best;
}

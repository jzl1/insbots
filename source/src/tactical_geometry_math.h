// ============================================================================
// tactical_geometry_math.h - Engine-free policy and geometry math for:
//   1. Multi-route objective assault & flanking (3-lane split, staging anchor,
//      perimeter entry point, and coherent A* corridor bias).
//   2. Non-sniper high-ground / fire-support overwatch (mid-range elevation
//      scoring, role eligibility, and dynamic break-off rules).
//   3. Height- and firing-angle-aware combat cover (upward climb gating,
//      elevation advantage bonus, sill/corner peek preference, lateral flank).
//
// Zero Source SDK dependencies so every rule is covered by native unit tests
// on both Windows (MSVC x86) and Linux (g++ -m32).
// ============================================================================
#pragma once

#include <math.h>

namespace tactical_geo
{

// ---- 1. Multi-route assault & flanking -------------------------------------

enum AssaultLane
{
    LANE_DIRECT      = 0,
    LANE_FLANK_LEFT  = 1,
    LANE_FLANK_RIGHT = 2
};

static const float kFlankMinStartDist     = 550.0f;
static const float kFlankStageArrivalDist = 180.0f;
static const float kFlankCloseCommitDist  = 420.0f;
static const float kFlankDefaultLateral   = 480.0f;
static const float kFlankStageTimeout     = 18.0f;
static const float kFlankDesiredCorridor  = 380.0f;
static const float kFlankMaxPathRatio     = 2.1f;

// Stable 3-way lane assignment (~1/3 Direct, ~1/3 Left Flank, ~1/3 Right Flank).
// Hashing (ordinal, objIdx) keeps a bot committed to one lane during a push
// while naturally rebalancing lanes when the team moves to a new objective.
inline AssaultLane SelectAssaultLane(int ordinal, int pathSeed, int objIdx)
{
    unsigned int h = (unsigned int)(ordinal + 1) * 2654435761u
                   ^ (unsigned int)(objIdx + 17) * 2246822519u
                   ^ (unsigned int)(pathSeed + 3) * 40503u;
    h ^= (h >> 16);
    int mod = (int)(h % 3u);
    if (mod == 1) return LANE_FLANK_LEFT;
    if (mod == 2) return LANE_FLANK_RIGHT;
    return LANE_DIRECT;
}

inline float LaneSideSign(AssaultLane lane)
{
    if (lane == LANE_FLANK_RIGHT) return 1.0f;
    if (lane == LANE_FLANK_LEFT)  return -1.0f;
    return 0.0f;
}

inline bool ShouldStartFlankStaging(float distToObjXY, AssaultLane lane)
{
    return lane != LANE_DIRECT && distToObjXY >= kFlankMinStartDist;
}

// Compute a lateral staging anchor off the bot->objective axis so flank-lane
// attackers swing onto a parallel street/alley before turning into the point.
// Returns false if the lane is direct or the vector is degenerate.
inline bool ComputeFlankStagingTarget(float botX, float botY,
                                      float objX, float objY,
                                      AssaultLane lane,
                                      float lateralScale,
                                      float &outX, float &outY)
{
    float side = LaneSideSign(lane);
    if (side == 0.0f) return false;

    float dx = objX - botX;
    float dy = objY - botY;
    float dist = sqrtf(dx * dx + dy * dy);
    if (dist < 1.0f) return false;

    float fx = dx / dist;
    float fy = dy / dist;
    // Right perpendicular of forward (fx, fy) in XY plane: (fy, -fx)
    float rx = fy;
    float ry = -fx;

    if (lateralScale <= 0.0f) lateralScale = kFlankDefaultLateral;
    // Scale lateral swing smoothly with distance so compact maps don't push
    // anchors far outside playable streets while large maps get real wide arcs.
    float lat = dist * 0.42f;
    if (lat < 300.0f) lat = 300.0f;
    if (lat > lateralScale) lat = lateralScale;

    // Place the staging point abeam/slightly short of the objective so turning
    // inward creates a clean side assault rather than overshooting behind spawn.
    float back = dist * 0.28f;
    if (back < 220.0f) back = 220.0f;
    if (back > 520.0f) back = 520.0f;

    outX = objX - fx * back + rx * (side * lat);
    outY = objY - fy * back + ry * (side * lat);
    return true;
}

// Pick a hull-safe point inside the objective brush on the side facing the
// bot's approach position, instead of funneling every lane to op->center.
inline void ComputeApproachEntryPoint(float minX, float maxX,
                                      float minY, float maxY,
                                      float approachX, float approachY,
                                      float &outX, float &outY)
{
    const float margin = 20.0f;
    float loX = minX + margin;
    float hiX = maxX - margin;
    float loY = minY + margin;
    float hiY = maxY - margin;
    if (loX > hiX) loX = hiX = (minX + maxX) * 0.5f;
    if (loY > hiY) loY = hiY = (minY + maxY) * 0.5f;

    outX = approachX;
    if (outX < loX) outX = loX;
    else if (outX > hiX) outX = hiX;

    outY = approachY;
    if (outY < loY) outY = loY;
    else if (outY > hiY) outY = hiY;
}

inline bool FlankStageCompleted(float distToAnchorXY, float distToObjXY,
                                float elapsedSec, float timeoutSec)
{
    if (distToAnchorXY <= kFlankStageArrivalDist) return true;
    if (distToObjXY <= kFlankCloseCommitDist) return true;
    if (timeoutSec > 0.0f && elapsedSec >= timeoutSec) return true;
    return false;
}

// Strictly non-negative additive A* edge cost that gently steers flank-lane
// routes toward their desired lateral corridor (sideSign = +1 right, -1 left)
// relative to the start->goal axis. Guarantees A* admissibility.
inline float FlankCorridorBiasCost(float areaX, float areaY,
                                   float startX, float startY,
                                   float dirX, float dirY,
                                   float sideSign, float strength,
                                   float desiredLateral)
{
    if (sideSign == 0.0f || strength <= 0.0f) return 0.0f;
    if (desiredLateral < 64.0f) desiredLateral = 64.0f;

    // Right perpendicular of unit dir (dirX, dirY) is (dirY, -dirX).
    float rx = dirY;
    float ry = -dirX;
    float relX = areaX - startX;
    float relY = areaY - startY;
    // Signed offset onto the bot's desired flank side (>0 = on desired flank).
    float lat = (relX * rx + relY * ry) * sideSign;
    if (lat >= desiredLateral) return 0.0f;

    float deficit = (desiredLateral - lat) / desiredLateral;
    if (deficit > 1.75f) deficit = 1.75f;
    return strength * deficit;
}

// Coarse spatial-cell coherent cost jitter (512u cells) so even direct-lane
// bots naturally diverge onto parallel streets instead of identical tile lines.
inline float CoarseCellRouteJitter(float areaX, float areaY, int seed)
{
    if (seed == 0) return 0.0f;
    int cx = (int)floorf(areaX * (1.0f / 512.0f));
    int cy = (int)floorf(areaY * (1.0f / 512.0f));
    unsigned int h = (unsigned int)cx * 374761393u
                   + (unsigned int)cy * 668265263u
                   + (unsigned int)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return (float)(h & 0x3Fu); // 0..63u coherent per 512u block
}

// ---- 2. Non-sniper high-ground / fire-support overwatch --------------------

enum OverwatchRole
{
    OW_ROLE_NONE     = 0,
    OW_ROLE_SNIPER   = 1,
    OW_ROLE_SUPPORT  = 2,   // WC_LMG (M249, RPK)
    OW_ROLE_RIFLEMAN = 3    // WC_RIFLE (capped per team per objective)
};

static const float kTacticalMinDist        = 350.0f;
static const float kTacticalIdealLowDist   = 550.0f;
static const float kTacticalIdealHighDist  = 1050.0f;
static const float kTacticalMaxDist        = 1600.0f;
static const float kTacticalElevatedFloorZ = 48.0f;
static const float kTacticalMaxElevCredit  = 350.0f;
static const float kTacticalPerchSpacing   = 192.0f;
static const float kTacticalMaxPhysPath    = 5500.0f;

// Mid-range curve for LMGs & overwatch Riflemen: 350..1600u, peaking 550..1050u.
inline float TacticalRangeScore(float distance)
{
    if (distance < kTacticalMinDist || distance > kTacticalMaxDist) return -1.0f;
    if (distance < kTacticalIdealLowDist)
        return (distance - kTacticalMinDist) / (kTacticalIdealLowDist - kTacticalMinDist);
    if (distance <= kTacticalIdealHighDist)
        return 1.0f;
    return (kTacticalMaxDist - distance) / (kTacticalMaxDist - kTacticalIdealHighDist);
}

// Strong height-advantage weighting for non-sniper overwatch so 2nd-floor
// windows, balconies, rooftops, and berms outrank flat street corners.
inline float TacticalElevationBonus(float elevationAboveObj)
{
    if (elevationAboveObj <= 0.0f) return 0.0f;
    float clamped = elevationAboveObj;
    if (clamped > kTacticalMaxElevCredit) clamped = kTacticalMaxElevCredit;
    float bonus = clamped * 0.14f;
    if (elevationAboveObj >= kTacticalElevatedFloorZ) bonus += 16.0f;
    return bonus;
}

// Three-band bucketing (350-900, 900-1600, 1600-3300) x compass sectors so
// close/mid balconies never starve far sniper nests and vice versa.
inline int StratifiedBandForDistance(float distance)
{
    if (distance < 900.0f)  return 0;
    if (distance < 1600.0f) return 1;
    return 2;
}

inline int StratifiedCandidateBucket(float dx, float dy, float distance, int sectorCount)
{
    if (sectorCount <= 0) return 0;
    float bearing = atan2f(dy, dx);
    int sector = (int)((bearing + 3.14159265f) * (float)sectorCount
                       / (2.0f * 3.14159265f));
    if (sector < 0) sector = 0;
    if (sector >= sectorCount) sector = sectorCount - 1;
    return sector * 3 + StratifiedBandForDistance(distance);
}

inline float TacticalPerchScore(float distance, float elevationAboveObj,
                                float frontlineBonus, float visibilityBonus,
                                float coverScore, bool hasSillCover,
                                unsigned char spotFlags, int areaConnCount)
{
    float range = TacticalRangeScore(distance);
    if (range < 0.0f) return -1e9f;

    float score = range * 50.0f + frontlineBonus
                + TacticalElevationBonus(elevationAboveObj)
                + visibilityBonus + coverScore;
    if (hasSillCover) score += 12.0f;
    if (spotFlags & 0x04) score += 12.0f;       // SNIPER_SPOT_IDEAL
    else if (spotFlags & 0x02) score += 8.0f;   // SNIPER_SPOT_GOOD
    else if (spotFlags & 0x01) score += 6.0f;   // SNIPER_SPOT_IN_COVER
    if (areaConnCount > 0 && areaConnCount <= 3) score += 3.0f;
    return score;
}

enum TacticalBreakoffReason
{
    TACTICAL_HOLD = 0,
    TACTICAL_BREAK_HURT,
    TACTICAL_BREAK_HOLD_EXPIRED,
    TACTICAL_BREAK_ATTACK_QUIET,
    TACTICAL_BREAK_DEFEND_CONTEST
};

// Dynamic break-off policy for perched LMGs and overwatch Riflemen.
inline TacticalBreakoffReason DecideTacticalPerchBreakoff(
    bool isDefending, float now, float arrivedAt, float lastEnemySeen,
    float holdUntil, bool hurt, bool objContestedByEnemy,
    int friendlyDefendersOnObj, float attackQuietTimeout)
{
    if (hurt) return TACTICAL_BREAK_HURT;
    if (holdUntil > 0.0f && now >= holdUntil) return TACTICAL_BREAK_HOLD_EXPIRED;

    if (isDefending)
    {
        if (objContestedByEnemy && friendlyDefendersOnObj < 2)
            return TACTICAL_BREAK_DEFEND_CONTEST;
    }
    else if (attackQuietTimeout > 0.0f && arrivedAt > 0.0f)
    {
        float sinceArrival = now - arrivedAt;
        float sinceContact = now - lastEnemySeen;
        if (sinceArrival >= attackQuietTimeout && sinceContact >= attackQuietTimeout)
            return TACTICAL_BREAK_ATTACK_QUIET;
    }
    return TACTICAL_HOLD;
}

// ---- 3. Height- and firing-angle-aware combat cover ------------------------

static const float kCoverMaxDownZ         = 72.0f;
static const float kCoverMaxUpZ           = 160.0f;
static const float kCoverElevMinDelta     = 32.0f;
static const float kCoverElevFullDelta    = 192.0f;
static const float kCoverLowSillBonus     = 18.0f;
static const float kCoverCornerPeekBonus  = 14.0f;
static const float kCoverLateralFlankBonus = 12.0f;
static const float kHighGroundMinDelta    = 64.0f;
static const float kHighGroundMaxDownZ    = 16.0f;
static const float kHighGroundDefDownZ    = 24.0f;
static const float kCoverDropOffPenalty   = 30.0f;
static const float kHighGroundHoldLoseSec = 2.5f;

inline bool HasHighGroundOverThreat(float botZ, float threatZ)
{
    return (botZ - threatZ) >= kHighGroundMinDelta;
}

// When already holding elevated geometry (roof/balcony >= 64u above threat),
// clamp downward cover search tightly to the same roof surface so bots never
// step off a rooftop edge just to reach lower cover.
inline float CoverEffectiveDownZ(float botZ, float threatZ,
                                 bool aggressiveMode, bool hurt,
                                 float defaultDownZ)
{
    if (!HasHighGroundOverThreat(botZ, threatZ)) return defaultDownZ;
    if (aggressiveMode) return kHighGroundMaxDownZ;
    if (!hurt) return kHighGroundDefDownZ;
    return defaultDownZ;
}

// Decide whether a bot on elevated geometry should hold its rooftop/balcony
// and engage in-range targets below instead of jumping off to chase.
inline bool ShouldHoldHighGroundInCombat(bool onHighGround,
                                         bool inWeaponRange,
                                         bool losNow,
                                         float sinceLastSeen,
                                         bool hurt)
{
    if (hurt || !onHighGround || !inWeaponRange) return false;
    return losNow || (sinceLastSeen <= kHighGroundHoldLoseSec);
}

// Verify a short cover path from an elevated roof/balcony never drops off the
// roof (e.g. crossing a street to an adjacent roof at the same Z).
inline bool PathDropsOffHighGround(float startZ, const float *pathAreaZ,
                                   int pathLen, float maxDrop = 48.0f)
{
    if (!pathAreaZ || pathLen <= 0) return false;
    float minAllowed = startZ - maxDrop;
    for (int i = 0; i < pathLen; i++)
    {
        if (pathAreaZ[i] < minAllowed) return true;
    }
    return false;
}

// Asymmetric Z window: keep downward drops tight (72u, or 16-24u when already
// on high ground over the threat) while allowing upward climbs up to maxUpZ
// (160u) onto stairs, ramps, berms, and low decks on the same nav component.
inline bool CoverZDeltaAllowed(float dz, float maxDownZ, float maxUpZ)
{
    return dz >= -maxDownZ && dz <= maxUpZ;
}

// Bounded elevation-advantage bonus when a cover spot sits higher than the
// active threat without dropping down off existing high ground.
inline float CoverElevationBonus(float botZ, float candZ, float threatZ,
                                 float maxBonus, bool aggressiveMode)
{
    if (HasHighGroundOverThreat(botZ, threatZ) && candZ < botZ - kHighGroundMaxDownZ)
    {
        // Penalize surrendering existing high ground (e.g., stepping down off
        // a roof ledge onto a lower tier).
        return aggressiveMode ? -kCoverDropOffPenalty : (-kCoverDropOffPenalty * 0.5f);
    }
    if (maxBonus <= 0.0f) return 0.0f;
    float elev = candZ - threatZ - kCoverElevMinDelta;
    if (elev <= 0.0f) return 0.0f;
    float span = kCoverElevFullDelta - kCoverElevMinDelta;
    float t = (span > 1.0f) ? (elev / span) : 1.0f;
    if (t > 1.0f) t = 1.0f;
    float scale = aggressiveMode ? 1.15f : 0.75f;
    return maxBonus * t * scale;
}

// Base protection score for a single threat bearing.
// - Defensive / secondary-flank threats (preferShootOver = false): full
//   standing walls are top priority (100) over crouch-only cover (55).
// - Healthy proactive cover toward the primary threat (preferShootOver = true):
//   shoot-over low sills (crouch-blocked, standing-open) outscore blind tall
//   walls (110 vs 50) so healthy bots prefer cover they can actively fight over.
inline float CoverProtectionScore(bool standBlocks, bool crouchBlocks,
                                  bool preferShootOver)
{
    if (preferShootOver)
    {
        if (crouchBlocks && !standBlocks) return 110.0f;
        if (standBlocks)                  return 50.0f;
        return -60.0f;
    }
    if (standBlocks)  return 100.0f;
    if (crouchBlocks) return 55.0f;
    return -60.0f;
}

// Extra firing-geometry & lateral-flank bonus when healthy (proactiveCover).
// When hurt/reloading/suppressed (aggressiveMode=false), returns 0 so hard
// full standing cover remains the top priority.
inline float CoverFiringGeometryBonus(bool aggressiveMode,
                                      bool isLowOnly,
                                      unsigned short blockMask,
                                      unsigned short crouchMask,
                                      int threatSector,
                                      int sectorCount,
                                      float botX, float botY,
                                      float candX, float candY,
                                      float threatX, float threatY)
{
    (void)isLowOnly;
    if (!aggressiveMode || sectorCount <= 0) return 0.0f;
    float bonus = 0.0f;

    int sec = threatSector % sectorCount;
    if (sec < 0) sec += sectorCount;
    bool standBlocks  = ((blockMask  >> sec) & 1u) != 0;
    bool crouchBlocks = ((crouchMask >> sec) & 1u) != 0;

    if (crouchBlocks && !standBlocks)
    {
        // Waist-high sill/sandbag/crate (even next to a side/back wall):
        // ideal standing fire over crouch cover.
        bonus += kCoverLowSillBonus;
    }
    else if (standBlocks)
    {
        int adjL = (sec + sectorCount - 1) % sectorCount;
        int adjR = (sec + 1) % sectorCount;
        bool openL = ((blockMask >> adjL) & 1u) == 0;
        bool openR = ((blockMask >> adjR) & 1u) == 0;
        if (openL || openR)
        {
            // Corner/doorway cover: hard wall on threat bearing with an open
            // adjacent firing lane for leaning/stepping out.
            bonus += kCoverCornerPeekBonus;
        }
    }

    // Mild lateral flank preference: reward stepping sideways off the direct
    // bot<->threat axis rather than retreating straight backward.
    float tx = threatX - botX;
    float ty = threatY - botY;
    float cx = candX - botX;
    float cy = candY - botY;
    float tLenSq = tx * tx + ty * ty;
    float cLenSq = cx * cx + cy * cy;
    if (tLenSq > 16.0f && cLenSq > 64.0f * 64.0f)
    {
        float cosAng = (tx * cx + ty * cy) / sqrtf(tLenSq * cLenSq);
        // Lateral sector: roughly 55..115 deg from threat line (-0.42 .. +0.57)
        if (cosAng >= -0.45f && cosAng <= 0.55f)
            bonus += kCoverLateralFlankBonus;
    }

    return bonus;
}

} // namespace tactical_geo

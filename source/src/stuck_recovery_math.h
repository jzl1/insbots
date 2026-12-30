// ============================================================================
// stuck_recovery_math.h - pure, SDK-free decision helpers for stuck detection,
// body-nocollide recovery, doorway choke progress, and moving-target tracking.
// ============================================================================
#ifndef INSBOTS_STUCK_RECOVERY_MATH_H
#define INSBOTS_STUCK_RECOVERY_MATH_H

// Effective 0.5s progress threshold (inches) scaled for intentional slowdowns
// (water drag, crouching, ironsights ADS, or throttled movement input). Keeps
// a non-zero floor (3u = 6 u/s) so a genuinely wedged bot still triggers
// stuck recovery.
inline float StuckEffectiveDist(float baseDist, bool inWater,
                                bool ducking, bool ads,
                                float cmdSpeed, float maxMoveSpeed)
{
    float d = baseDist > 0.0f ? baseDist : 16.0f;
    if (inWater) d *= 0.50f;
    if (ducking) d *= 0.45f;
    if (ads)     d *= 0.45f;
    if (maxMoveSpeed > 1.0f && cmdSpeed >= 0.0f && cmdSpeed < maxMoveSpeed)
    {
        float ratio = cmdSpeed / maxMoveSpeed;
        if (ratio < 0.25f) ratio = 0.25f;
        d *= ratio;
    }
    if (d < 3.0f) d = 3.0f;
    return d;
}

// True when a doorway choke progress timer was left armed across a pause
// (combat stop, hold, grenade, classic-mode switch, or curtime reset).
inline bool ChokeProgressIsStale(float progressTime, float lastTick,
                                 float now, float staleGap = 0.35f)
{
    if (progressTime <= 0.0f) return false;
    if (lastTick <= 0.0f) return true;
    if (now < lastTick) return true;
    return (now - lastTick) > staleGap;
}

// True when the doorway leader has made meaningful forward or corner-clearing
// progress relative to its anchor position. Backward motion during an
// intentional backoff window never counts as clearing the doorway.
inline bool ChokeProgressMade(float dx, float dy,
                              float laneFwdX, float laneFwdY,
                              bool inBackoff)
{
    float fwdProg = dx * laneFwdX + dy * laneFwdY;
    if (fwdProg >= 16.0f) return true;
    if (!inBackoff && fwdProg >= 0.0f && (dx * dx + dy * dy) >= 24.0f * 24.0f)
        return true;
    return false;
}

// True when the tracked nav destination has moved far enough from the anchored
// point used to compute m_bestDist (or m_bestDist has not been baselined yet)
// that m_bestDist must be re-baselined. Catches moving targets (squad leaders,
// chased enemies) that shift < 24u per tick but > 24u cumulatively.
inline bool NavDestAnchorNeedsRebaseline(float tx, float ty, float tz,
                                         float ax, float ay, float az,
                                         bool includeZ, float bestDist,
                                         float threshold = 24.0f)
{
    if (bestDist > 1e30f) return true;
    float dx = tx - ax;
    float dy = ty - ay;
    float distSq = dx * dx + dy * dy;
    if (includeZ)
    {
        float dz = tz - az;
        distSq += dz * dz;
    }
    return distSq > threshold * threshold;
}

// Body-recovery cancellation/pause/escape predicates. All preserve ladder
// recovery and expired spawn-nocollide overlap drain (spawnExpired == true).
inline bool BodyNoCollideShouldCancelOnStop(bool wantsToMove, bool isLadder,
                                            bool spawnExpired, bool hullOverlaps)
{
    return !wantsToMove && !isLadder && !spawnExpired && !hullOverlaps;
}

inline bool BodyNoCollideShouldPauseOnStop(bool wantsToMove, bool isLadder,
                                           bool spawnExpired, bool hullOverlaps)
{
    return !wantsToMove && !isLadder && !spawnExpired && hullOverlaps;
}

inline bool BodyNoCollideEscaped(float movedFromStart, bool isLadder,
                                 bool spawnExpired, bool hullOverlaps)
{
    return !isLadder && !spawnExpired && !hullOverlaps && movedFromStart >= 48.0f;
}

inline bool BodyNoCollideBlockerCleared(bool isLadder, bool spawnExpired,
                                        bool hullOverlaps, bool blockerFound,
                                        float movedFromStart, float curSpeed)
{
    return !isLadder && !spawnExpired && !hullOverlaps && !blockerFound
        && (movedFromStart >= 24.0f || curSpeed >= 40.0f);
}

// Unified arrival and retention predicate for cover spots. Keeping retention
// and arrival on the exact same XY/Z thresholds eliminates the 40u-44u dead
// band where retention kept extending a spot the bot could not arrive at, and
// prevents multi-story spots directly above/below from counting as arrived.
static const float kCoverArrivalXY = 40.0f;
static const float kCoverArrivalMaxDZ = 48.0f;

inline bool CoverSpotArrived(float px, float py, float pz,
                             float sx, float sy, float sz,
                             float maxXY = kCoverArrivalXY,
                             float maxDZ = kCoverArrivalMaxDZ)
{
    float dz = pz - sz;
    if (dz < 0.0f) dz = -dz;
    if (dz > maxDZ) return false;
    float dx = px - sx;
    float dy = py - sy;
    return (dx * dx + dy * dy) <= maxXY * maxXY;
}

// Generic terrain unstuck jiggle only applies while the bot actually intends
// to move. Any intentional stop (combat stop, open-field crouch fallback,
// objective hold, overwatch perch, reload hold, arrived cover) suppresses and
// cancels leftover en-route jiggle instead of finishing <= 0.9s of forced
// jump/strafe out of position.
inline bool ShouldRunUnstuckJiggle(bool wantsToMove, bool spawnNoCollideActive,
                                   bool spawnNoCollideExpired,
                                   bool hasBodyNoCollide,
                                   bool traversingLadder,
                                   float now, float unstuckUntil,
                                   bool doorYieldActive,
                                   bool doorwayRecoveryOwnsMove)
{
    if (!wantsToMove) return false;
    if (spawnNoCollideActive && !spawnNoCollideExpired) return false;
    if (hasBodyNoCollide || traversingLadder) return false;
    if (now >= unstuckUntil) return false;
    if (doorYieldActive || doorwayRecoveryOwnsMove) return false;
    return true;
}

#endif // INSBOTS_STUCK_RECOVERY_MATH_H

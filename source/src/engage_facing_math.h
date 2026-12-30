// ============================================================================
// engage_facing_math.h - Pure, engine-free math and policy helpers for keeping
// bots facing their engagement direction during small side/back movements.
//
// No Source SDK headers required so unit tests can include this standalone on
// both Windows MSVC x86 and Linux g++ -m32.
// ============================================================================
#ifndef INSBOTS_ENGAGE_FACING_MATH_H
#define INSBOTS_ENGAGE_FACING_MATH_H

#include <math.h>

namespace engage_facing {

static const float kPi = 3.14159265f;
static const float kDegToRad = 3.14159265f / 180.0f;
static const float kRadToDeg = 180.0f / 3.14159265f;
static const float kMinTrackXY = 32.0f;
static const float kDefaultMaxPitchAbs = 35.0f;

enum FacingMode
{
    FACING_NONE = 0,        // normal forward-facing navigation (SmoothNavTurn / SteerToPoint)
    FACING_ACTIVE_AIM = 1,  // combat aimer owns view; project movement via MoveAtWorldYaw
    FACING_LOCK_POINT = 2,  // smoothly track a 3D world engagement point while strafing/backing
    FACING_LOCK_VIEW = 3,   // preserve caller-supplied view angles while strafing/backing
};

// Shortest signed angular difference (delta) normalized into (-180, 180].
// Returns 0 on NaN/Inf so bad angles can never wedge a loop or poison view.
inline float WrapAngleDelta(float delta)
{
    if (delta != delta) return 0.0f; // NaN
    float d = fmodf(delta, 360.0f);
    if (d != d) return 0.0f;
    if (d > 180.0f) d -= 360.0f;
    if (d <= -180.0f) d += 360.0f;
    return d;
}

// Normalize a yaw angle into [0, 360).
inline float WrapYaw360(float yaw)
{
    if (yaw != yaw) return 0.0f;
    float y = fmodf(yaw, 360.0f);
    if (y != y) return 0.0f;
    if (y < 0.0f) y += 360.0f;
    return y;
}

// Decide whether MoveToward should preserve/track an engagement direction and
// project motion via MoveAtWorldYaw instead of turning the camera forward.
//
// Rules:
//  - Ladder traversal always yields (FACING_NONE) so Source can attach/climb.
//  - Active combat aim (aimingAtEnemy) always holds (FACING_ACTIVE_AIM),
//    regardless of move distance.
//  - Explicit 3D point lock (e.g. covering-fire occlusion sidestep) holds
//    (FACING_LOCK_POINT) while moveDistXY <= maxDistXY.
//  - Recent in-range engagement holds (FACING_LOCK_POINT) while within
//    holdWindowSec and moveDistXY <= maxDistXY.
//  - Explicit view lock (e.g. squad anti-boxing sidestep facing leader/guard)
//    holds (FACING_LOCK_VIEW) while moveDistXY <= maxDistXY (or maxDistXY <= 0
//    still honors explicit short sidestep locks when moveDistXY <= 280u).
inline int DecideMoveFacingMode(bool aimingAtEnemy,
                                bool onLadder,
                                bool explicitViewLock,
                                bool hasExplicitPoint,
                                bool hasRecentEngage,
                                float now,
                                float lastEngageTime,
                                float holdWindowSec,
                                float moveDistXY,
                                float maxDistXY)
{
    if (onLadder)
        return FACING_NONE;

    if (aimingAtEnemy)
        return FACING_ACTIVE_AIM;

    if (hasExplicitPoint && maxDistXY > 0.0f && moveDistXY <= maxDistXY)
        return FACING_LOCK_POINT;

    if (hasRecentEngage && holdWindowSec > 0.0f && maxDistXY > 0.0f
        && moveDistXY <= maxDistXY
        && now >= lastEngageTime
        && (now - lastEngageTime) <= holdWindowSec)
    {
        return FACING_LOCK_POINT;
    }

    if (explicitViewLock)
    {
        float cap = (maxDistXY > 0.0f) ? maxDistXY : 280.0f;
        if (moveDistXY <= cap)
            return FACING_LOCK_VIEW;
    }

    return FACING_NONE;
}

// Smoothly step (curYaw, curPitch) toward a 3D world point (targetX/Y/Z) from
// (eyeX/Y/Z), rate-limited by maxStepDeg per tick and clamped in pitch to
// [-maxPitchAbs, +maxPitchAbs]. Inside kMinTrackXY (32u XY) of the target,
// yaw is preserved to prevent spin when stepping across the last-known point.
inline void ComputeEngageFacingAngles(float eyeX, float eyeY, float eyeZ,
                                      float targetX, float targetY, float targetZ,
                                      float curYaw, float curPitch,
                                      float maxStepDeg, float maxPitchAbs,
                                      float &outYaw, float &outPitch)
{
    if (maxStepDeg < 0.0f) maxStepDeg = 0.0f;
    if (maxPitchAbs < 0.0f) maxPitchAbs = 0.0f;
    if (maxPitchAbs > 89.0f) maxPitchAbs = 89.0f;

    float dx = targetX - eyeX;
    float dy = targetY - eyeY;
    float dz = targetZ - eyeZ;
    float xySq = dx * dx + dy * dy;

    if (xySq < kMinTrackXY * kMinTrackXY)
    {
        outYaw = curYaw;
        float p = curPitch;
        if (p > maxPitchAbs) p = maxPitchAbs;
        else if (p < -maxPitchAbs) p = -maxPitchAbs;
        outPitch = p;
        return;
    }

    float hyp = sqrtf(xySq);
    float wantYaw = atan2f(dy, dx) * kRadToDeg;
    float wantPitch = -atan2f(dz, hyp) * kRadToDeg;
    if (wantPitch > maxPitchAbs) wantPitch = maxPitchAbs;
    else if (wantPitch < -maxPitchAbs) wantPitch = -maxPitchAbs;

    float dyaw = WrapAngleDelta(wantYaw - curYaw);
    if (dyaw > maxStepDeg) dyaw = maxStepDeg;
    else if (dyaw < -maxStepDeg) dyaw = -maxStepDeg;

    float dpitch = wantPitch - curPitch;
    if (dpitch != dpitch) dpitch = 0.0f;
    if (dpitch > maxStepDeg) dpitch = maxStepDeg;
    else if (dpitch < -maxStepDeg) dpitch = -maxStepDeg;

    outYaw = curYaw + dyaw;
    outPitch = curPitch + dpitch;
    if (outPitch > maxPitchAbs) outPitch = maxPitchAbs;
    else if (outPitch < -maxPitchAbs) outPitch = -maxPitchAbs;
}

// Project a desired world-space movement yaw into Source's view-relative
// (forwardmove, sidemove) pair. Matches MoveAtWorldYaw in bot_steer.cpp.
inline void ProjectMoveAtWorldYaw(float worldYawDeg, float viewYawDeg,
                                  float speed, float &outFwd, float &outSide)
{
    float rel = (worldYawDeg - viewYawDeg) * kDegToRad;
    outFwd  =  cosf(rel) * speed;
    outSide = -sinf(rel) * speed;
}

// When holding an engagement view while strafing or backing up (> 35 deg off
// camera forward), DoorAhead(view.y) alone misses closed doors along the actual
// movement vector. Return true when the caller should also probe moveYaw.
inline bool ShouldCheckMoveDoorYaw(bool holdingView,
                                   float moveYawDeg,
                                   float viewYawDeg)
{
    if (!holdingView) return false;
    return fabsf(WrapAngleDelta(moveYawDeg - viewYawDeg)) > 35.0f;
}

} // namespace engage_facing

#endif // INSBOTS_ENGAGE_FACING_MATH_H

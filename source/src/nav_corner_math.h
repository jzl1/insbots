// ============================================================================
// nav_corner_math.h - Pure, engine-free math and kinematic policy for path
// cornering, doorway alignment, sprint modulation, and vector-steered turns.
//
// Grounded in INS:MIC server physics (server_i486.so / server.dll):
//   - Human sprint sensitivity reduction is client-side only; bots have no
//     server-side turn-rate clamp.
//   - CINSGameMovement::IsSideMoveAllowed() hard-zeroes mv->m_flSideMove while
//     IsSprinting() is true (when INS_IN_FORWARD is not set). Therefore sprint
//     is only permitted when moving straight and aligned; whenever turning or
//     laterally centering into a doorway, sprint must drop so sidemove works.
//   - Ground physics runs sv_friction=4, sv_accelerate=6, sv_maxspeed=320, so
//     stopping/redirecting from sprint takes ~0.35s (~70-80u braking distance).
//
// No Source SDK headers required so unit tests can include this standalone on
// both Windows MSVC x86 and Linux g++ -m32.
// ============================================================================
#ifndef INSBOTS_NAV_CORNER_MATH_H
#define INSBOTS_NAV_CORNER_MATH_H

#include <math.h>

namespace nav_corner {

static const float kPi                 = 3.14159265f;
static const float kDegToRad           = 3.14159265f / 180.0f;
static const float kRadToDeg           = 180.0f / 3.14159265f;

// Curvature lookahead & chord-smoothing parameters.
// Using 64u/80u chords prevents 25u square NAV-tile diagonal staircases from
// registering as 90-degree corners while detecting true bends accurately.
static const float kCornerLookaheadDist    = 220.0f;
static const float kChordBeforeDist        = 64.0f;
static const float kChordAfterDist         = 80.0f;
static const float kMinChordLen            = 12.0f;
// Corridor half-width tolerance for simplifying 25u NAV-grid staircases before
// measuring bends: a 25u diagonal tooth deviates by 25/sqrt(2) = 17.68u < 18.5u,
// so grid staircases collapse to straight lines while real corners stay sharp.
static const float kGridSimplifyEps        = 18.5f;

// Corner braking & sprint thresholds.
static const float kGentleTurnDeg          = 30.0f;
static const float kSprintDropUpcomingDeg  = 40.0f;
static const float kSprintDropImmediateDeg = 25.0f;
static const float kSprintAlignGuardDeg    = 15.0f;
static const float kMinCornerSpeedScale    = 0.42f;

// Doorway alignment thresholds.
static const float kDoorwayControlDist     = 180.0f;
static const float kDoorwaySprintMaxAngDeg = 22.0f;
static const float kDoorwaySprintExitDeg   = 35.0f;
static const float kDoorwayMinSafeLat      = 8.0f;
static const float kDoorwayHullHalfPad     = 18.0f;
static const float kDoorwayApronMinAngDeg  = 40.0f;
static const float kDoorwayApronMinDist    = 52.0f;
static const float kDoorwayApronMaxDist    = 36.0f;

// Consistent, responsive camera turn rates (deg/s). Never slows down on brake.
static const float kTurnRateStraightDegPerSec = 720.0f;
static const float kTurnRateCornerDegPerSec   = 540.0f;

struct Point2D
{
    float x;
    float y;
};

struct NavCornerInput
{
    float curViewYaw;
    float moveYaw;
    float upcomingTurnDeg;
    float upcomingTurnDist;

    bool  hasDoorway;
    float doorwayDist;
    float doorwayHalfSpan;
    float doorwayCrossTrack;       // |lateral offset from portal centerline|
    float doorwayApproachAngDeg;   // angle between (portal - pos) and portalNormal
    float doorwayExitTurnDeg;      // angle between portalNormal and post-portal path
    bool  doorwayClear;
    bool  doorwayBlockedContext;   // teammate ahead, chained door, or CQB threat
    bool  doorwaySprintCvar;       // insbot_doorway_sprint
};

struct NavCornerOutput
{
    bool  allowSprint;
    float speedScale;              // [kMinCornerSpeedScale .. 1.0]
    bool  brakingForCorner;
    bool  doorwayAligned;
    float immediateTurnDeg;
};

// Shortest signed angular difference normalized into (-180, 180]. NaN-safe.
inline float WrapAngleDeg(float delta)
{
    if (delta != delta) return 0.0f;
    float d = fmodf(delta, 360.0f);
    if (d != d) return 0.0f;
    if (d > 180.0f) d -= 360.0f;
    if (d <= -180.0f) d += 360.0f;
    return d;
}

// Normalize a yaw angle into [0, 360). NaN-safe.
inline float WrapYaw360(float yaw)
{
    if (yaw != yaw) return 0.0f;
    float y = fmodf(yaw, 360.0f);
    if (y != y) return 0.0f;
    if (y < 0.0f) y += 360.0f;
    return y;
}

// Braking onset distance as a function of upcoming bend angle (degrees).
// 30 deg -> 60u, 90 deg -> 140u, 120+ deg -> 180u.
inline float CornerBrakeDist(float turnDeg)
{
    if (turnDeg <= kGentleTurnDeg) return 0.0f;
    float clamped = turnDeg > 120.0f ? 120.0f : turnDeg;
    return 60.0f + (clamped - kGentleTurnDeg) * (120.0f / 90.0f);
}

// Target speed fraction at the apex of a corner of angle turnDeg.
// 30 deg -> 1.0, 60 deg -> ~0.72, 90 deg -> ~0.55, 135+ deg -> 0.42.
inline float CornerApexSpeedScale(float turnDeg)
{
    if (turnDeg <= kGentleTurnDeg) return 1.0f;
    if (turnDeg >= 135.0f) return kMinCornerSpeedScale;
    float t = (turnDeg - kGentleTurnDeg) / (135.0f - kGentleTurnDeg);
    // Smooth concave curve: faster falloff for moderate turns, floors at 0.42.
    float scale = 1.0f - (1.0f - kMinCornerSpeedScale) * sqrtf(t);
    if (scale < kMinCornerSpeedScale) scale = kMinCornerSpeedScale;
    if (scale > 1.0f) scale = 1.0f;
    return scale;
}

// Speed scale required at distance distToTurn before a bend of angle turnDeg.
inline float CornerSpeedScaleAtDist(float turnDeg, float distToTurn)
{
    float brakeDist = CornerBrakeDist(turnDeg);
    if (brakeDist <= 0.0f || distToTurn >= brakeDist) return 1.0f;
    float prox = distToTurn <= 0.0f ? 1.0f : (brakeDist - distToTurn) / brakeDist;
    float apex = CornerApexSpeedScale(turnDeg);
    return 1.0f - prox * (1.0f - apex);
}

// Sample a point at arc-length s along a polyline of n vertices with precomputed
// cumulative arc-lengths cumLen[0..n-1].
inline Point2D SamplePolyline(const Point2D *pts, const float *cumLen, int n, float s)
{
    if (n <= 0) { Point2D z = { 0.0f, 0.0f }; return z; }
    if (n == 1 || s <= 0.0f) return pts[0];
    if (s >= cumLen[n - 1]) return pts[n - 1];

    for (int i = 1; i < n; i++)
    {
        if (s <= cumLen[i])
        {
            float segLen = cumLen[i] - cumLen[i - 1];
            float t = segLen > 1e-4f ? (s - cumLen[i - 1]) / segLen : 0.0f;
            Point2D out;
            out.x = pts[i - 1].x + (pts[i].x - pts[i - 1].x) * t;
            out.y = pts[i - 1].y + (pts[i].y - pts[i - 1].y) * t;
            return out;
        }
    }
    return pts[n - 1];
}

// Perpendicular distance from point P to segment AB.
inline float PointToSegmentDist(const Point2D &p, const Point2D &a, const Point2D &b)
{
    float abX = b.x - a.x;
    float abY = b.y - a.y;
    float lenSq = abX * abX + abY * abY;
    if (lenSq < 1e-4f)
    {
        float dx = p.x - a.x, dy = p.y - a.y;
        return sqrtf(dx * dx + dy * dy);
    }
    float t = ((p.x - a.x) * abX + (p.y - a.y) * abY) / lenSq;
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    float projX = a.x + abX * t;
    float projY = a.y + abY * t;
    float dx = p.x - projX;
    float dy = p.y - projY;
    return sqrtf(dx * dx + dy * dy);
}

// Iterative Douglas-Peucker simplification on a small polyline (n <= 17).
// Collapses 25u grid diagonal staircases into straight chords while preserving
// genuine corners and their exact vertex positions.
inline int SimplifyPolyline(const Point2D *inPts, int inCount, float eps,
                            Point2D *outPts)
{
    if (inCount <= 2)
    {
        for (int i = 0; i < inCount; i++) outPts[i] = inPts[i];
        return inCount;
    }

    bool keep[20];
    for (int i = 0; i < inCount; i++) keep[i] = false;
    keep[0] = true;
    keep[inCount - 1] = true;

    int stackLo[20], stackHi[20];
    int sp = 0;
    stackLo[sp] = 0;
    stackHi[sp] = inCount - 1;
    sp++;

    while (sp > 0)
    {
        sp--;
        int lo = stackLo[sp];
        int hi = stackHi[sp];
        if (hi <= lo + 1) continue;

        float maxDist = -1.0f;
        int bestIdx = -1;
        for (int i = lo + 1; i < hi; i++)
        {
            float d = PointToSegmentDist(inPts[i], inPts[lo], inPts[hi]);
            if (d > maxDist)
            {
                maxDist = d;
                bestIdx = i;
            }
        }
        if (bestIdx > lo && maxDist > eps)
        {
            keep[bestIdx] = true;
            if (sp < 18) { stackLo[sp] = lo; stackHi[sp] = bestIdx; sp++; }
            if (sp < 18) { stackLo[sp] = bestIdx; stackHi[sp] = hi; sp++; }
        }
    }

    int outCount = 0;
    for (int i = 0; i < inCount; i++)
        if (keep[i]) outPts[outCount++] = inPts[i];
    return outCount;
}

// Measure macro path curvature along (pos -> wp[0] -> wp[1] -> ...) up to
// kCornerLookaheadDist using corridor-simplified polyline vertices.
// Selects the vertex that demands the strongest speed reduction (most urgent
// braking) so a minor near wiggle cannot shadow a sharp bend right behind it.
inline void ComputePathCurvature(float posX, float posY,
                                 const Point2D *wps, int wpCount,
                                 float &outTurnDeg, float &outDistToTurn)
{
    outTurnDeg = 0.0f;
    outDistToTurn = kCornerLookaheadDist;
    if (!wps || wpCount < 2) return;

    const int kMaxPoly = 17; // pos + up to 16 waypoints
    Point2D rawPoly[kMaxPoly];
    int rawN = 0;
    float rawCum = 0.0f;

    rawPoly[rawN].x = posX;
    rawPoly[rawN].y = posY;
    rawN++;

    for (int i = 0; i < wpCount && rawN < kMaxPoly; i++)
    {
        float dx = wps[i].x - rawPoly[rawN - 1].x;
        float dy = wps[i].y - rawPoly[rawN - 1].y;
        float seg = sqrtf(dx * dx + dy * dy);
        if (seg < 1.0f) continue;
        rawPoly[rawN] = wps[i];
        rawCum += seg;
        rawN++;
        if (rawCum > kCornerLookaheadDist + kChordAfterDist + 32.0f)
            break;
    }

    if (rawN < 3) return;

    Point2D poly[kMaxPoly];
    int n = SimplifyPolyline(rawPoly, rawN, kGridSimplifyEps, poly);
    if (n < 3) return;

    float cumLen[kMaxPoly];
    cumLen[0] = 0.0f;
    for (int i = 1; i < n; i++)
    {
        float dx = poly[i].x - poly[i - 1].x;
        float dy = poly[i].y - poly[i - 1].y;
        cumLen[i] = cumLen[i - 1] + sqrtf(dx * dx + dy * dy);
    }

    float bestScale = 1.01f;
    float bestTurn = 0.0f;
    float bestDist = kCornerLookaheadDist;

    for (int k = 1; k < n - 1; k++)
    {
        float sk = cumLen[k];
        if (sk > kCornerLookaheadDist) break;

        float sBefore = sk - kChordBeforeDist;
        if (sBefore < 0.0f) sBefore = 0.0f;
        float sAfter = sk + kChordAfterDist;
        if (sAfter > cumLen[n - 1]) sAfter = cumLen[n - 1];

        Point2D before = SamplePolyline(poly, cumLen, n, sBefore);
        Point2D after  = SamplePolyline(poly, cumLen, n, sAfter);

        float inX = poly[k].x - before.x;
        float inY = poly[k].y - before.y;
        float outX = after.x - poly[k].x;
        float outY = after.y - poly[k].y;

        float inLen = sqrtf(inX * inX + inY * inY);
        float outLen = sqrtf(outX * outX + outY * outY);
        if (inLen < kMinChordLen || outLen < kMinChordLen) continue;

        float dot = (inX * outX + inY * outY) / (inLen * outLen);
        if (dot > 1.0f) dot = 1.0f;
        if (dot < -1.0f) dot = -1.0f;
        float angDeg = acosf(dot) * kRadToDeg;

        float scale = CornerSpeedScaleAtDist(angDeg, sk);
        bool moreUrgent = (scale < bestScale - 0.005f)
                       || (fabsf(scale - bestScale) <= 0.005f && angDeg > bestTurn);
        if (moreUrgent)
        {
            bestScale = scale;
            bestTurn = angDeg;
            bestDist = sk;
        }
    }

    outTurnDeg = bestTurn;
    outDistToTurn = bestDist;
}

// Compute the unified sprint & speed modulation decision for one MoveToward tick.
inline NavCornerOutput ComputeNavCornerControl(const NavCornerInput &in)
{
    NavCornerOutput out;
    out.allowSprint = true;
    out.speedScale = 1.0f;
    out.brakingForCorner = false;
    out.doorwayAligned = true;
    out.immediateTurnDeg = fabsf(WrapAngleDeg(in.moveYaw - in.curViewYaw));

    // 1. Immediate heading error: never sprint while turning sharply right now.
    if (out.immediateTurnDeg >= kSprintDropImmediateDeg)
    {
        out.allowSprint = false;
        out.brakingForCorner = true;
        float immScale = CornerApexSpeedScale(out.immediateTurnDeg);
        if (immScale < out.speedScale) out.speedScale = immScale;
    }

    // 2. Upcoming path curvature lookahead (applies to ALL corners, not just doorways).
    float brakeDist = CornerBrakeDist(in.upcomingTurnDeg);
    if (brakeDist > 0.0f && in.upcomingTurnDist < brakeDist)
    {
        float bendScale = CornerSpeedScaleAtDist(in.upcomingTurnDeg, in.upcomingTurnDist);
        if (bendScale < out.speedScale) out.speedScale = bendScale;
        if (in.upcomingTurnDeg >= kSprintDropUpcomingDeg)
        {
            out.allowSprint = false;
            out.brakingForCorner = true;
        }
    }

    // 3. Physical doorway / choke context within kDoorwayControlDist (180u).
    if (in.hasDoorway && in.doorwayDist <= kDoorwayControlDist)
    {
        float safeLat = in.doorwayHalfSpan - kDoorwayHullHalfPad;
        if (safeLat < kDoorwayMinSafeLat) safeLat = kDoorwayMinSafeLat;

        bool aligned = (in.doorwayApproachAngDeg <= kDoorwaySprintMaxAngDeg)
                    && (in.doorwayExitTurnDeg <= kDoorwaySprintExitDeg)
                    && (in.doorwayCrossTrack <= safeLat);
        out.doorwayAligned = aligned;

        if (!in.doorwaySprintCvar)
        {
            out.allowSprint = false;
        }

        if (!in.doorwayClear || in.doorwayBlockedContext)
        {
            out.allowSprint = false;
            out.brakingForCorner = true;
            if (out.speedScale > 0.72f) out.speedScale = 0.72f;
        }
        else if (!aligned)
        {
            // Dropping sprint restores INS:MIC sidemove so vector steering can
            // center the hull through the opening without clipping the jamb.
            out.allowSprint = false;
            out.brakingForCorner = true;
            float worstAng = in.doorwayApproachAngDeg > in.doorwayExitTurnDeg
                           ? in.doorwayApproachAngDeg : in.doorwayExitTurnDeg;
            if (worstAng < 40.0f) worstAng = 40.0f;
            float doorScale = CornerSpeedScaleAtDist(worstAng, in.doorwayDist);
            if (doorScale > 0.75f && in.doorwayDist < 120.0f)
                doorScale = 0.75f;
            if (doorScale < out.speedScale) out.speedScale = doorScale;
        }
    }

    if (out.speedScale < kMinCornerSpeedScale) out.speedScale = kMinCornerSpeedScale;
    if (out.speedScale > 1.0f) out.speedScale = 1.0f;
    return out;
}

// Compute a short, safe doorway approach target when entering a narrow opening
// from a steep side angle (> 40 deg) and still outside 52u. Inside 52u or when
// already aligned, returns the physical portal center directly so the bot
// never runs parallel to the jamb.
inline bool ComputeDoorwayApproachPoint(float posX, float posY,
                                        float centerX, float centerY,
                                        float normalX, float normalY,
                                        float approachAngDeg,
                                        float distToPortal,
                                        bool hasLosToApron,
                                        float &outX, float &outY)
{
    if (!hasLosToApron
        || approachAngDeg <= kDoorwayApronMinAngDeg
        || distToPortal <= kDoorwayApronMinDist)
    {
        outX = centerX;
        outY = centerY;
        return false;
    }

    // Check that the bot is still on the near side of the portal plane.
    float signedSide = (posX - centerX) * normalX + (posY - centerY) * normalY;
    if (signedSide >= -12.0f)
    {
        outX = centerX;
        outY = centerY;
        return false;
    }

    float apron = distToPortal * 0.35f;
    if (apron > kDoorwayApronMaxDist) apron = kDoorwayApronMaxDist;
    if (apron < 20.0f) apron = 20.0f;

    outX = centerX - normalX * apron;
    outY = centerY - normalY * apron;
    return true;
}

// Unified navigation steering & view update (replaces SmoothNavTurn + post-turn
// doorway runway override).
//
// Key invariants:
//  1. Camera turn rate NEVER slows down when braking for a corner (540 deg/s
//     during corners/doorways, 720 deg/s when running straight).
//  2. While braking/turning (!allowSprint), ALWAYS vector-steers (MoveAtWorldYaw)
//     so the body cuts directly toward targetYaw while the head catches up.
//  3. While sprinting (allowSprint), if the post-step angle error still exceeds
//     kSprintAlignGuardDeg (15 deg), drops outAllowSprint and switches to vector
//     steering so INS:MIC's sprint sidemove-zeroing cannot cause a wide arc.
inline void ComputeNavSteerCmd(float targetYaw, float curViewYaw,
                               float speed, float dt,
                               bool allowSprint, bool isCornerOrDoorway,
                               float &outViewYaw, float &outFwd, float &outSide,
                               bool &outAllowSprint, float &outRemainingDeg)
{
    if (dt <= 0.0f) dt = 0.015f;
    float delta = WrapAngleDeg(targetYaw - curViewYaw);
    float absDelta = fabsf(delta);

    float turnRate = (allowSprint && !isCornerOrDoorway)
                   ? kTurnRateStraightDegPerSec
                   : kTurnRateCornerDegPerSec;
    float maxStep = turnRate * dt;

    float step = delta;
    if (step > maxStep) step = maxStep;
    else if (step < -maxStep) step = -maxStep;

    outViewYaw = WrapYaw360(curViewYaw + step);
    float remaining = WrapAngleDeg(targetYaw - outViewYaw);
    outRemainingDeg = fabsf(remaining);

    outAllowSprint = allowSprint;
    if (outAllowSprint && outRemainingDeg > kSprintAlignGuardDeg)
        outAllowSprint = false;

    if (outAllowSprint)
    {
        // Aligned straight sprint: INS:MIC zeroes sidemove anyway, so push pure fwd.
        outFwd = speed;
        outSide = 0.0f;
    }
    else
    {
        // Non-sprint corner/doorway turn: INS:MIC honors sidemove in full.
        // Steer the wish vector directly at targetYaw relative to outViewYaw
        // so momentum redirects immediately instead of arcing along old view.
        float relRad = remaining * kDegToRad;
        outFwd = cosf(relRad) * speed;
        outSide = -sinf(relRad) * speed;
    }

    (void)absDelta;
}

} // namespace nav_corner

#endif // INSBOTS_NAV_CORNER_MATH_H

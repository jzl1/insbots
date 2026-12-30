// ============================================================================
// nav_terrain_math.h - Pure, engine-free math helpers for uneven-ground NAV
// lookup, monotonic portal extension, landing Z validation, and slope arrival.
//
// No Source SDK headers required so unit tests can include this standalone on
// both Windows MSVC x86 and Linux g++ -m32.
// ============================================================================
#ifndef INSBOTS_NAV_TERRAIN_MATH_H
#define INSBOTS_NAV_TERRAIN_MATH_H

#include <math.h>

namespace nav_terrain {

// FindArea Z-acceptance bands:
//  - Strict pass matches Source's CNavMesh::GetNavArea (up to 5u above feet).
//  - Trough fallback (up to 20u above feet) catches displacement troughs,
//    curbs, and rubble dips where the player's feet sit slightly below the
//    NAV quad's 4-corner bilinear interpolation, while staying well below
//    stacked floors (typically >= 96u) and drop thresholds (>= 24u).
static const float kFindAreaStrictAboveZ  = 5.0f;
static const float kFindAreaTroughAboveZ  = 20.0f;
static const float kFindAreaMaxBelowZ     = 120.0f;

// General walkable surface membership tolerance (PositionOnAreaSurface).
static const float kSurfaceAreaZTol       = 20.0f;

// Extra upward hull-support margin on uneven ground for IsOnAreaLanding:
// a 32x32 standing bbox rests on the highest corner under the hull, whereas a
// center-point floor trace can hit a recess or lower stair tread up to ~10u
// deeper. Total margin stays strictly below NAV_EDGE_DROP's 24u threshold.
static const float kLandingUnevenMargin   = 10.0f;
static const float kLandingUnevenMaxCap   = 20.0f;

// Portal step-in extension geometry (AdvanceWaypoint).
static const float kPortalExtendRadius    = 40.0f;
static const float kPortalExtendStep      = 48.0f;
static const float kPortalPastLead        = 32.0f;

// MoveToward arrival Z gates:
//  - Strict gate (18u) always applies without NAV context.
//  - Uneven-ground gate (48u) applies when the bot is already on the same NAV
//    area as the target or within 20u of the NAV surface at (dest.x, dest.y),
//    keeping stacked stories (>= 96u) strictly separated.
static const float kArrivalStrictZ        = 18.0f;
static const float kArrivalSlopeMaxZ      = 48.0f;
static const float kArrivalNavSurfaceZ    = 20.0f;

// Source engine walkable slope threshold (cos(45 deg) ~= 0.707).
static const float kWalkableSlopeNormalZ  = 0.70f;

// Strict FindArea surface check (highest surface within [posZ - 120, posZ + 5]).
inline bool IsFindAreaStrictZ(float surfaceZ, float posZ)
{
    return surfaceZ <= posZ + kFindAreaStrictAboveZ
        && surfaceZ >= posZ - kFindAreaMaxBelowZ;
}

// Secondary trough fallback for FindArea when no strict surface contains the
// bot: accepts a surface slightly above the feet in (posZ + 5, posZ + 20].
// Callers should pick the LOWEST such surfaceZ (closest to posZ).
inline bool IsFindAreaTroughZ(float surfaceZ, float posZ)
{
    return surfaceZ > posZ + kFindAreaStrictAboveZ
        && surfaceZ <= posZ + kFindAreaTroughAboveZ;
}

// Monotonic portal step-in extension for AdvanceWaypoint.
//
// Previously, AdvanceWaypoint only stepped 48u into the destination area while
// distXY(pos, portal) < 40u. If the bot crossed the portal on bumpy terrain
// and passed 40u beyond it before the strict area check completed, the <40u
// condition turned FALSE and snapped the waypoint BACK to the portal behind
// the bot, producing back-and-forth shuffling.
//
// Now we also test signed progress past the portal plane along the direction
// into the destination area: once signedPast > 0, the waypoint ALWAYS remains
// ahead of the bot (step = max(48u, signedPast + 32u), clamped to the segment
// length toward destCenter).
inline bool ComputePortalStepExtension(float posX, float posY,
                                       float portalX, float portalY,
                                       float destCenterX, float destCenterY,
                                       float &outX, float &outY)
{
    float ix = destCenterX - portalX;
    float iy = destCenterY - portalY;
    float ilen = sqrtf(ix * ix + iy * iy);
    if (ilen <= 1.0f)
    {
        outX = portalX;
        outY = portalY;
        return false;
    }

    float ux = ix / ilen;
    float uy = iy / ilen;

    float relX = posX - portalX;
    float relY = posY - portalY;
    float distSq = relX * relX + relY * relY;
    float signedPast = relX * ux + relY * uy;

    if (distSq >= kPortalExtendRadius * kPortalExtendRadius && signedPast <= 0.0f)
    {
        outX = portalX;
        outY = portalY;
        return false;
    }

    float step = kPortalExtendStep;
    if (signedPast > 0.0f)
    {
        float leadStep = signedPast + kPortalPastLead;
        if (leadStep > step) step = leadStep;
    }
    if (step > ilen) step = ilen;

    outX = portalX + ux * step;
    outY = portalY + uy * step;
    return true;
}

// Hull-consistent landing Z test for IsOnAreaLanding.
// Accepts the normal symmetric trace check (|traceFloorZ - posZ| <= maxZDelta)
// as well as uneven-terrain hull support where the 32x32 player box stands on
// a higher bump/tread while the center-point trace hits a dip slightly below,
// provided both traceFloorZ and the NAV surface Z stay within the capped
// uneven margin (< 24u drop elevation so upper floors never clear early).
inline bool IsLandingSurfaceZValid(float posZ, float traceFloorZ,
                                   float navSurfaceZ, float maxZDelta)
{
    if (fabsf(traceFloorZ - posZ) <= maxZDelta)
        return true;

    float unevenCap = maxZDelta + kLandingUnevenMargin;
    if (unevenCap > kLandingUnevenMaxCap)
        unevenCap = kLandingUnevenMaxCap;

    if (posZ > traceFloorZ
        && (posZ - traceFloorZ) <= unevenCap
        && fabsf(navSurfaceZ - posZ) <= unevenCap)
    {
        return true;
    }

    return false;
}

// Uneven-ground-aware arrival Z eligibility for MoveToward.
// Keeps multi-story separation intact while preventing SteerToPoint 180-deg
// shuffling over sloped/rubble destinations whose logical Z (e.g. objective
// center or area center) differs from the local standing floor by > 18u.
inline bool IsMoveArrivalZEligible(float posZ, float destZ,
                                   bool onSameArea,
                                   bool hasDestNavZ, float destNavZ)
{
    float dz = fabsf(destZ - posZ);
    if (dz <= kArrivalStrictZ)
        return true;
    if (dz > kArrivalSlopeMaxZ)
        return false;
    if (onSameArea)
        return true;
    if (hasDestNavZ && fabsf(destNavZ - posZ) <= kArrivalNavSurfaceZ)
        return true;
    return false;
}

// True when a trace plane normal corresponds to a walkable slope rather than
// a blocking vertical wall.
inline bool IsWalkableSlopeHit(float normalZ)
{
    return normalZ >= kWalkableSlopeNormalZ;
}

} // namespace nav_terrain

#endif // INSBOTS_NAV_TERRAIN_MATH_H

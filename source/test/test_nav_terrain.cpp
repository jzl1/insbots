// ============================================================================
// test_nav_terrain.cpp - Standalone unit tests for nav_terrain_math.h.
// Compile (MSVC): cl /nologo /EHsc /W3 /I source/src source/test/test_nav_terrain.cpp
// Compile (GCC):  g++ -m32 -Wall -Wextra -I source/src source/test/test_nav_terrain.cpp -lm
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "nav_terrain_math.h"

using namespace nav_terrain;

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *name)
{
    if (cond) { g_pass++; }
    else { g_fail++; printf("FAIL: %s\n", name); }
}

static bool approx(float a, float b, float eps = 0.25f)
{
    return fabsf(a - b) <= eps;
}

static void TestFindAreaZ()
{
    // Flat ground and normal surfaces within [posZ - 120, posZ + 5]
    check(IsFindAreaStrictZ(100.0f, 100.0f), "strict: exact match");
    check(IsFindAreaStrictZ(105.0f, 100.0f), "strict: +5u boundary");
    check(IsFindAreaStrictZ(20.0f, 100.0f), "strict: -80u below");
    check(!IsFindAreaStrictZ(106.0f, 100.0f), "strict: +6u rejected");
    check(!IsFindAreaStrictZ(-30.0f, 100.0f), "strict: -130u too far below");

    // Displacement trough fallback: (posZ + 5, posZ + 20]
    check(!IsFindAreaTroughZ(105.0f, 100.0f), "trough: +5u belongs to strict");
    check(IsFindAreaTroughZ(106.0f, 100.0f), "trough: +6u displacement dip accepted");
    check(IsFindAreaTroughZ(115.0f, 100.0f), "trough: +15u rubble trough accepted");
    check(IsFindAreaTroughZ(120.0f, 100.0f), "trough: +20u upper boundary accepted");
    check(!IsFindAreaTroughZ(121.0f, 100.0f), "trough: +21u ledge rejected");
    check(!IsFindAreaTroughZ(200.0f, 100.0f), "trough: +100u upper floor rejected");
}

static void TestPortalStepExtension()
{
    // Portal at (0, 0), destination center at (100, 0)
    float ox = 0.0f, oy = 0.0f;

    // 1. Far before portal (-60, 0): do NOT extend yet
    check(!ComputePortalStepExtension(-60.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy),
          "far before portal: no extension");
    check(approx(ox, 0.0f) && approx(oy, 0.0f), "far before portal: target stays at portal");

    // 2. Approaching within 40u (-35, 0): extend 48u into destination
    check(ComputePortalStepExtension(-35.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy),
          "within 40u: extends into dest");
    check(approx(ox, 48.0f) && approx(oy, 0.0f), "within 40u: target at +48");

    // 3. Just past portal (+10, 0): still extends at least 48u ahead
    check(ComputePortalStepExtension(10.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy),
          "just past portal: extends");
    check(approx(ox, 48.0f), "just past portal: target at +48");

    // 4. Regression test for the old 40u snap-back bug!
    // At (+41, 0), radial dist from portal (0,0) is 41 >= 40, but bot has
    // ALREADY crossed into the destination. Target must stay ahead (41+32=73),
    // NEVER snap back to 0!
    check(ComputePortalStepExtension(41.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy),
          "41u past portal: stays extended (no snap-back)");
    check(ox > 41.0f && approx(ox, 73.0f), "41u past portal: leads forward to +73");

    // 5. Monotonic across sweep from +1u to +95u past portal
    float prevX = 48.0f;
    bool monotonic = true;
    for (int px = 1; px <= 95; px += 2)
    {
        bool ext = ComputePortalStepExtension((float)px, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy);
        if (!ext || ox < (float)px || ox < prevX - 0.01f || ox > 100.01f)
            monotonic = false;
        prevX = ox;
    }
    check(monotonic, "portal extension monotonic & always ahead from +1u to +95u");

    // 6. Clamps cleanly at destCenter when near/past center
    check(ComputePortalStepExtension(85.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, ox, oy),
          "85u past portal: clamped to center");
    check(approx(ox, 100.0f), "85u past portal: target == 100");

    // 7. Short area (destCenter only 20u past portal): clamps to 20u
    check(ComputePortalStepExtension(-10.0f, 0.0f, 0.0f, 0.0f, 20.0f, 0.0f, ox, oy),
          "short area: extends and clamps");
    check(approx(ox, 20.0f), "short area: clamped at +20");

    // 8. Degenerate coincident portal and center: no NaN, returns false
    check(!ComputePortalStepExtension(5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, ox, oy),
          "degenerate portal==center: returns false");
}

static void TestLandingSurfaceZ()
{
    // Exact or within maxZDelta=8u
    check(IsLandingSurfaceZValid(100.0f, 100.0f, 100.0f, 8.0f), "landing: exact");
    check(IsLandingSurfaceZValid(100.0f, 92.0f, 95.0f, 8.0f), "landing: -8u trace");
    check(IsLandingSurfaceZValid(100.0f, 108.0f, 100.0f, 8.0f), "landing: +8u trace");

    // Uneven rubble/stairs: 32x32 hull stands at z=100, center point trace dips
    // to 86 (-14u), NAV bilinear plane is at 92 (-8u) -> valid!
    check(IsLandingSurfaceZValid(100.0f, 86.0f, 92.0f, 8.0f),
          "landing: uneven hull support (-14u center trace, -8u navZ)");
    check(IsLandingSurfaceZValid(100.0f, 82.0f, 84.0f, 8.0f),
          "landing: uneven hull support at -18u cap");

    // Still standing on upper floor of a stacked drop (>= 24u above lower floor):
    // MUST remain false so upper floor never clears a drop early!
    check(!IsLandingSurfaceZValid(100.0f, 76.0f, 76.0f, 8.0f),
          "landing: 24u drop upper floor rejected");
    check(!IsLandingSurfaceZValid(100.0f, 40.0f, 40.0f, 8.0f),
          "landing: 60u drop upper floor rejected");
    // Center trace hits dip (-14u) but NAV surface is 30u below -> still on upper ledge!
    check(!IsLandingSurfaceZValid(100.0f, 86.0f, 70.0f, 8.0f),
          "landing: navZ 30u below rejected");
    // Feet below floor by 14u (e.g. under a ceiling/bridge): rejected!
    check(!IsLandingSurfaceZValid(100.0f, 114.0f, 114.0f, 8.0f),
          "landing: floor 14u above feet rejected");
}

static void TestMoveArrivalZ()
{
    // Strict <= 18u always eligible
    check(IsMoveArrivalZEligible(100.0f, 118.0f, false, false, 0.0f), "arrival: +18u strict ok");
    check(IsMoveArrivalZEligible(100.0f, 82.0f, false, false, 0.0f), "arrival: -18u strict ok");

    // Sloped objective/cover target: dest.z differs by 32u, but bot is on the same NAV area
    check(IsMoveArrivalZEligible(100.0f, 132.0f, true, false, 0.0f),
          "arrival: +32u same NAV area ok");
    check(IsMoveArrivalZEligible(100.0f, 68.0f, true, false, 0.0f),
          "arrival: -32u same NAV area ok");

    // Different adjacent tile on slope, but navZ at (dest.x, dest.y) is within 20u of pos.z
    check(IsMoveArrivalZEligible(100.0f, 135.0f, false, true, 115.0f),
          "arrival: +35u dest.z with destNavZ within 15u ok");

    // Multi-story safety: different floor 60u or 128u away MUST NOT latch
    check(!IsMoveArrivalZEligible(100.0f, 160.0f, true, true, 100.0f),
          "arrival: +60u exceeds 48u cap -> rejected");
    check(!IsMoveArrivalZEligible(100.0f, 228.0f, false, true, 228.0f),
          "arrival: +128u second story -> rejected");
    // 32u away vertically on a different area with distant navZ -> rejected
    check(!IsMoveArrivalZEligible(100.0f, 132.0f, false, true, 132.0f),
          "arrival: +32u different area and distant navZ -> rejected");
}

static void TestWalkableSlopeHit()
{
    check(IsWalkableSlopeHit(1.0f), "flat ground normalZ=1.0 walkable");
    check(IsWalkableSlopeHit(0.75f), "41-deg slope normalZ=0.75 walkable");
    check(IsWalkableSlopeHit(0.70f), "boundary normalZ=0.70 walkable");
    check(!IsWalkableSlopeHit(0.69f), "steep slope normalZ=0.69 not walkable");
    check(!IsWalkableSlopeHit(0.0f), "vertical wall normalZ=0.0 not walkable");
    check(!IsWalkableSlopeHit(-0.5f), "overhang normalZ=-0.5 not walkable");
}

int main()
{
    TestFindAreaZ();
    TestPortalStepExtension();
    TestLandingSurfaceZ();
    TestMoveArrivalZ();
    TestWalkableSlopeHit();

    printf("test_nav_terrain: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

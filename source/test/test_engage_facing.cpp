// ============================================================================
// test_engage_facing.cpp - Standalone unit tests for engage_facing_math.h.
// Compile (MSVC): cl /nologo /EHsc /W3 /I source/src source/test/test_engage_facing.cpp
// Compile (GCC):  g++ -m32 -Wall -Wextra -I source/src source/test/test_engage_facing.cpp -lm
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "engage_facing_math.h"

using namespace engage_facing;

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

static void TestWrapAngle()
{
    check(approx(WrapAngleDelta(10.0f), 10.0f), "wrap +10");
    check(approx(WrapAngleDelta(-10.0f), -10.0f), "wrap -10");
    check(approx(WrapAngleDelta(350.0f), -10.0f), "wrap 350 -> -10");
    check(approx(WrapAngleDelta(-350.0f), 10.0f), "wrap -350 -> +10");
    check(approx(WrapAngleDelta(190.0f), -170.0f), "wrap 190 -> -170");
    check(approx(WrapAngleDelta(-190.0f), 170.0f), "wrap -190 -> +170");
    check(approx(WrapAngleDelta(180.0f), 180.0f), "wrap +180");
    check(approx(WrapAngleDelta(-180.0f), 180.0f), "wrap -180 -> +180");
    float nanVal = 0.0f / (float)(g_fail); // NaN since g_fail == 0
    check(approx(WrapAngleDelta(nanVal), 0.0f), "wrap NaN -> 0");
    check(approx(WrapYaw360(-30.0f), 330.0f), "wrap360 -30 -> 330");
    check(approx(WrapYaw360(390.0f), 30.0f), "wrap360 390 -> 30");
    check(approx(WrapYaw360(nanVal), 0.0f), "wrap360 NaN -> 0");
}

static void TestDecideMoveFacingMode()
{
    // 1. Ladder always releases facing lock, even during active combat
    check(DecideMoveFacingMode(true, true, true, true, true,
                               10.0f, 9.5f, 3.0f, 50.0f, 280.0f) == FACING_NONE,
          "ladder releases active aim");
    check(DecideMoveFacingMode(false, true, false, false, true,
                               10.0f, 9.5f, 3.0f, 50.0f, 280.0f) == FACING_NONE,
          "ladder releases post-engage hold");

    // 2. Active combat aim always holds regardless of distance
    check(DecideMoveFacingMode(true, false, false, false, false,
                               10.0f, 0.0f, 3.0f, 1200.0f, 280.0f) == FACING_ACTIVE_AIM,
          "active aim holds beyond maxDist");
    check(DecideMoveFacingMode(true, false, false, false, false,
                               10.0f, 0.0f, 0.0f, 500.0f, 0.0f) == FACING_ACTIVE_AIM,
          "active aim holds even if post-engage cvars disabled");

    // 3. Explicit 3D point lock (covering-fire occlusion sidestep)
    check(DecideMoveFacingMode(false, false, false, true, false,
                               10.0f, 0.0f, 3.0f, 120.0f, 280.0f) == FACING_LOCK_POINT,
          "explicit point lock active within 280u");
    check(DecideMoveFacingMode(false, false, false, true, false,
                               10.0f, 0.0f, 3.0f, 280.0f, 280.0f) == FACING_LOCK_POINT,
          "explicit point lock inclusive at 280u");
    check(DecideMoveFacingMode(false, false, false, true, false,
                               10.0f, 0.0f, 3.0f, 281.0f, 280.0f) == FACING_NONE,
          "explicit point lock released past 280u");

    // 4. Recent in-range engagement 3.0s window
    check(DecideMoveFacingMode(false, false, false, false, true,
                               12.0f, 10.0f, 3.0f, 150.0f, 280.0f) == FACING_LOCK_POINT,
          "recent engage holds at 2.0s and 150u");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               13.0f, 10.0f, 3.0f, 280.0f, 280.0f) == FACING_LOCK_POINT,
          "recent engage inclusive at 3.0s and 280u");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               13.05f, 10.0f, 3.0f, 80.0f, 280.0f) == FACING_NONE,
          "recent engage expires past 3.0s");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               11.0f, 10.0f, 3.0f, 350.0f, 280.0f) == FACING_NONE,
          "recent engage releases for long transit (> 280u)");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               9.0f, 10.0f, 3.0f, 80.0f, 280.0f) == FACING_NONE,
          "recent engage rejects future timestamp (map reset safety)");
    check(DecideMoveFacingMode(false, false, false, false, false,
                               11.0f, 10.0f, 3.0f, 80.0f, 280.0f) == FACING_NONE,
          "no recent engage returns FACING_NONE");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               11.0f, 10.0f, 0.0f, 80.0f, 280.0f) == FACING_NONE,
          "holdWindow=0 disables post-engage hold");
    check(DecideMoveFacingMode(false, false, false, false, true,
                               11.0f, 10.0f, 3.0f, 80.0f, 0.0f) == FACING_NONE,
          "maxDist=0 disables post-engage hold");

    // 5. Explicit view lock (anti-boxing sidestep when no recent enemy)
    check(DecideMoveFacingMode(false, false, true, false, false,
                               20.0f, 0.0f, 3.0f, 70.0f, 280.0f) == FACING_LOCK_VIEW,
          "explicit view lock active on 70u sidestep");
    check(DecideMoveFacingMode(false, false, true, false, true,
                               11.0f, 10.0f, 3.0f, 70.0f, 280.0f) == FACING_LOCK_POINT,
          "recent engage outranks generic view lock on sidestep");
    check(DecideMoveFacingMode(false, false, true, false, false,
                               20.0f, 0.0f, 3.0f, 300.0f, 280.0f) == FACING_NONE,
          "explicit view lock released past maxDist");
    check(DecideMoveFacingMode(false, false, true, false, false,
                               20.0f, 0.0f, 0.0f, 70.0f, 0.0f) == FACING_LOCK_VIEW,
          "explicit view lock still works on 70u sidestep when post-engage cvars are 0");
}

static void TestComputeEngageFacingAngles()
{
    float yaw = 0.0f, pitch = 0.0f;

    // Straight +X level target
    ComputeEngageFacingAngles(0, 0, 64, 500, 0, 64, 0.0f, 0.0f, 10.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 0.0f) && approx(pitch, 0.0f), "level +X target holds 0/0");

    // Rate-limited smooth turn toward +Y (90 deg) from 0 deg with maxStep=5
    ComputeEngageFacingAngles(0, 0, 64, 0, 500, 64, 0.0f, 0.0f, 5.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 5.0f) && approx(pitch, 0.0f), "rate-limited yaw step +5");

    // Shortest-arc wrap across -180/+180: from +175 toward -175 (delta = +10)
    ComputeEngageFacingAngles(0, 0, 64, -500, -43.7f, 64, 175.0f, 0.0f, 4.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 179.0f), "shortest-arc wrap +175 -> +179 toward -175");

    // Rooftop bot looking down at street target (dz = -200 over 400u -> pitch ~ +26.57 deg)
    ComputeEngageFacingAngles(0, 0, 300, 400, 0, 100, 0.0f, 0.0f, 40.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 0.0f) && approx(pitch, 26.57f, 0.5f), "rooftop downward pitch tracked");

    // Extreme downward target clamped to +35 deg
    ComputeEngageFacingAngles(0, 0, 500, 100, 0, 0, 0.0f, 0.0f, 90.0f, 35.0f, yaw, pitch);
    check(approx(pitch, 35.0f), "downward pitch clamped to +35");

    // Extreme upward target clamped to -35 deg
    ComputeEngageFacingAngles(0, 0, 0, 100, 0, 500, 0.0f, 0.0f, 90.0f, 35.0f, yaw, pitch);
    check(approx(pitch, -35.0f), "upward pitch clamped to -35");

    // Lateral strafe: bot moves +100u along +Y while target stays at (400, 0, 64)
    // Angle to target is atan2(-100, 400) = -14.04 deg
    ComputeEngageFacingAngles(0, 100, 64, 400, 0, 64, 0.0f, 0.0f, 30.0f, 35.0f, yaw, pitch);
    check(approx(yaw, -14.04f, 0.5f), "lateral strafe tracks 3D target point");

    // Near-zero XY guard (< 32u): preserves current yaw instead of spinning
    ComputeEngageFacingAngles(100, 100, 64, 110, 105, 64, 123.0f, 10.0f, 90.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 123.0f) && approx(pitch, 10.0f), "near-zero XY preserves yaw");

    // Near-zero XY guard still clamps out-of-range pitch
    ComputeEngageFacingAngles(100, 100, 64, 110, 105, 64, 123.0f, 60.0f, 90.0f, 35.0f, yaw, pitch);
    check(approx(yaw, 123.0f) && approx(pitch, 35.0f), "near-zero XY clamps pitch");
}

static void TestProjectMoveAndDoorCheck()
{
    float fwd = 0.0f, side = 0.0f;

    // Facing 0 (+X), moving 0 (+X): pure forward
    ProjectMoveAtWorldYaw(0.0f, 0.0f, 400.0f, fwd, side);
    check(approx(fwd, 400.0f) && approx(side, 0.0f), "move forward");

    // Facing 0 (+X), moving 180 (-X): pure backpedal
    ProjectMoveAtWorldYaw(180.0f, 0.0f, 400.0f, fwd, side);
    check(approx(fwd, -400.0f) && approx(side, 0.0f), "backpedal facing enemy");

    // Facing 0 (+X), moving +90 (+Y = left): sidemove = -400
    ProjectMoveAtWorldYaw(90.0f, 0.0f, 400.0f, fwd, side);
    check(approx(fwd, 0.0f) && approx(side, -400.0f), "strafe left facing enemy");

    // Facing 0 (+X), moving -90 (-Y = right): sidemove = +400
    ProjectMoveAtWorldYaw(-90.0f, 0.0f, 400.0f, fwd, side);
    check(approx(fwd, 0.0f) && approx(side, 400.0f), "strafe right facing enemy");

    // Facing 90 (+Y), moving 180 (-X = left of +Y): sidemove = -400
    ProjectMoveAtWorldYaw(180.0f, 90.0f, 400.0f, fwd, side);
    check(approx(fwd, 0.0f) && approx(side, -400.0f), "strafe left when facing +Y");

    // DoorAhead move-yaw check
    check(!ShouldCheckMoveDoorYaw(false, 180.0f, 0.0f), "no door move-yaw check when not holding view");
    check(!ShouldCheckMoveDoorYaw(true, 20.0f, 0.0f), "no extra door check when moving nearly forward");
    check(ShouldCheckMoveDoorYaw(true, 90.0f, 0.0f), "door move-yaw check active when strafing");
    check(ShouldCheckMoveDoorYaw(true, 180.0f, 0.0f), "door move-yaw check active when backpedaling");
    check(ShouldCheckMoveDoorYaw(true, -170.0f, 175.0f) == false, "wrapped 15 deg diff does not trigger extra door check");
    check(ShouldCheckMoveDoorYaw(true, -120.0f, 175.0f) == true, "wrapped 65 deg diff triggers extra door check");
}

int main()
{
    TestWrapAngle();
    TestDecideMoveFacingMode();
    TestComputeEngageFacingAngles();
    TestProjectMoveAndDoorCheck();

    printf("test_engage_facing: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

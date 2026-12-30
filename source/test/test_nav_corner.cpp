// ============================================================================
// test_nav_corner.cpp - Standalone unit tests for nav_corner_math.h.
// Compile (MSVC): cl /nologo /EHsc /W3 /I source/src source/test/test_nav_corner.cpp
// Compile (GCC):  g++ -m32 -Wall -Wextra -I source/src source/test/test_nav_corner.cpp -lm
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "nav_corner_math.h"

using namespace nav_corner;

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *name)
{
    if (cond) { g_pass++; }
    else { g_fail++; printf("FAIL: %s\n", name); }
}

static bool approx(float a, float b, float eps = 0.5f)
{
    return fabsf(a - b) <= eps;
}

static NavCornerInput MakeStraightInput()
{
    NavCornerInput in;
    in.curViewYaw = 0.0f;
    in.moveYaw = 0.0f;
    in.upcomingTurnDeg = 0.0f;
    in.upcomingTurnDist = 220.0f;
    in.hasDoorway = false;
    in.doorwayDist = 999.0f;
    in.doorwayHalfSpan = 32.0f;
    in.doorwayCrossTrack = 0.0f;
    in.doorwayApproachAngDeg = 0.0f;
    in.doorwayExitTurnDeg = 0.0f;
    in.doorwayClear = true;
    in.doorwayBlockedContext = false;
    in.doorwaySprintCvar = true;
    return in;
}

static void TestPathCurvature()
{
    float turn = 0.0f, dist = 0.0f;

    // 1. Straight path -> 0 deg turn
    Point2D straight[3] = { { 80.0f, 0.0f }, { 160.0f, 0.0f }, { 240.0f, 0.0f } };
    ComputePathCurvature(0.0f, 0.0f, straight, 3, turn, dist);
    check(turn < 1.0f, "straight path -> ~0 deg");

    // 2. Real 90-degree corner at (80, 0)
    Point2D corner90[2] = { { 80.0f, 0.0f }, { 80.0f, 120.0f } };
    ComputePathCurvature(0.0f, 0.0f, corner90, 2, turn, dist);
    check(approx(turn, 90.0f, 1.0f), "real 90-deg corner detected as 90 deg");
    check(approx(dist, 80.0f, 1.0f), "real 90-deg corner distance == 80u");

    // 3. 90-degree corner built from 25u tiles
    Point2D tiled90[7] = {
        { 25.0f, 0.0f }, { 50.0f, 0.0f }, { 75.0f, 0.0f },
        { 75.0f, 25.0f }, { 75.0f, 50.0f }, { 75.0f, 75.0f }, { 75.0f, 100.0f }
    };
    ComputePathCurvature(0.0f, 0.0f, tiled90, 7, turn, dist);
    check(approx(turn, 90.0f, 1.5f), "25u tiled 90-deg corner detected as 90 deg");
    check(approx(dist, 75.0f, 1.5f), "25u tiled 90-deg corner distance == 75u");

    // 4. 25u open-terrain diagonal staircase (Sinjar-style): MUST NOT trigger
    // sharp-corner sprint drop (< 40 deg)
    Point2D diagStair[10] = {
        { 25.0f, 0.0f }, { 25.0f, 25.0f }, { 50.0f, 25.0f }, { 50.0f, 50.0f },
        { 75.0f, 50.0f }, { 75.0f, 75.0f }, { 100.0f, 75.0f }, { 100.0f, 100.0f },
        { 125.0f, 100.0f }, { 125.0f, 125.0f }
    };
    ComputePathCurvature(0.0f, 0.0f, diagStair, 10, turn, dist);
    check(turn < kSprintDropUpcomingDeg, "25u diagonal staircase does not trigger 40-deg sprint drop");

    // 5. Hairpin (150 deg) behind a gentle wiggle (32 deg): picks the hairpin!
    Point2D wiggleThenHairpin[3] = {
        { 40.0f, 0.0f },
        { 90.0f, 30.0f },
        { 20.0f, 65.0f }
    };
    ComputePathCurvature(0.0f, 0.0f, wiggleThenHairpin, 3, turn, dist);
    check(turn > 100.0f, "hairpin behind gentle wiggle wins urgency selection");

    // 6. Close corner (20u away) still detected cleanly
    Point2D close90[2] = { { 20.0f, 0.0f }, { 20.0f, 120.0f } };
    ComputePathCurvature(0.0f, 0.0f, close90, 2, turn, dist);
    check(approx(turn, 90.0f, 1.0f) && approx(dist, 20.0f, 1.0f),
          "close 20u 90-deg corner detected accurately");

    // 7. Distant corner beyond lookahead (> 220u): ignored until in range
    Point2D far90[2] = { { 260.0f, 0.0f }, { 260.0f, 120.0f } };
    ComputePathCurvature(0.0f, 0.0f, far90, 2, turn, dist);
    check(turn < 1.0f, "corner beyond 220u lookahead ignored");
}

static void TestCornerControl()
{
    // 1. Straight open ground -> full sprint, full speed
    NavCornerInput in = MakeStraightInput();
    NavCornerOutput out = ComputeNavCornerControl(in);
    check(out.allowSprint && approx(out.speedScale, 1.0f, 0.01f) && !out.brakingForCorner,
          "straight open ground: full sprint & 1.0 speed");

    // 2. Gentle 20-deg bend at 60u -> full sprint preserved
    in = MakeStraightInput();
    in.upcomingTurnDeg = 20.0f;
    in.upcomingTurnDist = 60.0f;
    out = ComputeNavCornerControl(in);
    check(out.allowSprint && approx(out.speedScale, 1.0f, 0.01f),
          "gentle 20-deg bend: full sprint preserved");

    // 3. Open-map 90-deg sharp corner at 100u (NOT a doorway!) -> drops sprint and slows down!
    in = MakeStraightInput();
    in.upcomingTurnDeg = 90.0f;
    in.upcomingTurnDist = 100.0f;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && out.brakingForCorner && out.speedScale < 0.90f && out.speedScale >= kMinCornerSpeedScale,
          "open-map 90-deg corner at 100u: drops sprint & brakes");

    // 4. Open-map 90-deg corner at 20u (right at apex) -> drops sprint & strong speed modulation
    in = MakeStraightInput();
    in.upcomingTurnDeg = 90.0f;
    in.upcomingTurnDist = 20.0f;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && out.speedScale < 0.65f && out.speedScale >= kMinCornerSpeedScale,
          "open-map 90-deg corner at 20u: strong apex slowdown");

    // 5. Immediate heading error >= 25 deg -> drops sprint immediately
    in = MakeStraightInput();
    in.curViewYaw = 0.0f;
    in.moveYaw = 45.0f;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && out.brakingForCorner && approx(out.immediateTurnDeg, 45.0f, 0.1f),
          "immediate 45-deg heading mismatch drops sprint");

    // 6. Straight, clear, aligned doorway with insbot_doorway_sprint=1 -> allows sprint!
    in = MakeStraightInput();
    in.hasDoorway = true;
    in.doorwayDist = 90.0f;
    in.doorwayHalfSpan = 24.0f;
    in.doorwayCrossTrack = 4.0f;
    in.doorwayApproachAngDeg = 8.0f;
    in.doorwayExitTurnDeg = 10.0f;
    in.doorwayClear = true;
    in.doorwayBlockedContext = false;
    in.doorwaySprintCvar = true;
    out = ComputeNavCornerControl(in);
    check(out.allowSprint && out.doorwayAligned && approx(out.speedScale, 1.0f, 0.01f),
          "straight clear aligned doorway allows sprint");

    // 7. Same doorway with insbot_doorway_sprint=0 -> drops sprint
    in.doorwaySprintCvar = false;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint, "doorway_sprint=0 suppresses sprint at doorway");

    // 8. Off-axis doorway approach (approachAng=35 deg) -> drops sprint so sidemove works!
    in = MakeStraightInput();
    in.hasDoorway = true;
    in.doorwayDist = 70.0f;
    in.doorwayHalfSpan = 24.0f;
    in.doorwayCrossTrack = 12.0f;
    in.doorwayApproachAngDeg = 35.0f;
    in.doorwayClear = true;
    in.doorwaySprintCvar = true;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && !out.doorwayAligned && out.speedScale <= 0.75f,
          "misaligned doorway drops sprint and brakes");

    // 9. Laterally offset from narrow doorway (crossTrack=16u > safeLat=8u) -> drops sprint!
    in = MakeStraightInput();
    in.hasDoorway = true;
    in.doorwayDist = 60.0f;
    in.doorwayHalfSpan = 24.0f;
    in.doorwayCrossTrack = 16.0f;
    in.doorwayApproachAngDeg = 10.0f;
    in.doorwayClear = true;
    in.doorwaySprintCvar = true;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && !out.doorwayAligned,
          "laterally offset doorway drops sprint so hull centers");

    // 10. Straight entry into doorway with immediate 80-deg turn right inside -> drops sprint!
    in = MakeStraightInput();
    in.hasDoorway = true;
    in.doorwayDist = 80.0f;
    in.doorwayHalfSpan = 24.0f;
    in.doorwayCrossTrack = 2.0f;
    in.doorwayApproachAngDeg = 5.0f;
    in.doorwayExitTurnDeg = 80.0f;
    in.doorwayClear = true;
    in.doorwaySprintCvar = true;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && !out.doorwayAligned,
          "sharp exit turn through doorway drops sprint");

    // 11. Blocked doorway (swing door / teammate / CQB threat) -> drops sprint and caps speed
    in = MakeStraightInput();
    in.hasDoorway = true;
    in.doorwayDist = 100.0f;
    in.doorwayClear = false;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && out.speedScale <= 0.72f, "closed door drops sprint & caps speed");

    in.doorwayClear = true;
    in.doorwayBlockedContext = true;
    out = ComputeNavCornerControl(in);
    check(!out.allowSprint && out.speedScale <= 0.72f, "teammate/CQB doorway context drops sprint");
}

static void TestDoorwayApproachPoint()
{
    float ox = 0.0f, oy = 0.0f;

    // Steep side approach at 80u on near side with LOS -> short apron in front of door
    bool staged = ComputeDoorwayApproachPoint(-50.0f, 60.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                              50.0f, 78.0f, true, ox, oy);
    check(staged && ox < -19.0f && ox > -37.0f && approx(oy, 0.0f, 0.1f),
          "steep off-axis approach >52u stages short apron in front of mouth");

    // Close to mouth (<= 52u): aim straight at center (never snap backward!)
    staged = ComputeDoorwayApproachPoint(-30.0f, 25.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                         55.0f, 39.0f, true, ox, oy);
    check(!staged && approx(ox, 0.0f, 0.1f) && approx(oy, 0.0f, 0.1f),
          "within 52u aims directly at doorway center");

    // Aligned approach (<= 40 deg): aim directly at center
    staged = ComputeDoorwayApproachPoint(-80.0f, 10.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                         7.0f, 80.6f, true, ox, oy);
    check(!staged && approx(ox, 0.0f, 0.1f) && approx(oy, 0.0f, 0.1f),
          "aligned approach aims directly at doorway center");

    // Already past portal plane -> aim directly at center
    staged = ComputeDoorwayApproachPoint(10.0f, 60.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                                         80.0f, 60.8f, true, ox, oy);
    check(!staged, "past portal plane never pulls backward to apron");
}

static void TestNavSteerCmd()
{
    float viewY = 0.0f, fwd = 0.0f, side = 0.0f, rem = 0.0f;
    bool sprint = false;

    // 1. Aligned straight sprint -> pure forward, sprint stays true
    ComputeNavSteerCmd(5.0f, 0.0f, 400.0f, 0.015f, true, false,
                       viewY, fwd, side, sprint, rem);
    check(sprint && approx(viewY, 5.0f, 0.1f) && approx(fwd, 400.0f, 0.5f) && approx(side, 0.0f, 0.1f),
          "aligned straight sprint: snaps smoothly within 1 tick, pure fwd");

    // 2. Sharp 90-deg turn while braking (!allowSprint) at 0.015s tick:
    // Camera turns at 540 deg/s (8.1 deg/tick), AND body vector-steers directly
    // toward 90 deg (world) instead of pushing fwd along old 0-deg heading!
    ComputeNavSteerCmd(90.0f, 0.0f, 220.0f, 0.015f, false, true,
                       viewY, fwd, side, sprint, rem);
    check(!sprint && approx(viewY, 8.1f, 0.2f), "corner turn steps camera at 540 deg/s (8.1 deg/tick)");
    // World wish vector = viewY + atan2(-side, fwd) must equal targetYaw (90 deg)!
    float worldMoveYaw = viewY + atan2f(-side, fwd) * kRadToDeg;
    check(approx(worldMoveYaw, 90.0f, 0.5f), "corner turn vector-steers body directly toward 90 deg");
    check(approx(sqrtf(fwd * fwd + side * side), 220.0f, 0.5f), "corner turn preserves commanded speed");

    // 3. Even if caller requested allowSprint=true on a sudden 90-deg heading jump,
    // ComputeNavSteerCmd automatically drops sprint (remaining > 15 deg) and vector-steers!
    ComputeNavSteerCmd(90.0f, 0.0f, 400.0f, 0.015f, true, false,
                       viewY, fwd, side, sprint, rem);
    check(!sprint, "sudden 90-deg jump auto-drops sprint via 15-deg guard");
    worldMoveYaw = viewY + atan2f(-side, fwd) * kRadToDeg;
    check(approx(worldMoveYaw, 90.0f, 0.5f), "auto-dropped sprint vector-steers directly at target");

    // 4. Slowing down for a corner does NOT drop turn rate below 540 deg/s
    // (regression check for old SmoothNavTurn speed>250 bug that dropped 750->300!)
    ComputeNavSteerCmd(90.0f, 0.0f, 140.0f, 0.015f, false, true,
                       viewY, fwd, side, sprint, rem);
    check(approx(viewY, 8.1f, 0.2f), "low corner speed (140) keeps full 540 deg/s turn rate");

    // 5. Wrap-around across 350 -> 10 deg turns +20 deg (shortest path)
    ComputeNavSteerCmd(10.0f, 350.0f, 300.0f, 0.015f, false, true,
                       viewY, fwd, side, sprint, rem);
    check(approx(viewY, 358.1f, 0.2f), "350->10 wrap turns +8.1 deg to 358.1");
}

int main()
{
    TestPathCurvature();
    TestCornerControl();
    TestDoorwayApproachPoint();
    TestNavSteerCmd();

    printf("test_nav_corner: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

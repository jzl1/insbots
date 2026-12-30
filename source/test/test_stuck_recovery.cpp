// ============================================================================
// test_stuck_recovery.cpp - host unit tests for stuck_recovery_math.h
// Verifies fixes for non-stuck bot teleports (body-nocollide cancellation/
// escape, doorway choke staleness/progress, moving-target anchor drift, and
// effective stuck threshold scaling for crouch/ADS/throttled movement).
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "stuck_recovery_math.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(expr) do { \
    if (expr) { g_pass++; } \
    else { \
        g_fail++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

static void Test_StuckEffectiveDist()
{
    // Baseline full-speed standing hip-fire
    CHECK(fabsf(StuckEffectiveDist(16.0f, false, false, false, 400.0f, 400.0f) - 16.0f) < 0.01f);
    // Water halves threshold (legacy parity)
    CHECK(fabsf(StuckEffectiveDist(16.0f, true, false, false, 400.0f, 400.0f) - 8.0f) < 0.01f);
    // Crouch and ADS each scale down for reduced engine speed
    CHECK(fabsf(StuckEffectiveDist(16.0f, false, true, false, 400.0f, 400.0f) - 7.2f) < 0.01f);
    CHECK(fabsf(StuckEffectiveDist(16.0f, false, false, true, 400.0f, 400.0f) - 7.2f) < 0.01f);
    // Combined crouch + ADS stays above 3u floor so genuinely wedged bots still trigger
    float crouchAds = StuckEffectiveDist(16.0f, false, true, true, 400.0f, 400.0f);
    CHECK(crouchAds >= 3.0f && crouchAds < 4.0f);
    // Squad convergence scaling (0.25x input) scales threshold proportionally
    CHECK(fabsf(StuckEffectiveDist(16.0f, false, false, false, 100.0f, 400.0f) - 4.0f) < 0.01f);
    // Extreme stacking clamps at 3.0u floor (never collapses to 0)
    CHECK(fabsf(StuckEffectiveDist(16.0f, true, true, true, 50.0f, 400.0f) - 3.0f) < 0.01f);
    // Non-positive base falls back to 16u
    CHECK(fabsf(StuckEffectiveDist(0.0f, false, false, false, 400.0f, 400.0f) - 16.0f) < 0.01f);
}

static void Test_ChokeStalenessAndProgress()
{
    // Unarmed timer is never stale
    CHECK(!ChokeProgressIsStale(0.0f, 0.0f, 10.0f));
    // Active tick within 0.35s is fresh
    CHECK(!ChokeProgressIsStale(10.0f, 11.2f, 11.3f));
    // Paused across a 3s combat stop -> stale (must re-anchor, not instant-teleport)
    CHECK(ChokeProgressIsStale(10.0f, 10.2f, 13.5f));
    // Missing lastTick with armed progressTime -> stale
    CHECK(ChokeProgressIsStale(10.0f, 0.0f, 10.5f));
    // Curtime reset -> stale
    CHECK(ChokeProgressIsStale(10.0f, 12.0f, 2.0f));

    // Forward progress >= 16u always clears
    CHECK(ChokeProgressMade(16.0f, 0.0f, 1.0f, 0.0f, false));
    CHECK(ChokeProgressMade(16.0f, 0.0f, 1.0f, 0.0f, true));
    // Stuck with < 16u forward and < 24u planar -> not cleared
    CHECK(!ChokeProgressMade(8.0f, 4.0f, 1.0f, 0.0f, false));
    // Corner turn / lateral clear >= 24u with non-negative forward projection -> cleared outside backoff
    CHECK(ChokeProgressMade(2.0f, 25.0f, 1.0f, 0.0f, false));
    // Same motion during active backoff must NOT clear
    CHECK(!ChokeProgressMade(2.0f, 25.0f, 1.0f, 0.0f, true));
    // Walking backward never clears even if >= 24u
    CHECK(!ChokeProgressMade(-30.0f, 0.0f, 1.0f, 0.0f, false));
}

static void Test_MovingTargetAnchorDrift()
{
    // Uninitialized m_bestDist always triggers baseline
    CHECK(NavDestAnchorNeedsRebaseline(100.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false, 3.4e38f));

    // Simulate a squad leader moving 3u per tick over 10 ticks (30u cumulative).
    // Old per-tick comparison against m_navDest never fired; anchor comparison must fire at tick 9 (27u > 24u).
    float ax = 100.0f, ay = 0.0f, az = 0.0f;
    int rebaselines = 0;
    for (int tick = 1; tick <= 10; tick++)
    {
        float tx = 100.0f + tick * 3.0f;
        if (NavDestAnchorNeedsRebaseline(tx, 0.0f, 0.0f, ax, ay, az, false, 120.0f))
        {
            rebaselines++;
            ax = tx;
        }
    }
    CHECK(rebaselines == 1);

    // Stationary waypoint never re-baselines
    CHECK(!NavDestAnchorNeedsRebaseline(100.0f, 5.0f, 0.0f, 100.0f, 0.0f, 0.0f, false, 80.0f));
    // Z-axis drift ignored on ground, honored on ladder
    CHECK(!NavDestAnchorNeedsRebaseline(100.0f, 0.0f, 50.0f, 100.0f, 0.0f, 0.0f, false, 80.0f));
    CHECK(NavDestAnchorNeedsRebaseline(100.0f, 0.0f, 50.0f, 100.0f, 0.0f, 0.0f, true, 80.0f));
}

static void Test_BodyNoCollidePredicates()
{
    // Intentional stop in clear space cancels body recovery
    CHECK(BodyNoCollideShouldCancelOnStop(false, false, false, false));
    CHECK(!BodyNoCollideShouldPauseOnStop(false, false, false, false));

    // Intentional stop while still overlapping pauses instead of cancelling
    CHECK(!BodyNoCollideShouldCancelOnStop(false, false, false, true));
    CHECK(BodyNoCollideShouldPauseOnStop(false, false, false, true));

    // Active movement never cancels/pauses on stop
    CHECK(!BodyNoCollideShouldCancelOnStop(true, false, false, false));
    CHECK(!BodyNoCollideShouldPauseOnStop(true, false, false, true));

    // Ladder recovery and expired spawn-nocollide (Fix #1 preserved) are exempt
    CHECK(!BodyNoCollideShouldCancelOnStop(false, true, false, false));
    CHECK(!BodyNoCollideShouldCancelOnStop(false, false, true, false));
    CHECK(!BodyNoCollideShouldPauseOnStop(false, true, false, true));
    CHECK(!BodyNoCollideShouldPauseOnStop(false, false, true, true));

    // Physical escape >= 48u with clear hull cancels recovery (e.g. bot switched goal and ran away)
    CHECK(BodyNoCollideEscaped(50.0f, false, false, false));
    CHECK(!BodyNoCollideEscaped(30.0f, false, false, false));
    CHECK(!BodyNoCollideEscaped(60.0f, false, false, true));
    CHECK(!BodyNoCollideEscaped(60.0f, true, false, false));
    CHECK(!BodyNoCollideEscaped(60.0f, false, true, false));

    // Blocker cleared + moving/displaced cancels before teleport; genuinely stalled still escalates
    CHECK(BodyNoCollideBlockerCleared(false, false, false, false, 30.0f, 10.0f));
    CHECK(BodyNoCollideBlockerCleared(false, false, false, false, 5.0f, 80.0f));
    CHECK(!BodyNoCollideBlockerCleared(false, false, false, false, 5.0f, 10.0f));
    CHECK(!BodyNoCollideBlockerCleared(false, false, false, true, 30.0f, 80.0f));
    CHECK(!BodyNoCollideBlockerCleared(false, false, true, false, 30.0f, 80.0f));
    CHECK(!BodyNoCollideBlockerCleared(true, false, false, false, 30.0f, 80.0f));
    CHECK(!BodyNoCollideBlockerCleared(false, true, false, false, 30.0f, 80.0f));
}

static void Test_CoverArrivalAndUnstuckJiggle()
{
    // Exact boundary and interior on same floor count as arrived
    CHECK(CoverSpotArrived(0.0f, 0.0f, 100.0f, 40.0f, 0.0f, 100.0f));
    CHECK(CoverSpotArrived(0.0f, 0.0f, 100.0f, 20.0f, 20.0f, 148.0f));
    // Former 40u-44u mismatch band is now consistently NOT arrived (so retention cannot trap it)
    CHECK(!CoverSpotArrived(0.0f, 0.0f, 100.0f, 42.0f, 0.0f, 100.0f));
    CHECK(!CoverSpotArrived(0.0f, 0.0f, 100.0f, 44.0f, 0.0f, 100.0f));
    // Multi-story spot directly above/below within 40u XY does NOT count as arrived
    CHECK(!CoverSpotArrived(0.0f, 0.0f, 100.0f, 10.0f, 0.0f, 228.0f));
    CHECK(!CoverSpotArrived(0.0f, 0.0f, 228.0f, 10.0f, 0.0f, 100.0f));

    // Active mover with armed jiggle timer runs jiggle
    CHECK(ShouldRunUnstuckJiggle(true, false, false, false, false, 10.2f, 10.9f, false, false));
    // Intentional stop (wantsToMove == false) NEVER runs leftover jiggle
    CHECK(!ShouldRunUnstuckJiggle(false, false, false, false, false, 10.2f, 10.9f, false, false));
    // Expired timer, spawn grace, body recovery, ladder, door yield, doorway recovery suppress jiggle
    CHECK(!ShouldRunUnstuckJiggle(true, false, false, false, false, 10.9f, 10.9f, false, false));
    CHECK(!ShouldRunUnstuckJiggle(true, true, false, false, false, 10.2f, 10.9f, false, false));
    CHECK(ShouldRunUnstuckJiggle(true, true, true, false, false, 10.2f, 10.9f, false, false));
    CHECK(!ShouldRunUnstuckJiggle(true, false, false, true, false, 10.2f, 10.9f, false, false));
    CHECK(!ShouldRunUnstuckJiggle(true, false, false, false, true, 10.2f, 10.9f, false, false));
    CHECK(!ShouldRunUnstuckJiggle(true, false, false, false, false, 10.2f, 10.9f, true, false));
    CHECK(!ShouldRunUnstuckJiggle(true, false, false, false, false, 10.2f, 10.9f, false, true));
}

int main()
{
    Test_StuckEffectiveDist();
    Test_ChokeStalenessAndProgress();
    Test_MovingTargetAnchorDrift();
    Test_BodyNoCollidePredicates();
    Test_CoverArrivalAndUnstuckJiggle();

    printf("test_stuck_recovery: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

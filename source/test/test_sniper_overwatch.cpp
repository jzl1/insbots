// ============================================================================
// test_sniper_overwatch.cpp - native tests for the engine-free sniper policy.
//
// The seam is header-only and takes an injectable probe interface, so this
// binary links against the CRT alone: no Source engine, no nav mesh, no
// engine trace. It exercises the rules that decide where a Sniper perch may
// exist, when a sniper has arrived, and how a perch is abandoned.
// ============================================================================
#include <stdio.h>
#include <math.h>

#include "../src/sniper_overwatch.h"

static int g_pass = 0;
static int g_fail = 0;

static void Check(bool ok, const char *what)
{
    if (ok) g_pass++;
    else { g_fail++; printf("  [FAIL] %s\n", what); }
}

static bool Near(float a, float b, float eps = 0.001f)
{
    return fabsf(a - b) <= eps;
}

static void Test_CandidateSectors()
{
    int sectors[8];
    for (int i = 0; i < 8; i++)
    {
        float deg = -157.5f + (float)i * 45.0f;
        float rad = deg * 3.14159265f / 180.0f;
        sectors[i] = sniper_ow::CandidateSector(cosf(rad), sinf(rad), 8);
    }
    bool seen[8] = { false, false, false, false, false, false, false, false };
    bool allUnique = true;
    for (int i = 0; i < 8; i++)
    {
        if (sectors[i] < 0 || sectors[i] >= 8 || seen[sectors[i]])
            allUnique = false;
        else
            seen[sectors[i]] = true;
    }
    Check(allUnique, "candidate sectors cover all eight compass directions");
    Check((sectors[0] + 4) % 8 == sectors[4],
          "opposite candidate directions land in opposite sectors");
    Check(sniper_ow::CandidateSector(0.0f, 0.0f, 8) == 4,
          "candidate sector clamps the degenerate zero vector");
    Check(sniper_ow::CandidateSector(-1.0f, 0.0f, 0) == 0,
          "candidate sector tolerates a zero sector count");
}

// A scripted probe: each trace is matched against a small table of blockers.
// This keeps the tests independent of the production trace implementation.
struct TestProbe : public sniper_ow::ISniperProbe
{
    struct Segment
    {
        float x1, y1, z1, x2, y2, z2;
        bool blocked;
    };
    Segment segs[8];
    int count;

    TestProbe() : count(0) {}

    void Add(float x1, float y1, float z1, float x2, float y2, float z2, bool blocked)
    {
        if (count >= 8) return;
        Segment &s = segs[count++];
        s.x1 = x1; s.y1 = y1; s.z1 = z1;
        s.x2 = x2; s.y2 = y2; s.z2 = z2;
        s.blocked = blocked;
    }

    virtual bool HullClear(float, float, float, float) { return true; }

    virtual bool WorldLOS(float x1, float y1, float z1, float x2, float y2, float z2)
    {
        for (int i = 0; i < count; i++)
        {
            const Segment &s = segs[i];
            if (Near(x1, s.x1) && Near(y1, s.y1) && Near(z1, s.z1)
                && Near(x2, s.x2) && Near(y2, s.y2) && Near(z2, s.z2))
                return !s.blocked;
        }
        return true;
    }
};

static void Test_RangeScore()
{
    Check(sniper_ow::RangeScore(499.0f) < 0.0f, "range below 500 is rejected");
    Check(Near(sniper_ow::RangeScore(500.0f), 0.0f), "range at 500 starts at zero");
    Check(Near(sniper_ow::RangeScore(1200.0f), 1.0f), "range at 1200 reaches one");
    Check(Near(sniper_ow::RangeScore(2200.0f), 1.0f), "range at 2200 remains one");
    Check(Near(sniper_ow::RangeScore(3300.0f), 0.0f), "range at 3300 returns zero");
    Check(sniper_ow::RangeScore(3301.0f) < 0.0f, "range above 3300 is rejected");
}

static void Test_Frontline()
{
    // Objective at origin, enemy home on +X. Friendly home is behind -X.
    sniper_ow::FrontlineRule attack = sniper_ow::EvaluateFrontline(
        251.0f, 0.0f, 0.0f, 0.0f, 4000.0f, 0.0f, false);
    Check(!attack.allowed, "attacking perch 251u past the point is rejected");

    sniper_ow::FrontlineRule flank = sniper_ow::EvaluateFrontline(
        0.0f, 1400.0f, 0.0f, 0.0f, 4000.0f, 0.0f, false);
    Check(flank.allowed, "90-degree flank is allowed");

    sniper_ow::FrontlineRule friendly = sniper_ow::EvaluateFrontline(
        -600.0f, 0.0f, 0.0f, 0.0f, 4000.0f, 0.0f, false);
    Check(friendly.allowed && friendly.bonus > 0.0f,
          "friendly hemisphere receives a positive bonus");

    sniper_ow::FrontlineRule defend = sniper_ow::EvaluateFrontline(
        901.0f, 0.0f, 0.0f, 0.0f, 4000.0f, 0.0f, true);
    Check(!defend.allowed, "friendly objective rejects beyond the forward cap");
}

static void Test_HomeReadiness()
{
    Check(!sniper_ow::CacheReady(true, false, 5.0f, 10.0f),
          "cache waits for both teams before the fallback");
    Check(sniper_ow::CacheReady(true, true, 5.0f, 10.0f),
          "cache is ready when both teams have Home");
    Check(sniper_ow::CacheReady(true, false, 10.0f, 10.0f),
          "cache falls back after the timeout");
    Check(!sniper_ow::CacheReady(false, true, 10.0f, 10.0f),
          "single-team fallback requires the requesting team");
    Check(!sniper_ow::CacheReady(false, false, 10.0f, 10.0f),
          "zero-team fallback never builds an arbitrary axis");
    Check(sniper_ow::HomeDrifted(0.0f, 0.0f, 501.0f, 0.0f),
          "Home drift over 500u invalidates");
    Check(!sniper_ow::HomeDrifted(0.0f, 0.0f, 499.0f, 0.0f),
          "Home drift under 500u stays valid");
}

static void Test_OwnershipFlip()
{
    Check(sniper_ow::OwnershipFlipRequiresRebuild(-1, true),
          "friendly-to-hostile ownership flip invalidates");
    Check(sniper_ow::OwnershipFlipRequiresRebuild(1, false),
          "hostile-to-friendly ownership flip invalidates");
    Check(!sniper_ow::OwnershipFlipRequiresRebuild(-1, false),
          "hostile-to-hostile ownership does not invalidate");
    Check(!sniper_ow::OwnershipFlipRequiresRebuild(-2, true),
          "unknown ownership does not force a rebuild");
}

static void Test_ArrivalAndTimers()
{
    Check(sniper_ow::AtPerch(10.0f, 10.0f, 40.0f, 0.0f, 0.0f, 0.0f),
          "24u XY and 48u Z is an arrival");
    Check(!sniper_ow::AtPerch(0.0f, 0.0f, 49.0f, 0.0f, 0.0f, 0.0f),
          "wrong floor is not an arrival");
    Check(!sniper_ow::AtPerch(25.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f),
          "25u XY is not an aperture arrival");
    Check(Near(sniper_ow::TransitDeadline(0.0f, 7000.0f), 80.0f),
          "long transit deadline scales with path cost");
    Check(Near(sniper_ow::HoldDeadline(100.0f, 45.0f, 75.0f, 0.5f), 160.0f),
          "hold deadline uses the supplied roll");
}

static void Test_CompromisedPerch()
{
    Check(sniper_ow::PerchCompromised(399.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 46.0f),
          "compromised perch excludes inside 400u while active");
    Check(!sniper_ow::PerchCompromised(401.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 46.0f),
          "compromised perch does not exclude outside 400u");
    Check(!sniper_ow::PerchCompromised(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 46.0f, 46.0f),
          "compromised perch exclusion expires");
}

static void Test_ArcAndCover()
{
    float yaws[2] = { 355.0f, 5.0f };
    sniper_ow::Arc arc = sniper_ow::ArcFromYaws(yaws, 2);
    Check(Near(arc.centerDeg, 0.0f) || Near(arc.centerDeg, 360.0f),
          "wrapped arc centres on zero");
    Check(Near(arc.halfSpanDeg, 8.0f), "arc pads to the minimum eight degrees");

    float wide[2] = { 0.0f, 180.0f };
    arc = sniper_ow::ArcFromYaws(wide, 2);
    Check(Near(arc.halfSpanDeg, 35.0f), "arc caps at thirty-five degrees");

    bool blocked[8] = { true, false, false, false, true, false, false, false };
    float score = sniper_ow::CoverScore(blocked, 8, 0.0f, false);
    Check(score > 0.0f, "forward cover scores positively");
    bool forwardOnly[8] = { true, false, false, false, false, false, false, false };
    bool rearOnly[8] = { false, false, false, false, true, false, false, false };
    Check(sniper_ow::CoverScore(forwardOnly, 8, 0.0f, false)
              > sniper_ow::CoverScore(rearOnly, 8, 0.0f, false),
          "forward cover outranks rear back-wall cover");
    bool none[8] = { false, false, false, false, false, false, false, false };
    Check(Near(sniper_ow::CoverScore(none, 8, 0.0f, false), -12.0f),
          "completely exposed perch is penalized");
    Check(sniper_ow::CoverScore(none, 8, 0.0f, true) > 0.0f,
          "Sill cover rescues an otherwise exposed perch");

    TestProbe probe;
    probe.Add(0.0f, 0.0f, 30.0f, 96.0f, 0.0f, 30.0f, true);
    probe.Add(0.0f, 0.0f, 58.0f, 96.0f, 0.0f, 58.0f, false);
    Check(sniper_ow::HasSillCover(probe, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f),
          "low blocked / high clear is Sill cover");

    TestProbe jamb;
    float jambYaw = 35.0f * 3.14159265f / 180.0f;
    jamb.Add(0.0f, 0.0f, 58.0f,
             cosf(jambYaw) * 96.0f, sinf(jambYaw) * 96.0f, 58.0f, true);
    float clamped = sniper_ow::ClampArcToJambs(jamb, 0.0f, 0.0f, 0.0f,
                                               58.0f, 0.0f, 35.0f);
    Check(clamped < 35.0f, "jamb blocks the arc edge and clamps it inward");

    TestProbe centerJamb;
    centerJamb.Add(0.0f, 0.0f, 58.0f, 96.0f, 0.0f, 58.0f, true);
    float centerClamped = sniper_ow::ClampArcToJambs(centerJamb, 0.0f, 0.0f,
                                                     0.0f, 58.0f, 0.0f, 35.0f);
    Check(Near(centerClamped, 0.0f),
          "arc with a blocked center ray is rejected");
}

static void Test_RouteOverlap()
{
    Check(sniper_ow::AabbOverlaps(0.0f, 0.0f, 100.0f, 100.0f,
                                  -50.0f, -50.0f, 50.0f, 50.0f),
          "overlapping objective box is detected");
    Check(!sniper_ow::AabbOverlaps(100.0f, 100.0f, 200.0f, 200.0f,
                                   -50.0f, -50.0f, 50.0f, 50.0f),
          "disjoint objective box is not detected");

    sniper_ow::Box2D pathBoxes[2] =
    {
        { 0.0f, 0.0f, 10.0f, 10.0f },
        { 20.0f, 20.0f, 30.0f, 30.0f }
    };
    sniper_ow::Box2D objectiveBoxes[2] =
    {
        { 5.0f, 5.0f, 15.0f, 15.0f },
        { 40.0f, 40.0f, 50.0f, 50.0f }
    };
    bool skipObjective[2] = { false, false };
    Check(sniper_ow::PathOverlapsAnyBox(pathBoxes, 2, objectiveBoxes,
                                        skipObjective, 2),
          "path detects an unowned objective box");
    skipObjective[0] = true;
    Check(!sniper_ow::PathOverlapsAnyBox(pathBoxes, 2, objectiveBoxes,
                                         skipObjective, 2),
          "friendly objective box is skipped");
}

static void Test_HoldSupport()
{
    Check(sniper_ow::SniperHoldSupported(true, false),
          "crouch-validated perch supports holding");
    Check(sniper_ow::SniperHoldSupported(false, true),
          "Sill cover supports holding");
    Check(!sniper_ow::SniperHoldSupported(false, false),
          "exposed standing perch does not support holding");
}

static void Test_AssignmentScore()
{
    Check(Near(sniper_ow::AssignmentScore(100.0f, 2.0f, 1000.0f), 100.5f),
          "assignment score subtracts path cost");
}

static void Test_CandidateBuckets()
{
    int nearB = sniper_ow::CandidateBucket(800.0f, 0.0f, 800.0f, 8);
    int farB  = sniper_ow::CandidateBucket(1800.0f, 0.0f, 1800.0f, 8);
    Check(nearB != farB, "near and far spots in same sector use distinct buckets");
    Check((nearB >> 1) == (farB >> 1), "near and far spots share the same compass sector");
    Check((nearB & 1) == 0 && (farB & 1) == 1, "band bit separates <1200u from >=1200u");
}

static void Test_RouteCostAndPhysicalDist()
{
    Check(sniper_ow::RouteCostAcceptable(2200.0f, 9500.0f),
          "A*-penalized ladder/jump route cost stays acceptable");
    Check(!sniper_ow::RouteCostAcceptable(8001.0f, 8001.0f),
          "straight distance over 8000u is rejected");
    Check(!sniper_ow::RouteCostAcceptable(1000.0f, -1.0f),
          "unreachable negative path cost is rejected");
    Check(!sniper_ow::RouteCostAcceptable(1000.0f, 500000.0f),
          "broken-link penalized route is rejected");
    Check(Near(sniper_ow::CappedRankCost(2000.0f, 9500.0f), 3500.0f),
          "rank cost caps A* penalty inflation above straight distance");
    Check(Near(sniper_ow::CappedRankCost(2000.0f, 2400.0f), 2400.0f),
          "uninflated path cost is preserved");
    Check(sniper_ow::PhysicalRouteAcceptable(8999.0f),
          "physical route under 9000u is acceptable");
    Check(!sniper_ow::PhysicalRouteAcceptable(9001.0f),
          "physical route over 9000u is rejected");
}

static void Test_VisibilityPolicy()
{
    Check(sniper_ow::VisibilityAcceptable(1, 1),
          "single useful approach/edge ray is accepted for tight urban lanes");
    Check(!sniper_ow::VisibilityAcceptable(1, 0),
          "center-only ray without useful lane is rejected");
    Check(!sniper_ow::VisibilityAcceptable(0, 0),
          "zero visible rays is rejected");
    Check(sniper_ow::VisibilityScoreBonus(2, 1) > sniper_ow::VisibilityScoreBonus(1, 1),
          "multi-ray overlook strictly outranks single-ray lane");
}

static void Test_RouteOverlap3D()
{
    sniper_ow::Box3D upperFloor = { 0.0f, 0.0f, 200.0f, 100.0f, 100.0f, 272.0f };
    sniper_ow::Box3D groundObj  = { 10.0f, 10.0f, 0.0f, 90.0f, 90.0f, 120.0f };
    sniper_ow::Box3D groundPath = { 0.0f, 0.0f, 0.0f, 100.0f, 100.0f, 72.0f };
    Check(!sniper_ow::AabbOverlaps3D(upperFloor, groundObj),
          "upper floor route does not overlap ground objective");
    Check(sniper_ow::AabbOverlaps3D(groundPath, groundObj),
          "same-floor route overlaps ground objective");

    sniper_ow::Box3D pathHigh[1] = { upperFloor };
    sniper_ow::Box3D pathLow[1]  = { groundPath };
    sniper_ow::Box3D objs[1]     = { groundObj };
    bool skip[1] = { false };
    Check(!sniper_ow::PathOverlapsAnyBox3D(pathHigh, 1, objs, skip, 1),
          "rooftop route above enemy objective is allowed");
    Check(sniper_ow::PathOverlapsAnyBox3D(pathLow, 1, objs, skip, 1),
          "ground route through enemy objective is rejected");
    skip[0] = true;
    Check(!sniper_ow::PathOverlapsAnyBox3D(pathLow, 1, objs, skip, 1),
          "friendly objective is skipped in 3D overlap");
}

static void Test_DecidePerchStep()
{
    Check(sniper_ow::DecidePerchStep(false, false, 10.0f, 30.0f, 0.0f)
              == sniper_ow::PERCH_STEP_MOVE,
          "en route before transit deadline keeps moving");
    Check(sniper_ow::DecidePerchStep(false, false, 30.0f, 30.0f, 0.0f)
              == sniper_ow::PERCH_STEP_ABANDON_TRANSIT,
          "en route at transit deadline abandons perch");
    Check(sniper_ow::DecidePerchStep(true, false, 35.0f, 30.0f, 0.0f)
              == sniper_ow::PERCH_STEP_HOLD,
          "reaching perch aperture transitions to hold");
    Check(sniper_ow::DecidePerchStep(true, true, 50.0f, 30.0f, 80.0f)
              == sniper_ow::PERCH_STEP_HOLD,
          "arrived sniper at perch holds until deadline");
    Check(sniper_ow::DecidePerchStep(true, true, 80.0f, 30.0f, 80.0f)
              == sniper_ow::PERCH_STEP_ABANDON_HOLD,
          "arrived sniper at perch abandons when hold expires");
    Check(sniper_ow::DecidePerchStep(false, true, 50.0f, 30.0f, 80.0f)
              == sniper_ow::PERCH_STEP_MOVE,
          "displaced arrived sniper walks back to perch");
    Check(sniper_ow::DecidePerchStep(false, true, 80.0f, 30.0f, 80.0f)
              == sniper_ow::PERCH_STEP_ABANDON_HOLD,
          "displaced arrived sniper abandons once hold expires");
}

int main()
{
    Test_CandidateSectors();
    Test_RangeScore();
    Test_Frontline();
    Test_HomeReadiness();
    Test_OwnershipFlip();
    Test_ArrivalAndTimers();
    Test_CompromisedPerch();
    Test_ArcAndCover();
    Test_RouteOverlap();
    Test_HoldSupport();
    Test_AssignmentScore();
    Test_CandidateBuckets();
    Test_RouteCostAndPhysicalDist();
    Test_VisibilityPolicy();
    Test_RouteOverlap3D();
    Test_DecidePerchStep();

    printf("sniper overwatch unit tests\n");
    printf("passed: %d  failed: %d\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

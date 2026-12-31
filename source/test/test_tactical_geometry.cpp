// ============================================================================
// test_tactical_geometry.cpp - Native unit tests for tactical_geometry_math.h.
//
// Build (Windows MSVC x86):
//   cl /EHsc /W3 /I source\src source\test\test_tactical_geometry.cpp /Fe:F:\claude\temp\test_tactical_geometry.exe
// Build (Linux g++ -m32):
//   g++ -m32 -Wall -Wextra -I source/src source/test/test_tactical_geometry.cpp -o /tmp/test_tactical_geometry
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "tactical_geometry_math.h"

using namespace tactical_geo;

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); } \
} while (0)

static void TestAssaultLaneSplit()
{
    int counts[3] = { 0, 0, 0 };
    for (int ord = 0; ord < 30; ord++)
    {
        AssaultLane lane = SelectAssaultLane(ord, ord + 1, 2);
        CHECK(lane >= LANE_DIRECT && lane <= LANE_FLANK_RIGHT, "valid lane enum");
        counts[(int)lane]++;
        // Deterministic across ticks for the same (ordinal, seed, obj)
        CHECK(SelectAssaultLane(ord, ord + 1, 2) == lane, "lane selection is deterministic");
    }
    CHECK(counts[LANE_DIRECT] >= 5, "direct lane gets meaningful share");
    CHECK(counts[LANE_FLANK_LEFT] >= 5, "left flank lane gets meaningful share");
    CHECK(counts[LANE_FLANK_RIGHT] >= 5, "right flank lane gets meaningful share");

    CHECK(!ShouldStartFlankStaging(1200.0f, LANE_DIRECT), "direct lane never stages");
    CHECK(!ShouldStartFlankStaging(400.0f, LANE_FLANK_LEFT), "close bot skips flank staging");
    CHECK(ShouldStartFlankStaging(900.0f, LANE_FLANK_LEFT), "far left flanker starts staging");
    CHECK(ShouldStartFlankStaging(900.0f, LANE_FLANK_RIGHT), "far right flanker starts staging");
}

static void TestFlankStagingAndEntryGeometry()
{
    float lx = 0.0f, ly = 0.0f;
    float rx = 0.0f, ry = 0.0f;
    // Bot at (0, 0) pushing east to objective at (1600, 0).
    // Forward = (+1, 0), right perp = (0, -1), left perp = (0, +1).
    CHECK(!ComputeFlankStagingTarget(0.0f, 0.0f, 1600.0f, 0.0f, LANE_DIRECT, 480.0f, lx, ly),
          "direct lane produces no staging target");
    CHECK(ComputeFlankStagingTarget(0.0f, 0.0f, 1600.0f, 0.0f, LANE_FLANK_LEFT, 480.0f, lx, ly),
          "left flank staging target computed");
    CHECK(ComputeFlankStagingTarget(0.0f, 0.0f, 1600.0f, 0.0f, LANE_FLANK_RIGHT, 480.0f, rx, ry),
          "right flank staging target computed");

    CHECK(lx > 900.0f && lx < 1500.0f, "left staging point sits ahead of bot and short of obj");
    CHECK(ly > 300.0f, "left staging point offsets to +Y");
    CHECK(ry < -300.0f, "right staging point offsets to -Y");
    CHECK(fabsf(ly + ry) < 1.0f, "left and right flanks are symmetric");

    // Perimeter entry selection clamps to the facing side inside brush margin.
    float ex = 0.0f, ey = 0.0f;
    ComputeApproachEntryPoint(1500.0f, 1700.0f, -100.0f, 100.0f, 1200.0f, 500.0f, ex, ey);
    CHECK(fabsf(ex - 1520.0f) < 0.1f, "entry X clamps to west margin");
    CHECK(fabsf(ey - 80.0f) < 0.1f, "entry Y clamps to north margin");

    // Tiny brush smaller than 2*margin collapses safely to brush center.
    ComputeApproachEntryPoint(100.0f, 120.0f, 50.0f, 70.0f, 0.0f, 0.0f, ex, ey);
    CHECK(fabsf(ex - 110.0f) < 0.1f && fabsf(ey - 60.0f) < 0.1f, "narrow brush entry falls back to center");

    CHECK(FlankStageCompleted(150.0f, 900.0f, 2.0f, 18.0f), "arrived near staging anchor completes stage");
    CHECK(FlankStageCompleted(500.0f, 380.0f, 2.0f, 18.0f), "close to objective completes stage");
    CHECK(FlankStageCompleted(500.0f, 900.0f, 18.5f, 18.0f), "timeout completes stage");
    CHECK(!FlankStageCompleted(500.0f, 900.0f, 5.0f, 18.0f), "mid-transit flank stays active");
}

static void TestCorridorBiasAndCellJitter()
{
    // Forward = (+1, 0), right = (0, -1). Desired flank = RIGHT (sideSign=+1 -> -Y is good).
    float onRightFlank = FlankCorridorBiasCost(500.0f, -400.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 40.0f, 380.0f);
    float onCenterLine = FlankCorridorBiasCost(500.0f, 0.0f,    0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 40.0f, 380.0f);
    float onWrongSide  = FlankCorridorBiasCost(500.0f, +400.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 40.0f, 380.0f);

    CHECK(onRightFlank == 0.0f, "desired flank corridor pays zero bias cost");
    CHECK(onCenterLine > 35.0f && onCenterLine < 45.0f, "centerline pays full strength penalty");
    CHECK(onWrongSide > onCenterLine, "opposite side pays higher penalty than centerline");
    CHECK(onWrongSide <= 40.0f * 1.75f + 0.01f, "wrong-side penalty is bounded");
    CHECK(FlankCorridorBiasCost(500.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 40.0f, 380.0f) == 0.0f,
          "direct lane pays zero corridor bias");

    // Coarse cell jitter is coherent inside one 512u block and non-negative.
    float j1 = CoarseCellRouteJitter(100.0f, 200.0f, 7);
    float j2 = CoarseCellRouteJitter(400.0f, 450.0f, 7);
    float j0 = CoarseCellRouteJitter(100.0f, 200.0f, 0);
    CHECK(j1 >= 0.0f && j1 <= 63.0f, "cell jitter bounded 0..63");
    CHECK(j1 == j2, "adjacent areas in same 512u block share coherent jitter");
    CHECK(j0 == 0.0f, "seed=0 disables cell jitter");
}

static void TestTacticalOverwatchScoringAndBreakoff()
{
    CHECK(TacticalRangeScore(200.0f) < 0.0f, "too close rejected");
    CHECK(TacticalRangeScore(1800.0f) < 0.0f, "too far rejected");
    CHECK(TacticalRangeScore(800.0f) == 1.0f, "ideal mid-range peaks at 1.0");
    CHECK(TacticalRangeScore(450.0f) > 0.0f && TacticalRangeScore(450.0f) < 1.0f, "ramp-in range positive");
    CHECK(TacticalRangeScore(1300.0f) > 0.0f && TacticalRangeScore(1300.0f) < 1.0f, "ramp-out range positive");

    float flatElev = TacticalElevationBonus(0.0f);
    float lowElev  = TacticalElevationBonus(30.0f);
    float highElev = TacticalElevationBonus(120.0f);
    CHECK(flatElev == 0.0f, "flat elevation gives zero bonus");
    CHECK(highElev > lowElev + 20.0f, "second-floor elevation gets strong height bonus");

    // High balcony beats flat ground at the same distance and visibility.
    float flatScore = TacticalPerchScore(750.0f, 0.0f, 5.0f, 30.0f, 10.0f, false, 0x02, 4);
    float highScore = TacticalPerchScore(750.0f, 140.0f, 5.0f, 30.0f, 10.0f, true, 0x02, 3);
    CHECK(highScore > flatScore + 40.0f, "elevated sill perch strongly outranks flat ground");

    // 3-band bucketing separates close/mid/far perches cleanly.
    CHECK(StratifiedBandForDistance(600.0f) == 0, "600u in band 0");
    CHECK(StratifiedBandForDistance(1200.0f) == 1, "1200u in band 1");
    CHECK(StratifiedBandForDistance(2400.0f) == 2, "2400u in band 2");
    int b0 = StratifiedCandidateBucket(600.0f, 0.0f, 600.0f, 8);
    int b2 = StratifiedCandidateBucket(2400.0f, 0.0f, 2400.0f, 8);
    CHECK(b0 != b2 && (b0 / 3) == (b2 / 3), "same sector different bands get distinct buckets");

    // Break-off rules:
    CHECK(DecideTacticalPerchBreakoff(false, 50.0f, 40.0f, 45.0f, 70.0f, true, false, 0, 13.0f)
          == TACTICAL_BREAK_HURT, "hurt breaks off immediately");
    CHECK(DecideTacticalPerchBreakoff(false, 71.0f, 40.0f, 70.0f, 70.0f, false, false, 0, 13.0f)
          == TACTICAL_BREAK_HOLD_EXPIRED, "expired hold timer breaks off");
    CHECK(DecideTacticalPerchBreakoff(false, 55.0f, 40.0f, 30.0f, 70.0f, false, false, 0, 13.0f)
          == TACTICAL_BREAK_ATTACK_QUIET, "quiet attacker leaves perch to push");
    CHECK(DecideTacticalPerchBreakoff(false, 55.0f, 40.0f, 50.0f, 70.0f, false, false, 0, 13.0f)
          == TACTICAL_HOLD, "engaged attacker keeps holding perch");
    CHECK(DecideTacticalPerchBreakoff(true, 55.0f, 40.0f, 20.0f, 70.0f, false, false, 0, 13.0f)
          == TACTICAL_HOLD, "quiet defender stays on overwatch");
    CHECK(DecideTacticalPerchBreakoff(true, 55.0f, 40.0f, 50.0f, 70.0f, false, true, 1, 13.0f)
          == TACTICAL_BREAK_DEFEND_CONTEST, "defender drops in when contested and under-defended");
    CHECK(DecideTacticalPerchBreakoff(true, 55.0f, 40.0f, 50.0f, 70.0f, false, true, 2, 13.0f)
          == TACTICAL_HOLD, "defender stays on high ground when 2+ teammates already hold the brush");
}

static void TestHeightAndAngleCombatCover()
{
    CHECK(CoverZDeltaAllowed(0.0f, kCoverMaxDownZ, kCoverMaxUpZ), "same floor allowed");
    CHECK(CoverZDeltaAllowed(128.0f, kCoverMaxDownZ, kCoverMaxUpZ), "upstairs/berm within 160u allowed");
    CHECK(!CoverZDeltaAllowed(200.0f, kCoverMaxDownZ, kCoverMaxUpZ), "too high rejected");
    CHECK(CoverZDeltaAllowed(-64.0f, kCoverMaxDownZ, kCoverMaxUpZ), "mild step down allowed");
    CHECK(!CoverZDeltaAllowed(-100.0f, kCoverMaxDownZ, kCoverMaxUpZ), "deep drop rejected");

    float noElev = CoverElevationBonus(100.0f, 100.0f, 100.0f, 35.0f, true);
    float aggElev = CoverElevationBonus(100.0f, 240.0f, 100.0f, 35.0f, true);
    float defElev = CoverElevationBonus(100.0f, 240.0f, 100.0f, 35.0f, false);
    CHECK(noElev == 0.0f, "level ground gets zero elevation bonus");
    CHECK(aggElev > 20.0f, "high ground over threat gets strong elevation bonus");
    CHECK(aggElev > defElev && defElev > 0.0f, "healthy mode weights elevation higher than hurt mode");

    // Rooftop retention: bot on roof (Z=309) over street threat (Z=98) must NOT
    // be rewarded for stepping down off the roof (dz=-55 -> Z=254).
    CHECK(HasHighGroundOverThreat(309.0f, 98.0f), "roof Z=309 over Z=98 is high ground");
    CHECK(!HasHighGroundOverThreat(130.0f, 98.0f), "32u step is not full rooftop high ground");
    CHECK(CoverEffectiveDownZ(309.0f, 98.0f, true, false, kCoverMaxDownZ) == kHighGroundMaxDownZ,
          "healthy bot on roof clamps downward cover to 16u");
    CHECK(CoverEffectiveDownZ(309.0f, 98.0f, false, false, kCoverMaxDownZ) == kHighGroundDefDownZ,
          "reloading/suppressed bot on roof clamps downward cover to 24u");
    CHECK(CoverEffectiveDownZ(309.0f, 98.0f, false, true, kCoverMaxDownZ) == kCoverMaxDownZ,
          "hurt bot on roof may escape down up to 72u");
    CHECK(!CoverZDeltaAllowed(-55.0f, CoverEffectiveDownZ(309.0f, 98.0f, true, false, kCoverMaxDownZ), kCoverMaxUpZ),
          "Mustafa Z=309 -> dz=-55 off-roof cover is rejected");
    float dropScore = CoverElevationBonus(309.0f, 254.0f, 98.0f, 35.0f, true);
    float sameRoofScore = CoverElevationBonus(309.0f, 305.0f, 98.0f, 35.0f, true);
    CHECK(dropScore < 0.0f, "dropping down off existing roof high ground is penalized");
    CHECK(sameRoofScore > 30.0f, "same-roof cover retains full elevation advantage bonus");

    CHECK(ShouldHoldHighGroundInCombat(true, true, true, 0.0f, false),
          "healthy bot on roof holds high ground to shoot visible in-range enemy");
    CHECK(ShouldHoldHighGroundInCombat(true, true, false, 1.5f, false),
          "healthy bot on roof holds briefly when enemy ducks behind cover");
    CHECK(!ShouldHoldHighGroundInCombat(true, true, false, 3.0f, false),
          "bot on roof stops holding after 2.5s of no LOS");
    CHECK(!ShouldHoldHighGroundInCombat(true, false, true, 0.0f, false),
          "out-of-weapon-range bot (e.g. shotgun) does not freeze on roof");
    CHECK(!ShouldHoldHighGroundInCombat(true, true, true, 0.0f, true),
          "critically hurt bot is allowed to break off roof");

    const float sameRoofZ[4] = { 309.0f, 305.0f, 300.0f, 304.0f };
    const float streetDropZ[4] = { 309.0f, 104.0f, 104.0f, 305.0f };
    CHECK(!PathDropsOffHighGround(309.0f, sameRoofZ, 4, 48.0f),
          "same-roof path does not drop off high ground");
    CHECK(PathDropsOffHighGround(309.0f, streetDropZ, 4, 48.0f),
          "cross-street roof-to-roof path dropping to street is rejected");

    // Firing geometry: threat in sector 0 (east).
    unsigned short sillBlock  = 0x0000;
    unsigned short sillCrouch = (1u << 0);
    unsigned short cornerBlock = (1u << 0) | (1u << 11); // sector 0 blocked, sector 1 open
    unsigned short bunkerBlock = (1u << 0) | (1u << 1) | (1u << 11); // all adjacent blocked

    float sillBonus = CoverFiringGeometryBonus(true, true, sillBlock, sillCrouch, 0, 12,
                                               0.0f, 0.0f, 0.0f, 150.0f, 500.0f, 0.0f);
    float cornerBonus = CoverFiringGeometryBonus(true, false, cornerBlock, cornerBlock, 0, 12,
                                                 0.0f, 0.0f, 0.0f, 150.0f, 500.0f, 0.0f);
    float bunkerRetreat = CoverFiringGeometryBonus(true, false, bunkerBlock, bunkerBlock, 0, 12,
                                                   0.0f, 0.0f, -150.0f, 0.0f, 500.0f, 0.0f);
    float defensiveBonus = CoverFiringGeometryBonus(false, true, sillBlock, sillCrouch, 0, 12,
                                                    0.0f, 0.0f, 0.0f, 150.0f, 500.0f, 0.0f);

    CHECK(sillBonus >= kCoverLowSillBonus + kCoverLateralFlankBonus - 0.1f,
          "healthy sill cover on lateral flank gets both bonuses");
    CHECK(cornerBonus >= kCoverCornerPeekBonus + kCoverLateralFlankBonus - 0.1f,
          "healthy corner peek on lateral flank gets both bonuses");
    CHECK(bunkerRetreat == 0.0f, "blind bunker straight behind gets no aggressive firing bonus");
    CHECK(defensiveBonus == 0.0f, "defensive hurt/reload mode applies no aggressive firing bonus");

    // Healthy bots prefer shoot-over low cover over tall walls; defensive bots prefer tall walls.
    float healthyLow  = CoverProtectionScore(false, true, true);
    float healthyTall = CoverProtectionScore(true, true, true);
    float defLow      = CoverProtectionScore(false, true, false);
    float defTall     = CoverProtectionScore(true, true, false);
    CHECK(healthyLow > healthyTall + 50.0f,
          "healthy proactive cover strongly prefers shoot-over low cover over tall wall");
    CHECK(defTall > defLow + 40.0f,
          "defensive cover strongly prefers full standing tall wall over low cover");
    CHECK(CoverProtectionScore(false, false, true) < 0.0f
          && CoverProtectionScore(false, false, false) < 0.0f,
          "exposed cover scores negative in both modes");

    // Low sill next to a tall flank wall (isLowOnly=false, threat sector crouch-only) still gets sill bonus.
    unsigned short flankWallBlock  = (1u << 3) | (1u << 4) | (1u << 5);
    unsigned short flankWallCrouch = flankWallBlock | (1u << 0);
    float mixedSillBonus = CoverFiringGeometryBonus(true, false, flankWallBlock, flankWallCrouch, 0, 12,
                                                    0.0f, 0.0f, 0.0f, 150.0f, 500.0f, 0.0f);
    CHECK(mixedSillBonus >= kCoverLowSillBonus + kCoverLateralFlankBonus - 0.1f,
          "mixed tall-flank + low-front sill earns full shoot-over sill bonus");
}

int main()
{
    TestAssaultLaneSplit();
    TestFlankStagingAndEntryGeometry();
    TestCorridorBiasAndCellJitter();
    TestTacticalOverwatchScoringAndBreakoff();
    TestHeightAndAngleCombatCover();

    printf("test_tactical_geometry: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

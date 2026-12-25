// ============================================================================
// test_dm_compat.cpp - Host-native unit tests for insbots DM/FFA compatibility
//                      policy helpers & combat-hotspot ring buffer.
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TESTING_NATIVE 1
#include "dm_compat.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); } \
} while (0)

static void TestModeResolution()
{
    CHECK(DM_ResolveMode("auto", INSDM_STATE_MODE_OFF) == INSDM_STATE_MODE_OFF, "auto + OFF -> OFF");
    CHECK(DM_ResolveMode("auto", INSDM_STATE_MODE_TDM) == INSDM_STATE_MODE_TDM, "auto + TDM -> TDM");
    CHECK(DM_ResolveMode("AUTO", INSDM_STATE_MODE_FFA) == INSDM_STATE_MODE_FFA, "AUTO + FFA -> FFA");
    CHECK(DM_ResolveMode("0", INSDM_STATE_MODE_FFA) == INSDM_STATE_MODE_OFF, "explicit 0 overrides bridge");
    CHECK(DM_ResolveMode("off", INSDM_STATE_MODE_TDM) == INSDM_STATE_MODE_OFF, "explicit off overrides bridge");
    CHECK(DM_ResolveMode("1", INSDM_STATE_MODE_OFF) == INSDM_STATE_MODE_TDM, "explicit 1 forces TDM");
    CHECK(DM_ResolveMode("tdm", INSDM_STATE_MODE_OFF) == INSDM_STATE_MODE_TDM, "explicit tdm forces TDM");
    CHECK(DM_ResolveMode("2", INSDM_STATE_MODE_OFF) == INSDM_STATE_MODE_FFA, "explicit 2 forces FFA");
    CHECK(DM_ResolveMode("FFA", INSDM_STATE_MODE_TDM) == INSDM_STATE_MODE_FFA, "explicit FFA forces FFA");
    CHECK(DM_ResolveMode("garbage", INSDM_STATE_MODE_TDM) == INSDM_STATE_MODE_TDM, "unknown cfg falls back to bridge");
}

static void TestHostilityAndFriendlies()
{
    // OFF / TDM: cross-team hostile, same-team friendly, never self
    for (int m = INSDM_STATE_MODE_OFF; m <= INSDM_STATE_MODE_TDM; m++)
    {
        CHECK(!DM_IsHostile(m, 1, 1, 1, 1), "not hostile to self");
        CHECK(!DM_IsHostile(m, 1, 1, 2, 1), "not hostile to same team in OFF/TDM");
        CHECK( DM_IsHostile(m, 1, 1, 3, 2), "hostile to opposite team in OFF/TDM");
        CHECK(!DM_IsHostile(m, 1, 1, 4, 3), "not hostile to spectator");
        CHECK( DM_IsFriendly(m, 1, 1, 2, 1), "same team is friendly in OFF/TDM");
        CHECK(!DM_IsFriendly(m, 1, 1, 3, 2), "opposite team not friendly");
    }

    // FFA: everyone else on team 1 or 2 is hostile; nobody is friendly
    CHECK(!DM_IsHostile(INSDM_STATE_MODE_FFA, 1, 1, 1, 1), "FFA: not hostile to self");
    CHECK( DM_IsHostile(INSDM_STATE_MODE_FFA, 1, 1, 2, 1), "FFA: hostile to same underlying team");
    CHECK( DM_IsHostile(INSDM_STATE_MODE_FFA, 1, 1, 3, 2), "FFA: hostile to opposite underlying team");
    CHECK(!DM_IsHostile(INSDM_STATE_MODE_FFA, 1, 1, 4, 0), "FFA: ignores unassigned");
    CHECK(!DM_IsHostile(INSDM_STATE_MODE_FFA, 1, 1, 5, 3), "FFA: ignores spectator");
    CHECK(!DM_IsFriendly(INSDM_STATE_MODE_FFA, 1, 1, 2, 1), "FFA: never friendly to same team");
    CHECK(!DM_IsFriendly(INSDM_STATE_MODE_FFA, 1, 1, 3, 2), "FFA: never friendly to other team");
}

static void TestFeatureGates()
{
    CHECK( DM_SquadsAllowed(INSDM_STATE_MODE_OFF, false), "OFF always allows squads");
    CHECK( DM_SquadsAllowed(INSDM_STATE_MODE_TDM, true),  "TDM allows squads when dm_squads=1");
    CHECK(!DM_SquadsAllowed(INSDM_STATE_MODE_TDM, false), "TDM blocks squads when dm_squads=0");
    CHECK(!DM_SquadsAllowed(INSDM_STATE_MODE_FFA, true),  "FFA always blocks squads");

    CHECK( DM_TeamIntelAllowed(INSDM_STATE_MODE_OFF), "OFF allows team intel");
    CHECK( DM_TeamIntelAllowed(INSDM_STATE_MODE_TDM), "TDM allows team intel");
    CHECK(!DM_TeamIntelAllowed(INSDM_STATE_MODE_FFA), "FFA disables team intel");

    CHECK( DM_ObjectivesAllowed(INSDM_STATE_MODE_OFF, true),  "OFF allows objectives when cfg=1");
    CHECK(!DM_ObjectivesAllowed(INSDM_STATE_MODE_OFF, false), "OFF respects objectives=0");
    CHECK(!DM_ObjectivesAllowed(INSDM_STATE_MODE_TDM, true),  "TDM bypasses objectives");
    CHECK(!DM_ObjectivesAllowed(INSDM_STATE_MODE_FFA, true),  "FFA bypasses objectives");

    CHECK(!DM_ShouldHoldForIntermission(INSDM_STATE_MODE_TDM, INSDM_STATE_PHASE_WARMUP), "fight during warmup");
    CHECK(!DM_ShouldHoldForIntermission(INSDM_STATE_MODE_TDM, INSDM_STATE_PHASE_LIVE),   "fight during live");
    CHECK( DM_ShouldHoldForIntermission(INSDM_STATE_MODE_TDM, INSDM_STATE_PHASE_ENDED),  "hold during intermission");
    CHECK(!DM_ShouldHoldForIntermission(INSDM_STATE_MODE_OFF, INSDM_STATE_PHASE_ENDED),  "OFF never holds for DM intermission");

    CHECK(!DM_ExplosivesAllowed(INSDM_STATE_MODE_TDM, true, false), "bridge allow_explosives=0 blocks explosives");
    CHECK( DM_ExplosivesAllowed(INSDM_STATE_MODE_TDM, true, true),  "bridge allow_explosives=1 allows explosives");
    CHECK( DM_ExplosivesAllowed(INSDM_STATE_MODE_OFF, true, false), "OFF ignores DM explosive gate");

    CHECK( DM_ShouldSyncKillRefill(INSDM_STATE_MODE_TDM, true, true),  "sync kill refill when enabled");
    CHECK(!DM_ShouldSyncKillRefill(INSDM_STATE_MODE_TDM, true, false), "no sync when bridge refill=0");
    CHECK(!DM_ShouldSyncKillRefill(INSDM_STATE_MODE_OFF, true, true),  "no sync when OFF");

    // Spawn protection penalty makes a far unprotected target beat a close protected one
    float closeProt = DM_ApplySpawnProtectionScorePenalty(100.0f * 100.0f, true);
    float farOpen   = DM_ApplySpawnProtectionScorePenalty(3000.0f * 3000.0f, false);
    CHECK(farOpen < closeProt, "unprotected enemy outranks close spawn-protected enemy");
}

static void TestHotspotRing()
{
    DMHotspotRing ring;
    ring.Reset();

    // Coalescing nearby events into one slot
    ring.Record(1000.0f, 1000.0f, 0.0f, 10.0f);
    ring.Record(1050.0f, 1040.0f, 0.0f, 12.0f);
    CHECK(ring.CountLive(12.0f, 18.0f) == 1, "nearby events coalesce into 1 hotspot");

    // Distinct distant hotspot
    ring.Record(-1200.0f, 500.0f, 0.0f, 15.0f);
    CHECK(ring.CountLive(15.0f, 18.0f) == 2, "distant event gets its own hotspot");

    // Picking from origin returns a flanked point around a valid hotspot
    float ox = 0, oy = 0, oz = 0;
    bool ok = ring.PickTarget(16.0f, 18.0f, 0.0f, 0.0f, 0.0f, 3, 12345u, ox, oy, oz);
    CHECK(ok, "PickTarget finds live hotspot");

    // Different bot ordinals get different flank offsets even on the same hotspot
    DMHotspotRing single;
    single.Reset();
    single.Record(1000.0f, 0.0f, 0.0f, 20.0f);
    float aX, aY, aZ, bX, bY, bZ;
    CHECK(single.PickTarget(21.0f, 18.0f, 0.0f, 0.0f, 0.0f, 1, 777u, aX, aY, aZ), "bot 1 pick");
    CHECK(single.PickTarget(21.0f, 18.0f, 0.0f, 0.0f, 0.0f, 2, 777u, bX, bY, bZ), "bot 2 pick");
    float sep = sqrtf((aX - bX) * (aX - bX) + (aY - bY) * (aY - bY));
    CHECK(sep > 20.0f, "different bot ordinals flank from distinct offsets");

    // Expired hotspots are ignored
    CHECK(!ring.PickTarget(50.0f, 18.0f, 0.0f, 0.0f, 0.0f, 0, 1u, ox, oy, oz), "expired hotspots return false");

    // Hotspot right on top of the bot (<250u) is skipped
    CHECK(!single.PickTarget(21.0f, 18.0f, 1020.0f, 10.0f, 0.0f, 1, 1u, ox, oy, oz), "too-close hotspot skipped");
}

int main()
{
    printf("Running insbots DM compatibility unit tests...\n");
    TestModeResolution();
    TestHostilityAndFriendlies();
    TestFeatureGates();
    TestHotspotRing();
    printf("Result: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}

// ============================================================================
// test_difficulty.cpp - Host-native unit tests for insbots difficulty presets.
//
// Links directly against source/src/cfgvar.cpp and source/src/difficulty.cpp.
// ============================================================================
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfgvar.h"
#include "difficulty.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); } \
} while (0)

// Mirror the real plugin CfgVars (compiled defaults from insbots.cpp & bot_loadout.cpp)
static CfgVar cv_reaction("reaction", "0.6", "");
static CfgVar cv_aim_error("aim_error", "4.0", "");
static CfgVar cv_aim_speed("aim_speed", "260", "");
static CfgVar cv_recoil_control("recoil_control", "realistic", "");
static CfgVar cv_burst_pause("burst_pause", "0.45", "");
static CfgVar cv_fov("fov", "120", "");
static CfgVar cv_vis_range("vis_range", "2500", "");
static CfgVar cv_hear_range("hear_range", "1000", "");
static CfgVar cv_lose_time("lose_time", "1.2", "");
static CfgVar cv_intel_time("intel_time", "8", "");

static CfgVar cv_grenades("grenades", "0", "");
static CfgVar cv_grenade_chance("grenade_chance", "0.25", "");
static CfgVar cv_grenade_cooldown("grenade_cooldown", "30", "");
static CfgVar cv_m203_chance("m203_chance", "0.5", "");
static CfgVar cv_m203_obj_chance("m203_obj_chance", "0.4", "");
static CfgVar cv_m203_cooldown("m203_cooldown", "15", "");
static CfgVar cv_rpg_cooldown("rpg_cooldown", "3.0", "");

#define DECLARE_CLASS_CVARS(cls) \
    static CfgVar cv_##cls##_detect_range(#cls "_detect_range", "-1", ""); \
    static CfgVar cv_##cls##_engage_range(#cls "_engage_range", "-1", ""); \
    static CfgVar cv_##cls##_reaction(#cls "_reaction", "-1", ""); \
    static CfgVar cv_##cls##_aim_error(#cls "_aim_error", "-1", ""); \
    static CfgVar cv_##cls##_aim_speed(#cls "_aim_speed", "-1", ""); \
    static CfgVar cv_##cls##_recoil_control(#cls "_recoil_control", "inherit", ""); \
    static CfgVar cv_##cls##_recoil_percent(#cls "_recoil_percent", "-1", "");

DECLARE_CLASS_CVARS(rifle)
DECLARE_CLASS_CVARS(lmg)
DECLARE_CLASS_CVARS(sniper)
DECLARE_CLASS_CVARS(shotgun)
DECLARE_CLASS_CVARS(pistol)
DECLARE_CLASS_CVARS(rpg)
DECLARE_CLASS_CVARS(grenadelauncher)

// Unrelated server-layout CfgVars that presets must never touch
static CfgVar cv_quota("quota", "30", "");
static CfgVar cv_aggression("aggression", "1", "");
static CfgVar cv_smoke_chance("smoke_chance", "1", "");
static CfgVar cv_rpg_reserve_mags("rpg_reserve_mags", "9999", "");
static CfgVar cv_sniper_stop_dist("sniper_stop_dist", "4000", "");
static CfgVar cv_turret_aim_error("turret_aim_error", "4.0", "");

static void TestInitialStateAndParsing()
{
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_CUSTOM, "starts as DIFFICULTY_CUSTOM");
    CHECK(strcmp(Difficulty_GetCurrentName(), "custom") == 0, "initial name is 'custom'");
    CHECK(strcmp(cv_reaction.GetString(), "0.6") == 0, "initial compiled default untouched");

    CHECK(Difficulty_ParseName("easy")   == DIFFICULTY_EASY,   "parse easy");
    CHECK(Difficulty_ParseName("Normal") == DIFFICULTY_NORMAL, "parse Normal");
    CHECK(Difficulty_ParseName("HARD")   == DIFFICULTY_HARD,   "parse HARD");
    CHECK(Difficulty_ParseName("HeLl")   == DIFFICULTY_HELL,   "parse HeLl");
    CHECK(Difficulty_ParseName("custom") == DIFFICULTY_CUSTOM, "parse custom -> invalid preset");
    CHECK(Difficulty_ParseName("insane") == DIFFICULTY_CUSTOM, "parse unknown -> DIFFICULTY_CUSTOM");
    CHECK(Difficulty_ParseName("")       == DIFFICULTY_CUSTOM, "parse empty -> DIFFICULTY_CUSTOM");
    CHECK(Difficulty_ParseName(0)        == DIFFICULTY_CUSTOM, "parse null -> DIFFICULTY_CUSTOM");
}

static void TestTableCompletenessAndApply()
{
    int count = 0;
    const DifficultyEntry *table = Difficulty_GetTable(&count);
    CHECK(table != 0 && count > 0, "preset table is non-empty");

    // Every single entry must resolve cleanly with zero missing CfgVars
    const char *names[DIFFICULTY_COUNT] = { "easy", "normal", "hard", "hell" };
    for (int p = 0; p < DIFFICULTY_COUNT; p++)
    {
        int applied = -1, missing = -1;
        bool ok = Difficulty_ApplyByName(names[p], &applied, &missing);
        CHECK(ok, "apply succeeds for valid preset");
        CHECK(applied == count, "applied count matches table count");
        CHECK(missing == 0, "zero missing CfgVars in preset table");
        CHECK(strcmp(Difficulty_GetCurrentName(), names[p]) == 0, "active name matches applied preset");
    }

    // Verify Hard matches the autoexec.cfg baseline
    CHECK(Difficulty_ApplyByName("HARD"), "apply HARD (case-insensitive)");
    CHECK(strcmp(Difficulty_GetCurrentName(), "hard") == 0, "canonical lowercase 'hard'");
    CHECK(strcmp(cv_reaction.GetString(), "0.50") == 0, "hard reaction = 0.50");
    CHECK(strcmp(cv_aim_error.GetString(), "2.0") == 0, "hard aim_error = 2.0");
    CHECK(strcmp(cv_aim_speed.GetString(), "260") == 0, "hard aim_speed = 260");
    CHECK(strcmp(cv_recoil_control.GetString(), "perfect") == 0, "hard recoil_control = perfect");
    CHECK(strcmp(cv_burst_pause.GetString(), "0.45") == 0, "hard burst_pause = 0.45");
    CHECK(strcmp(cv_lmg_recoil_percent.GetString(), "100") == 0, "hard lmg_recoil_percent = 100");
    CHECK(strcmp(cv_sniper_aim_error.GetString(), "2.0") == 0, "hard sniper_aim_error = 2.0");
    CHECK(strcmp(cv_pistol_aim_error.GetString(), "1.0") == 0, "hard pistol_aim_error = 1.0");
    CHECK(strcmp(cv_m203_cooldown.GetString(), "0.5") == 0, "hard m203_cooldown = 0.5");
    CHECK(strcmp(cv_rpg_cooldown.GetString(), "1.0") == 0, "hard rpg_cooldown = 1.0");
    CHECK(strcmp(cv_grenades.GetString(), "1") == 0, "hard grenades = 1");

    // Unrelated server-layout CfgVars must remain completely untouched
    CHECK(strcmp(cv_quota.GetString(), "30") == 0, "quota untouched");
    CHECK(strcmp(cv_aggression.GetString(), "1") == 0, "aggression untouched");
    CHECK(strcmp(cv_smoke_chance.GetString(), "1") == 0, "smoke_chance untouched");
    CHECK(strcmp(cv_rpg_reserve_mags.GetString(), "9999") == 0, "rpg_reserve_mags untouched");
    CHECK(strcmp(cv_sniper_stop_dist.GetString(), "4000") == 0, "sniper_stop_dist untouched");
    CHECK(strcmp(cv_turret_aim_error.GetString(), "4.0") == 0, "turret_aim_error untouched");
}

static void TestNormalizationAcrossSwitches()
{
    // Pollute per-class overrides as if an admin ran custom `insbot set` commands
    cv_rifle_aim_error.SetValue("0.2");
    cv_rifle_reaction.SetValue("0.05");
    cv_rifle_recoil_control.SetValue("perfect");
    cv_lmg_recoil_control.SetValue("perfect");
    cv_lmg_recoil_percent.SetValue("100");
    cv_sniper_recoil_percent.SetValue("100");

    // Switching to easy must normalize all overrides cleanly
    CHECK(Difficulty_Apply(DIFFICULTY_EASY), "apply easy after polluted state");
    CHECK(strcmp(cv_rifle_aim_error.GetString(), "-1") == 0, "rifle_aim_error normalized to -1");
    CHECK(strcmp(cv_rifle_reaction.GetString(), "-1") == 0, "rifle_reaction normalized to -1");
    CHECK(strcmp(cv_rifle_recoil_control.GetString(), "inherit") == 0, "rifle_recoil_control normalized to inherit");
    CHECK(strcmp(cv_lmg_recoil_control.GetString(), "inherit") == 0, "lmg_recoil_control normalized to inherit");
    CHECK(strcmp(cv_lmg_recoil_percent.GetString(), "-1") == 0, "lmg_recoil_percent normalized to -1");
    CHECK(strcmp(cv_sniper_recoil_percent.GetString(), "-1") == 0, "sniper_recoil_percent normalized to -1");
    CHECK(strcmp(cv_recoil_control.GetString(), "realistic") == 0, "easy recoil_control = realistic");
    CHECK(strcmp(cv_grenades.GetString(), "0") == 0, "easy disables frag grenades");

    // Invalid preset must not mutate current state or values
    CHECK(!Difficulty_ApplyByName("bogus"), "reject bogus preset");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_EASY, "active preset unchanged after invalid apply");
    CHECK(strcmp(cv_grenades.GetString(), "0") == 0, "CfgVars unchanged after invalid apply");
}

static void TestCustomFlipTracking()
{
    CHECK(Difficulty_Apply(DIFFICULTY_HARD), "apply hard for tracking test");

    // Unrelated CfgVars do not flip difficulty
    CHECK(!Difficulty_IsControlledVar("quota"), "quota is not preset-controlled");
    CHECK(!Difficulty_IsControlledVar("turret_aim_error"), "turret_aim_error is not preset-controlled");
    CHECK(!Difficulty_OnCfgVarSet("quota", "16"), "changing quota keeps hard");
    CHECK(!Difficulty_OnCfgVarSet("aggression", "0.5"), "changing aggression keeps hard");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_HARD, "still hard after unrelated edits");

    // Equivalent numeric / case-insensitive writes do not spuriously flip
    CHECK(!Difficulty_OnCfgVarSet("aim_error", "2"), "numeric-equal '2' vs '2.0' keeps hard");
    CHECK(!Difficulty_OnCfgVarSet("recoil_control", "PERFECT"), "case-equal 'PERFECT' keeps hard");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_HARD, "still hard after equivalent edits");

    // Divergent edit on a preset-controlled var flips to custom
    CHECK(Difficulty_OnCfgVarSet("aim_error", "1.5"), "divergent aim_error flips to custom");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_CUSTOM, "now custom");
    CHECK(strcmp(Difficulty_GetCurrentName(), "custom") == 0, "difficulty_raw reports 'custom'");

    // Applying a preset again restores named tracking
    CHECK(Difficulty_Apply(DIFFICULTY_HELL), "apply hell");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_HELL, "now hell");
    CHECK(Difficulty_OnCfgVarSet("grenades", "0"), "divergent grenades flips hell to custom");
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_CUSTOM, "back to custom");

    // ResetState resets label without mutating CfgVars
    CHECK(Difficulty_Apply(DIFFICULTY_NORMAL), "apply normal");
    Difficulty_ResetState();
    CHECK(Difficulty_GetCurrent() == DIFFICULTY_CUSTOM, "reset flips label to custom");
    CHECK(strcmp(cv_reaction.GetString(), "0.70") == 0, "reset keeps CfgVar values intact");
}

int main()
{
    TestInitialStateAndParsing();
    TestTableCompletenessAndApply();
    TestNormalizationAcrossSwitches();
    TestCustomFlipTracking();

    printf("test_difficulty: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

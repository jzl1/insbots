// ============================================================================
// difficulty.cpp - compiled bot difficulty presets (see difficulty.h)
// ============================================================================
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>

#ifndef _WIN32
#include <strings.h>
#ifndef _stricmp
#define _stricmp strcasecmp
#endif
#endif

#include "cfgvar.h"
#include "difficulty.h"

static BotDifficultyPreset s_activeDifficulty = DIFFICULTY_CUSTOM;

static const char *s_presetNames[DIFFICULTY_COUNT] = {
    "easy",
    "normal",
    "hard",
    "hell"
};

// Columns:                       easy,       normal,     hard,       hell
// Hard is anchored on the production autoexec.cfg baseline; Easy, Normal, and
// Hell scale smoothly around it. All 7 weapon classes' recoil_control modes
// and rifle/lmg inherit overrides are normalized on every preset switch so
// stale manual tweaks never leak across presets.
static const DifficultyEntry s_difficultyTable[] = {
    // ---- Core Combat ----
    { "reaction",                       { "1.00",     "0.70",     "0.50",     "0.15"     } },
    { "aim_error",                      { "6.0",      "3.8",      "2.0",      "0.5"      } },
    { "aim_speed",                      { "180",      "220",      "260",      "420"      } },
    { "recoil_control",                 { "realistic","aimerror", "perfect",  "perfect"  } },
    { "burst_pause",                    { "0.80",     "0.60",     "0.45",     "0.15"     } },

    // ---- Perception & Awareness ----
    { "fov",                            { "95",       "110",      "120",      "165"      } },
    { "vis_range",                      { "1800",     "2200",     "2500",     "3800"     } },
    { "hear_range",                     { "600",      "850",      "1000",     "1600"     } },
    { "lose_time",                      { "0.7",      "1.0",      "1.2",      "2.5"      } },
    { "intel_time",                     { "5",        "9",        "15",       "25"       } },

    // ---- Weapon Class: Rifle (inherit globals; recoil_percent normalized) ----
    { "rifle_detect_range",             { "-1",       "-1",       "-1",       "-1"       } },
    { "rifle_engage_range",             { "-1",       "-1",       "-1",       "-1"       } },
    { "rifle_reaction",                 { "-1",       "-1",       "-1",       "-1"       } },
    { "rifle_aim_error",                { "-1",       "-1",       "-1",       "-1"       } },
    { "rifle_aim_speed",                { "-1",       "-1",       "-1",       "-1"       } },
    { "rifle_recoil_control",           { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "rifle_recoil_percent",           { "-1",       "-1",       "-1",       "100"      } },

    // ---- Weapon Class: LMG (inherit globals; recoil_percent normalized) ----
    { "lmg_detect_range",               { "-1",       "-1",       "-1",       "-1"       } },
    { "lmg_engage_range",               { "-1",       "-1",       "-1",       "-1"       } },
    { "lmg_reaction",                   { "-1",       "-1",       "-1",       "-1"       } },
    { "lmg_aim_error",                  { "-1",       "-1",       "-1",       "-1"       } },
    { "lmg_aim_speed",                  { "-1",       "-1",       "-1",       "-1"       } },
    { "lmg_recoil_control",             { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "lmg_recoil_percent",             { "-1",       "-1",       "100",      "100"      } },

    // ---- Weapon Class: Sniper ----
    { "sniper_detect_range",            { "4000",     "4000",     "4000",     "4000"     } },
    { "sniper_engage_range",            { "4000",     "4000",     "4000",     "4000"     } },
    { "sniper_reaction",                { "1.0",      "0.7",      "0.5",      "0.15"     } },
    { "sniper_aim_error",               { "4.0",      "3.0",      "2.0",      "0.2"      } },
    { "sniper_aim_speed",               { "160",      "185",      "210",      "340"      } },
    { "sniper_recoil_control",          { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "sniper_recoil_percent",          { "-1",       "-1",       "100",      "100"      } },

    // ---- Weapon Class: Shotgun ----
    { "shotgun_detect_range",           { "1400",     "1400",     "1400",     "1400"     } },
    { "shotgun_engage_range",           { "850",      "850",      "850",      "850"      } },
    { "shotgun_reaction",               { "0.9",      "0.7",      "0.5",      "0.15"     } },
    { "shotgun_aim_error",              { "5.5",      "3.8",      "2.0",      "0.6"      } },
    { "shotgun_aim_speed",              { "220",      "270",      "320",      "450"      } },
    { "shotgun_recoil_control",         { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "shotgun_recoil_percent",         { "-1",       "-1",       "-1",       "100"      } },

    // ---- Weapon Class: Pistol ----
    { "pistol_detect_range",            { "2000",     "2000",     "2000",     "2000"     } },
    { "pistol_engage_range",            { "1300",     "1300",     "1300",     "1300"     } },
    { "pistol_reaction",                { "0.9",      "0.7",      "0.5",      "0.15"     } },
    { "pistol_aim_error",               { "4.5",      "2.5",      "1.0",      "0.4"      } },
    { "pistol_aim_speed",               { "220",      "260",      "300",      "450"      } },
    { "pistol_recoil_control",          { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "pistol_recoil_percent",          { "-1",       "-1",       "-1",       "100"      } },

    // ---- Weapon Class: RPG ----
    { "rpg_detect_range",               { "2400",     "3200",     "4000",     "4500"     } },
    { "rpg_engage_range",               { "1800",     "2800",     "4000",     "4500"     } },
    { "rpg_reaction",                   { "0.8",      "0.45",     "0.2",      "0.10"     } },
    { "rpg_aim_error",                  { "4.0",      "2.5",      "1.0",      "0.2"      } },
    { "rpg_aim_speed",                  { "220",      "290",      "360",      "450"      } },
    { "rpg_recoil_control",             { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "rpg_recoil_percent",             { "-1",       "-1",       "100",      "100"      } },

    // ---- Weapon Class: Grenade Launcher (M203) ----
    { "grenadelauncher_detect_range",   { "3500",     "3500",     "3500",     "3500"     } },
    { "grenadelauncher_engage_range",   { "3500",     "3500",     "3500",     "3500"     } },
    { "grenadelauncher_reaction",       { "0.8",      "0.45",     "0.2",      "0.10"     } },
    { "grenadelauncher_aim_error",      { "3.5",      "2.0",      "1.0",      "0.3"      } },
    { "grenadelauncher_aim_speed",      { "200",      "250",      "300",      "420"      } },
    { "grenadelauncher_recoil_control", { "inherit",  "inherit",  "inherit",  "inherit"  } },
    { "grenadelauncher_recoil_percent", { "-1",       "-1",       "100",      "100"      } },

    // ---- Explosives & Ordnance ----
    { "grenades",                       { "0",        "1",        "1",        "1"        } },
    { "grenade_chance",                 { "0.0",      "0.20",     "0.50",     "0.75"     } },
    { "grenade_cooldown",               { "45",       "35",       "30",       "15"       } },
    { "m203_chance",                    { "0.20",     "0.45",     "0.80",     "0.95"     } },
    { "m203_obj_chance",                { "0.20",     "0.50",     "1.0",      "1.0"      } },
    { "m203_cooldown",                  { "25",       "10",       "0.5",      "0.25"     } },
    { "rpg_cooldown",                   { "10.0",     "4.0",      "1.0",      "0.5"      } },
};

static const int s_difficultyTableCount =
    (int)(sizeof(s_difficultyTable) / sizeof(s_difficultyTable[0]));

static bool TryParsePureNumber(const char *s, double *outVal)
{
    if (!s || !s[0]) return false;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) return false;
    char *end = 0;
    double v = strtod(s, &end);
    if (end == s) return false;
    while (*end && isspace((unsigned char)*end)) end++;
    if (*end != '\0') return false;
    if (outVal) *outVal = v;
    return true;
}

static bool ValuesEquivalent(const char *a, const char *b)
{
    if (!a) a = "";
    if (!b) b = "";
    while (*a == ' ' || *a == '\t') a++;
    while (*b == ' ' || *b == '\t') b++;
    const char *ae = a + strlen(a);
    while (ae > a && (ae[-1] == ' ' || ae[-1] == '\t')) ae--;
    const char *be = b + strlen(b);
    while (be > b && (be[-1] == ' ' || be[-1] == '\t')) be--;
    size_t la = (size_t)(ae - a);
    size_t lb = (size_t)(be - b);
    if (la == lb && _strnicmp(a, b, la) == 0) return true;
    double va = 0.0, vb = 0.0;
    if (TryParsePureNumber(a, &va) && TryParsePureNumber(b, &vb))
        return fabs(va - vb) < 1e-6;
    return false;
}

static const DifficultyEntry *FindEntry(const char *name)
{
    if (!name || !name[0]) return 0;
    for (int i = 0; i < s_difficultyTableCount; i++)
    {
        if (_stricmp(s_difficultyTable[i].name, name) == 0)
            return &s_difficultyTable[i];
    }
    return 0;
}

BotDifficultyPreset Difficulty_ParseName(const char *name)
{
    if (!name || !name[0]) return DIFFICULTY_CUSTOM;
    for (int i = 0; i < DIFFICULTY_COUNT; i++)
    {
        if (_stricmp(name, s_presetNames[i]) == 0)
            return (BotDifficultyPreset)i;
    }
    return DIFFICULTY_CUSTOM;
}

const char *Difficulty_PresetName(BotDifficultyPreset preset)
{
    if (preset >= 0 && preset < DIFFICULTY_COUNT)
        return s_presetNames[preset];
    return "custom";
}

BotDifficultyPreset Difficulty_GetCurrent()
{
    return s_activeDifficulty;
}

const char *Difficulty_GetCurrentName()
{
    return Difficulty_PresetName(s_activeDifficulty);
}

bool Difficulty_Apply(BotDifficultyPreset preset, int *outApplied, int *outMissing)
{
    if (outApplied) *outApplied = 0;
    if (outMissing) *outMissing = 0;
    if (preset < 0 || preset >= DIFFICULTY_COUNT)
        return false;

    int applied = 0;
    int missing = 0;
    for (int i = 0; i < s_difficultyTableCount; i++)
    {
        CfgVar *cv = CfgFind(s_difficultyTable[i].name);
        if (cv)
        {
            cv->SetValue(s_difficultyTable[i].values[preset]);
            applied++;
        }
        else
        {
            missing++;
        }
    }

    s_activeDifficulty = preset;
    if (outApplied) *outApplied = applied;
    if (outMissing) *outMissing = missing;
    return true;
}

bool Difficulty_ApplyByName(const char *name, int *outApplied, int *outMissing)
{
    BotDifficultyPreset preset = Difficulty_ParseName(name);
    if (preset == DIFFICULTY_CUSTOM)
    {
        if (outApplied) *outApplied = 0;
        if (outMissing) *outMissing = 0;
        return false;
    }
    return Difficulty_Apply(preset, outApplied, outMissing);
}

bool Difficulty_OnCfgVarSet(const char *name, const char *newValue)
{
    if (s_activeDifficulty == DIFFICULTY_CUSTOM)
        return false;

    const DifficultyEntry *entry = FindEntry(name);
    if (!entry)
        return false;

    if (!ValuesEquivalent(newValue, entry->values[s_activeDifficulty]))
    {
        s_activeDifficulty = DIFFICULTY_CUSTOM;
        return true;
    }
    return false;
}

void Difficulty_ResetState()
{
    s_activeDifficulty = DIFFICULTY_CUSTOM;
}

const DifficultyEntry *Difficulty_GetTable(int *outCount)
{
    if (outCount) *outCount = s_difficultyTableCount;
    return s_difficultyTable;
}

bool Difficulty_IsControlledVar(const char *name)
{
    return FindEntry(name) != 0;
}

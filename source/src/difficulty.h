// ============================================================================
// difficulty.h - compiled bot difficulty presets (easy, normal, hard, hell).
//
// Presets atomically update combat, perception, weapon-class combat/recoil,
// and ordnance CfgVars while leaving server-layout settings (quota, reserve,
// class quotas, reserve mags, stop_dist, aggression, smoke, turrets, nav)
// untouched. Editing any preset-controlled CfgVar via `insbot set` to a value
// that differs from the active preset flips the reported difficulty to
// "custom".
// ============================================================================
#pragma once

enum BotDifficultyPreset
{
    DIFFICULTY_CUSTOM = -1,
    DIFFICULTY_EASY   = 0,
    DIFFICULTY_NORMAL = 1,
    DIFFICULTY_HARD   = 2,
    DIFFICULTY_HELL   = 3,
    DIFFICULTY_COUNT  = 4
};

struct DifficultyEntry
{
    const char *name;
    const char *values[DIFFICULTY_COUNT];
};

// Parse a preset name (case-insensitive): "easy", "normal", "hard", "hell".
// Returns DIFFICULTY_CUSTOM if unrecognized.
BotDifficultyPreset Difficulty_ParseName(const char *name);

// Canonical lowercase name ("easy", "normal", "hard", "hell", or "custom").
const char *Difficulty_PresetName(BotDifficultyPreset preset);

// Currently active preset (starts as DIFFICULTY_CUSTOM on plugin load).
BotDifficultyPreset Difficulty_GetCurrent();
const char *Difficulty_GetCurrentName();

// Apply a named preset to all matching CfgVars.
// Returns true if the preset is valid (even if some CfgVars were missing in a
// partial test harness). outApplied / outMissing are optional diagnostic counts.
bool Difficulty_Apply(BotDifficultyPreset preset, int *outApplied = 0, int *outMissing = 0);
bool Difficulty_ApplyByName(const char *name, int *outApplied = 0, int *outMissing = 0);

// Notify the tracker that a CfgVar was written via `insbot set`.
// If `name` is controlled by the preset table and `newValue` differs from the
// active preset's value, flips the active difficulty to DIFFICULTY_CUSTOM.
// Returns true if the active difficulty flipped to DIFFICULTY_CUSTOM.
bool Difficulty_OnCfgVarSet(const char *name, const char *newValue);

// Reset state to DIFFICULTY_CUSTOM without changing any CfgVar values.
void Difficulty_ResetState();

// Read-only access to the preset table (for tests / diagnostics).
const DifficultyEntry *Difficulty_GetTable(int *outCount);
bool Difficulty_IsControlledVar(const char *name);

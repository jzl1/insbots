// ============================================================================
// fire_control_math.h - pure range-gating and semi-auto rapid tap-fire helpers.
//
// Deliberately free of Source engine types so both bot_think.cpp and host unit
// tests (source/test/test_fire_control.cpp) execute the exact same logic.
// ============================================================================
#pragma once

// True when a tracked target is still inside the bot's configured detect_range
// (or vis_range fallback). Non-positive detectRange fails closed.
inline bool InsTargetInDetectRange(float distSq, float detectRange)
{
    if (detectRange < 1.0f) return false;
    return distSq <= detectRange * detectRange;
}

// True when a target is inside the held weapon class's configured engage_range.
// Non-positive engageRange fails closed.
inline bool InsTargetInEngageRange(float dist, float engageRange)
{
    if (engageRange <= 0.0f) return false;
    return dist <= engageRange;
}

// True when combat should aim the weapon (and optionally raise ironsights /
// fire) at the current target. Targets between engage_range and detect_range
// may be chased to close distance, but bots must not aim or ADS at them until
// inside engage_range. Suppression orders always aim at the designated marker.
inline bool InsShouldAimAtTarget(bool suppressCombat, float dist, float engageRange)
{
    if (suppressCombat) return true;
    return InsTargetInEngageRange(dist, engageRange);
}

// Number of rapid semi-auto shots to fire in a single burst before taking a
// recoil-recovery burst pause. Bolt-action weapons (e.g. L42A1) always stay
// single-shot.
inline int InsSemiBurstCount(bool isBolt, bool isSniper, bool isShotgun,
                             bool isPistol, bool suppress)
{
    if (isBolt) return 1;
    if (suppress)
    {
        if (isShotgun) return 4;
        if (isSniper)  return 5;
        if (isPistol)  return 6;
        return 8; // semi-auto rifles (L1A1/FNFAL, or select-fire in semi)
    }
    if (isShotgun) return 3;
    if (isSniper)  return 3; // M14, SKS, SVD: controlled rapid follow-ups
    if (isPistol)  return 4; // M9, Makarov, 1911
    return 5;                // L1A1/FNFAL and rifles in semi mode
}

// Time between consecutive semi-auto trigger pulses inside a rapid burst.
//
// Engine contract (CWeaponBallisticBase::CanPrimaryAttack in server_i486.so):
// semi-auto weapons require BOTH
//   1. curtime - m_flLastPrimaryAttack >= GetCycleTime() (cyc = 60 / rpm), AND
//   2. (owner->m_afButtonPressed & IN_ATTACK) != 0 (a rising edge).
//
// Always guarantees strictly more than cyc + 1 tick (and at least 2 ticks) so
// IN_ATTACK is released between taps and never dropped by tick quantization.
inline float InsSemiTapInterval(float cyc, float tickDt, float recoil,
                                float control, float burstPause, bool suppress)
{
    if (tickDt < 0.005f) tickDt = 0.015f;
    if (cyc < 0.02f) cyc = 0.02f;
    if (recoil < 0.0f) recoil = 0.0f;
    if (control < 0.0f) control = 0.0f;
    if (control > 1.0f) control = 1.0f;
    if (burstPause < 0.0f) burstPause = 0.0f;

    float minTap = cyc + tickDt * 1.15f;
    float twoTicks = tickDt * 2.0f;
    if (minTap < twoTicks) minTap = twoTicks;

    if (suppress) return minTap;

    float extra = burstPause * (0.08f + 0.04f * recoil) * (1.25f - 0.75f * control);
    float interval = cyc + extra;
    if (interval < minTap) interval = minTap;
    return interval;
}

// True on a tick where emitting a 1-tick IN_ATTACK pulse will produce a clean
// rising edge (m_afButtonPressed & IN_ATTACK) in CBasePlayer::UpdateButtonState.
inline bool InsSemiCanPulseNow(float now, float nextShotTime,
                               int lastButtons, int attackBit)
{
    return (now >= nextShotTime) && ((lastButtons & attackBit) == 0);
}

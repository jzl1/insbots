// ============================================================================
// test_fire_control.cpp - host unit tests for fire_control_math.h & vehicle
// range gating.
//
// Simulates the exact engine semi-auto trigger contract decompiled from
// server_i486.so (CBaseCombatWeapon::ItemPostFrame + CWeaponBallisticBase::
// CanPrimaryAttack + CBasePlayer::UpdateButtonState) at both 66 Hz and 33 Hz.
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "fire_control_math.h"
#include "vehicle_target_math.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(expr) do { \
    if (expr) { g_pass++; } \
    else { \
        g_fail++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

static const int kInAttack = 1;

// Simulate one semi-auto burst against the real engine CanPrimaryAttack rules:
//   - rising edge required: ((lastButtons ^ buttons) & buttons & IN_ATTACK) != 0
//   - cycle time required:  curtime - lastPrimaryAttack >= cycleTime
// Returns how many shots the engine actually accepted; sets outPulses to how
// many IN_ATTACK ticks the bot emitted.
static int SimulateSemiBurst(float rpm, float tickDt, float recoil, float control,
                             float burstPause, bool isBolt, bool isSniper,
                             bool isShotgun, bool isPistol, bool suppress,
                             int &outPulses, float &outDuration)
{
    const float cyc = 60.0f / rpm;
    const int burstN = InsSemiBurstCount(isBolt, isSniper, isShotgun, isPistol, suppress);
    const float tapInterval = InsSemiTapInterval(cyc, tickDt, recoil, control, burstPause, suppress);

    int lastButtons = 0;
    float lastPrimaryAttack = -10.0f;
    float nextPrimaryAttack = -10.0f;
    float now = 10.0f;
    float startTime = now;
    float nextShotTime = now;
    float fireStateEnd = now + (float)burstN * tapInterval + 0.25f;
    int burstShots = 0;
    int engineFired = 0;
    outPulses = 0;

    for (int tick = 0; tick < 500; tick++)
    {
        int buttons = 0;
        if (burstShots >= burstN || now >= fireStateEnd)
        {
            outDuration = now - startTime;
            break;
        }
        if (InsSemiCanPulseNow(now, nextShotTime, lastButtons, kInAttack))
        {
            buttons |= kInAttack;
            burstShots++;
            outPulses++;
            nextShotTime = now + tapInterval;
        }

        // Exact CBasePlayer::UpdateButtonState rising-edge calculation:
        int buttonsChanged = lastButtons ^ buttons;
        int afButtonPressed = buttonsChanged & buttons;

        // Exact CBaseCombatWeapon::ItemPostFrame + CWeaponBallisticBase::CanPrimaryAttack:
        if ((buttons & kInAttack) != 0 && now >= nextPrimaryAttack)
        {
            if ((now - lastPrimaryAttack) >= cyc && (afButtonPressed & kInAttack) != 0)
            {
                engineFired++;
                lastPrimaryAttack = now;
                nextPrimaryAttack = now + cyc;
            }
        }

        lastButtons = buttons;
        now += tickDt;
    }
    return engineFired;
}

static void TestRangeGating()
{
    // Detect range: fails closed on <= 0 or < 1
    CHECK(!InsTargetInDetectRange(100.0f * 100.0f, 0.0f));
    CHECK(!InsTargetInDetectRange(100.0f * 100.0f, -1.0f));
    CHECK(InsTargetInDetectRange(1400.0f * 1400.0f, 1400.0f));
    CHECK(!InsTargetInDetectRange(1401.0f * 1401.0f, 1400.0f));

    // Engage range & aim gating: shotgun detect=1400, engage=850
    CHECK(!InsTargetInEngageRange(100.0f, 0.0f));
    CHECK(!InsTargetInEngageRange(100.0f, -10.0f));
    CHECK(InsTargetInEngageRange(850.0f, 850.0f));
    CHECK(!InsTargetInEngageRange(851.0f, 850.0f));

    // Between engage_range (850) and detect_range (1400): must NOT aim in normal combat
    CHECK(!InsShouldAimAtTarget(false, 1100.0f, 850.0f));
    // Inside engage_range: MUST aim
    CHECK(InsShouldAimAtTarget(false, 800.0f, 850.0f));
    // Covering fire suppression marker: always aims regardless of engage_range
    CHECK(InsShouldAimAtTarget(true, 2200.0f, 850.0f));

    // Vehicle true-distance check (must reject 1.1x maxRange even though 0.64 * 1.1^2 < 1.0)
    const float maxVehRange = 1500.0f;
    const float dOut = 1650.0f;
    const float distSq = dOut * dOut;
    CHECK(!InsVehicleInRange(distSq, maxVehRange));
    CHECK(InsVehicleInRange(distSq * 0.64f, maxVehRange)); // proves why hysteresis must run AFTER range check
}

static void TestSemiBurstCountsAndIntervals()
{
    // Burst counts
    CHECK(InsSemiBurstCount(true,  true,  false, false, false) == 1); // L42A1 bolt
    CHECK(InsSemiBurstCount(true,  true,  false, false, true)  == 1); // L42A1 bolt suppress
    CHECK(InsSemiBurstCount(false, false, false, false, false) == 5); // L1A1/FNFAL combat
    CHECK(InsSemiBurstCount(false, false, false, false, true)  == 8); // L1A1/FNFAL suppress
    CHECK(InsSemiBurstCount(false, true,  false, false, false) == 3); // M14/SKS/SVD combat
    CHECK(InsSemiBurstCount(false, false, true,  false, false) == 3); // M1014/TOZ combat
    CHECK(InsSemiBurstCount(false, false, false, true,  false) == 4); // M9/Makarov/1911 combat

    // L1A1 (650 RPM, cyc=0.0923s) interval ordering across difficulties at 66 Hz
    const float cyc = 60.0f / 650.0f;
    const float dt66 = 1.0f / 66.0f;
    float tSuppress = InsSemiTapInterval(cyc, dt66, 2.5f, 0.93f, 0.45f, true);
    float tHell     = InsSemiTapInterval(cyc, dt66, 2.5f, 1.00f, 0.15f, false);
    float tHard     = InsSemiTapInterval(cyc, dt66, 2.5f, 0.93f, 0.45f, false);
    float tNormal   = InsSemiTapInterval(cyc, dt66, 2.5f, 0.65f, 0.60f, false);
    float tEasy     = InsSemiTapInterval(cyc, dt66, 2.5f, 0.55f, 0.80f, false);

    CHECK(tSuppress > cyc + dt66);
    CHECK(tHell >= tSuppress);
    CHECK(tHard > tHell);
    CHECK(tNormal > tHard);
    CHECK(tEasy > tNormal);
    // Hard L1A1 should rapid-fire well above 350 RPM (interval < 0.17s)
    CHECK(tHard < 0.17f);
    // Suppress L1A1 should rapid-fire above 500 RPM (interval < 0.12s)
    CHECK(tSuppress < 0.12f);

    // Rising-edge guard
    CHECK(InsSemiCanPulseNow(10.5f, 10.5f, 0, kInAttack));
    CHECK(!InsSemiCanPulseNow(10.5f, 10.5f, kInAttack, kInAttack)); // still held -> must wait
    CHECK(!InsSemiCanPulseNow(10.49f, 10.5f, 0, kInAttack));        // too early
}

static void TestSimulatedEngineSemiFire()
{
    const float tickRates[2] = { 1.0f / 66.0f, 1.0f / 33.0f };
    for (int r = 0; r < 2; r++)
    {
        float dt = tickRates[r];
        int pulses = 0;
        float dur = 0.0f;

        // L1A1 (650 RPM) Hard combat: 5 shots, 0 dropped by engine
        int fired = SimulateSemiBurst(650.0f, dt, 2.5f, 0.93f, 0.45f,
                                      false, false, false, false, false, pulses, dur);
        CHECK(pulses == 5);
        CHECK(fired == 5);

        // L1A1 (650 RPM) Hell combat: 5 shots, 0 dropped by engine
        fired = SimulateSemiBurst(650.0f, dt, 2.5f, 1.00f, 0.15f,
                                  false, false, false, false, false, pulses, dur);
        CHECK(pulses == 5);
        CHECK(fired == 5);

        // L1A1 (650 RPM) covering fire: 8 rapid shots, 0 dropped by engine
        fired = SimulateSemiBurst(650.0f, dt, 2.5f, 0.55f, 0.80f,
                                  false, false, false, false, true, pulses, dur);
        CHECK(pulses == 8);
        CHECK(fired == 8);

        // M14 (290 RPM) Hard combat: 3 shots, 0 dropped
        fired = SimulateSemiBurst(290.0f, dt, 2.5f, 0.93f, 0.45f,
                                  false, true, false, false, false, pulses, dur);
        CHECK(pulses == 3);
        CHECK(fired == 3);

        // M1014 (200 RPM) Hard combat: 3 shots, 0 dropped
        fired = SimulateSemiBurst(200.0f, dt, 5.0f, 0.93f, 0.45f,
                                  false, false, true, false, false, pulses, dur);
        CHECK(pulses == 3);
        CHECK(fired == 3);

        // M9 (240 RPM) Hard combat: 4 shots, 0 dropped
        fired = SimulateSemiBurst(240.0f, dt, 4.0f, 0.93f, 0.45f,
                                  false, false, false, true, false, pulses, dur);
        CHECK(pulses == 4);
        CHECK(fired == 4);

        // L42A1 (55 RPM bolt-action): 1 shot, 0 dropped
        fired = SimulateSemiBurst(55.0f, dt, 2.5f, 0.93f, 0.45f,
                                  true, true, false, false, false, pulses, dur);
        CHECK(pulses == 1);
        CHECK(fired == 1);
    }
}

int main()
{
    TestRangeGating();
    TestSemiBurstCountsAndIntervals();
    TestSimulatedEngineSemiFire();
    printf("test_fire_control: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// ============================================================================
// test_hitbox_aim.cpp - host tests for infantry hitbox aim selection & math.
//
// Pure CRT-only tests for hitbox_aim_math.h (no engine, no SDK, no srcds).
//
// Build (x86 MSVC environment, from any directory):
//   cl.exe /nologo /EHsc /W3 /D_CRT_SECURE_NO_WARNINGS
//          /I <repo>\source\src
//          <repo>\source\test\test_hitbox_aim.cpp
//          /Fe:test_hitbox_aim.exe
// ============================================================================
#include <stdio.h>
#include <math.h>

#include "hitbox_aim_math.h"

static int g_pass = 0;
static int g_fail = 0;

static void Check(const char *what, bool ok)
{
    if (ok) { g_pass++; printf("  PASS  %s\n", what); }
    else    { g_fail++; printf("  FAIL  %s\n", what); }
}

static bool Near(float a, float b, float eps = 0.001f) { return fabsf(a - b) < eps; }

// Exact hitbox layout dumped from shipped iraqi_insurgent.mdl / us_rifleman.mdl.
static const InsHitboxDesc kInsPlayerHitboxes[] = {
    {  1, 4, { -3.75f, -4.55f, -6.0f }, {  3.75f,  2.95f,  6.0f }, "Pelvis"     },
    { 14, 5, { -1.50f, -3.50f, -2.25f}, { 13.50f,  3.50f,  3.25f}, "L Thigh"    },
    { 70, 7, { -2.50f, -2.50f, -2.50f}, { 14.50f,  2.50f,  2.50f}, "L Calf"     },
    { 71, 9, { -5.40f, -1.60f, -1.10f}, {  4.40f,  2.40f,  1.90f}, "L Foot"     },
    { 15, 6, { -1.50f, -3.50f, -2.95f}, { 13.50f,  3.50f,  2.55f}, "R Thigh"    },
    { 73, 8, { -2.50f, -2.50f, -2.30f}, { 14.50f,  2.50f,  2.70f}, "R Calf"     },
    { 74,10, { -4.50f, -1.60f, -1.70f}, {  3.50f,  2.40f,  1.30f}, "R Foot"     },
    {  2, 4, {  0.00f, -3.00f, -6.00f}, {  8.00f,  5.00f,  6.00f}, "Spine"      },
    {  3, 3, {  2.00f, -3.00f, -6.50f}, { 12.00f,  5.00f,  6.50f}, "Spine1"     },
    {  4, 2, {  0.70f, -2.50f, -2.00f}, {  3.70f,  1.50f,  2.00f}, "Neck"       },
    {  5, 1, { -1.00f, -3.00f, -2.50f}, {  7.00f,  4.00f,  2.50f}, "Head"       },
    {  7,11, {  0.00f, -2.50f, -2.90f}, { 12.00f,  1.50f,  1.10f}, "L UpperArm" },
    {  8,13, {  1.00f, -1.95f, -2.25f}, { 11.00f,  1.55f,  1.25f}, "L Forearm"  },
    {  9,13, {  0.70f, -0.70f, -2.00f}, {  6.70f,  2.10f,  2.00f}, "L Hand"     },
    { 11,12, {  0.00f, -2.50f, -1.10f}, { 12.00f,  1.50f,  2.90f}, "R UpperArm" },
    { 12,14, {  1.00f, -1.95f, -1.25f}, { 11.00f,  1.55f,  2.25f}, "R Forearm"  },
    { 13,14, {  0.20f, -0.40f, -1.70f}, {  6.20f,  1.40f,  2.50f}, "R Hand"     },
};

static void Test_InsModelSelection()
{
    int sel[INS_HITBOX_AIM_MAX_POINTS] = { -1, -1, -1 };
    int count = InsSelectAimHitboxes(
        kInsPlayerHitboxes,
        (int)(sizeof(kInsPlayerHitboxes) / sizeof(kInsPlayerHitboxes[0])),
        sel);

    Check("INS player model selects 3 hitboxes", count == 3);
    Check("priority 0 is Spine1 (group 3, idx 8) NOT Neck (group 2)", sel[0] == 8);
    Check("priority 1 is Head (group 1, idx 10)", sel[1] == 10);
    Check("priority 2 is Spine (group 4, idx 7) NOT Pelvis (idx 0)", sel[2] == 7);
}

static void Test_Hl2StyleFallbackSelection()
{
    // Non-INS custom model where group 2 is Chest and group 3 is Stomach.
    const InsHitboxDesc hl2Boxes[] = {
        { 1, 3, { -4, -4, -4 }, { 4, 4, 4 }, "ValveBiped.Bip01_Pelvis" },
        { 2, 2, { -5, -5, -5 }, { 5, 5, 5 }, "ValveBiped.Bip01_Spine2" },
        { 3, 1, { -3, -3, -3 }, { 3, 3, 3 }, "ValveBiped.Bip01_Head1"  },
    };
    int sel[INS_HITBOX_AIM_MAX_POINTS] = { -1, -1, -1 };
    int count = InsSelectAimHitboxes(hl2Boxes, 3, sel);
    Check("HL2-style model selects 3 hitboxes", count == 3);
    Check("HL2-style picks Spine2 (chest, idx 1) as slot 0", sel[0] == 1);
    Check("HL2-style picks Head (idx 2) as slot 1", sel[1] == 2);
    Check("HL2-style picks Pelvis (stomach, idx 0) as slot 2", sel[2] == 0);

    // Model with only group 2 Chest + group 1 Head (no group 3 or 4).
    const InsHitboxDesc twoBoxes[] = {
        { 2, 2, { -5, -5, -5 }, { 5, 5, 5 }, "Chest" },
        { 3, 1, { -3, -3, -3 }, { 3, 3, 3 }, "Head"  },
    };
    int sel2[INS_HITBOX_AIM_MAX_POINTS] = { -1, -1, -1 };
    int count2 = InsSelectAimHitboxes(twoBoxes, 2, sel2);
    Check("group-2 non-neck chest + head selects 2", count2 == 2);
    Check("group-2 non-neck chest is slot 0", sel2[0] == 0);
    Check("head is slot 1", sel2[1] == 1);

    // Neck-only group 2 must NOT be mistaken for chest.
    const InsHitboxDesc neckOnly[] = {
        { 4, 2, { -1, -1, -1 }, { 1, 1, 1 }, "Neck" },
        { 5, 1, { -3, -3, -3 }, { 3, 3, 3 }, "Head" },
    };
    int sel3[INS_HITBOX_AIM_MAX_POINTS] = { -1, -1, -1 };
    int count3 = InsSelectAimHitboxes(neckOnly, 2, sel3);
    Check("neck-only + head skips neck and selects head", count3 == 1 && sel3[0] == 1);

    // Null / empty / invalid-bone inputs fail closed.
    Check("null boxes returns 0", InsSelectAimHitboxes(0, 5, sel) == 0);
    Check("zero count returns 0", InsSelectAimHitboxes(twoBoxes, 0, sel) == 0);
    const InsHitboxDesc badBone[] = { { -1, 3, {0,0,0}, {1,1,1}, "Spine1" } };
    Check("negative bone index skipped", InsSelectAimHitboxes(badBone, 1, sel) == 0);
}

static void Test_SentinelAndTransform()
{
    float mat[3][4];
    InsInitBoneMatrixSentinel(mat);
    Check("sentinel matrix is rejected as non-finite", !InsBoneMatrixIsFinite(mat));

    float world[3] = { 0, 0, 0 };
    const float bbmin[3] = { 2.0f, -3.0f, -6.5f };
    const float bbmax[3] = { 12.0f, 5.0f,  6.5f };
    Check("transform rejects untouched sentinel matrix",
          !InsTransformHitboxCenter(bbmin, bbmax, mat, world));

    // All-zero matrix is also rejected.
    float zeroMat[3][4] = { {0,0,0,0}, {0,0,0,0}, {0,0,0,0} };
    Check("all-zero matrix is rejected", !InsBoneMatrixIsFinite(zeroMat));

    // 90-degree yaw rotation around Z + translation (100, 200, 50).
    // Local center is (7, 1, 0) -> rotated is (-1, 7, 0) -> world (99, 207, 50).
    float rotMat[3][4] = {
        {  0.0f, -1.0f,  0.0f, 100.0f },
        {  1.0f,  0.0f,  0.0f, 200.0f },
        {  0.0f,  0.0f,  1.0f,  50.0f }
    };
    Check("valid rotation matrix passes finite check", InsBoneMatrixIsFinite(rotMat));
    Check("transform succeeds on valid matrix",
          InsTransformHitboxCenter(bbmin, bbmax, rotMat, world));
    Check("transformed X is 99.0", Near(world[0], 99.0f));
    Check("transformed Y is 207.0", Near(world[1], 207.0f));
    Check("transformed Z is 50.0", Near(world[2], 50.0f));
}

static void Test_PlausibilityEnvelope()
{
    const float origin[3] = { 1000.0f, -500.0f, 128.0f };

    // Standing head at +66u with 12u lateral lean -> valid (must NOT be rejected!).
    const float standingHeadLean[3] = { 1012.0f, -500.0f, 194.0f };
    Check("standing leaning head (+66z, +12x) is valid",
          InsHitboxPointIsValid(standingHeadLean, origin));

    // Prone chest offset 28u horizontally at +9u Z -> valid.
    const float proneChest[3] = { 1028.0f, -500.0f, 137.0f };
    Check("prone horizontal chest (+28x, +9z) is valid",
          InsHitboxPointIsValid(proneChest, origin));

    // Bogus world-origin fallback (0,0,0) when player is at (1000,-500,128) -> rejected.
    const float worldOrigin[3] = { 0.0f, 0.0f, 0.0f };
    Check("world origin far from player is rejected",
          !InsHitboxPointIsValid(worldOrigin, origin));

    // Too high (+120u) -> rejected.
    const float tooHigh[3] = { 1000.0f, -500.0f, 248.0f };
    Check("point +120u above origin is rejected",
          !InsHitboxPointIsValid(tooHigh, origin));

    // Too low (-25u below feet) -> rejected.
    const float tooLow[3] = { 1000.0f, -500.0f, 103.0f };
    Check("point -25u below origin is rejected",
          !InsHitboxPointIsValid(tooLow, origin));

    // Duplicate filtering.
    const float existing[2][3] = {
        { 1000.0f, -500.0f, 173.0f },
        { 1000.0f, -500.0f, 194.0f }
    };
    const float dupPt[3] = { 1000.2f, -500.1f, 173.3f };
    const float distinctPt[3] = { 1000.0f, -500.0f, 160.0f };
    Check("nearby duplicate point is filtered",
          InsHitboxPointIsDuplicate(dupPt, existing, 2));
    Check("distinct point is kept",
          !InsHitboxPointIsDuplicate(distinctPt, existing, 2));
}

int main()
{
    Test_InsModelSelection();
    Test_Hl2StyleFallbackSelection();
    Test_SentinelAndTransform();
    Test_PlausibilityEnvelope();

    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

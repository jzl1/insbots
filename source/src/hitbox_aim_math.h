// ============================================================================
// hitbox_aim_math.h - pure rules for infantry hitbox selection and validation.
//
// Deliberately free of engine/SDK types so it compiles and runs on the host in
// milliseconds (source/test/test_hitbox_aim.cpp). bot_perceive.cpp is the
// runtime consumer.
//
// INS:MIC player models (iraqi_insurgent, us_rifleman, us_engineer, us_support)
// all declare a single hitbox set ('ins', 17 hitboxes) with custom hitgroup
// numbering that inserts Neck at group 2:
//   * group 1: Head   (bone 5,  8.0 x 7.0 x 5.0)
//   * group 2: Neck   (bone 4,  3.0 x 4.0 x 4.0)  <-- NOT chest!
//   * group 3: Spine1 (bone 3, 10.0 x 8.0 x 13.0) <-- upper chest
//   * group 4: Spine  (bone 2,  8.0 x 8.0 x 12.0) + Pelvis (bone 1)
//
// Aim priority is Chest (Spine1) -> Head -> Lower Torso (Spine), keeping the
// exact 3-ray budget of legacy BuildEnemyTargetPoints().
// ============================================================================
#pragma once

#include <math.h>

#define INS_HITBOX_AIM_MAX_POINTS 3

// INS:MIC hitgroup IDs measured directly from shipped player .mdl files.
#define INS_HITGROUP_HEAD    1
#define INS_HITGROUP_NECK    2
#define INS_HITGROUP_CHEST   3
#define INS_HITGROUP_STOMACH 4

// Physical plausibility envelope relative to pi->GetAbsOrigin():
//   * Standing head reaches ~68u + up to 12u lateral lean + jump/anim margin.
//   * Prone body extends ~35-40u horizontally in XY.
//   * 96u matches BuildEnemyTargetPoints()'s existing maxs.z sanity ceiling
//     while rejecting bogus (0,0,0) or corrupted bone transforms.
#define INS_HITBOX_MAX_DIST_FROM_ORIGIN 96.0f
#define INS_HITBOX_MIN_Z_OFFSET        -16.0f
#define INS_HITBOX_MAX_Z_OFFSET         96.0f

struct InsHitboxDesc
{
    int         bone;
    int         group;
    float       bbmin[3];
    float       bbmax[3];
    const char *boneName; // optional; may be NULL
};

inline bool InsHitboxFloatFinite(float v)
{
    return (v == v) && (v > -1e7f) && (v < 1e7f);
}

// Fill a 3x4 matrix with quiet NaN so an early return from
// CBaseAnimating::GetBoneTransform() (which leaves `out` untouched when
// GetModelPtr() is NULL or iBone is out of range) is unambiguously detected.
inline void InsInitBoneMatrixSentinel(float m[3][4])
{
    union { unsigned int u; float f; } qnan;
    qnan.u = 0x7FC00000u;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            m[r][c] = qnan.f;
}

inline bool InsBoneMatrixIsFinite(const float m[3][4])
{
    float rotMagSq = 0.0f;
    for (int r = 0; r < 3; r++)
    {
        for (int c = 0; c < 4; c++)
        {
            if (!InsHitboxFloatFinite(m[r][c])) return false;
            if (c < 3) rotMagSq += m[r][c] * m[r][c];
        }
    }
    // Reject an all-zero rotation matrix (degenerate / uninitialized buffer).
    return rotMagSq > 0.01f;
}

inline bool InsHitboxStrContainsI(const char *haystack, const char *needle)
{
    if (!haystack || !needle || !needle[0]) return false;
    for (const char *h = haystack; *h; h++)
    {
        const char *a = h;
        const char *b = needle;
        while (*a && *b)
        {
            char ca = *a;
            char cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
            if (ca != cb) break;
            a++;
            b++;
        }
        if (*b == '\0') return true;
    }
    return false;
}

// Select up to 3 hitbox indices in priority order:
//   0: Chest (INS group 3 / Spine1; falls back to non-neck group 2 on HL2-style models)
//   1: Head  (group 1 / Head)
//   2: Lower Torso (group 4 preferring Spine/Stomach over Pelvis; falls back to unused group 3)
//
// Returns the number of selected hitbox indices (0..3).
inline int InsSelectAimHitboxes(const InsHitboxDesc *boxes, int count,
                                int outIndices[INS_HITBOX_AIM_MAX_POINTS])
{
    if (!boxes || count <= 0 || !outIndices) return 0;

    // ---- Slot 0: Chest (Spine1) ----
    int chestIdx = -1;
    int chestScore = -1;
    for (int i = 0; i < count; i++)
    {
        if (boxes[i].bone < 0) continue;
        int score = -1;
        if (boxes[i].group == INS_HITGROUP_CHEST)
        {
            if (InsHitboxStrContainsI(boxes[i].boneName, "spine1")
                || InsHitboxStrContainsI(boxes[i].boneName, "chest"))
                score = 30;
            else if (!InsHitboxStrContainsI(boxes[i].boneName, "pelvis"))
                score = 20;
            else
                score = 5;
        }
        else if (boxes[i].group == INS_HITGROUP_NECK
                 && !InsHitboxStrContainsI(boxes[i].boneName, "neck"))
        {
            // Non-INS/HL2-style custom model where group 2 is chest.
            score = (InsHitboxStrContainsI(boxes[i].boneName, "chest")
                     || InsHitboxStrContainsI(boxes[i].boneName, "spine")) ? 15 : 10;
        }
        if (score > chestScore)
        {
            chestScore = score;
            chestIdx = i;
        }
    }

    // ---- Slot 1: Head ----
    int headIdx = -1;
    int headScore = -1;
    for (int i = 0; i < count; i++)
    {
        if (boxes[i].bone < 0 || i == chestIdx) continue;
        if (boxes[i].group != INS_HITGROUP_HEAD) continue;
        int score = InsHitboxStrContainsI(boxes[i].boneName, "head") ? 20 : 10;
        if (score > headScore)
        {
            headScore = score;
            headIdx = i;
        }
    }

    // ---- Slot 2: Lower Torso (Spine, preferring non-Pelvis) ----
    int lowerIdx = -1;
    int lowerScore = -1;
    for (int i = 0; i < count; i++)
    {
        if (boxes[i].bone < 0 || i == chestIdx || i == headIdx) continue;
        int score = -1;
        if (boxes[i].group == INS_HITGROUP_STOMACH)
        {
            bool isPelvis = InsHitboxStrContainsI(boxes[i].boneName, "pelvis");
            bool isSpine  = InsHitboxStrContainsI(boxes[i].boneName, "spine")
                         || InsHitboxStrContainsI(boxes[i].boneName, "stomach");
            if (isSpine && !isPelvis) score = 30;
            else if (!isPelvis)       score = 20;
            else                      score = 10;
        }
        else if (boxes[i].group == INS_HITGROUP_CHEST)
        {
            // HL2-style model where group 2 was picked as chest and group 3 is stomach.
            score = 15;
        }
        if (score > lowerScore)
        {
            lowerScore = score;
            lowerIdx = i;
        }
    }

    int outCount = 0;
    if (chestIdx >= 0) outIndices[outCount++] = chestIdx;
    if (headIdx  >= 0) outIndices[outCount++] = headIdx;
    if (lowerIdx >= 0) outIndices[outCount++] = lowerIdx;
    return outCount;
}

// Transform the center of a hitbox's local AABB through a 3x4 bone-to-world
// matrix (exact match for Source's VectorTransform).
inline bool InsTransformHitboxCenter(const float bbmin[3], const float bbmax[3],
                                     const float boneToWorld[3][4],
                                     float outWorld[3])
{
    if (!bbmin || !bbmax || !boneToWorld || !outWorld) return false;
    if (!InsBoneMatrixIsFinite(boneToWorld)) return false;
    for (int i = 0; i < 3; i++)
    {
        if (!InsHitboxFloatFinite(bbmin[i]) || !InsHitboxFloatFinite(bbmax[i]))
            return false;
    }

    float cx = 0.5f * (bbmin[0] + bbmax[0]);
    float cy = 0.5f * (bbmin[1] + bbmax[1]);
    float cz = 0.5f * (bbmin[2] + bbmax[2]);

    outWorld[0] = boneToWorld[0][0] * cx + boneToWorld[0][1] * cy
                + boneToWorld[0][2] * cz + boneToWorld[0][3];
    outWorld[1] = boneToWorld[1][0] * cx + boneToWorld[1][1] * cy
                + boneToWorld[1][2] * cz + boneToWorld[1][3];
    outWorld[2] = boneToWorld[2][0] * cx + boneToWorld[2][1] * cy
                + boneToWorld[2][2] * cz + boneToWorld[2][3];

    return InsHitboxFloatFinite(outWorld[0])
        && InsHitboxFloatFinite(outWorld[1])
        && InsHitboxFloatFinite(outWorld[2]);
}

inline bool InsHitboxPointIsValid(const float pt[3], const float origin[3])
{
    if (!pt || !origin) return false;
    for (int i = 0; i < 3; i++)
    {
        if (!InsHitboxFloatFinite(pt[i]) || !InsHitboxFloatFinite(origin[i]))
            return false;
    }

    float dx = pt[0] - origin[0];
    float dy = pt[1] - origin[1];
    float dz = pt[2] - origin[2];
    if (dz < INS_HITBOX_MIN_Z_OFFSET || dz > INS_HITBOX_MAX_Z_OFFSET)
        return false;

    float distSq = dx * dx + dy * dy + dz * dz;
    return distSq <= (INS_HITBOX_MAX_DIST_FROM_ORIGIN * INS_HITBOX_MAX_DIST_FROM_ORIGIN);
}

inline bool InsHitboxPointIsDuplicate(const float pt[3],
                                      const float existing[][3],
                                      int existingCount)
{
    for (int i = 0; i < existingCount; i++)
    {
        float dx = pt[0] - existing[i][0];
        float dy = pt[1] - existing[i][1];
        float dz = pt[2] - existing[i][2];
        if (dx * dx + dy * dy + dz * dz < 1.0f)
            return true;
    }
    return false;
}

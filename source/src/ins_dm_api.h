// ============================================================================
// ins_dm_api.h - Read-only C-ABI state interface exported by ins_dm via
//                CreateInterface("INSDM_State001") for cross-plugin consumers
//                such as insbots.
//
// Plain function-pointer struct (default __cdecl calling convention on x86)
// so Windows MSVC and Linux GCC builds interoperate with zero C++ vtable ABI
// assumptions. Consumers resolve ins_dm's module handle dynamically each frame
// (GetModuleHandleA / dlopen RTLD_NOLOAD) so hot-unloading ins_dm never leaves
// a dangling pointer.
// ============================================================================
#pragma once

#define INSDM_STATE_INTERFACE_VERSION "INSDM_State001"
#define INSDM_STATE_ABI_VERSION 1

enum InsDMStateMode
{
    INSDM_STATE_MODE_OFF = 0,
    INSDM_STATE_MODE_TDM = 1,
    INSDM_STATE_MODE_FFA = 2
};

enum InsDMStatePhase
{
    INSDM_STATE_PHASE_IDLE = 0,
    INSDM_STATE_PHASE_WARMUP = 1,
    INSDM_STATE_PHASE_LIVE = 2,
    INSDM_STATE_PHASE_ENDED = 3
};

struct InsDMStateV1
{
    int version;                           // INSDM_STATE_ABI_VERSION (1)
    int size;                              // sizeof(InsDMStateV1)
    int (*GetMode)();                      // 0=OFF, 1=TDM, 2=FFA
    int (*GetMatchPhase)();                // InsDMStatePhase (0..3)
    int (*GetAllowExplosives)();           // 0 or 1
    int (*GetRefillOnKill)();              // 0 or 1
    int (*IsSpawnProtected)(int entIndex); // 0 or 1
};

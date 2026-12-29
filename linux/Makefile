# Linux i386 build for insbots 0.20.0
#
# Requires the local hl2sdk-episode1 tree and a 32-bit-capable g++ toolchain:
#   apt install g++-multilib gcc-multilib
#
CC := g++
SDK := ../../../hl2sdk-episode1/hl2sdk-episode1
SRC := ../source/src
BUILD := build
OUT := ../insbots_i486.so

ARCH := -m32 -march=pentium4 -msse2 -mfpmath=sse -O2 -fno-math-errno -fno-trapping-math -fno-exceptions -fno-rtti -fvisibility=hidden -fvisibility-inlines-hidden -ffunction-sections -fdata-sections -flto
DEFS := -D_LINUX -DARCH=i486 -DNDEBUG -DINSBOT_PROFILER
DEFS += -Dstricmp=strcasecmp -D_stricmp=strcasecmp -D_strnicmp=strncasecmp -Dstrnicmp=strncasecmp
DEFS += -Dstrcmpi=strcasecmp -D_vsnprintf=vsnprintf -D_snprintf=snprintf
DEFS += -D_strdup=strdup -D_alloca=alloca
BUILD_TIME ?= $(shell LC_ALL=C date -u '+%b %d %Y %H:%M:%S')
VERSION_NUM ?=
VERSION_SUFFIX ?=
DEFS += -DBUILD_TIMESTAMP="\"$(BUILD_TIME)\""
ifneq ($(strip $(VERSION_NUM)),)
DEFS += -DINSBOTS_VERSION_NUM="\"$(VERSION_NUM)\""
endif
ifneq ($(strip $(VERSION_SUFFIX)),)
DEFS += -DINSBOTS_VERSION_SUFFIX="\"$(VERSION_SUFFIX)\""
endif
WARN := -Wall -Wno-unused-parameter -Wno-sign-compare -Wno-reorder -Wno-switch -Wno-write-strings -Wno-unknown-pragmas -Wno-deprecated-declarations -Wno-class-memaccess -Wno-format-truncation -Wno-stringop-truncation -fno-strict-aliasing
INC := -I$(SRC)
INC += -I$(SRC)/bot
INC += -I$(SDK)/public -I$(SDK)/public/tier0 -I$(SDK)/public/tier1 -I$(SDK)/public/dlls
INC += -I$(SDK)/public/engine -I$(SDK)/public/vstdlib -I$(SDK)/public/mathlib
INC += -I$(SDK)/game_shared -I$(SDK)/tier1
# game_shared/IEffects.h (used by turret.cpp) pulls in predictable_entity.h,
# which needs sendproxy.h. That header lives in $(SDK)/dlls, not public/dlls.
INC += -I$(SDK)/dlls
# -MMD -MP emit a .d file per object listing the headers it included, so a
# change to a header rebuilds every object that consumes it. Without this the
# pattern rule below depends ONLY on the .cpp, and a header-only edit is
# silently ignored: that is exactly how a fix to turret_math.h produced a
# "clean" build that still contained the old code.
CFLAGS := $(ARCH) $(DEFS) $(WARN) $(INC) -fPIC -MMD -MP

OBJS := $(BUILD)/sdk_glue.o $(BUILD)/cfgvar.o $(BUILD)/difficulty.o $(BUILD)/dm_compat.o $(BUILD)/nav.o $(BUILD)/objective.o
OBJS += $(BUILD)/voice.o $(BUILD)/profile.o $(BUILD)/bot_util.o $(BUILD)/bot_entry.o $(BUILD)/bot_loadout.o $(BUILD)/bot_cover.o $(BUILD)/bot_core.o $(BUILD)/bot_perceive.o $(BUILD)/bot_roster.o $(BUILD)/bot_ladder.o $(BUILD)/bot_body.o $(BUILD)/bot_steer.o $(BUILD)/bot_recover.o $(BUILD)/bot_doorway.o $(BUILD)/bot_path.o $(BUILD)/bot_weapons.o $(BUILD)/bot_squad.o $(BUILD)/bot_think.o $(BUILD)/turret.o $(BUILD)/insbots.o $(BUILD)/convar.o

all: $(OUT)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: $(SRC)/%.cpp | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: $(SRC)/bot/%.cpp | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/convar.o: $(SDK)/tier1/convar.cpp | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT): $(OBJS)
	$(CC) -m32 -shared -flto -Wl,--gc-sections -o $@ $(OBJS) -L$(SDK)/linux_sdk -l:tier0_i486.so -l:vstdlib_i486.so -lm -ldl

clean:
	rm -rf $(BUILD) $(OUT)

-include $(OBJS:.o=.d)

.PHONY: all clean

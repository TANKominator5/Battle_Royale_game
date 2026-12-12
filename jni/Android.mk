# Survive Royale - native module "game" (libgame.so), loaded by NativeActivity.
# Build through scripts/build.ps1; it passes SR_RELEASE=0|1.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE     := game
LOCAL_SRC_FILES  := ../src/platform/main_android.c \
                    ../src/platform/egl.c \
                    ../src/platform/gl_info.c \
                    ../src/platform/devprops.c \
                    ../src/platform/settings.c \
                    ../src/platform/log.c \
                    ../src/platform/memstat.c \
                    ../src/platform/input.c \
                    ../src/core/frame_stats.c \
                    ../src/core/pacer.c \
                    ../src/core/quality.c \
                    ../src/core/strbuf.c \
                    ../src/game/game.c \
                    ../src/game/anim.c \
                    ../src/game/items.c \
                    ../src/game/loot.c \
                    ../src/game/inventory.c \
                    ../src/game/weapons.c \
                    ../src/game/damage.c \
                    ../src/game/bots.c \
                    ../src/game/nav.c \
                    ../src/game/flight.c \
                    ../src/render/frame.c \
                    ../src/render/gl_util.c \
                    ../src/render/renderer.c \
                    ../src/ui/font.c \
                    ../src/ui/batch.c \
                    ../src/ui/debug_overlay.c \
                    ../src/ui/controls.c \
                    ../src/ui/hud.c \
                    ../src/ui/sights.c \
                    ../src/ui/inventory_ui.c \
                    ../src/ui/crate_ui.c \
                    ../src/ui/mapui.c \
                    ../src/test/m4_scene.c \
                    ../src/test/m4_bench.c \
                    ../src/world/map.c \
                    ../src/world/collide.c \
                    ../src/render/terrain.c \
                    ../src/render/sky.c \
                    ../src/render/detail_tex.c \
                    ../src/render/props_mesh.c \
                    ../src/render/doors.c \
                    ../src/render/actors.c \
                    ../src/render/loot_markers.c \
                    ../src/render/fx.c \
                    ../src/game/camera.c \
                    ../src/audio/audio_sles.c
LOCAL_C_INCLUDES := $(LOCAL_PATH)/../src $(LOCAL_PATH)/../shared

# Cortex-A7: NEON + VFPv4 verified in /proc/cpuinfo (docs/device/).
LOCAL_CFLAGS := -std=gnu11 -Wall -Wextra -Wshadow \
                -Werror=implicit-function-declaration -Werror=return-type \
                -O2 -ffast-math -fvisibility=hidden \
                -ffunction-sections -fdata-sections \
                -mfpu=neon-vfpv4 -mfloat-abi=softfp

# Keep the glue entry point alive under --gc-sections.
LOCAL_LDFLAGS := -Wl,--gc-sections -u ANativeActivity_onCreate
LOCAL_LDLIBS  := -llog -landroid -lEGL -lGLESv2

LOCAL_STATIC_LIBRARIES := android_native_app_glue

ifeq ($(SR_AUDIO),0)
  LOCAL_CFLAGS  += -DFEATURE_AUDIO=0
else
  LOCAL_LDLIBS  += -lOpenSLES
endif

ifeq ($(SR_RELEASE),1)
  LOCAL_CFLAGS  += -DSR_RELEASE=1 -flto
  LOCAL_LDFLAGS += -flto
else
  LOCAL_CFLAGS  += -DSR_RELEASE=0
endif

include $(BUILD_SHARED_LIBRARY)

$(call import-module,android/native_app_glue)

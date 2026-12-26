# Survive Royale — Plan

Offline, single-player, 10-minute survival game in the PUBG style, for a very old Android phone.
You drop from a helicopter onto a 1 km × 1 km map, loot gear, and survive 20 AI bots until 10:00, or kill the last one.
Pure C + NDK + OpenGL ES 2.0. No engine, no Java, no permissions, no network.

> Living document. `AGENTS.md` holds the hard rules. `docs/decisions.md` records approvals. `docs/perf_log.md` holds measured gate results.
> Status of every milestone: section 12.

---

## 0. Approved decisions (2026-11-29)

| # | Decision |
|---|---|
| Q1 | FPS targets follow the panel's **57.0 Hz** refresh: full rate = 57 FPS (17.54 ms), locked fallback = 28.5 FPS (35.1 ms). Heavy-scene acceptance = 1% lows ≥ 28 FPS. Budgets are still sized against 16.7 / 33.3 ms. |
| Q2 | The host baker is built with **MSVC 2022 x64** (v14.42, installed). The 32-bit MinGW gcc 6.3 is not used. |
| Q3 | Blob shadows are **opaque** discs (ground colour × 0.6, polygon offset), "for now". Blending stays limited to muzzle flash, tracer, HUD and, since 2026-12-27, impact dust and muzzle smoke. |
| Q4 | Bots fight each other: real combat when near, abstract duels when far (> 200 m). |
| Q5 | Loot **positions and tier/category tags are baked**. The concrete item is rolled per match from a per-match seed. |
| Q6 | **The last bot must fight the player** (section 7.4). The timer starts at Play. |
| Q7 | The map is **exactly 1000 m × 1000 m**, cut into 16×16 chunks of 62.5 m. |
| Name | **Survive Royale**, package `com.surviveroyale.game`, log tag `SurviveRoyale`. |
| Git | One commit per milestone (message style in AGENTS.md), pushed to `origin/main` (github.com/TANKominator5/Battle_Royale_game). |

---

## 1. Environment and device facts

### 1.1 Host toolchain (pinned in `scripts/env.ps1`)

| Component | Version / path | Note |
|---|---|---|
| Android SDK | `%LOCALAPPDATA%\Android\Sdk` | |
| NDK | **r26d 26.3.11579264** | min API 21, armeabi-v7a, ndk-build, clang 17.0.2. Fallback: r25b. |
| build-tools | **34.0.0** | aapt v1 (`-0 bin`), zipalign, apksigner.jar |
| platform jar | android-33 | for linking the manifest only |
| adb | 37.0.1 | |
| JDK | Microsoft JDK 17.0.14 | **The `java` on PATH is 1.8**, so scripts call JDK 17 explicitly |
| Host C compiler (baker) | MSVC 2022 v14.42 x64 (`cl`, located via vswhere) | `/O2 /fp:precise /W4`, never fast-math |
| Scripts | Windows PowerShell 5.1 (ASCII-only `.ps1`) | |

### 1.2 Device: Lava A3 (verified over adb unless marked)

| Fact | Value |
|---|---|
| OS | Android 5.1, API 22 (LMY47D), user build, `ro.config.low_ram=true` |
| SoC / CPU | sc8830 (Spreadtrum). 4× Cortex-A7 (0xc07 r0p5), 1.3 GHz. NEON, VFPv4, idiva, vfpd32 → `-mfpu=neon-vfpv4 -mfloat-abi=softfp` |
| GPU | "ARM, Mali-400 MP, OpenGL ES 2.0". Core count not reported (**ASSUMPTION: MP2**) |
| GL extensions | ETC1, OES_depth24, EXT_discard_framebuffer, OES_vertex_array_object (not relied on), OES_get_program_binary, OES_vertex_half_float. **No** OES_element_index_uint. |
| Display | 480×854 panel, 240 dpi (×1.5), ~226 ppi. **Real refresh 57.42 Hz (17.415 ms)**; HWC reports a nominal 57.0 / 17.544 ms (M1). In landscape the app gets 854×480. No on-screen navigation bar. |
| Composition | **HWC overlay only at native 854×480.** Any scaled buffer (`setBuffersGeometry` 640×360 … 427×240) is **GLES-composited** by SurfaceFlinger, an extra GPU pass of ~410k px per frame (M1). M4 decides. |
| EGL / GL (in-app, M1) | Config R5G6B5 + D24S8, no MSAA. `EGL_ANDROID_presentation_time` available (**timestamps are sticky**). Fragment: no highp, mediump = fp16. Vertex: fp32. 256/256 uniform vec4s (vertex/fragment), 12 varyings, 16 attribs, 0 vertex texture units, max texture 4096. |
| Cores | Only 2 of 4 online at idle (kernel hotplug) (M1) |
| Touch | Delivered in landscape 854×480 coordinates; TrackingId max 255. **The panel tracks at most 2 simultaneous touches** (user-verified, M3). The input layer handles 10. |
| RAM | MemTotal 457 MB (the spec said 384). ZRAM swap 400 MB. Snapshot: ~251 MB free incl. caches. |
| Not readable | LMK minfree, cpufreq governor, GPU clock (permission denied) |
| Full report | `docs/device/2026-11-29.txt` (`scripts/devinfo.ps1`) |

### 1.3 Still to verify

| Fact | Milestone |
|---|---|
| ~~Fragment precision, GL_MAX_* limits, in-app GL strings~~ | ✅ M1 (1.2) |
| ~~`setBuffersGeometry` scaling; HWC vs GLES composition~~ | ✅ M1: scaling works; scaled = GLES composition |
| ~~Present cadence at swap intervals 0/1/2; surface-recreate stall~~ | ✅ M1: 2 = 1; 0 = unthrottled; stall 5–7 ms |
| ~~Max simultaneous touches on the real panel~~ | ✅ M3: **2** (user test); coordinates always 854×480 screen space; the input layer handles 10 (injected) |
| GPU fill / vertex throughput; **cost of SurfaceFlinger's GLES composition** (640×360 scaled vs native 854×480 on HWC); thermal over 5 min | M4 |
| eMMC cold read speed (map load) | M5 |
| 30-minute thermal / frame-time drift | M29 |

### 1.4 Lifecycle facts (observed in M0)

- The process **survives back/finish**, so `android_main` runs again in the same process. All state lives in structs reset at entry; no file-scope state may assume a fresh process.
- **Screen-off** gives PAUSE, SAVE_STATE, STOP and CONFIG_CHANGED (the lock screen is portrait), usually **without TERM_WINDOW**. Rendering must be gated on resumed + focused + window, not on the window alone.
- Home gives PAUSE, LOST_FOCUS, TERM_WINDOW, SAVE_STATE, STOP. Returning gives START, RESUME, INIT_WINDOW, WINDOW_RESIZED, REDRAW_NEEDED, GAINED_FOCUS.
- (M1) An unhandled **MENU** key makes NativeActivity open an empty options panel that steals focus. The game consumes MENU.
- (M1) 10× home + 10× screen-off + back/relaunch: 12 surface rebuilds, context kept, 0 errors (`scripts/lifecycle_test.ps1`).
- (M29) An app opened over the game (the dialer, as an incoming call would) gives PAUSE, LOST_FOCUS, TERM_WINDOW, STOP like home. LOST_FOCUS pauses the match at once (clock, bots, everything). `am kill` while in the background (what the low-memory killer does) ends the process without DESTROY; the next launch is a normal cold start. The notification shade cannot be opened over adb on this phone (fullscreen keeps focus), so it is checked by hand.
- (M29) Context loss: `app_context_rebuild` destroys surface + context, marks every GL object lost, creates a new context and re-uploads everything from the assets (≈ 95 ms, 0 GL errors). It runs on EGL_CONTEXT_LOST from the swap or from eglMakeCurrent when a surface is created.

---

## 2. Architecture

### 2.1 Key decisions

| Decision | Chosen | Rejected alternative (why) |
|---|---|---|
| Language | C (gnu11) | C++ (no benefit without the STL) |
| Build | ndk-build + aapt/zipalign/apksigner from PowerShell | Gradle (forbidden); CMake + Ninja (Ninja not installed, extra layer) |
| Threading | One game thread (the glue thread) does input, sim, AI and GL | Render thread (+1 frame latency, sync cost on in-order A7). Contingency: one AI worker thread at M26 if over budget. |
| Simulation | Fixed 60 Hz plus render interpolation | 30 Hz + interpolation (saves < 0.3 ms per frame, adds ~17 ms latency) |
| Memory | One arena (mmap'd at init, 24 MB reserve) plus fixed pools. Debug builds count calls via `--wrap=malloc`. | Heap (fragmentation; zero-malloc can't be verified) |
| Asset files | `map.bin` (locked, checksummed) + `props.bin` (meshes + textures) | Embedded arrays (no validation); one file (prop changes would break the map lock) |
| Font | M2 (done): own 5×7 glyph table (ASCII 32–126, lowercase drawn as uppercase), expanded at GL init into a 128×64 LA88 atlas with a white cell (dev exception). M18 (done): own stroke font with lowercase + the 5×7 atlas baked into **ui.bin** (kept out of props.bin so the map lock is untouched). | Third-party font data (licensing); system-font rasterising (licensing) |
| Map residency | mmap the uncompressed asset → upload VBO/IBO → copy CPU sections (~0.8 MB) → close | Per-chunk streaming (geometry is only ~5 MB; streaming risks hitches) |
| Colliders | AABB + vertical cylinders; buildings rotate only in 90° steps | Oriented boxes / mesh colliders |

### 2.2 Modules

| Module | Owns | Reads |
|---|---|---|
| `platform/` | glue, lifecycle, EGL, window geometry, input queue, clock, AAssetManager (the only Android/EGL code) | — |
| `core/` | arena, pools, math, CRC32, grid queries, DDA raycast, collision, match RNG | — |
| `world/` | map data (read-only after load) + validation | `shared/mapfile.h` |
| `game/` | all mutable sim state: player, bots (SoA), loot, inventory, weapons, damage, match, hints, screens | world, core |
| `render/` | GL objects, state cache, culling, draw list, dynamic rings, quality level; can rebuild after context loss | world, game (read-only) |
| `ui/` | HUD, controls, menus, quad batcher, text (reference units 854×480) | game, input |
| `audio/` | OpenSL ES (`FEATURE_AUDIO`, M30) | game events |
| `shared/` | `mapfile.h`, `propsfile.h`: structs, enums and static asserts only | — |
| `tools/baker/` | **all** generation code; never compiled into the APK | shared |

### 2.3 Data layouts (structure of arrays)

| Set | Capacity | Fields |
|---|---|---|
| Characters (0 = player) | `MAX_CHARS 32` | pos/vel xyz, yaw, pitch, prev pos/yaw (interpolation), hp, boost, state, flags, helmetLv/Dur, vestLv/Dur, bagLv, wpn[2], wpnAmmo[2], activeSlot, ammo[3], meds[3], animPhase, cell |
| Bot AI (parallel) | 32 | aiState, aiTimer, targetIdx, lastKnown xz, goal xz, stuckTimer, reactTimer, lodTier, tickSlot, roamNode, lootTarget |
| Loot | `MAX_LOOT 192` | xyz, itemId, count, flags, cell, chunk |
| Static colliders | ~4,000 (from the map) | `Collider16` (min/max int16 at 1/16 m, type, flags, owner) |
| Dynamic grid | 32×32 cells (31.25 m each) | cellHead[1024], next[32] (rebuilt every tick) |
| FX / events | tracers 32, flashes 8, puffs 16, damage events 32 | rings |

### 2.4 Main loop and frame pacing

1. `ALooper_pollOnce` (timeout 0 when active, −1 when paused or stopped).
2. CLOCK_MONOTONIC; `acc += min(dt, 250 ms)`; reset on resume.
3. Freeze the input snapshot.
4. Fixed steps while `acc ≥ 1/60` and steps < 4: player, physics, weapons, the bot steering slice, the AI/perception round-robin slice, the match timer.
5. `alpha = acc/DT`; characters and the camera are rendered interpolated.
6. Quality governor.
7. Render: cull → draw list → submit → `glDiscardFramebufferEXT(depth)` → `eglSwapBuffers`.
8. Stats → `PERF` log every 5 s.

| Mode | Mechanism | When a frame misses |
|---|---|---|
| FULL (57.4) | `eglSwapInterval(1)`; period P measured from swap deltas (17.415 ms) | The frame shows one vsync late (measured: 20 ms frames give 100/26 judder at 47.6 FPS); interpolation keeps speeds correct |
| HALF (28.7) | **Measured in M1:** swap interval 2 is ignored, so each frame gets `eglPresentationTimeANDROID(prev + 2P)`, plus a sleep until `prev_start + 2P` to keep the queue shallow. Reset the timestamp to AUTO when leaving HALF (sticky). Sleep-only fallback judders (19/87/20). | Steady 34.83 ms frames: **0/126/0** even with 20 ms CPU frames |
| Never | `glFinish`, `glReadPixels`, mid-frame FBO switches | — |

Estimated sim step cost: player 0.10 + 20-bot steering 0.30 + hitscan/timers 0.05 ≈ 0.45 ms. At 60 Hz that is about 2.8% of 16.7 ms.

### 2.5 File tree

```
AGENTS.md PLAN.md README.md AndroidManifest.xml .gitignore .gitattributes
jni/Android.mk jni/Application.mk
src/config.h
src/platform/  main_android.c log.h  (+ egl.c input.c clock.c asset.c lifecycle.c)
src/core/      arena.c pool.h math.h crc32.c rng.h grid.c ray.c collide.c perf.c
src/world/     map.c props.c
src/render/    gl_state.c shaders.h programs.c terrain.c chars.c dyn.c sky.c fx.c cull.c drawlist.c quality.c
src/ui/        batch.c font.c hud.c controls.c menus.c inventory_ui.c debug_overlay.c
src/game/      game.c screens.c player.c camera.c physics.c items.c inventory.c loot.c weapons.c damage.c
               meds.c drop.c bots.c bot_fsm.c steer.c perception.c match.c hints.c
src/audio/     audio_sles.c
shared/        mapfile.h propsfile.h
tools/baker/   main.c cli.c rng.c dmath.c noise.c heightmap.c water.c sites.c roads.c settlements.c compound.c
               scatter.c lighting.c mesh_terrain.c mesh_props.c tex.c etc1enc.c colliders.c grid.c loot.c
               landing.c flight.c roam.c audit.c checks.c stats.c writer.c preview_bmp.c export_ply.c sweep.c
scripts/       env build install run perf logcat shot devinfo (M0) | pacing_test lifecycle_test (M1) | build_baker bake sweep verify_map install_hooks (M5+)
assets/        map.bin props.bin      (committed baker outputs)
config/        map_lock.txt
docs/          device/ shots/ perf_log.md decisions.md
build/ previews/                      (gitignored)
```

### 2.6 `config.h` groups (each tunable is a `#define` with a comment)

Build (`FEATURE_AUDIO`, `FEATURE_PERF_OVERLAY`, `FEATURE_MALLOC_GUARD`) · Display (resolution ladder, `COLOR_FORMAT_565`, `DEPTH_BITS_PREF 24`) · Pacing (`SIM_HZ 60`, `MAX_STEPS 4`, `DT_CLAMP_MS 250`, `HALF_RATE_MARGIN_MS 1.5`) · Quality (`Q_DOWN_MS 20`, `Q_DOWN_HALF_MS 36`, `Q_WINDOW_S 2`, `Q_RESTORE_S 10`, `Q_BLOCK_S 60`, view and bot ladders) · Memory (`ARENA_MB 24`, pool caps, `DYN_RING 3`) · World (`MAP_SIZE_M 1000`, `CHUNK_COUNT 16`, `HM_RES 513`, `GRID_COUNT 32`, `LOD0_DIST 80`, `FAR_PLANE 250`, `NEAR_PLANE 0.5`, `FOG_START 60`, `FOG_END 240`) · Camera · Player · Drop · Match · AI · Controls/HUD rectangles.

---

## 3. Budgets (re-baselined by M4, approved 2026-11-29)

### 3.1 Memory (PSS)

| Subsystem | MB | Note |
|---|---|---|
| Process baseline (ART runtime, zygote share, .so mmaps) | 4 | **Measured: 3.1 MB (M0), 4.0 MB with a live GLES context (M1)** |
| Mali driver + 4 programs | 18 | Driver/GPU memory is **not attributed to PSS** on this phone (no Graphics/GL rows). System-wide cost at M1 ≈ 2.6 MB. Track it with `/proc/meminfo` deltas, not PSS. |
| Window buffers (3 × 640×360 RGB565) + depth | 2.3 | |
| Static GL geometry | 6 | may not show in PSS (memtrack); cross-check `/proc/meminfo` |
| Textures | 1 | |
| Arena: map CPU sections / game state / staging + scratch | 1 / 1 / 3 | |
| Props meshes | 0.5 | |
| Audio (optional) | 3 | |
| **Total target** | **≈ 40** | target 60–80; **ceiling 100** |

### 3.2 CPU ms per frame

Budgets are unchanged (they still bound the code); the M4 column is the measured cost of the equivalent synthetic work, so the budgets carry large margins.

| Subsystem | @16.7 | @33.3 | M4 measured |
|---|---|---|---|
| Events + input | 0.2 | 0.2 | 0.01–0.02 (M3) |
| Fixed-step sim (1 / 2 steps) | 0.6 | 1.2 | 0.11 per step incl. 20 bots' steering + collision (proxy) |
| Bot FSM + steering (20 bots) | 1.5 | 2.5 | (in the line above) |
| Perception raycasts | 0.6 | 1.2 | 3.6 µs per 30–150 m ray → ≈ 165 rays per 0.6 ms |
| Loot / inventory / match | 0.1 | 0.2 | — |
| Camera + culling + sort | 0.5 | 0.5 | frustum test of 256 chunks 18 µs |
| Dynamic batches | 0.4 | 0.4 | — |
| HUD build | 0.5 | 0.5 | overlay + controls ≈ 0.3–0.5 (M2/M3) |
| GL submit (≤ 60 draws; ≤ 90 heavy) | 3.0 | 3.0 | ≈ 20 µs/draw: 1.2 ms @ 60, 1.8 ms @ 89 |
| Swap / driver | 1.0 | 1.0 | 0.8–1.4 |
| Debug overlay | 0.3 | 0.3 | 0.1–0.5 avg |
| **Total** | **8.7** | **11.0** | **2.0 for the full M4 scene (thread CPU)** |

Measured with thread-CPU timers (`SRPerf` log) and `scripts/calibrate.ps1` (section F).

### 3.3 GPU per frame

| Item | Draws | Tris |
|---|---|---|
| Chunks at LOD0 (≤ 80 m; terrain + statics + water merged) | ~5 | ~5,500 |
| Chunks at LOD1 (80–250 m) | ~18 | ~4,100 |
| Near characters (6 × soldier + weapon) | 12 | 1,860 |
| Far characters (6 × LOD1) | 6 | 360 |
| Dynamic world batch (loot + blob shadows) | 1 | 450 |
| Sky / FX / HUD | 1 / 1 / 2 | 64 / 40 / 500 |
| **Total** | **≈ 46** | **≤ 12,000 typical** |

- **G2 trial (2026-12-23): typical scenes 18k tris / 60 draws; heavy scenes (towns + combat) hard caps 20k tris / 90 draws.** The table above is the original M4 estimate. Keep the per-area limits at 3,600 near / 700 far. 4 programs, 3 textures (≤ 512² POT).
- **GPU time ≤ 8 ms per frame** for our own rendering (fence-timed). The M4 reference scene uses 4.0 ms; this keeps ≥ 9 ms for SurfaceFlinger's GPU composition, spikes and thermal margin.
- **Fill:** one extra full-screen P0 layer at 640×360 costs 1.30 ms (≈ 177 Mpix/s). Keep average shaded overdraw ≤ 2.5. Textures ≤ 0.5 MB (ETC1 vs RGB565 made no measurable difference).
- **Resolution:** **720×405 is the default** (chosen at VC1, M8; GPU 3.76 ms on terrain); 640×360 is the first adaptive step down. **Native 854×480 is rejected**: ≈ 4× the GPU/pipeline time and 2–3 missed vsyncs per 126 frames. **720×405 will be A/B-tested at M8 (VC1)** for sharpness (estimated +0.7 ms GPU); you pick.
- **How measured:** fence timing (`EGL_KHR_fence_sync`, dev prop `debug.sr.gputime`), SurfaceFlinger presents, and a headroom search with full-screen layers (`scripts/calibrate.ps1`). Never use swap interval 0 to measure cost on this driver.

---

## 4. Rendering

### 4.1 Shader programs

| ID | Use | Vertex shader | Fragment shader | Blend |
|---|---|---|---|---|
| P0 WORLD | terrain/statics/water chunks, loot markers, blob shadows | highp; chunk-local int16 positions × camera-relative MVP; `uv = pos.xz·DETAIL_SCALE`; per-vertex fog (lowp varying) | mediump: `col·mix(1, detail·2, a)`, then fog mix; varying used directly as the UV | none |
| P1 CHAR | soldiers, weapons, helicopter, parachute | highp; blended bones, tint by level, cloth UV from rest pose | lowp/mediump | shared world detail atlas, blue channel |
| P2 UNLIT | sky dome (`z = w`), flash, tracer, smoke, dust and fragments | highp | lowp | additive flash/tracers; alpha smoke/dust; opaque fragments |
| P3 UI | HUD, menus, text | mediump | mediump tex × colour | alpha |

### 4.2 Vertex formats (12 bytes each; 16-bit indices)

| Format | Layout |
|---|---|
| World | int16 xyz (1/128 m, chunk-local: x,z 0–8000; y 0–256 m), int16 pad, u8 rgb (baked lit colour), u8 detail weight |
| Character | int16 xyz (1/1024 m), int16 partId, u8 rgb shade, u8 tintFlag |
| Unlit | int16 xyz, pad, u8 rgba |
| UI | int16 xy, u16 uv (normalized), u8 rgba |

One big VBO/IBO per class; the attribute pointer offset is set per draw (ES 2.0 has no base vertex). Each chunk has ≤ 65,535 vertices.

### 4.3 Terrain

- Collision heightmap: 513×513 u16 (1/256 m), step 1000/512 ≈ 1.953 m.
- 16×16 chunks of 62.5 m.
  - LOD0: 16×16 quads (3.906 m), 512 tris + 128 skirt tris.
  - LOD1: 8×8 quads (7.81 m), 128 + 32 skirt tris.
- Skirts are 2 m deep (rejected: 16 stitched index variants).
- LOD switch at 80 m with 8 m hysteresis. Statics switch with their chunk: pine 50 → 12, house 250 → 40, rock 30 → 8.

### 4.4 Culling and order

- Ring lookup within the far radius, then chunk AABB vs frustum.
- Order: P0 chunks front to back → P0 dynamic → P1 characters front to back → P2 sky → P2 additive FX → P3 HUD.
- GL state cache. Each dynamic stream is a ring of 3 VBOs.
- `glClear(color|depth)` first; `glDiscardFramebufferEXT(depth)` before swap.

### 4.5 Fog, sky, textures, precision

- **Fog:** per vertex, `smoothstep(60, 240, d)²`, colour #B8C2C4.
- **Sky:** dome, #4E8AC2 → #BCCFDC above the fog horizon, with the sun glow baked into vertex colours.
- **Textures:**
  - T0: detail 256² (ETC1 / RGB565 fallback, repeating, mipmapped).
  - T1: UI 256² LA88 (font, icons, 2 px gutters, mips).
  - T2: 512² atlas reserved (needs a UV attribute).
- **Precision:** fragment shaders use mediump/lowp only. Depth is 24-bit with a 0.5 m near plane.

### 4.6 Characters

- One draw per soldier, with ≤ 14 part ids.
- Walk cycle via per-part angle uniforms.
- **User requirement (M9 feedback): a proper-looking person, not blocky, and real animation.** Target for M15:
  - Real proportions with a modelled head/face shape, shoulders, tapered limbs, hands, boots, clothing folds as vertex colour, helmet/vest/backpack as parts.
  - Detail levels: near (≤ 15 m) 1,780 tris; mid 382; far 132. Limbs are single tubes with blended joints (two matrices per vertex). The governor lowers distant bots first.
  - Hierarchical rigid parts (pelvis, chest, head, upper/lower arm ×2, thigh/shin ×2, weapon) driven by keyframed poses: idle (breathing), walk, run, jump/fall, land, crouch, aim. Blended by speed, so the stride matches ground speed (no foot sliding).
  - Lighting is baked per vertex from a fixed model-space light (above, slightly left and behind) plus height occlusion; it turns with the soldier. **User 2026-12-06: no live sun lighting and no sun disc for now.**
- The weapon is part 14 of the soldier mesh (the contingency, M15): one draw per soldier including the rifle; other weapons become further hidden parts when weapons arrive.
- No blob shadow (user after M15: the disc looked bad); part 15 stays reserved and empty.

### 4.7 Adaptive quality

| Step | Setting |
|---|---|
| Q0 | 640×360 / 250 m / full rate / 20 bots |
| Q1–Q3 | 569×320 → 480×270 → 427×240 |
| Q4–Q5 | view distance 200 → 170 m |
| Q6 | lock to half rate |
| Q7–Q8 | bots 14 → 10 (out-of-view far bots are eliminated; never the last bot) |

- **Down:** step down when the 2 s average is above 20 ms (above 36 ms in half mode).
- **Up:** step up after 10 s with no misses and CPU < 60%. A failed step-up blocks that level for 60 s.
- **Resolution change:** keep the context, recreate the surface. If the stall exceeds 50 ms (M1 measures it), only change at quiet moments.
- **M28 (user):** a SETTINGS page (start screen + pause menu) sets the top of the ladder: auto quality on/off, FPS cap 57 / 28, resolution 854×480 (added by the user in M28c) / 720×405 … 427×240, view distance 250 / 200 / 170 m, look sensitivity, FPS counter; saved in the app's data folder. With auto quality on, the ladder runs from the chosen settings down (resolution → view distance → half rate); off = the settings are kept exactly. Down uses a rolling 2 s mean; up allows ≤ 2 % missed frames in the 10 s. **Q7–Q8 (fewer bots) are not implemented** pending the user's call.

---

## 5. Style bible

### 5.1 Palette

| Material | Hex | Material | Hex |
|---|---|---|---|
| grass | #6F7B3F | roof terracotta | #A5532F |
| dry grass | #A89A55 | wood | #6B4E32 |
| dirt/road | #8A7A5E | foliage | #3E5A2A |
| asphalt (main road) | #4A4C4E | trunk | #4A3A2A |
| rock | #77746C | sky top → horizon | #7FA0BF → #C9D2D6 |
| sand/shore | #B9AD88 | fog | #B8C2C4 |
| water | #4F7A8C | concrete / bunker | #A5A29A / #8E8B84 |
| window/door void | #2B2B28 | plaster wall | #B7AE98 |
| gear L1 / L2 / L3 | #8C8A6A / #4F5A3A / #2E3034 | skin set | #C39A7A #9E7457 #6E4E3A |
| bot clothes | #5B6147 #6A6456 #4B4F55 #7A6B52 | player clothes | #3F4A5A |
| gun metal / stock | #2F3133 / #5A4632 | helicopter / chute | #55603F / #7E8C5A |
| flash / tracer | #FFD27A / #FFE6A0 | HUD / damage | white 70% / #C0392B 60% |

### 5.2 Lighting (baked)

- Sun: elevation 25°, colour #FFE8C8. Ambient #A9B6C0 at 0.45.
- Terrain: Lambert + heightfield ray-march shadow + 8-direction horizon AO.
- Statics: Lambert + vertical AO gradient.
- Contact patches: −25–35% within r × 1.4 of trees and buildings.
- Baked colours are desaturated by 15%. Since 0.0.50, the world and soldier vertex shaders boost saturation by 20% and contrast by 15% before texture detail and fog. Grass and roads retain full grain; walls, rock and paving use softer grain.

### 5.3 Meshes (tris, LOD0 / LOD1)

| Mesh | LOD0 / LOD1 | Note |
|---|---|---|
| Soldier | 250 / 60 | 1.8 m, realistic proportions |
| Pistol / SMG / AR / Shotgun / Sniper | 40 / 50 / 60 / 55 / 60 | |
| House | 250 / 40 | 3 footprints; door, 2 windows, pitched roof, interior |
| Bunker / wall segment | 120 / 24, 12 / 12 | |
| Pine | 50 / 12 | 3 sizes, cones, no alpha |
| Rock | 30 / 8 | 3 variants |
| Helicopter / parachute | 300 / 60 | |
| Loot markers | ≤ 24 each | culled beyond 60 m |
| Sky dome / blob shadow | 64 / 8 | |

### 5.4 Signature elements

1. Right-shoulder camera (0.6 m offset) with collision, crosshair, ADS FOV.
2. Muted palette, haze, low warm sun.
3. Real-proportioned soldiers with visible, level-coloured gear.
4. Grassland, dirt roads, terracotta roofs, bunkers, cone pines, shore.
5. Minimal translucent HUD.
6. Distinct weapon silhouettes, recoil kick, flash, tracer.

**Visual checkpoints:** VC1 M8 · VC2 M14 · VC3 M15 · VC4 M21 · VC5 M26 · VC6 M32. Screenshots via `scripts/shot.ps1 -Name M<n>_x` into `docs/shots/`.

---

## 6. Map baker

### 6.1 Stages (fixed order; `--preview` stops after stage 5)

| # | Stage | Algorithm | RNG stream |
|---|---|---|---|
| 1 | Heightmap | 5-octave value/gradient fBm on integer hash lattices, light domain warp, 0–45 m, sea level 10 m | TERRAIN |
| 2 | Water | coastline falloff on one random edge + optional lake; shore = within 1.5 m of sea level | WATER |
| 3 | Sites | 4–6 settlement sites by Poisson-disk (slope < 8°, ≥ 3 m above water, 180 m spacing, 60 m from edges) + 1 compound site (flattest 90×90 m, ≥ 150 m from settlements) | SITES |
| 4 | Roads | MST + 1 loop; baker-only grid A* (slope cost, no water); Chaikin smoothing; carve a 6 m band; paint dirt; longest edge asphalt | ROADS |
| 5 | Pads | flatten and blend pads | — |
| 6 | Settlements | 4–8 houses per site, 90° rotations, doors face the street, 2–4 indoor loot points + door waypoint per house | SETTLE |
| 7 | Compound | 4–6 bunkers + perimeter walls with 2 gates | COMPOUND |
| 8 | Trees / rocks | Candidates come from their own stream; exclusion only *removes* candidates (no RNG spent on rejection). ~2,400 pines in forest patches; ~575 rocks biased to slopes. | TREES / ROCKS |
| 9 | Lighting | sun + shadow + horizon AO + contact patches | — |
| 10 | Meshes | per-chunk merged geometry, 2 LODs, packed | — |
| 11 | Colliders + grid | walls with door/window gaps (separate boxes under sills and over lintels), cylinders, 31.25 m cell lists | — |
| 12 | Loot points | ~100: indoor 70% / compound 15% / outdoor 15%; tier 1–3 + category | LOOT |
| 13 | Landing points | 40 near POIs; the runtime picks 20 | LANDING |
| 14 | Flight paths | 8 lines over land, each passing ≥ 2 POIs within 150 m; the runtime picks 1 | FLIGHT |
| 15 | Roam graph | road nodes + site centres + door waypoints (≤ 256) | — |
| 16 | Audit | simulated culling every 16 m × 8 yaw directions, at eye height and helicopter altitude → max tris/draws | — |
| 17 | Write + self-check | write, re-read, validate, recompute CRCs | — |

**RNG:**
- `streamSeed(F) = splitmix64(MAP_SEED ^ (0x9E3779B97F4A7C15 · F_ID))`.
- Frozen IDs: TERRAIN=1, WATER=2, SITES=3, ROADS=4, SETTLE=5, COMPOUND=6, TREES=7, ROCKS=8, LOOT=9, LANDING=10, FLIGHT=11. New features append new IDs.
- Per-item sub-streams; PCG32 generator; stateless noise.
- Deterministic `dmath.c` (no C runtime transcendental functions in hashed outputs). Compiler version pinned in the lock file.

### 6.2 `map.bin` layout

Little-endian; sections 16-byte aligned; static asserts in `shared/mapfile.h`.

| Section | Type | Size (est.) |
|---|---|---|
| Header (offset 0) | magic `BRMP`, u32 version, seedLo, seedHi, u32 mapSize_mm = 1,000,000, u32 hmRes = 513, u32 chunkCount = 16, u32 gridCount = 32, u32 sectionCount, u32 fileSize, u32 fileCrc (bytes 128..end), u32 headerCrc, reserved | 128 B |
| Section table (offset 128) | {u32 id, offset, size, crc32, count, stride, reserved[2]} | 32 B each |
| HEIGHTMAP | u16[513²], 1/256 m | 514 KB |
| COLORMAP | RGB565[257²] | 129 KB |
| CHUNKS | 256 × 64 B (AABB, LOD0/LOD1 vb/ib ranges, tri counts, flags) | 16 KB |
| VB_WORLD / IB_WORLD | World12[] / u16[] | ≈ 3.1 MB / 1.8 MB |
| COLLIDERS | Collider16[] | ≈ 64 KB |
| GRID | {u16 first, u16 count}[1024] + u16 indices[] | ≈ 24 KB |
| LOOT_PTS | {int16 xyz (1/16 m), u8 tier, cat, indoor, doorWp, u16 house} | ≈ 1.5 KB |
| LANDING_PTS / FLIGHT_PATHS / ROAM_NODES / POIS / STATS | small fixed records | < 6 KB |
| **Total** | | **≈ 6 MB at M12** (budget **≤ 25 MB**, raised by the user on 2026-11-29; was ≤ 8, hard 12) |

`props.bin` uses the same container with magic `BRPR`: meshes + detail ETC1/565 + UI LA88 + font metrics, ≈ 0.6 MB.

### 6.3 Loading

| Step | Budget |
|---|---|
| `AAsset_getBuffer` on the uncompressed asset (zero-copy mmap) | 10 ms |
| Validate: magic, version, size, header + file CRC, section bounds, counts ≤ caps. Failure → error screen, never a crash. | 40 ms |
| Cold page-in | ~150 ms |
| GL upload | ~80 ms |
| Copy CPU sections, close | 5 ms |
| **Map load** | **≤ 0.5 s expected (budget 3 s); cold start ≤ 8 s** |

After a GL context loss: reopen the asset and re-upload.

### 6.4 Preview, stats, checks, sweep

- `baker --seed N --preview` writes a 500² BMP at 2 m/px (`--px 1000` for 1 m/px): palette + hillshade + overlays.
- Stats CSV columns: `seed, verdict, reasons, water_pct, slope_max, slope_mean, settlements, houses, bunkers, compound_x, compound_z, road_m, trees, rocks, loot, landing, worst_tris, worst_draws, score`.

| Hard-reject check | Threshold | Added at |
|---|---|---|
| Water share | < 3% or > 25% | M10 |
| Road grade / every site connected | > 15% / A* fails | M10 |
| Settlements | < 4 | M13 |
| Pad slope before flattening | > 10° | M13 |
| Walkable reachability between all sites | any unreachable | M13 |
| Compound present (exactly one, ≥ 4 bunkers), ≥ 150 m from every town, reachable | fail | M14 (distance check M14b) |
| Worst view tris / draws | > 12,000 / > 60 | M14 |
| Chunk LOD0 / LOD1 tris | > 2,400 / > 450 | M14 |
| Loot points in colliders / water / unreachable; fewer than 80 | any | M16 |
| Flight paths not over land / fewer than 2 POIs | any | M20 |
| Landing points in water or within 1 m of a collider | any | M24 |

- `scripts/sweep.ps1 -From 1 -To 200 -Jobs 4` writes `previews/stats.csv` and `previews/index.html` (PASS rows first by soft score; FAIL greyed with reasons).
- `--full` writes `map.bin` + `props.bin`; `--export-ply` writes `build/map.ply`.
- `scripts/bake.ps1` is the one-command rebake.

### 6.5 Map lock (M14b)

1. Sweep; you pick seed S.
2. `bake.ps1 -Seed S -Full`; write `config/map_lock.txt` (seed, baker commit, cl version, size, CRC32, SHA-256).
3. Commit `assets/map.bin` + the lock file.
4. `verify_map.ps1` rebakes and compares SHA-256. It runs in `build.ps1 -Release` and the pre-commit hook.
5. Re-audit.
6. From then on, any generator change needs explicit approval, logged in `docs/decisions.md`.

---

## 7. Gameplay data (HP 100)

### 7.1 Weapons

11 weapons (user request after M18: more than 5 types, own names). Invented names only — no real or PUBG weapon names. Stats are the design targets for M21–M23.

| Weapon | Type | Ammo | Dmg | RPM | Mag | Reload s | Range full/zero m | Spread hip/ADS ° | ADS FOV | Kick ° | Tier |
|---|---|---|---|---|---|---|---|---|---|---|---|
| VIPER 9 | pistol | Light | 22 | 400 semi | 15 | 1.6 | 20/50 (floor 60%) | 3.0/1.0 | 50 | 1.2 | 1 |
| COBRA | heavy revolver | Medium | 45 | 150 semi | 6 | 2.4 | 25/60 | 3.0/0.8 | 48 | 3.0 | 1–2 |
| HORNET | SMG | Light | 18 | 750 auto | 30 | 2.2 | 25/60 | 4.0/1.5 | 50 | 0.6 | 1–2 |
| MAMBA | machine pistol | Light | 15 | 1000 auto | 25 | 1.9 | 15/40 | 5.0/2.0 | 52 | 0.7 | 1–2 |
| RAPTOR | assault rifle | Medium | 30 | 600 auto | 30 | 2.6 | 60/150 | 3.5/0.8 | 45 | 0.9 | 1–3 |
| FALCON | bullpup rifle | Medium | 28 | 700 auto | 30 | 2.8 | 55/140 | 3.2/0.7 | 44 | 0.8 | 2–3 |
| HAWK | marksman rifle | Medium | 50 | 180 semi | 10 | 3.0 | 120/220 | 4.0/0.3 | 30 | 2.0 | 2–3 |
| GRIZZLY | light machine gun | Medium | 28 | 650 auto | 60 | 5.0 | 60/150 | 4.5/1.2 | 45 | 1.0 | 2–3 |
| BULLDOG | pump shotgun | Shell | 9×12 pellets | 70 pump | 5 | 3.5 | 8/25 (floor 20%) | 5.0/4.0 | 55 | 3.0 | 1–3 |
| JACKAL | double-barrel shotgun | Shell | 9×12 pellets | 2 shots | 2 | 2.8 | 6/20 (floor 20%) | 5.5/4.5 | 55 | 3.5 | 1–2 |
| LONGBOW | sniper rifle | Medium | 80 | 40 bolt | 5 | 3.5 | 250/250 | 6.0/0.05 | 22 | 4.0 | 3 |

Shapes: `shared/weapon_shapes.h` (own side profiles) drive both the guns lying on the ground and the HUD silhouettes in ui.bin.

Hit zones: head (y > 1.5 m) ×2.0 (sniper ×2.5), torso ×1.0, legs (y < 0.9 m) ×0.8.

### 7.2 Ammo, armour, meds, bags

| Ammo | Used by | Weight/round | Stack |
|---|---|---|---|
| Light | Pistol, SMG | 0.4 | 30 |
| Medium | AR, Sniper | 0.5 | 30 |
| Shell | Shotgun | 1.0 | 10 |

| Armour | L1 | L2 | L3 |
|---|---|---|---|
| Helmet (head): reduction / durability | 30% / 80 | 40% / 150 | 55% / 230 |
| Vest (torso): reduction / durability | 30% / 200 | 40% / 220 | 55% / 250 |

Durability drops by the pre-reduction damage; the item breaks (and is removed) at 0.

| Med | Use s | Effect | Cap | Weight |
|---|---|---|---|---|
| Bandage | 4 | +10 HP | 75 | 2 |
| First-aid kit | 6 | HP set to 75 | 75 | 10 |
| Health shot | 4 | +40 HP over 20 s | 100 | 6 |

Shooting, jumping, swapping or picking up interrupts a med; walking at 50% speed is allowed. Backpack capacity: none 50 / L1 150 / L2 200 / L3 250.

**Damage:** `base × falloff × zone × (1 − armour) × (bot attacker ? BOT_DMG_MULT 0.7 : 1)`.
**Bot accuracy:** spread × 2.5 (× 1.5 while moving); reaction 0.5–0.9 s; bursts of 3–6.

### 7.3 Bot state machine

| State | Entered when | Behaviour | Exits to |
|---|---|---|---|
| LAND | spawn at t ∈ [5, 60] s on a baked landing point | appears on the ground | LOOT |
| LOOT | after LAND / under-equipped | nearest unclaimed loot within 80 m (door waypoint first) | ROAM (45–90 s or 4 pickups) |
| ROAM | default | roam graph toward a POI, biased by hints | INVESTIGATE, ATTACK |
| INVESTIGATE | shot heard within 120 m, took damage, or got a hint | go to the point, scan for 5 s | ATTACK, ROAM |
| CHASE | lost line of sight within 10 s | go to the last known position | ATTACK, ROAM |
| ATTACK | target visible and in range | strafe, stop-and-shoot bursts, ADS beyond 40 m | CHASE, FLEE |
| FLEE | HP < 30% (**not** in HUNT) | break away, heal out of sight | ROAM, ATTACK |
| **HUNT** | this is the last bot alive | see section 7.4 | — |

- **Perception:** ≤ 150 m → 110° cone → one grid DDA raycast + heightmap occlusion every 4 m.
- **Rates:** near (≤ 200 m) 10 Hz round-robin; far 2 Hz, distance-only.
- **Steering:** seek + 2 feelers (±30°, 4 m). Stuck → side-step → new goal → hidden teleport to a roam node after 8 s.
- **Bot vs bot:** near = real; far = 3–8 s abstract duel weighted by HP and armour (one survivor guaranteed).
- **Hints:** every 60 ± 10 s, `K = 2 + floor(t/120)` bots get the player's position ± 30–60 m and switch to INVESTIGATE. With ≤ 3 bots alive, the period drops to 30 s.

### 7.4 Endgame rule (Q6: "the last bot has to fight me")

| Rule | Detail |
|---|---|
| No auto-win from bot attrition | A bot-vs-bot kill always leaves its killer alive, and abstract duels always produce one survivor, so at least one bot always remains for the player. |
| Quality never removes it | The adaptive-quality bot reduction (Q7–Q8) never takes the bot count below 2. |
| HUNT | When exactly 1 bot is alive, it gets the exact player position every 3 s, moves straight in, never FLEEs, and heals only when out of sight. |
| Win | Kill the last bot → **"WINNER"** immediately; or be alive at 10:00 → **"YOU SURVIVED"**. |
| Lose | HP reaches 0 → **"ELIMINATED"**. |
| Timer | Starts at Play (helicopter phase counts; auto-eject ≤ 30 s). End screens show survival time, bots remaining, Home and Restart. |

---

## 8. Controls and HUD (reference units 854×480; targets ≥ 64 px)

| Element | Rect / centre (x, y, size) |
|---|---|
| Joystick (fixed, user) | centre (150, 370), radius 70, grab radius 125; sprint lock target 165 above |
| Look drag | x 380–854 outside buttons; FIRE also drags to look |
| FIRE | (752, 318) Ø104 |
| ADS | (640, 250) Ø72 |
| RELOAD | (652, 410) Ø72 |
| JUMP | (790, 428) Ø72 |
| Weapon slots 1 / 2 | (372, 392, 92×64) / (468, 392, 92×64): silhouette + name (M18), above the health bar |
| CROUCH (toggle) | (812, 236) Ø72 (M19) |
| USE MED (tap = best, long-press = choose) | (300, 420) Ø72 |
| PICK UP (contextual) | (330, 300, 170×64), below-left of the crosshair (M17) |
| BAG | (20, 96, 72×64) |
| PAUSE | (16, 16, 64×64) |
| Helicopter JUMP | (640, 300, 180×80) |

| HUD | Position |
|---|---|
| Health bar | bottom centre (277, 456, 300×14), 10 segments, red below 25 HP |
| Ammo / mag | (690, 470) |
| Compass | (247, 8, 360×24), 15° ticks |
| Alive / timer | top-right (838, 12) |
| Crosshair / hit marker | (427, 240) |
| Damage arcs | 8 segments on a radius-90 ring |
| Gear icons | (90, 456) |
| Inventory panel | (180, 60, 494×300); the game does not pause |

Glyphs are 16 reference px tall (8 px at 427×240) with baked outlines.

---

## 9. Milestones

Each milestone is one session and one commit, pushed to `origin/main`, with the gate logged in `docs/perf_log.md`.

"57" means a median ≥ 56.5 FPS with ≤ 1% missed vsyncs. Gates are at 640×360 unless stated otherwise.

| ID | Scope | ~Lines | Device gate | Phone test (you) |
|---|---|---|---|---|
| M0 | scripts, manifest, NativeActivity hello, device report, AGENTS/PLAN | 400 | installs; logs hello; APK ≤ 100 KB; PSS ≤ 8 MB; cold start ≤ 1 s | open/close in airplane mode |
| M1 | EGL/GLES2, clear, loop + accumulator, pacing FULL/HALF, GL info dump, INIT/TERM, setBuffersGeometry 640×360, swap-interval test, surface-recreate stall, composition check | 700 | 57 FPS; interval p99 ≤ 19 ms; PSS ≤ 25 MB; report HWC/GLES, stall ms, interval-2 support | screen off/on ×10, home ×10 |
| M2 | quad batcher, dev font, perf overlay, config.h | 800 | 57; ≤ 3 draws; overlay ≤ 0.5 ms | overlay readable |
| M3 | multitouch, joystick, look-drag, buttons (react on press, visible pressed state), debug view; dev toggles become labelled on-screen buttons | 700 | 57; input ≤ 0.2 ms; 0 stuck pointers / 100 cycles | finger mash, edge swipes |
| M4 | **calibration test** (12k tris, 60 draws, fog, texture, overdraw 1.8) + resolution sweep **incl. native 854×480 (HWC) vs scaled sizes (GLES composition)** + CPU micro-benchmarks | 900 | ≥ 56 median and 1% ≥ 50 → GO; 45–56 → re-budget; < 45 → propose locked 28.5 (**needs approval**) | warmth / FPS after 5 min |
| M5 | baker skeleton, RNG streams, heightmap, BMP preview, map v1 + CRC, packaging, loader + validation | 1,200 | load ≤ 0.3 s; PSS +≤ 2 MB; corrupt file → error screen | — |
| M6 | terrain chunk baking, packed format, LODs, upload, flat render, fly camera (map.bin v2; later format changes bump the version each time) | 1,000 | 57; ≤ 30 draws; ≤ 10k tris; load ≤ 1 s; PSS ≤ 40 MB | no gaps |
| M7 | culling, LOD switch + skirts, fog, sky, far plane | 800 | 57; terrain ≤ 24 draws / ≤ 7k tris | cracks / pop-in |
| M8 | palette colours, baked sun + AO, detail ETC1 + 565, **640×360 vs 720×405 A/B screenshots + GPU ms (you pick the default)** — **VC1** | 1,000 | 57 on both texture paths | screenshot |
| M9 | camera + collision, movement, slope / water limits, interpolation | 900 | 57; sim ≤ 0.5 ms | feel |
| M10 | sites, coast/lake, roads, map v2, water/road stats + checks | 1,200 | load ≤ 1.5 s; 57 | roads, shore |
| M11 | trees/rocks, merged LODs, contact patches | 900 | audit ≤ 11k / ≤ 40; 57 (1% ≥ 50); PSS ≤ 55 MB | forest look |
| M12 | grid + colliders, player collision, raycast API | 900 | collision ≤ 0.3 ms; 100 rays ≤ 0.5 ms | no walking through objects |
| M13 | houses, settlements, pads, AO, map v5, settlement checks | 1,400 | town ≤ 12k tris; 57 (1% ≥ 45); load ≤ 2 s; map ≤ 25 MB | enter houses |
| M13b | settlement rework (user): 6 building types + colour variants, town clusters + farms (~90 buildings), openable doors (dynamic batch, OPEN button, door colliders), two-storey buildings with stairs (floor physics), map v6 | 1,500 | town ≤ 12k tris; 57 (1% ≥ 45); doors + stairs work | walk, climb, open |
| M14 | compound, bunkers, walls, polish, whole-map audit — **VC2** | 1,100 | audit: all views ≤ 12k / ≤ 60; worst view ≥ 50 FPS | screenshot |
| M14b | sweep → you pick → lock → verify → re-audit | 400 | load ≤ 2.5 s; cold start ≤ 5 s; PSS ≤ 60 MB; 57 / heavy ≥ 45; checksum identical across 2 rebakes | **pick the seed** |
| M15 | proper soldier model (3 LODs), keyframed run/walk/idle/jump/crouch/aim animation, blob shadow, gear visuals — **VC3** | 1,100 | 7 soldiers: 57; ≤ 0.8 ms | screenshot |
| M16 | item tables, baked loot points, per-match roll, marker batch | 900 | 100 items: 57; ≤ 0.3 ms | markers |
| M17 | pickup, inventory, capacity, equip/drop/swap, prompt | 900 | 0 mallocs per frame; ≤ 0.1 ms | pickup flow |
| M18 | HUD v1 + baked font in props.bin | 900 | ≤ 2 draws / ≤ 600 tris / ≤ 0.6 ms; legible at 427×240 | readability |
| M19 | final controls, thumb zones, inventory panel. **2-touch rule:** every action works with ≤ 2 fingers (left = move, right = look/fire; FIRE look-drags; ADS and other actions are taps; sprint = **sprint lock**: push the fixed stick forward onto the LOCK target and release; touching the stick ends it (user, after M14b), CROUCH while locked auto-walks crouched and CROUCH again sprints on (user), not a held button) | 900 | targets ≥ 64 px; 57 | ergonomics |
| M20 | start screen, helicopter, flight path, Jump, auto-eject, flight checks; **high-altitude view budget** (LOD1-only terrain, larger draw cap; M7 found 25 visible chunks at 86 m) | 900 | 57 in flight | jump timing |
| M21 | freefall, parachute, landing, camera — **VC4** | 800 | 57; no frame > 50 ms | screenshot |
| M22 | 11 weapons, hitscan, fire rate, spread, per-gun recoil, reload, SCOPE (iron / red dot / 2x / 4x), flash, tracer | 1,300 | full-auto: 57; ≤ 0.2 ms | weapon feel |
| M23 | damage, armour, hit marker, damage direction, meds, death | 1,000 | no FPS change; 0 mallocs | heal rules |
| M24 | bot pool, landing points + checks, spawn, render, steering, LAND/LOOT/ROAM | 1,300 | 20 bots: 57; AI ≤ 1.5 ms; PSS ≤ 70 MB | bots not stuck |
| M25 | perception, INVESTIGATE/CHASE/ATTACK/FLEE, shooting, death + drop, bot vs bot | 1,300 | 4 fighting: 57 (1% ≥ 45); perception ≤ 0.6 ms | fair fights |
| M26 | AI LOD, staggering, hints, far duels, **HUNT / last-bot rule**, 20-bot gate — **VC5** | 1,000 | typical 57; heavy 1% ≥ 28; CPU ≤ 10 ms | last bot comes for you |
| M27 | timer, WINNER / SURVIVED / ELIMINATED screens, Home/Restart, reset | 700 | 5 restarts: PSS growth ≤ 0.5 MB; restart ≤ 1 s | full match |
| M28 | adaptive quality + half-rate lock | 700 | steps down ≤ 2 s; restores after 10 s; ≤ 1 change / 10 s | visible switches |
| M29 | lifecycle hardening, context loss, back, low memory, 30-min soak | 900 | 0 crashes; drift ≤ 1 MB; rebuild ≤ 2 s | calls, lock screen |
| M30 | optional OpenSL ES audio | 700 | ≤ 0.5 ms; +≤ 3 MB | on/off builds |
| M31 | full-match profiling + tuning | 500 | all section 3 budgets over 3 matches | 3 matches |
| M32 | final visual pass, release build, size audit, acceptance — **VC6** | 500 | APK ≤ 30 MB (map.bin ≤ 25 MB); cold start ≤ 8 s (target 5); all acceptance criteria | final judgement |

---

## 10. Risks and cut list

| # | Risk | Mitigation |
|---|---|---|
| 1 | ~~57 FPS not reachable on Mali-400 MP2~~ | **Retired by M4:** 57.4 FPS at 640×360 with GPU at ≈ 23 % of the frame; ladder and locked 28.7 remain as safety nets |
| 2 | **60 Hz sim + driver CPU cost on an in-order A7** | **Largely retired by M4:** sim step proxy 0.11 ms, ≈ 20 µs per draw. Re-check at M26 with real AI |
| 3 | 57 Hz panel → 28.7 half rate | resolved (Q1); real rate 57.42 Hz |
| 4 | **Confirmed (M1): every scaled buffer is GLES-composited** (an extra SurfaceFlinger GPU pass); only native 854×480 stays on an HWC overlay | M4 measures both under the synthetic load and picks: 640×360+GLES vs 854×480 HWC (more shading, no composition) vs a smaller scaled size |
| 4c | **Touch panel tracks only 2 fingers** (M3) | Controls designed for 2 thumbs: FIRE look-drags, ADS is a toggle, actions are taps, no held third input; M19 must verify every action with ≤ 2 touches |
| 4b | **Full-rate pipeline latency ≈ 51 ms** (3 buffers deep, M1) | M28/M31: start frames just in time (sleep to ~1 frame before the deadline) or cap queue depth; measure the touch-to-present time |
| 5 | Driver memory / low_ram kills | M1 measurement, ~40 MB target, rebuild path |
| 6 | fp16 fragment precision | per-vertex fog, chunk-local UVs, direct varyings, dithering |
| 7 | Draw-call driver cost without VAOs | ≤ 46 draws, state cache, big buffers |
| 8 | Bots stuck without a navmesh | baked waypoints, feelers, stuck escalation, hidden teleport |
| 9 | Baker non-determinism | `dmath.c`, integer noise, pinned compiler, verify hook |
| 10 | Thermal throttling | 5- and 30-minute logs, adaptive ladder |

**Cut order:** sniper → sun glow → house interiors (make solid) → compass → far-bot duels → LOD1 far characters → health shot → shotgun.
A feature that breaks a budget is cut; the performance targets never are.

---

## 11. Dev workflow

| Task | Command |
|---|---|
| Build (dev / release / clean) | `scripts\build.ps1` / `-Release` / `-Clean` → `build\survive-royale.apk` |
| Install (`-Fresh` after a key change) | `scripts\install.ps1` |
| Cold start + launch time + log | `scripts\run.ps1 [-Wait 5] [-Warm]` |
| Memory (+ CPU) | `scripts\perf.ps1 [-Top] [-Full]` (dumpsys meminfo TOTAL PSS) |
| Log stream / dump | `scripts\logcat.ps1 [-Dump] [-Clear]` |
| Screenshot (landscape) | `scripts\shot.ps1 -Name M8_terrain` |
| Device report | `scripts\devinfo.ps1` → `docs\device\<date>.txt` |
| Pacing / resolution matrix (SurfaceFlinger present times, composition, stall) | `scripts\pacing_test.ps1 [-Only 'half*']` |
| Lifecycle stress (home, screen off/on, back/relaunch) | `scripts\lifecycle_test.ps1 [-Cycles 30]` |
| Multitouch stress (real evdev injection, stuck-pointer audit) | `scripts\touch_test.ps1 [-Cycles 100 -Seed 42]` |
| Dev overrides (dev builds) | `adb shell setprop debug.sr.res 640x360\|native`, `debug.sr.swap`, `debug.sr.pace full\|half`, `debug.sr.load <ms>`, `debug.sr.ptime 0\|1` (empty = default) |
| Baker (M5+) | `scripts\bake.ps1`, `scripts\sweep.ps1`, `scripts\verify_map.ps1` |

| Claude verifies (adb is attached) | You verify on the phone |
|---|---|
| build, install, launch, logs, crashes, PSS, frame timing | multitouch feel, ergonomics |
| screenshots, scripted single taps/keys, lifecycle via keyevents | visual-checkpoint sign-off |
| baker checks, audits, checksum reproducibility | seed pick, budget approvals, heat, real play |

**Session protocol:** read AGENTS.md + PLAN.md → do one milestone → build, install, measure → log the gate → commit (style in AGENTS.md) → push → list your phone tests.

---

## 12. Status

| ID | Status | Gate result | Commit |
|---|---|---|---|
| M0 | **done, user-verified** | see `docs/perf_log.md`: APK 16.3 KB, PSS 3.1 MB, cold start 325–453 ms, 0 crashes in the lifecycle smoke test; phone test passed | `32af270` |
| M1 | **done, user-verified** (dev tap tests needed visible indicators; fixed) | 57.42 FPS with 126/126 consecutive-vsync presents; half rate 0/126/0 via presentation time; PSS 4.0 MB; resize stall 5–7 ms; lifecycle test PASS (21 cycles); cold start 344 ms | `M1: EGL/GLES2, main loop, frame pacing` |
| M2 | **done, user-verified** (toggle-on-release UX noted for M3) | overlay 1 draw, 0.26–0.41 ms avg; 57.43 FPS 126/126; PSS 3.8 MB (= dumpsys); lifecycle PASS | `M2: quad batcher, built-in font, perf overlay` |
| M3 | **done, user-verified** (panel max = 2 touches) | 0 stuck pointers over 277 injected contacts; input 0.01–0.02 ms; 57.42 FPS 126/126; 1 draw; lifecycle PASS | `M3: multitouch input layer, controls, debug view` |
| M4 | **done, GO, user-verified (no heating); budgets approved** (12k/60 typical + 18k/90 heavy, GPU ≤ 8 ms; 720×405 A/B at M8) | 640×360: 57.41 FPS 126/126 at 12.7k tris / 60 draws, GPU 4.0 ms (≈ 23 %), +10 full-screen layers of headroom; 5-min soak flat; native 854×480 rejected. Proposal: keep 12k/60 typical, add 18k/90 heavy-scene cap (measured 126/126), GPU budget ≤ 8 ms. Details: docs/perf_log.md M4 | `M4: calibration test` |
| M5 | **done** (awaiting user phone test) | map load 9.5 ms (mmapped), validator self-test 6/6, error screen, reproducible bake (seed 1, 526,656 B) | `M5: baker skeleton, map.bin v1, loader` |
| M6 | **done** (awaiting user phone test) | 57.4 FPS, 30 terrain draws, 8.1k tris, first frame 170 ms, PSS 4.8 MB; map.bin v2 3.28 MB | `M6: terrain chunk meshes, fly camera` |
| M7 | **done** (awaiting user phone test) | 57.4 FPS, 22 terrain draws / ~5.1k tris on foot, no cracks; cap bites only at altitude (drop phase gets its own view budget in M20) | `M7: culling, LOD hysteresis, fog, sky` |
| M8 | **done, VC1 approved; default 720×405** | 57.4 FPS on ETC1 and 565 paths, ETC1 detail 43.7 KB; GPU 3.31 ms @640×360 vs 3.76 ms @720×405 | `M8: palette, baked sun + AO, detail texture (VC1)` |
| M9 | **done** (feel awaits the user) | 57.4 FPS at 720×405, sim 0.01 ms, water limit verified, slope limit pending steeper terrain (M10) | `M9: third-person camera, player movement` |
| M10 | **done** (roads/shore look awaits the user) | map.bin v3; load 48 ms; 57.4 FPS, GPU ≤ 5.1 ms; water 10 %, road grade 12.6 %, 12/12 seeds pass; slope limit verified by self-test | `M10: water, sites, roads (map v3)` |
| M11 | **done** (forest look awaits the user) | audit 10.8k tris / 27 draws (≤ 11k / 40); 57.4 FPS, 0 missed presents at the worst view; PSS 5.4 MB; 2,403 pines, 606 rocks | `M11: pines, rocks, contact patches, view audit` |
| M12 | **done** (user walk test pending) | collision 0.016 ms for 21 characters; 100 rays 0.41–0.45 ms (30–150 m profile), 0.53–0.64 ms all-150 m; map.bin v4 with 3,009 colliders | `M12: colliders, player collision, raycast API` |
| M13 | **done** (house look awaits the user) | town audit 10.5k / 27 draws; 0 missed presents in town / indoors; load 69 ms; map.bin v5 6.22 MB; 30 houses, all doors reachable; seeds 1–12 PASS | `M13: houses, settlements, reachability (map v5)` |
| M13b | **done** (doors/stairs/towns await the user) | 80 buildings / 6 types, 6 farms, 71 openable doors, two-storey with stairs; town audit 11.1k / 27 draws; 0–1 missed presents; rays 0.42–0.49 ms | `M13b: building types, town clusters, farms, doors, upper floors (map v6)` |
| M14 | **done; VC2 approved (island kept)** | whole-map audit 11.2k / 28 (≤ 12k / 60, now a hard check); worst view 57.4 FPS, 0 missed; compound 6 bunkers + 2 towers + walls with gates; island edges | `M14: compound, island edge, polish, whole-map audit (VC2)` |
| M14b | **done; map locked to seed 48** | sweep 1–200: 169 PASS; user picked 48; verify_map identical over 2 rebakes; load 68–84 ms, cold start 344–431 ms, PSS ≤ 10.3 MB; 57.4 FPS, 0 missed at 4 heavy spots | `M14b: seed sweep, map lock (seed 48), verify, re-audit` |
| M15 | **done; VC3 awaits the user** | soldier 852 / 268 / 114 tris (3 LODs, 16 rigid parts) in actors.bin; keyframed walk/run + idle, jump/fall, land, crouch, aim; 7 soldiers 57.4 FPS, 0 missed, pose+bones+draw 0.18–0.30 ms (≤ 0.8) | `M15: soldier model, 3 LODs, keyframed animation, gear (VC3)` |
| M16 | **done** | 150 baked loot points (116 indoor / 10 compound / 24 outdoor), map v7 re-locked (user approved); 20 item types rolled per match (~190 items with ammo beside weapons); 100 items on screen 57.4 FPS, loot CPU 0.04 ms | `M16: item tables, baked loot points, per-match roll, loot on the ground` |
| M17 | **done** | PICK UP prompt (nearest item, in front first), 2 weapon slots (tap = in hand / put away, hold = drop), armour and backpack auto-equip with swap-drop, ammo/meds by capacity (partial pickups); 9/9 inventory self-tests; pickup + inventory 0.02 ms, 0 allocations | `M17: pickup, inventory, capacity, equip/drop/swap, prompt` |
| M18 | **done** (+ 11 named weapons, silhouettes, ground models) | own HUD font (stroke font, upper + lower case, baked outline) + UI atlas in new ui.bin; HUD v1: compass, alive/timer, health bar, weapon + ammo, gear levels; 188 quads / 376 tris in the shared UI draw, HUD + controls 0.11 ms | `M18: HUD v1 + baked HUD font (ui.bin)` |
| M19 | **done** | inventory panel (BAG, 3×4 cells with 64-unit DROP buttons, game keeps running), CROUCH toggle (slower, camera lower), all targets ≥ 64 units; 2-touch rule verified with injected touches (6/6 gestures) | `M19: inventory panel, crouch, final controls, 2-touch check` |
| M20 | **done** | start screen (orbit over the island, PLAY), helicopter (320 tris, spinning rotors) on 1 of 8 baked flight paths (map v8, re-locked with approval), JUMP / auto-eject before the coast, placeholder steerable descent; flight 57.4 FPS 0 missed, 30–43 draws, 9.8k tris | `M20: start screen, helicopter, flight paths, jump, auto-eject` |
| M21 | **done** | freefall glide (belly-down pose, stick dives / brakes / drifts), parachute opens by itself at 55 m (62-tri canopy + lines, unfolds in 1 s, hands on the risers), steerable glide, landing; altitude meter + km/h at the right; helicopter 150 m (was 120) and 36 m/s (was 42); descent 57.4 FPS 0 missed | `M21: freefall, auto parachute, altitude meter` |
| M21b | **done** | roofs and walls solid in the descent (flat roofs walkable, gable roofs slide you off), ram-air parachute (248 tris, 7 cells, 16 lines), PARACHUTE button to open early | `M21b: descent collision, ram-air parachute, open early` |
| M21c | **done** | landing transition: the camera eases in from the parachute view to the shoulder view (1.4 s) and tilts up; the canopy collapses ahead | `M21c: gradual landing transition` |
| M21d | **done** | window vault (JUMP reads VAULT next to a window), more detailed loot models | `M21d: window vault, better loot models` |
| M22 | **done** | 11 guns with own fire mode, spread and recoil; hitscan; reload; SCOPE button (no over-the-shoulder ADS) with iron sights on every gun and red dot / 2x / 4x sights as loot; gun model in hand; flash, tracers, impact puffs; full-auto 57.4 FPS | `M22: weapons, sights, recoil` |
| M22b | **done** | iron sights redrawn, one design per gun (shaded vector art, round apertures) | `M22b: unique iron sights` |
| M22c | **done** | realistic iron sights: baked 3D renders per gun (sights.bin, texture 3 of 3) | `M22c: realistic baked iron sights` |
| M23 | **done** | damage (falloff, zones, armour + wear), hit marker, damage arcs, meds (bandage / first aid / health shot), fall damage, death screen | `M23: damage, armour, meds, death` |
| M24 | **done** | 20 bots: baked landing points (map v9), LAND 5–60 s, LOOT (door waypoints, opens doors), ROAM along roads (nav graph from baked roads), feelers + stuck escalation, render with looted gear, shootable; 20 near: 57.4 FPS, AI ≤ 0.6 ms | `M24: bots land, loot and roam` |
| M25 | **done** | perception (150 m, 110° cone, line of sight), INVESTIGATE / CHASE / ATTACK (react, bursts, strafe, reload) / FLEE (heal), bots shoot the player and each other; 4 fighting 57.4 FPS, AI ≤ 0.36 ms | `M25: bot perception and combat` |
| M25b | **done** | playtest fixes: loot clusters (~550 items), bots loot by need and fight back, 10:00 SURVIVED / WINNER screens + countdown, KILLS counter | `M25b: loot, bots fight back, match end` |
| M26 | **done** | AI LOD, hints, far duels, HUNT / last-bot rule (fallback gun), 20-bot match 57.3–57.9 FPS, 1% ≥ 31, CPU ≤ 2.8 ms — VC5 | `M26: hints, far duels, last-bot hunt, 20-bot gate` |
| M27 | **done** | pause menu (II / BACK / focus loss: RESUME, RESTART, HOME), WINNER / YOU SURVIVED / ELIMINATED screens (rank, kills, time, cause), HOME / RESTART, full match reset; restarts +0.0 MB PSS after the first match, new match ready in 2–3 ms | `M27: pause menu, end screens, restart and reset` |
| M28 | **done** | adaptive quality (rolling 2 s mean: first step 0.5–0.75 s; restores one level per 10 s; failed step up blocked 60 s) + **settings page** (user: auto quality, FPS cap 57/28, resolution, view distance, look sensitivity, FPS counter; saved on the phone) | `M28: adaptive quality and settings page` |
| M29 | **done** | interruptions in a match (home, lock screen, dialer/call screen, MENU, BACK): paused at once, clock frozen, 3 rounds 22/22 checks; GL context loss rebuilt in ~95 ms, first frame back 63–157 ms (gate 2 s); killed in the background -> clean cold start, settings kept; **31-min soak: 0 crashes, PSS drift −0.05 MB, 57.41 FPS first and last 5 min, battery 30.4 -> 31.2 °C** | `M29: lifecycle hardening, context loss, 30-min soak` |
| M30 | **done** | OpenSL ES sound: 41 baked sounds (sounds.bin 1.36 MB: a report per gun, distant reports, steps, impacts, near-miss crack, hits, reload, doors, pickups, heli, wind, chute, UI, end stings); 16 voices + 3 loops mixed on the audio thread; SOUND setting (OFF/LOW/MEDIUM/HIGH). Mixer **0.19–0.29 ms/frame** in a 6-bot town fight (worst buffer 0.50), game side 0.01 ms; **+1.23 MB PSS** vs `-NoAudio`; both builds pass | `M30: OpenSL ES sound effects` |
| M31 | **done**; re-run 2026-12-13 after the hand-made island, landmarks and sights: 3 matches at 854x480 (vsync on) 56.4 FPS, 1% low >= 28.7, 0 crashes, CPU 2.8 ms mean / 3.4 worst 5 s, PSS 22 MB; triangles peaked 19.3k -> per-frame triangle governor (soldiers drop a level farthest first, fewer full loot models in heavy views): 17.8k max; GPU 13-18 ms at 854x480 (fill-bound, the user's resolution; 720x405 stays 6-7 ms) (earlier: final 3-match confirmation runs with the map work) | `scripts\match_profile.ps1`, 3 autopilot matches twice: 57.40–57.41 FPS every match, 1% low ≥ 28.9 FPS, 0 crashes; every CPU line within budget (total 2.3–2.5 ms mean, worst 5 s 2.9–3.2 vs 8.7); GPU 4.6–4.7 ms mean (worst 5 s 6.3–7.2 vs 8); PSS ≤ 22.4 MB; draws ≤ 60. Tuned: loot per 40 m cell with plain far boxes (loot 3.7k → ≤ 0.6k tris, 23 ms rebuild hitch → ≤ 0.7 ms), terrain LOD by 3-D distance and a 60 m full-detail radius in the air (landing peak 19.1k → 13.8k) | `M31: full-match profiling + tuning` |
| after M31 | **done** (user requests) | live map + minimap, med picker, healing animations, freefall/parachute animations from the user's video, vault rework (640/642 windows clean), UNCAPPED FPS option, button icons, parachute ram-air canopy, tree look (map re-locked, seed 48). 3-match profile: 0 crashes, CPU/GPU/memory budgets met (HUD fixed to 0.16 ms); details in docs/perf_log.md | `0.0.1-m31b` |
| HM1 | **done** (hand-made map 1/3: terrain, water, roads, bridges, placeholder towns) | user map traced into design/; 12 places, 30 roads (8.2 km), 6 road bridges + footbridge, 3,976 trees; whole-map audit 13.3k / 28 draws (<= 15k); map.bin 8.7 MB; load 95 ms; Crossroads 14.0k tris on the phone; map + walking self-tests pass | hand-made island on the phone |
| HM2 | **done** (hand-made map 2/3: landmark buildings) | 9 new building types (lighthouse, hangar, warehouse, factory hall + office, command tower + hall, barracks, guard post), arched roofs, two-tone facades and trim bands; 25 prop kinds (tanks, silos, chimneys, helipads, sawtooth roofs, excavators, crane, containers, ruins, quays...); Military Base walled 140 x 116 m; reference models studied (docs/BUILDING_STUDY.md), none shipped; audit 14.3k; worst area 3,500 / 656 (cap 3,600 / 700, not raised); phone 15.6-16.8k tris at the base, 0 missed frames; all climbs walked in the host harness; vault sweep 98.5% | landmarks on the phone |
| HM2.5 | **done** (older buildings in the landmark style) | two-tone fronts (brick ground floor on two-storey houses), slab/eaves trim bands, dark base course, door canopies, window sills on cottages, family and two-storey houses, flat blocks, barns, watchtowers and the lodge; new plaster/concrete colours (beige, cream, sage, blue-grey, dark brown, grey-green); cabins and sheds unchanged (resort area at its cap); worst area 3,576 / 608, audit 14.5k; phone: Crossroads 16.8k, 0 missed frames | town looks on the phone |
| HM3 | **done** (loot by place, landing / flight checks, profile, re-lock) | loot quality by place (Military 3, landmarks 2 with some 3, towns 1-2, farm 1) + 36 points in landmark yards: 238 points, ~950 items per match (MAP_MAX_LOOT 240, GAME_MAX_LOOT 1280); every place >= 2 bot landing points (checked); 8 flight paths; profile (2.7 of 3 matches before the PC ran low on memory): CPU 2.4 ms mean / 3.0 worst 5 s, PSS 16 MB, 0 crashes; descent peaked at 21.4k tris -> fixed (view distance, draws and LOD0 close in with the fog as the ground nears): drops now <= 15.6k; GPU at 720x405 6.0-7.2 ms at the heaviest views; at the user's 854x480 13.6-15.8 ms, 56.4 FPS (as at M28c) | a full 3-match re-run at the 57 cap (needs the user's go) |
| M32 | **done, awaiting your final judgement (VC6)** | release APK 28.4 MB (target 30; sights.bin 14.7 MB of it, map.bin 9.1 MB of 25); no permissions, API 21-23, armeabi-v7a, GLES 2.0, no Java, not debuggable; cold start 0.43-0.47 s (8 s, target 5), map load 0.10 s (3 s), PSS 21 MB in a match (100); M31 re-run budgets (see above); two-finger and interruption tests pass (22/22); VC6 sheet docs/shots/VC6_sheet.png; landscape follows the phone (sensorLandscape, user). Signed with the debug key: a store release needs your own key | see git log |
| G1 | **done** (building finishes) | Brick, plaster, concrete panels, boards, tiled roofs, panelled doors and shaded openings. Same geometry and draw batches. | Crossroads screenshots and phone measurements in docs/perf_log.md |
| G1b | **done** | Skirting stops at openings. Recessed window edges, even wall shading, original doors and floors. | Crossroads 20-bot check: 17,466 triangles / 53 draws |
| G2 | **done** (18k/20k trial) | Folded pine boughs, baked canopy shade, varied rock faces, grass, worn road edges and wheel tracks. Same placements, area caps and gameplay data. | Audit 16,546 / 28; phone combat peaks 19,540 triangles and 53 draws across tests. Native GPU time remains above target. See docs/perf_log.md. |
| G3 | **implemented** (GPU peaks over target) | Industrial surfaces, crane, machinery, truck wheels and bridges. Gameplay data unchanged. | Area 3,598 / 608; A3 720×405 combat sample 19,356 tris / 50 draws, 57.47 FPS. See docs/perf_log.md. |
| G4 | **implemented** (GPU peaks over target) | Soldier silhouette, face, camouflage, harness, helmet and gear. Same LOD counts and budgets. | A3 720×405 combat 57.42 FPS, native 56.52–56.61 without GPU timing. See docs/perf_log.md. |
| Roads | **implemented** | Removed nine marked branches, connected 21 paths through 28 junctions and rounded destination ends. Map and minimap retain junctions. | 13.4% maximum grade, 3,598 / 672 per area, 16,824 triangles / 28 draws in the bake audit. See docs/shots/Roads_compare.png. |
| Military Base | **implemented** | West driveway ends at the entrance. Ring road clears both southern corners. Both maps trace the physical perimeter and gate openings. | 13.2% maximum grade, 3,598 / 672 per area, 16,885 triangles / 28 draws in the bake audit. |
| East gate | **implemented** | Curved asphalt connection to the southern ring. Both roads stop at the entrances. | Audit 16,797 / 28. A3 57.42 FPS playing, 56.88 with full map. GPU peaks above target. |
| Trucks | **implemented** | Four raised truck frames, six separate tyres each, three axles and open collision gaps. | Audit 17,167 / 28; A3 Military Base 19,206 / 50 at 57.43 FPS. GPU peaks above target. |
| Quarry | **implemented** | Both excavators have wraparound steel tracks, dished wheels, rollers, hydraulic linkages and an open bucket. | Area maxima 3,598 / 672; bake audit 17,167 / 28. See docs/perf_log.md. |
| Jump | **implemented** | Separate standing and running jumps keyed on vertical speed; planted landing on bending knees; a running jump lands into the next stride. | A3 57.42 FPS with 6 dummies; see docs/perf_log.md. |
| Descent | **implemented** | Freefall and canopy speeds, poses and opening follow the user's reference video: looking level with the stick forward glides far, looking down dives almost straight down. Automatic opening at 40 m (was 55). | A3 57.4 FPS, 16,563 triangles / 55 draws maximum over four drops; see docs/perf_log.md. |
| Diagonal run | **implemented** | Running at an angle turns hips, chest and head into the run with a lean, after the user's reference video. Shooting, hitting and running backwards keep the chest on the view. | A3 57.4 FPS at 720x405, 15,320 triangles / 34 draws maximum on open ground; see docs/perf_log.md. |
| Crownmere Hall | **implemented** | Replaces the Lakeside hotel and its two old annexes. Three floors linked by twin switchback stairs, four corner towers, four entrances, arched windows and a raised lake balcony. | Bake audit 17,167 triangles / 28 draws, area maxima 3,523 / 681. Both stair routes pass; vault sweep 97.7%. |
| Crownmere stairs | **implemented** | Central staircase from the entrance to the rear landing, twin returns along the wings and clear ground-floor side passages. | Both round trips pass. Area maxima 3,593 / 681. [Lava screenshots](docs/shots/Crownmere_Stairs.png). |
| Colour and grain | **implemented** | Richer colours, softer surfaces and cloth, full grass and road detail. [Before and after](docs/shots/Colour_compare.png). | Lava A3 720x405: 57.44 FPS combat; GPU peaks above target. |
| Weapon effects | **implemented** | Weapon-specific flashes, smoke, tapered tracers and surface-dependent impacts. [Lava screenshots](docs/shots/Weapon_effects.png). | 720x405: 57.41 FPS automatic fire, 57.46 FPS combat. GPU time above target. |
| Fullscreen map | **implemented** | Centered, full-height square map with two-finger pinch, one-finger pan, and marker placement at any zoom. | Lava A3 at 720×405: 57.41 FPS, 1 draw, up to 1,518 triangles, and ≤ 4.15 ms GPU with the map open. |

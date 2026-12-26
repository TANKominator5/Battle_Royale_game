# Performance / gate log

Device: Lava A3 (Mali-400 MP, 57 Hz). One section per milestone. These are measured numbers only.

## M0 — toolchain + NativeActivity hello (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Installs and logs "hello" | yes | yes (`hello from Survive Royale 0.0.1-m0`) | ✅ |
| APK size | ≤ 100 KB | 16.3 KB (libgame.so 13.9 KB), dev and release | ✅ |
| PSS | ≤ 8 MB | 3.1 MB TOTAL PSS (+4.9 MB swapped dirty in ZRAM) | ✅ |
| Cold start (`am start -W -S`, TotalTime) | ≤ 1 s | 325–453 ms; first paint 40–61 ms after `android_main` | ✅ |
| Crashes in the lifecycle smoke test | 0 | 0 (home/return ×3, back + relaunch, screen off/on ×3) | ✅ |

Other measurements:
- Window: 854×480 landscape, RGB_565, stride 856. CPU fill of the full window takes 3–7 ms.
- Composition: our layer is an **HWC overlay** (RGB_565) at native size, not GLES composition.
- Back/finish keeps the process alive (same PID on relaunch, `android_main` re-entered).
- Screen-off: PAUSE / STOP / CONFIG_CHANGED, usually without TERM_WINDOW.
- Touch device: logical frame 854×480 in landscape; TrackingId max 255.
- Build: clang 17.0.2 (r26d), thumb2, NEON on, `__ARM_FP=0xe`. Dev build 2–4 s.
- Screenshot: `docs/shots/M0_hello.png`.

User phone test (2026-11-29): ✅ opens in airplane mode, back exits cleanly, launcher shows "Survive Royale".

## M1 — EGL/GLES2, main loop, frame pacing (2026-11-29)

Scene: full clear + 2 scissored clears (fog sky, grass, a moving pacing bar), fixed 60 Hz sim with interpolation.
Measured with `scripts/pacing_test.ps1` (SurfaceFlinger present times = ground truth) and `scripts/lifecycle_test.ps1`.

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Full rate | 57 FPS | **57.42 FPS displayed, 126/126 frames on consecutive vsyncs** (640×360) | ✅ |
| Frame-interval p99 | ≤ 19 ms | Display: every present on the next vsync. App-side swap-return p99 is 21–28 ms, but that is jitter in when the swap returns, not missed presents (see notes). | ✅ (by display data) |
| PSS | ≤ 25 MB | **4.0 MB** (GPU driver memory is not attributed to PSS; system-wide cost ≈ 2.6 MB) | ✅ |
| Screen off/on ×10, home ×10, back + relaunch | no crash | `lifecycle_test.ps1` PASS: 21 PAUSE/RESUME, 12 TERM/INIT_WINDOW, 12 surfaces rebuilt, 0 EGL errors, 0 crashes, 57.8 FPS afterwards | ✅ |
| Report: composition | — | **HWC overlay only at native 854×480.** Every scaled buffer (640×360 … 427×240) is **GLES-composited** by SurfaceFlinger | ⚠️ M4 |
| Report: resolution-change stall | — | **5–7 ms** (surface recreate 4–6 ms) for every ladder step | ✅ |
| Report: swap interval 2 | — | Ignored (behaves as 1). Interval 0 = unthrottled (1,426 FPS app-side, still 57 displayed) | — |
| Cold start | ≤ 1 s | 335–344 ms (`am` TotalTime); first frame 63–81 ms after `android_main` | ✅ |
| CPU per frame (thread CPU) | — | 0.72 ms (clears + sim + stats) | ✅ |

### Pacing matrix (640×360 unless noted; vsync gaps = presents 1/2/3/4+ vsyncs apart over 126 frames)

| Config | Composition | Display FPS | Vsync gaps | Queue→display lag |
|---|---|---|---|---|
| full 640×360 | GLES | 57.42 | 126/0/0/0 | 51.5 ms |
| full native 854×480 | **HWC** | 56.53 | 123/3/0/0 | 51.8 ms |
| full 569×320 / 480×270 / 427×240 | GLES | 57.42 | 126/0/0/0, 126/0/0/0, 125/1/0/0 | 51.5 ms |
| swap interval 0 | GLES | 57.42 | 126/0/0/0 | 1.9 ms (app burns 1,426 FPS) |
| swap interval 2 | GLES | 57.42 | 126/0/0/0 | same as 1 |
| full + 20 ms CPU load | GLES | 47.59 | **100/26/0/0 (judder)** | 9.8 ms |
| **half + presentation time** | GLES | **28.71** | **0/126/0/0** | −2.6 to −9.5 ms |
| half, sleep only | GLES | 28.60 | **19/87/20/0 (judder)** | 13.3 ms |
| **half + presentation time + 20 ms load** | GLES | **28.71** | **0/126/0/0** | −8.7 ms |

### Findings
- **Real refresh is 57.42 Hz (17.415 ms).** HWC reports a nominal 17.544 ms; `config.h` now uses 17.415, and the in-app estimator independently measured 17.416.
- **Locked half rate needs `EGL_ANDROID_presentation_time`** (available in-app; SurfaceFlinger's own list doesn't show it). Sleep-only pacing judders.
- **Presentation timestamps are sticky**: the window keeps the last value for every later frame until reset to AUTO (`INT64_MIN`). `egl_swap()` resets automatically. Without that, stale timestamps (seconds old) broke presentation.
- **Scaled buffers cost a SurfaceFlinger GPU composition pass** (≈ 410k px/frame at 854×480 output). M4 must compare 640×360+GLES against native 854×480 on HWC under real load.
- **Full rate runs ≈ 3 frames deep (51 ms queue→display).** That adds input latency; to be addressed in M28/M31 (start frames later / cap queue depth).
- Mali blocks for a free buffer inside the first GL call after a swap, so wall time before the swap ("prep", ~15.7 ms) is mostly vsync wait. Budgets use thread CPU time.
- Only **2 of 4 cores were online** while idle (the kernel parks cores).
- Fragment shaders: no highp (range 2^0), mediump = fp16 (10-bit mantissa, ±2^15). Vertex shaders: fp32 everywhere. 256 vertex / 256 fragment uniform vectors, 12 varyings, 16 attribs, **0 vertex texture units**, max texture 4096.
- EGL config: **R5G6B5, depth 24, stencil 8** (D24S8 packed), no MSAA.
- **The MENU key opened NativeActivity's empty options panel** and paused the game; it is now consumed. Test scripts send MENU only while the keyguard shows.
- The logcat ring buffer is only 256 KB, so long tests stream the log to a file.
- Screenshot: `docs/shots/M1_pacing_scene.png`.

User phone test (2026-11-29): ✅ smooth bar; ✅ screen off/on and home/return.
The dev tap tests "didn't work" because nothing on screen changed, even though every tap registered (log: resolution → 854×480, load → 10 ms, pacing toggled about 15×). Fixed by adding status squares (top-left: white = resolution level, green/orange = full/half pacing, red = CPU load) and a bar whose width is fixed in render pixels. Verified via `adb shell input tap` and screenshots `docs/shots/M1_indicators_*.png`.

Extra fact (for M3): **touch coordinates are always in 854×480 screen space**, whatever the render-buffer size (taps at x = 750 logged as 750 with a 569×320 surface).
Extra data point (for M4): at native 854×480 (HWC) with 10 ms load, the app logged ~5 missed vsyncs per 5 s (56.4 FPS) vs ~0–2 at 640×360.

## M2 — quad batcher, built-in font, perf overlay (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate with overlay | 57 FPS | **57.43 FPS, 126/126 consecutive-vsync presents** (640×360); 57.41 at 427×240; half rate 28.71 with 0/126/0 | ✅ |
| Draw calls | ≤ 3 | **1** (overlay + font test share one batch/texture) | ✅ |
| Overlay CPU (thread time, incl. PSS sampling) | ≤ 0.5 ms | **0.26–0.41 ms average** (0.70 with the 96-glyph font test); per-frame max 0.9 ms on frames that read an smaps chunk | ✅ (avg) |
| PSS | ≤ 25 MB | **3.8–4.0 MB**; the in-app value equals `dumpsys meminfo` TOTAL exactly (3,782 KB both) | ✅ |
| Lifecycle (10× home, 10× screen off/on, back + relaunch) | no crash | PASS: 12 surface rebuilds, 0 GL/EGL errors, UI program built once per process (GL objects survive surface loss) | ✅ |
| Cold start | — | 329 ms; first frame 56 ms after `android_main`; renderer GL init 1.1–8 ms | ✅ |

Details:
- Frame CPU total (sim + clears + overlay + stats): 1.15–1.27 ms average, 3.3–4.7 ms max.
- One UI program (P3), one texture (128×64 LA88: own 5×7 font + white cell), 3× 48 KB dynamic VBO ring + 12 KB static IBO.
- PSS sampling: smaps is 352 KB / 650 mappings, read 4 KB per frame (87 frames ≈ 1.5 s per pass, every 5 s). No FILE*, no malloc. ZRAM (swapped) is shown separately (~3.4 MB).
- No printf in the frame loop (strbuf formatter); only the 5-second PERF log line uses printf.
- Overlay legibility: crisp at all ladder sizes (integer font scale 2 at ≤ 360 rows, 3 at 480). Screenshots: `docs/shots/M2_overlay_640x360.png`, `M2_overlay_427x240.png`, `M2_overlay_854x480.png`, `M2_fonttest_640x360.png`.
- Release build: overlay compiled out (libgame.so 34.7 KB vs 45.5 KB dev), 0 warnings.
- New dev prop: `debug.sr.fonttest 1` draws every printable character.

User phone test (2026-11-29): ✅ overlay readable, ✅ resolution taps, ⚠️ "right-third tap halves only for a second; press-and-hold has no effect".
Investigated with a raw-touch capture (`adb shell getevent -lt` + game log): **23 touches → 23 game taps, 1:1**, no chatter on `focaltech_ts`. Cause is UX, not input:
1. The dev toggles fire on finger-up, so nothing happens during a hold (holds measured 1.2–2.6 s).
2. Each tap flips FULL↔HALF, so a follow-up press 1–2.5 s later flipped it back.
Fix in M3: dev controls become labelled on-screen buttons that react on press and show their state.
Touch facts for M3: quick taps last 74–119 ms, deliberate presses 1.2–2.6 s; the raw panel is portrait 480×854 and Android maps it to landscape 854×480.

## M3 — multitouch input layer, controls, debug view (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate | 57 FPS | **57.42 FPS, 126/126** consecutive-vsync presents with controls + overlay (1 draw, 412–526 tris) | ✅ |
| Input CPU (handlers + controls update, thread time) | ≤ 0.2 ms | **0.01–0.02 ms** per frame | ✅ |
| Stuck pointers after 100 multitouch cycles | 0 | **0**. `touch_test.ps1` seed 42: 100 random 1–5-finger gestures (edge starts, lift-all and one-by-one lifts, fast taps) = 277 contacts → **277 downs, 277 ups, 0 stale, 0 dropped, 0 active** | ✅ |
| Max simultaneous (injected) | — | **10 tracked** (INPUT_MAX_POINTERS). The real panel limit must be checked by hand | ✅ |
| Focus loss mid-touch | no stuck | HOME with 3 fingers held → 3 cancels on PAUSE, 0 active after return | ✅ |
| Lifecycle stress | no crash | `lifecycle_test.ps1` PASS (21 cycles, 12 surface rebuilds, 0 errors) | ✅ |
| PSS | — | 4.0–4.2 MB | ✅ |

Details:
- **Test method:** `tools/touch_inject` (host test tool, never in the APK) writes multitouch protocol-A reports into `/dev/input/event2` (the adb shell user is in the `input` group). Injected touches therefore go through kernel → InputReader → app like real fingers.
- **Input design:** fixed 10-slot pointer table plus an ordered down/up/cancel queue with per-touch serials. Stale reconciliation: every motion event lists all down pointers, so a missing one is released. Cancel-all on PAUSE, LOST_FOCUS, TERM_WINDOW.
- **Controls:** buttons react on press (dev toggles verified: PACE changes 0.7 s into a 1.5 s hold), floating joystick (radius 70, deadzone 0.12), look-drag (0.25°/ref unit), FIRE also look-drags. One shared atlas (font + anti-aliased disc/ring), so everything stays in one draw call.
- **Layout fix vs PLAN §8:** slots 1/2 overlapped RELOAD and PICK UP overlapped FIRE/ADS, so slots moved to x 372/468 and PICK UP to (400, 240, 170×64).
- **Observation for M28:** one half-rate sample read 2/122/2 instead of 0/126/0 (app-side misses 0). Possibly the desired-present phase sits near a vsync boundary; anchor half-rate present times to the vsync phase in M28.
- Screenshots: `docs/shots/M3_controls.png`, `M3_viz_joystick.png`, `M3_pace_during_hold.png`.

User phone test (2026-11-29): ✅ finger mash returns to TOUCH 0, ✅ joystick + camera together, ✅ edge swipes / notification pull-down, ✅ PACE switches on press. **The real panel tracks a maximum of 2 simultaneous touches**, a hard constraint for the control design (PLAN.md risk 4c, M19 2-touch rule).

## M4 — calibration test: go/no-go (2026-11-29)

Synthetic worst case built with the planned paths (`src/test/m4_scene.c`, dev builds only): P0 world shader (12-byte vertex, per-draw camera-relative MVP, vertex fog, ETC1 detail texture), P1 character shader (per-part rotation + tint arrays), P2 sky at the far plane, P3 UI batch. At load 100 %: 5 LOD0 + 17 LOD1 terrain chunks (with skirts), 24 tree/rock clusters, 12 animated soldiers, sky, UI = **60 draws, 12,658 tris**. Measured with `scripts/calibrate.ps1 -Soak 300`.

**A. Displayed cadence (SurfaceFlinger presents, 126-frame windows)**

| Config | Display FPS | Gaps 1/2/3/4+ | CPU ms | Submit ms | Draws | Tris |
|---|---|---|---|---|---|---|
| 640×360, load 100 | **57.41** | **126/0/0/0** | 2.01 | 1.24 | 60 | 12,658 |
| 640×360, load 150 | 57.42 | 126/0/0/0 | 2.62 | 1.82 | 89 | 18,922 |
| 640×360, load 200 | 57.42 | 125/1/0/0 | 3.18 | 2.41 | 118 | 24,740 |
| native 854×480, load 100 | 56.53 | 124/2/0/0 | 1.99 | 1.18 | 60 | 12,658 |
| native 854×480, load 200 | 56.52 | 124/2/0/0 | 3.45 | 2.76 | 118 | 24,740 |

**B. GPU time per frame** (fence-timed with `EGL_KHR_fence_sync`; avg/max ms)

| Res | Load 100 | Load 200 |
|---|---|---|
| **640×360** | **4.02** / 12.33 | 5.06 / 9.74 |
| native 854×480 | 15.58 / 30.18 | 18.83 / 26.79 |
| 480×270 | 3.02 / 7.66 | 4.04 / 10.22 |
| 427×240 | 2.66 / 9.80 | 3.83 / 6.32 |

Linear fit over the scaled sizes: ≈ 1.6 ms fixed (vertex/setup for ~12.6k tris) + ≈ 10.6 ns per output pixel.

**C–E. Fill, texture, order** (fence-timed, 640×360)
- One extra full-screen P0 layer (texture + fog, no depth) = **1.30 ms ≈ 177 Mpix/s**.
- ETC1 vs RGB565 detail texture: 9.00 vs 9.01 ms (no difference; 256² stays in cache).
- Front-to-back vs back-to-front at load 200: 4.97 vs 5.27 ms (early-Z saves ≈ 6 %).

**G. GPU headroom** (640×360, load 100, swap 1): +10 full-screen layers → still 126/126; +12 → 52 FPS. So **≈ 13 ms of the 17.4 ms frame is free** at the reference load, including SurfaceFlinger's composition.

**F. CPU micro-benchmarks** (`src/test/m4_bench.c`, 1 km map, 4,000 int16 colliders in 32×32 cells)

| Operation | Cost | vs PLAN §3.2 |
|---|---|---|
| Draw submission | ≈ 20 µs/draw → 1.2 ms for 60 draws | planned 3.0 ms |
| Sim step: player + 20 bots (2 feeler rays, 3×3-cell collision, heightmap) | **0.11 ms** | planned 0.6 ms (sim) + 1.5 ms (bots) |
| Perception ray 30–150 m (grid DDA + terrain occlusion every 4 m) | **3.6 µs** (≈ 280 rays/ms) | planned 0.6 ms total |
| Heightmap bilinear sample | 140 ns | — |
| Frustum test of 256 chunk AABBs | 18 µs | — |
| mat4 multiply | 125 ns | — |

**Soak** (300 s at 640×360, load 100): 57.4 FPS in every window, CPU 2.1–2.2 ms, battery 32.7–33.2 °C (flat), no throttling.

**Artifact warning:** swap interval 0 on this driver busy-waits and caps throughput near 85 FPS whatever the work. Never use it to measure cost; use fence timing.

**Verdict: GO.** Full rate (57.4 FPS) at 640×360 holds with 126/126 presents at the reference load and up to 1.5× (18.9k tris / 89 draws). GPU uses ≈ 23 % of the frame. Native 854×480 is rejected (≈ 4× GPU/pipeline time, 2–3 misses per 126). Proposed budget changes are in PLAN.md §3 (**pending user approval**).
Screenshots: `docs/shots/M4_scene_640x360.png`, `M4_load200.png`, `M4_fill10.png`.

User phone test (2026-11-29): ✅ **no noticeable heating** during extended play; ✅ all controls respond after the interactive-camera fix (1abccbf). The user's screenshot at 45.4 FPS / CPU 21 ms was taken with the dev LOAD button at 20 ms (intentional overload test), not a regression.

## M5 — baker skeleton, map.bin v1, loader + validation (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Map load (open + validate both CRCs + copy + close) | ≤ 0.3 s | **9.5 ms** (open 0.1, validate+CRC 6.0, copy+close 3.4) | ✅ |
| PSS increase | ≤ 2 MB | RSS +0.66 MB at load (526 KB heightmap); PSS 5.3–5.5 MB total (≈ +1 MB vs M4; +1 MB more only after the dev self-test touches its scratch buffer) | ✅ |
| Corrupt file → error screen, no crash | yes | self-test 6/6 PASS (pristine accepted; flipped byte → file CRC, bad magic, truncated → size mismatch, version 2, section out of bounds). Forced error screen renders, game keeps running | ✅ |
| Asset memory-mapped (stored uncompressed) | yes | `aapt list -v`: Stored; `AAsset_isAllocated` = 0 | ✅ |
| Bake reproducibility | identical | 2 bakes → identical SHA-256 `9472478D…5724EA3` | ✅ |
| Lifecycle | no crash | `lifecycle_test.ps1 -Cycles 5` PASS (map reloaded on relaunch) | ✅ |

Details:
- Baker (MSVC 19.42 x64, `/O2 /fp:precise /W4 /WX`): seed 1 bakes in 0.09 s → `map.bin` 526,656 bytes (header 128 + table + HEIGHTMAP 513² u16 + STATS), CRC32 84325B93.
- Dev seed 1 stats: h 4.00–44.00 m (mean 17.5), water 24.95 % (no coastline shaping yet, M10), max slope 45 %, mean 9.8 %.
- Preview: `previews/seed_1.bmp` (513², hillshade, style-bible palette; gitignored).
- APK 576 KB (dev) / 552 KB (release); cold start 348 ms, first frame 122 ms after `android_main` (includes the map load).
- Dev props: `debug.sr.maptest 1` (corruption self-test), `debug.sr.mapfail 1` (forced error screen).
- Screenshots: `docs/shots/M5_map_loaded.png`, `M5_map_error_screen.png`.

## M6 — terrain chunk meshes, static VB/IB, flat render, fly camera (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate | 57 FPS | **57.4–57.9 FPS** (CPU 1.6–1.8 ms, submit 0.92 ms) | ✅ |
| Draws | ≤ 30 terrain | **30 terrain + 1 UI** (nearest chunks within 200 m) | ✅ |
| Triangles | ≤ 10k | **8,070 incl. UI** (4–5 LOD0 chunks × 640 + 25–26 LOD1 × 192) | ✅ |
| Load time | ≤ 1 s | map validate+CRC 30 ms + terrain upload 6.3 ms; **first frame 170 ms** after `android_main` | ✅ |
| PSS | ≤ 40 MB | **4.8–5.5 MB** (GPU buffers not attributed; mapping released after upload) | ✅ |
| Lifecycle | no crash | 5-cycle `lifecycle_test` PASS, 0 GL errors | ✅ |

Details:
- `map.bin` v2: + CHUNKS (256 × 64 B), VB_TERRAIN 1,456,128 B (121,344 vertices × 12 B), IB_TERRAIN 1,277,952 B → **3,277,264 B**, reproducible SHA-256 `8BF43E09…FE8D4C5`. Bake 0.2 s.
- Per chunk: LOD0 16×16 quads + skirts = 640 tris; LOD1 8×8 + skirts = 192 tris; skirts 4 m deep, drawn without face culling.
- LOD is chosen by chunk-centre distance (< 80 m). The first version used nearest-corner distance → 13 LOD0 chunks, 12.1k tris (fixed).
- Mistake caught on device: the baker's detail weight was changed to 0 but the map wasn't rebaked, so near terrain went white (the shader multiplied by the font atlas). **Always rebake after baker changes** (already in AGENTS.md).
- Colours are provisional (height + slope tint, simple sun); M8 brings the palette, lighting, AO and detail texture.
- APK 3.19 MB (dev) / 3.17 MB (release).
- Screenshots: `docs/shots/M6_terrain_start.png`, `M6_terrain_lookdown.png`, `M6_terrain_flying.png`.

## M7 — frustum + distance culling, LOD hysteresis, fog, sky (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate | 57 FPS | **57.2–57.8 FPS** (CPU 1.6–1.75 ms, submit 0.56–0.80 ms) | ✅ |
| Terrain draws | ≤ 24 | **22 on the ground** (22 of 66 in-range chunks survive the frustum); capped at 24 | ✅ |
| Terrain triangles | ≤ 7k | **≈ 5.1k on the ground, ≈ 6.0k at 86 m** (frame totals 5,828–6,660 incl. UI + sky) | ✅ |
| No visible cracks | yes | none seen at ground level, looking down from 86 m, or in a 360° turn (skirts + hysteresis) | ✅ |
| Lifecycle | no crash | PASS, 0 GL errors; PSS 5.3 MB | ✅ |

Details:
- Culling: per-chunk AABB (baked min/max y incl. skirts) vs 6 frustum planes in camera-relative space; distance cull = far plane (250 m) on the nearest footprint point. Typical on foot: 66 in range → 22 visible.
- LOD: chunk-centre distance with hysteresis (LOD0 < 76 m, LOD1 > 84 m); 2–3 LOD0 chunks typical.
- **Cap observation:** at 86 m looking down, 25 chunks are visible and the farthest (≈ 220–250 m, ≈ 80 % fogged) is dropped. On foot the cap never bit. The drop phase (M20–21) gets its own high-altitude view settings instead of raising the approved 24-draw cap.
- Sky: 97-vertex dome, P2 shader, drawn last at depth = far with LEQUAL; horizon ring = fog colour #B8C2C4, gradient through #C9D2D6 to #7FA0BF, warm glow around the sun (azimuth 40°, elevation 25°). Fog (vertex, f², 60→240 m) ends in exactly the horizon colour, so far chunks dissolve without popping.
- Screenshots: `docs/shots/M7_horizon.png`, `M7_turned.png`, `M7_high.png`, `M7_after_flight.png`.

## M8 — terrain look: palette, baked sun + AO, detail texture — VISUAL CHECKPOINT 1 (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate, ETC1 path | 57 FPS | **57.4 FPS**, GPU 3.31 ms (fence), CPU 1.8–2.0 ms | ✅ |
| Frame rate, RGB565 fallback (`debug.sr.tex 565`) | 57 FPS | **57.4 FPS**, GPU 3.25 ms | ✅ |
| Detail texture size | ≤ 64 KB | **ETC1 43,704 B** (256², 9 mips); RGB565 fallback 174,762 B | ✅ |
| Lifecycle / map self-test | pass | lifecycle PASS; map self-test 0 failures after the validator refactor | ✅ |
| VC1 screenshots | user judges | `docs/shots/M8_vc1_640x360.png`, `M8_vc1_high_640x360.png`, `M8_vc1_high_720x405.png`, `M8_vc1_high_565.png` | ⏳ user |

**Resolution A/B** (same view, fence-timed GPU, 57.4 FPS both):

| Render size | GPU ms/frame | Note |
|---|---|---|
| 640×360 | 3.31 | current default |
| 720×405 | 3.76 (+0.45, +14 %) | crisper grain and text; both far inside the 8 ms budget |

Details:
- Baker `lighting.c`: style-bible palette (grass ↔ dry grass by height + 70 m noise, dirt patches from 22 m noise, rock on slopes > 38 % and above 37 m, sand at the shore, dark olive under the water line), sun Lambert × soft heightfield shadow (ray-march towards the sun, 2 m penumbra), 8-direction horizon AO, sky-tinted ambient, 15 % desaturation. Per-vertex detail weight: grass/dirt 255, rock 170, sand 140, underwater 90.
- Sun direction is one exact constant in `shared/mapfile.h` (MAP_SUN_X/Y/Z), used by the baker's lighting and the game's sky glow.
- Baker `tex.c`: 256² tileable grain (periodic value noise + speckle, mean 0.5), box-filtered mips, **own ETC1 encoder** (differential/individual × both flips, best table per sub-block) + RGB565 fallback → `assets/props.bin` (218,672 B, magic BRPR, same container as map.bin).
- Game: `container_validate()` shared by map.bin and props.bin; `render/detail_tex.c` picks ETC1 when the extension is present, else 565; 3.0 ms load.
- Bake time 0.69 s; both files reproducible (map.bin `BD56B751…`, props.bin `50505D82…`). map.bin layout unchanged (still v2).
- 720×405 added to the dev RES cycle (854 → 720 → 640 → 569 → 480 → 427) for the on-device A/B.

## M9 — third-person camera, player movement, slope / water limits (2026-11-29)

Render size is now **720×405** (user's VC1 choice).

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate on foot | 57 FPS | **57.4–57.9 FPS**, 27 draws / 7.3k tris (terrain 24 + player 1 + sky + UI) | ✅ |
| Simulation CPU | ≤ 0.5 ms | **0.01 ms** per frame (thread CPU, overlay SIM) | ✅ |
| Water limit | stop at wading depth | walking north from shore (590, 356) stops at z = 320 where the ground is 1.2 m below sea level; overlay BLK while pushing | ✅ |
| Slope limit (40°) | refuse steeper uphill | logic in place; **not exercisable yet**: the steepest slope on seed 1 is 24° (checked over the whole heightmap). Re-check when M10 adds coast/cliffs | ⏳ |
| Jump / gravity | lands back on the ground | AIR → GND, +1.3 m apex | ✅ |
| Camera vs terrain | never inside a hill | collision march + ground skim; looking straight up keeps the full distance | ✅ |
| Lifecycle / map self-test / release build | pass | PASS / 0 failures / clean | ✅ |
| Feel | user | | ⏳ user |

Details:
- One gameplay camera (user decision): pivot 1.5 m above the feet, 3.6 m back, 0.6 m right shoulder, 0.3 m up; ADS 1.3 m back, FOV 45°. All in `config.h` (`CAM_*`).
- Player: 5.5 m/s camera-relative run, jump 4.2 m/s, gravity 9.8, axis-slide when a step is refused, map-edge clamp, spawn search for dry land. Fixed 60 Hz steps, interpolated for rendering.
- Placeholder player mesh (13 boxes, 156 tris, sun-lit in the baker) in `props.bin` section 3; drawn with the terrain program (still 4 programs max). The real soldier comes in M15.
- **Fixed a chunk-edge seam in the detail texture**: the 8 m repeat did not divide the 62.5 m chunk, so the grain jumped at every chunk edge. Repeat is now 7.8125 m (8 tiles per chunk).
- At ground level 26 chunks can be visible against the 24-draw terrain cap (M7 gate); the 2 dropped chunks are the farthest, 200+ m out and almost fully fogged into the horizon colour. Kept the cap; revisit in M12 with trees in view.
- New dev props: `debug.sr.tp "x z"` (teleport), `debug.sr.scene fly` (old fly camera).

## M10 — water, sites, roads (map.bin v3) (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Map load | ≤ 1.5 s | **48 ms** (validate + CRC 44.5 ms), cold start 0.35–0.40 s | ✅ |
| Frame rate | 57 FPS | **57.2–57.9 FPS** at the lake, sea, asphalt road, dirt road and map edge | ✅ |
| GPU per frame (fence-timed, 720×405) | ≤ 8 ms | lake 3.68, sea 4.76, asphalt road 5.05 ms avg (max 7.7) | ✅ |
| Water share (hard check) | 3–25 % | **9.97 %** (sea on the south edge + lake) | ✅ |
| Road grade (hard check) | ≤ 15 % | **12.6 %** max, measured on the final quantised heightmap | ✅ |
| Every site connected (hard check) | A* path for every edge | 7/7 roads | ✅ |
| Sweep, seeds 1–12 | | **12/12 PASS**, road grade 8.6–12.6 %, water 8.5–11 % | ✅ |
| Slope limit (carried over from M9) | 40° | on-device self-test with the real `player_step`: 30° ramp climbed 22 m, 45° ramp blocked at its foot, shore stop at 1.19 m depth | ✅ |
| Map self-test / lifecycle / release build | pass | 8/8 (new: apron index out of range), PASS, clean | ✅ |
| Roads, shore look | user | `docs/shots/M10_*.png`, map `M10_map_seed1.png` | ⏳ user |

Seed 1: 6 towns + 1 compound, 7 roads (1.83 km, one asphalt), south coast, lake. Chunk max 714 tris LOD0 / 266 LOD1; water 3,460 tris and road ribbons 916 tris over the whole map. map.bin 3.46 MB (was 3.28 MB). Bake 0.4 s, reproducible.

Baker:
- **Base terrain raised to 11.5–45 m**, so all water now comes from stage 2 (the old noise basins are gone).
- **Water (stage 2):** sea on one random edge with a noisy coastline (35–145 m in) sloping to a 4.5 m seabed; lake (70 % chance) in the lowest of 64 inland candidates, noisy rim, same 10 m water plane.
- **Sites (stage 3):** 4–6 towns by Poisson disk over 4,096 fixed candidates (mean slope < 8°, ≥ 3 m above water, 180 m spacing, 60 m from edges); compound = flattest 90×90 m square ≥ 200 m from towns.
- **Pads (5a):** towns flatten to their mean height within 45 m (blend 30 m); compound square likewise.
- **Roads (stage 4):** Euclidean MST + the shortest extra edge (one loop); A* on a 3.9 m grid with grade cost and a steep penalty above 10 %; Douglas–Peucker 2.5 m (removes the grid switchbacks), Chaikin ×4, resample 4 m; height profile = moving average + grade limit 12 % per actual step length. Longest MST road is asphalt.
- **Carve (5b):** flat 5.5 m each side of the centre line, blend to 11 m; where roads converge their profiles are blended by distance weight (no steps). Shoulders get a dirt tint.
- **Meshes:** opaque water quads (one per 7.8 m cell touching water, depth-tinted) and road ribbons (6 m, +0.10 m LOD0 / +0.35 m LOD1, asphalt +0.03 m) are merged into the chunk meshes (no extra draws); terrain quads fully under water are dropped. A **sea apron** (separate section, 1 draw) continues the sea 400 m beyond the map edge so the horizon is water, not a cut.

Game: v3 loader validates sites, roads and the apron mesh (every index); camera never goes below the water surface; overlay map line shows towns / compound / road km / water %; dev `debug.sr.tp "x z yaw"`, `debug.sr.slopetest 1`.

Known: where land reaches the map edge the terrain just ends. At ground level it reads as a crest against the sky; from the helicopter (M20) it will look like a cliff. To be handled with the high-altitude view (M20) or an edge treatment at VC2 (M14).

## M11 — pines, rocks, contact patches, view audit (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| View audit, worst eye-height view (30,752 views: every 16 m × 8 directions) | ≤ 11,000 tris / ≤ 40 draws | **10,822 tris / 27 draws** (seed 1); seeds 1–12 all 9,974–10,896 | ✅ |
| Frame rate at the worst view | 57 FPS | **57.4 FPS**, in-game 9.1k tris / 27 draws | ✅ |
| 1 % lows | ≥ 50 FPS | SurfaceFlinger: **504 presents, 0 missed** (all single-vsync), so the 1 % low is 57.4 FPS | ✅ |
| GPU at the worst view (fence-timed) | ≤ 8 ms | 4.91 ms avg | ✅ |
| PSS | ≤ 55 MB | **5.1–5.4 MB** in play (11.3 MB only after the dev map self-test copies map.bin into its scratch buffer) | ✅ |
| map.bin size | ≤ 8 MB | 6.05 MB (seed 1); 5.1–6.3 MB over seeds 1–12 | ✅ |
| Map load / cold start | ≤ 1.5 s / ≤ 8 s | 62 ms / 0.78–0.97 s | ✅ |
| Self-tests, lifecycle, release build | pass | map 8/8, player 3/3, lifecycle PASS, clean | ✅ |
| Forest look | user | `docs/shots/M11_*.png`, map `M11_map_seed1.png` | ⏳ user |

Seed 1: **2,403 pines, 606 rocks** (plan ~2,400 / ~575), max 41 pines in one chunk. Statics add 57.8k LOD0 / 5.8k LOD1 tris over the whole map; the busiest chunk is 1,504 tris at LOD0 and 306 at LOD1.

Mesh budgets used (below the plan's ceilings, so forests can be denser):

| Mesh | Plan LOD0 / LOD1 | Built |
|---|---|---|
| Pine | 50 / 12 | 24 (tall, 3 tiers) or 18 (small/mid, 2 tiers) / 6; LOD1 keeps every third pine |
| Rock | 30 / 8 | 18 / 4 (LOD1 only rocks ≥ 1 m radius) |

How the audit got from 18.9k to 10.8k: fewer pines (4,579 to 2,403, the plan figure), triangular trunks, 2-tier small pines, LOD1 thinning, merging uniformly deep water cells into greedy rectangles (water 3,460 to 2,310 tris) and merging deep runs of the sea apron (472 to about 70 tris).

Baker:
- Stage 8 (`statics.c`): fixed draws per candidate (7), exclusions only remove candidates. Pines follow a 150 m + 45 m forest-patch noise plus a sparse scatter; none in water, on roads, on site pads or on slopes > 35°; 3.2 m spacing. Rocks biased to slopes and high ground.
- Flat-shaded, sun-lit (foliage light wrap), vertical AO gradient, hill shadow at the base, ±10 % brightness variation, 15 % desaturation. Hexagon geometry from exact constants (no trig).
- Contact patches: ground −32 % under pines, −25 % under rocks, within 1.4 × radius.
- Stage 16 (`audit.c`): replays the game's chunk selection (far cull, frustum, nearest 24, LOD0 within 84 m) at eye height and at 150 m altitude (helicopter: 10.3k worst over seeds 1–12, kept for the M20 budget). Results go into the STATS line.

Known: no collision yet, so you can walk through trees and rocks (M12).

## M12 — colliders, collision grid, player collision, raycast API (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Collision CPU | ≤ 0.3 ms | **21 characters × push-out: 0.012–0.016 ms** (forest, lake, open ground) | ✅ |
| 100 rays | ≤ 0.5 ms | **0.41–0.45 ms** with the plan's perception profile (30–150 m, PLAN 3.2) | ✅ |
| 100 rays, all at the full 150 m | (worst case) | 0.53–0.64 ms (colliders 0.20–0.27, terrain 0.32–0.39) | ⚠️ noted |
| No walking through objects | user + self-test | head-on into a trunk stops at the expected 0.66 m (on device: z 552.66, BLK); 11/11 self-tests | ✅ / ⏳ user |
| Frame rate | 57 FPS | 57.4–57.8 FPS, sim 0.01–0.02 ms | ✅ |
| Map self-test / lifecycle / release build | pass | 9/9 (new: grid index past colliders), PASS, clean | ✅ |

Rays are measured over 1,000 rays per figure: this device's thread-CPU clock ticks at ~30.5 µs, so single 100-ray readings were coarse. Early readings of 1.6–1.9 ms were mostly the benchmark's own sin/cos inside the timer.

**map.bin v4** (6.11 MB): `COLLIDERS` (Collider16 exactly as PLAN 2.3: int16 min/max at 1/16 m, type, flags, owner) and `GRID` (32×32 cells of 31.25 m, u16 first/count + index list). Seed 1: 3,009 colliders (2,403 trunks + 606 rocks), 3,197 grid entries, at most 17 per cell.
- Pines: trunk cylinder from the ground to the treetop (a shot through the middle of a pine hits the trunk); blocks movement and shots, not the camera.
- Rocks: cylinder 0.85 × radius; blocks shots, and movement only above 0.45 m (small rocks are stepped over; step height 0.35 m).
- Flags MOVE / SHOT / CAMERA; only walls and buildings (M13+) will carry CAMERA, so trunks never yank the third-person camera.

Game (`world/collide.c`):
- Character push-out against cylinders and boxes via the baked grid, 3 iterations; the push must still pass the slope and wading checks.
- `world_raycast`: DDA over a fine 15.6 m ray grid **derived at load** from the baked colliders (acceleration data only), with per-collider rejection by perpendicular distance before the exact cylinder/box test; terrain march with per-block max-height skipping and a per-block gradient bound for safe large steps, then bisection.
- Camera pulls in front of CAMERA colliders (none yet).
- Dev: FIRE casts the screen-centre ray, shown on overlay line 8 (`RAY 13.3M TREE`); crosshair; `debug.sr.raybench 1`; teleport accepts decimals.

Found by the validator: cylinders rounded min and max separately, so x and z extents could differ by 1/16 m. The loader rejected the map (error screen); the baker now quantises centre and radius once.

## M13 — settlements: houses, pads, AO, reachability checks (map.bin v5) (2026-11-29)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Town view | ≤ 12,000 tris | **audit worst town view 10,508 tris / 27 draws** (every 16 m × 8 directions within 60 m of a town); in-game 7.2k | ✅ |
| Frame rate, 1 % lows | 57; 1 % ≥ 45 | SurfaceFlinger, 504 presents each: **0 missed** in town, inside a house and at the forest worst view (57.4 FPS) | ✅ |
| Map load | ≤ 2 s | 61–69 ms | ✅ |
| map.bin | ≤ 25 MB | 6.22 MB | ✅ |
| Hard checks (new) | ≥ 4 settlements; pad slope ≤ 10°; all sites reachable on foot | seed 1: 6 towns, pad slope 10.0 %, 0 unreachable sites, 0 unreachable doors; **seeds 1–12 all PASS** (18–36 houses each) | ✅ |
| Enter houses | user | on device: walked in through the door (`M13_inside.png`), wall beside the door blocks (BLK at x 680.05) | ✅ / ⏳ user |
| Whole-map audit | (M14: ≤ 12k) | 10,922 tris / 27 draws (seed 1), 10,048–11,056 over seeds 1–12 | ✅ |
| Rays (M12 gate, re-checked) | ≤ 0.5 ms | 30–150 m profile 0.375–0.473 ms; all-150 m 0.47–0.59 ms | ✅ |
| PSS / graphics | — | PSS 5.4 MB. This Mali driver reports no GL memory in meminfo; uploaded GL buffers are 5.6 MB (terrain VB+IB) + 0.04 MB detail texture | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player/ray 11/11, PASS, clean; bake reproducible | ✅ |

Seed 1: **30 houses** in 6 towns (4–6 each), 3,429 colliders (420 new house boxes).

Houses (`settle.c`):
- 3 footprints (6×7, 8×8, 10×7 m), 3 m walls, 0.25 m thick, gable roof (rise 0.45 per metre, 0.4 m eaves, 0.3 m gable overhang).
- **Real openings:** a 1.1 × 2.1 m doorway on the front wall, facing the town centre, and two 1 × 1 m window holes (back wall and one gable wall). You can walk in, and see and shoot through the windows.
- Mesh LOD0 **84 tris** (outer + inner faces, door/window reveals, roof + underside, ceiling, floor); LOD1 **20 tris** (closed box, dark openings, roof). The plan's ceiling was 250 / 40.
- Lighting: sun Lambert × hill shadow + sky ambient + warm ground bounce outside; dim ambient inside; vertical AO; contact patch −35 % around the walls.
- Placement: 4–8 per town from the SETTLE stream (fixed 5 draws per candidate), ring 15–34 m, 3 m apart, 4.5 m clear of roads, inside the flat pad; the ground under each house is flattened to the floor.
- Colliders: wall pieces around the real gaps (MOVE | SHOT | CAMERA, owner = house) and the roof as two stacked boxes (SHOT | CAMERA, which is also the ceiling for the camera).
- HOUSES section: centre, floor, footprint, rotation, site and the door waypoint 1.5 m outside (for AI and loot later).

Also:
- **Exact chunk bounds:** each chunk's real xz extent (pine canopies, roofs) is baked into the chunk table and used for culling by the game and the audit. A blanket 7 m margin was tried first; it pushed the whole-map audit from 10.8k to 12.5k.
- Reachability flood fill at 1.95 m: wading limit, 40° slopes both ways, house footprints blocked; every site and every door waypoint must be reached.
- Rays: the ground crossing is refined by false position (3 steps) instead of 8 bisections.

## M13b — settlement rework: building types, town clusters, farms, openable doors, upper floors (map.bin v6) (2026-12-05)

User request after M13: houses all looked the same, had no doors, and there were too few; make clusters of different building types. Decisions (docs/decisions.md): openable doors, two-storey buildings with stairs, about 90 buildings.

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Town view | ≤ 12,000 tris | audit worst view (in a town) **11,086 tris / 27 draws**; seeds 1–12: 10,712–11,606 | ✅ |
| Frame rate, 1 % lows | 57; 1 % ≥ 45 | SurfaceFlinger, 504 presents each: worst view **1 missed** (0.2 %), town **0**, upstairs **0**; 57.4 FPS | ✅ |
| GPU (fence-timed) | ≤ 8 ms | worst view 4.30, town 4.85, upstairs 6.09 ms avg | ✅ |
| Doors and stairs | work | on device: closed door blocks (BLK), OPEN swings it, walk in; stairs climb 3 m to the upper floor. Self-test: landing reached (y 23.00), fall off the edge (20.00), closed door stops at 600.45 and stops rays, open door lets both through | ✅ / ⏳ user |
| Map load / size | ≤ 2 s / ≤ 25 MB | 59–89 ms / 6.43 MB | ✅ |
| Hard checks | pass | seeds 1–12 all PASS: 4–6 towns + 5–8 farms, 58–88 buildings, every door reachable | ✅ |
| Rays (M12 gate) | ≤ 0.5 ms / 100 | 30–150 m profile 0.42–0.49 ms; all-150 m 0.54–0.58 ms | ✅ |
| Collision (21 characters) | ≤ 0.3 ms | 0.017–0.026 ms | ✅ |
| PSS | ≤ 55 MB | 5.3 MB | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player/ray **17/17**, lifecycle PASS, clean, bake reproducible | ✅ |

Seed 1: **80 buildings** (25 cottages, 13 family houses, 9 two-storey, 10 flat-roof blocks, 9 barns, 14 sheds; 19 two-storey), 6 towns of 9–14 + **6 farms**, **71 doors**, 5,433 colliders.

Buildings (`tools/baker/buildings.c`, replaces settle.c): six original types declared as data (footprint, storeys, roof, material, openings per wall per storey), from which the mesh, colliders, door records and walkable floors are all derived.
- Types: cottage 6×7, family house 9×8 (interior wall with a doorway), two-storey 8×8 (stairs + upper floor), flat-roof block 10×8 (2 storeys, parapet), barn 8×14 (4.5 m, wood, wide opening, high windows), shed 4×5 (metal). 4 wall styles × 4 roof colours, ±6 % tint.
- Towns (pad radius 58 m): 9–14 buildings lined along the roads inside the town (doors to the road) and around the square (doors to the centre), 2.5 m apart, doors kept clear. Farms (own stream FEAT_FARMS): 5–8 farmyards (farmhouse + barn + shed) 48–68 m off a road, flattened pad clear of the road.
- Upper floors: slab with a stair hole (FLOOR colliders), 12 stair steps of 0.25 m (FLOOR, stepped up by the 0.35 m step rule). The player stands on the highest floor within step height and falls when the ground drops more than 0.45 m.
- Doors: hinged leaves (game-side state, drawn in **one** dynamic draw with the world program, ≤ 40 within 60 m); a MAP_COLL_DOOR blocker fills the doorway while closed. **OPEN / CLOSE** button within 1.8 m; closing is refused while the player stands in the doorway.
- Windows get camera-only panes, so shots and sight pass but the third-person camera stays in the room.

Camera and render fixes found on device:
- Camera: a wall close on the right shrinks the shoulder offset; the backward check runs from that shoulder point; near plane 0.5 → **0.2 m** (24-bit depth still ~2 cm at 250 m); the character is hidden when the camera is within 0.8 m of its head (tight rooms).
- **Keep screen on** (AWINDOW_FLAG_KEEP_SCREEN_ON): the phone's 15 s timeout would sleep the game while a player stands still.

Ray speed (buildings put 2,400 extra pieces in range):
- Each building enters the fine ray grid once by its bounding box; a ray tests its pieces only inside that box.
- Ray grid entries pack the quick-rejection data (centre, radius, flags; 16 B) per cell, so a ray reads contiguous memory instead of 48-byte collider records. Collider part −35 %.

## M14 — compound, island edge, polish, whole-map audit — VISUAL CHECKPOINT 2 (2026-12-05)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Whole-map audit, every view (16 m × 8 directions) | ≤ 12,000 tris / ≤ 60 draws | **11,180 / 28** (seed 1); seeds 1–12: 10,880–11,622 / 28. Now a hard check | ✅ |
| Worst view on device | ≥ 50 FPS | **57.4 FPS, 0 missed presents of 504** at 11.4k tris (504, 824); GPU 5.1 ms | ✅ |
| Chunk caps (new hard check) | LOD0 ≤ 2,400, LOD1 ≤ 450 | 2,224 / 382 (seed 1); LOD1 316–384 over all seeds | ✅ |
| Compound present, reachable (new hard check) | ≥ 4 bunkers, reachable | 6 bunkers + 2 watchtowers, 2 gates; every site and door reachable | ✅ |
| Sweep seeds 1–12 | | 10 PASS; seed 6 FAIL `compound` (5 roads cross it, only 3 bunkers fit); seed 8 FAIL `chunk_tris` (2,412 LOD0) | ✅ (checks working) |
| Map / load / PSS | ≤ 25 MB / ≤ 3 s / ≤ 55 MB | 6.54 MB / 69–85 ms / 6.2 MB | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player/ray 17/17, PASS, clean, bake reproducible | ✅ |
| VC2 screenshots | user | `docs/shots/M14_*.png`, map `M14_map_seed1.png` | ⏳ user |

Compound (stage 7, `buildings.c`): concrete perimeter wall (2.5 m, 0.3 m thick, square of half-side 40 m) in pieces of ≤ 16 m, with **gates where roads cross the wall** (and one opposite if only one road enters); 4–6 **bunkers** (8×6 m, flat thick roof, open doorway, firing slits) on 8 shuffled yard slots, doors facing the centre; 2 **watchtowers** (4×5 m, two storeys, stairs, windows on all sides upstairs) on a diagonal; packed-earth yard tint. New building types 6 (bunker) and 7 (watchtower); MAP_HOUSE_TYPES 8. Wall pieces are MOVE/SHOT/CAMERA colliders and block the reachability flood fill (gates must work).

Polish:
- **Island:** every map edge now slopes to a beach and a 6 m-deep seabed at the border (60 m band). The main coast keeps its wide sea, the sea apron rings the whole map, and the land edge never ends in a cut. Water 14–18 % (limit 25 %).
- Distant buildings (LOD1) draw only doorways, not every window: LOD1 chunk max 468 → 382.
- Walls and building sides use a much weaker detail grain (the top-down grain smeared into vertical stripes).
- Hard checks added: `compound`, `worst_view` (> 12k / > 60), `chunk_tris` (> 2,400 / > 450).

## M14b — seed sweep, map lock, verify, re-audit (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Sweep | ranked previews, user picks | seeds 1–200 in 41 s: **169 PASS** (31 FAIL: chunk_tris 22, worst_view 9, compound 1, road_grade 1); `previews/index.html` | ✅ user picked **48** (top score 87.1) |
| Checksum identical across 2 rebakes | identical | `verify_map.ps1` ×2: map.bin SHA-256 6F9B2914…, props.bin 8D732D1E… match the lock; a flipped byte in assets\map.bin is caught (exit 1) | ✅ |
| Map load | ≤ 2.5 s | 66–84 ms (mmapped, stored uncompressed) | ✅ |
| Cold start | ≤ 5 s | 344–456 ms (am TotalTime, 7 runs) | ✅ |
| PSS | ≤ 60 MB | ≤ 10.3 MB in game (5.6 MB after the lifecycle test) | ✅ |
| 57 FPS / heavy ≥ 45 | 57.4 | worst view (232, 456) 57.4, 0 missed of 504, 9.1k tris, GPU 4.0 ms; town (789, 722) 0 missed; compound 0 missed; west town (200, 466) 0 missed, 9.7k tris, GPU 4.5 ms | ✅ |
| Whole-map audit (seed 48) | ≤ 12k / 60 | 11,202 / 28 (altitude 10,290 / 28) | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player/ray 17/17; lifecycle PASS (0 crashes, 0 GL errors); release build runs verify_map first: VERIFY OK | ✅ |
| Rays, 100 × 30–150 m (M12 budget) | ≤ 0.5 ms | 0.38–0.49 ms at most spots; **0.50–0.51 ms** inside the dense west town (232, 456), was 0.64 before the ray blocks below | ⚠️ at the limit |

Seed 48: 6 towns + 7 farms, 90 buildings (22 two-storey), 73 doors, compound (129, 745) with 6 bunkers, 2 towers, 286 m from the nearest town; lake; water 16.3 %; map.bin 6.17 MB.

Lock: `config/map_lock.txt` (seed, generator source hash over tools/baker + shared with LF line endings, MSVC 19.42.34435, sizes, CRC32, SHA-256). `verify_map.ps1` fails when the rebake or the committed assets differ; a source change that leaves the output identical is only noted. `install_hooks.ps1` installs a pre-commit hook that runs it when tools/baker, shared, assets/*.bin or the lock are staged. `config/dev_seed.txt` removed (bake.ps1 reads the lock).

Baker (before the lock): the `compound` stat counted farms too; now exactly one compound, plus `comp_x/comp_z/comp_town_m` in STATS and the PLAN 6.4 check "≥ 150 m from every town" (by construction 200 m).

Runtime (no map change): seed 48's west town put rays at 0.64 ms per 100. Rays now precompute 1/d once per ray, skip the duplicate stamp inside a building, and test each building's pieces in **runs of 8 with a joint box** (`RayBlock`, built at load): exact tests at the worst spot 416 → 214 per 100 rays. The remaining ~0.23 ms is the grid walk and trees, the same at every spot. 21 × collide_resolve inside that town: 0.13 ms (0.01 elsewhere).

## M15 — soldier model, 3 LODs, keyframed animation, gear — VISUAL CHECKPOINT 3 (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 7 soldiers on screen | 57 FPS | field: 57.4 FPS, **0 missed of 504**, 12.4k tris, GPU 4.3 ms; densest town (232, 462): 57.4, 0 missed of 504, 13.0k tris, GPU 4.4 ms | ✅ |
| Soldier CPU (pose + bones + draw submission) | ≤ 0.8 ms | 7 soldiers: **0.18–0.30 ms/frame** (300-frame means); 1 soldier 0.09 ms | ✅ |
| Detail levels | ≈ 700–900 / 300 / 80 | **852 / 268 / 114** tris (LOD by camera distance: < 15 m, < 60 m, beyond) | ✅ (far ≈ 114) |
| Draws per soldier | 1 | 1 (rifle and contact shadow are parts of the mesh) | ✅ |
| Shader programs | ≤ 4 | UI, world, unlit, char = 4 | ✅ |
| Locked map unchanged | identical | verify_map OK (map.bin 6F9B2914…, props.bin 8D732D1E…); soldier in new actors.bin (22 KB) | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player 19/19, lifecycle PASS, release build with VERIFY OK | ✅ |
| VC3 screenshots | user | `docs/shots/M15_*.png` | ⏳ user |

Soldier (baker `actors.c`): superellipse lofts and ellipsoids per rigid part — pelvis, chest, head (face painted: eyes, brows, mouth, hair), helmet, vest with pouches, backpack with bedroll, upper/lower arms with gloved hands, thighs, shins with boots, rifle, contact-shadow disc. Clothing gets a three-tone camouflage from integer noise; lighting is baked from a fixed model-space light (no live sun, user). Gear parts are baked light grey and tinted per level (1–3), level 0 hides the part.

Animation (`game/anim.c`): keyframed half-cycles for walk and run (4 keys, cosine ease, second half mirrored), blended by speed (walk ≤ 2 m/s, run ≥ 4 m/s); the gait phase advances with distance (1.5 m / 2.6 m / 1.1 m per cycle walk / run / crouch), so the stride matches the speed. Idle breathing, jump/fall, landing absorb, crouch and aim are layers; arm angles for the low-ready carry and the aim were fitted numerically so the rifle crosses the body / points straight ahead. The body faces the travel direction, or the camera while aiming or firing (legs strafe up to ±70°, backpedal runs the cycle backwards). P1 shader: one 3×4 matrix per part (48 vec4) + per-part tint, one fog value per soldier.

## M16 — item tables, baked loot points, per-match roll, loot on the ground (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 100 items on screen | 57 FPS | field: 57.4 FPS, 1 missed of 504 (one 21 ms GPU spike); west town: 57.4, **0 missed of 504**, 12.3k tris, GPU 4.6 ms | ✅ |
| Loot CPU | ≤ 0.3 ms | **0.04 ms/frame** (100 items, 165 boxes, 1 draw) — the first per-frame-rebuild version measured 0.70–0.82 ms | ✅ |
| Baked loot points | ≥ 80, none in colliders / water | seed 48: **150** (116 indoor, 10 compound yard, 24 outdoor; 33 tier 3), 0 bad; seeds 1, 7, 22: 125–147, all pass. New hard check `loot` | ✅ |
| Per-match roll | different every match | ~190 items per match (weapons ~40–45 each with an ammo stack beside it, meds ~35–40, armour + backpacks ~35); 0.06–0.27 ms | ✅ |
| Map lock | user approval | approved; map v7 re-locked (SHA-256 AF9E71AD…), verify OK; props.bin unchanged | ✅ |
| Self-tests, lifecycle, release build | pass | map 9/9, player 19/19, lifecycle PASS, release VERIFY OK | ✅ |

Baker `loot.c` (stage 12, stream FEAT_LOOT): one point per building floor (two in bunkers, watchtowers upstairs only), picked from a 0.8 m grid inside the walls in random order, clear of MOVE colliders by 0.3 m, of door blockers by 1.1 m (door swings) and of stair steps, ≥ 1.6 m apart; compound yard 10 points (tier 3); 24 outdoor points near farms and beside roads (dry, ≤ ~17° slope, ≥ 12 m apart). Tiers by building type (cottage / family / barn / shed 1, two-storey / flat block 2, bunker / tower 3; 15 % upgrade), category hint any 40 / weapon 20 / armour 15 / med 15 / ammo 10.

Game: `items.c` (20 items, weights, stacks, per-tier roll tables: sniper rifles only at tier 3, level-3 armour only at tiers 2–3), `loot.c` (per-match roll, independent stream per point, ammo stack beside each weapon). Renderer `loot_markers.c`: 1–2 coloured boxes per item (×1.35 for readability), all items in one static float VBO sorted into 8×8 map cells, rebuilt only when the loot changes; cells within 60 m drawn as merged ranges with the world program.

## M17 — pickup, inventory, capacity, equip/drop/swap, prompt (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Pickup + inventory CPU | ≤ 0.1 ms | **0.021–0.025 ms/frame** (nearest-item search over ~190 items + button labels), 300-frame means | ✅ |
| Allocations per frame | 0 | none: fixed `Inventory`, drops reuse the loot pool, labels built with `StrBuf` (no printf) | ✅ |
| Pickup never hitches | — | a pickup only zeroes that item's boxes in the loot VBO (`glBufferSubData`), no rebuild; drops (new items) rebuild once | ✅ |
| Rules (self-test, 9 cases) | pass | slots fill 1 then 2, third weapon swaps the one in hand (old dropped), helmet swap drops the old one, 100 light rounds fit in 50 units, 30 medium rounds: 20 fit / 10 stay, full bag refuses a bandage, backpack L2 → 200, dropping the weapon in hand switches to the other | ✅ 9/9 |
| Pickup flow on the phone | works | PICK UP SNIPER → slot 1 SNIPER in hand (rifle shown); helmet L2, vest L3, backpack L3 worn on the soldier; light ammo stacked; hold slot 1 → sniper dropped and pickable again | ✅ |
| Lifecycle, release build | pass | PASS, VERIFY OK | ✅ |

Rules: the PICK UP button (below-left of the crosshair) names the nearest item within 1.8 m on the player's floor, favouring what lies in front ("BAG FULL" when nothing fits). Weapons: 2 slots, the first one goes in hand; both full → swap the one in hand (dropped at your feet). Helmet / vest / backpack: worn at once, the old one is dropped. Ammo and meds: as many units as the backpack allows (none 50 / L1 150 / L2 200 / L3 250; light 0.4, medium 0.5, shell 1.0, bandage 2, first aid 10, health shot 6). Slots: tap = take in hand / put away, hold 0.8 s = drop. BAG shows load/capacity. The soldier's helmet, vest, backpack and rifle follow the inventory (dev `gear` / `armed` props override; empty = inventory).

## M18 — HUD v1 + baked HUD font (ui.bin) (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| HUD draws | ≤ 2 | **0 extra**: HUD, controls and overlay share the UI batch's one draw (one 256² LA88 texture) | ✅ |
| HUD triangles | ≤ 600 | 188 quads = **376 tris** (HUD + all controls, with a weapon, gear and the pickup prompt) | ✅ |
| HUD CPU | ≤ 0.6 ms | **0.11–0.12 ms/frame** (HUD + controls, 300-frame means) | ✅ |
| Legible at 427×240 | user | labels, pickup prompt, weapon/ammo, gear and compass readable at 427×240 (slightly soft); crisp at 720×405 — `docs/shots/M18_hud_*.png` | ⏳ user |
| No runtime texture generation | — | the UI texture comes from ui.bin; the old runtime atlas is only a fallback | ✅ |
| Lifecycle, release build | pass | PASS (texture reloads after context loss), VERIFY OK | ✅ |

Font (baker `ui.c`): own design — 5 × 9 cell grids (capitals, digits and punctuation reuse the game's 5×7 table, lowercase drawn with ascenders/descenders), each lit cell a 1.05 px-radius stroke joined to its orthogonal neighbours (diagonals only without an orthogonal path), 4×4 supersampled, 1.4 px dark outline from a dilation, proportional advances. 95 glyphs, cap height 14 px. ui.bin = 256² LA88 atlas (dev font + white cell + control shapes in the top-left 128², HUD glyphs in the rest) + glyph metrics, 132 KB.

HUD (`ui/hud.c`, reference units): compass top centre (±60°, 15° ticks, N/NE/E… labels, heading number), "1 ALIVE" + match timer top right, health bar bottom centre (10 segments, red below 25 HP), weapon in hand + its ammo in the bag bottom right (red at 0), H/V/B gear levels bottom left (level colour bar). Button labels use the HUD font (cap 13 reference units).

### M18 follow-up — 11 named weapons, silhouettes, ground models (2026-12-06)

User request: different gun names, silhouettes on the HUD, guns identifiable on the ground, more than 5 types. `shared/weapon_shapes.h`: 11 own side profiles (4–8 boxes each). The baker rasterises them into ui.bin (256×512 LA88 now; 62×26 silhouettes with outline below y 256); the game extrudes the same boxes into the loot models (a gun lies on its side, ×1.35). Weapon slots show silhouette + name (slot number in the corner), the HUD shows the silhouette in hand + ammo. Loot roll tables per tier over 11 weapons (sniper and marksman rifles mostly tier 3). Self-tests (player 19/19, inventory 9/9) pass; 100-item stress (≈40 guns) 57.4 FPS, 13.3k tris; static loot VBO capped at 2,600 boxes (16-bit indices).

## M19 — inventory panel, crouch, final controls, 2-touch check (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 2-touch rule | every action with ≤ 2 touches | `twotouch_test.ps1`, real injected touches: move + look, move + fire-drag, move + jump, sprint lock + look + fire (13 m hands-free), move + crouch on/off, move + open inventory — **6/6 PASS** | ✅ |
| Touch targets | ≥ 64 px | buttons Ø72–104, slots 92×64, PICK UP 170×64, BAG 72×64, inventory cells 156×64 with 64×60 DROP (panel close 64×40; BAG also closes) | ✅ |
| Frame rate | 57 | 57.4–59 FPS with the panel open over 100 items | ✅ |
| Input robustness | no stuck pointers | touch_test 60 cycles + 10-finger hold: active 0, downs = ups | ✅ |
| Lifecycle, release build | pass | PASS, VERIFY OK | ✅ |
| Ergonomics | user | `docs/shots/M19_*.png` | ⏳ user |

Inventory panel (`ui/inventory_ui.c`): BAG toggles it, the game keeps running; header with load/capacity and close; one cell per weapon (silhouette + name, the one in hand highlighted), worn helmet / vest / backpack ("WORN") and backpack stacks (count), each with a DROP button; long names shrink to fit. Drops go to the ground at your feet (stacks over 255 split); a backpack can only be dropped if the load fits without it. While the panel is open its rectangle takes the taps (PICK UP / OPEN hide under it).

Crouch: tap toggle (right edge above FIRE), crouched speed ×0.45, camera 0.45 m lower with the crouch blend, JUMP from a crouch only stands up, sprint lock stands up. Weapon slots 64 tall.

## M20 — start screen, helicopter, flight paths, jump, auto-eject (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate in flight | 57 | **57.4 FPS, 0 missed of 378 presents**, 30–43 draws, 9.5–9.9k tris (LOD1 by distance, draw cap 48, far 340 m, fog 110–330 m) | ✅ |
| Flight paths baked + checked | 8, over land, ≥ 2 POIs | seed 48: 8 paths (≥ 450 m of land, ≥ 2 towns/compound within 150 m, spread in angle/offset); seeds 1, 7: 8. New hard check `flight`. Map v8 re-locked (user-approved), SHA-256 45B6170A… | ✅ |
| Jump / auto-eject | works | JUMP at 14–18 s; no JUMP → auto-eject at 27.9 s (60 m before the last land on the path, ≤ 40 s cap); landed 8–9 s later | ✅ |
| Jump timing | user | | ⏳ user |
| Self-tests, 2-touch (6/6), lifecycle, release build | pass | map 9/9, player 19/19, inventory 9/9; 2-touch PASS; lifecycle PASS; release VERIFY OK | ✅ |

Match flow (`game/flight.c`, main): **MENU** (title over a slow orbit of the island, PLAY) → **FLIGHT** (helicopter on the match's path at 42 m/s, 120 m; orbit camera around it, look drag; "TAP JUMP TO DROP / AUTO-JUMP IN n") → **DROP** (placeholder until M21: sink 11 m/s, steer 9 m/s with the stick; a deep-water landing moves to the nearest wadeable ground) → **GROUND**. The match timer starts at PLAY. Phase decides the visible buttons; the joystick is hidden in the menu and the helicopter. Dev teleports go straight to GROUND (a new match when coming from the menu).

Helicopter: actors.bin v2 section, 320 tris (olive body, glass, boom, fin, stabiliser, skids; main and tail rotor as separate parts turned by the P1 bone matrices). Fog distances are per frame now (`render/fog.h`).

Note: `twotouch_test.ps1` now tags its state queries per run — a stale log line from an earlier run had caused one false FAIL.

## M21 — freefall, automatic parachute, altitude meter (2026-12-06)

User feedback after M20 (with two reference pictures): fly higher and a little slower, drop the "AUTO-JUMP IN" and "STEER WITH THE STICK" texts, a glide instead of the cartoonish sink, the parachute opening by itself at a set height, an altitude meter at the side.

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate during the descent | 57 | **57.4 FPS, 0 missed of 126 presents** (freefall into chute), 44–52 draws, 12.9–16.8k tris | ✅ |
| Glide → auto parachute → landing | works | jump 10.3 s into the flight, landed 25–27 s later; canopy opens at 55 m above the ground | ✅ |
| Descent look (VC4) | user | screenshots `docs/shots/M21_*.png` | ⏳ user |
| Self-tests, 2-touch (6/6), lifecycle, release build | pass | map / player / inventory 0 failures; 2-touch PASS; lifecycle PASS; release VERIFY OK | ✅ |

- Helicopter: 150 m (baked 120 m + `FLIGHT_ALT_EXTRA_M` 30 in the game, so map.bin stays locked), 36 m/s (was 42). Flight hint is only "TAP JUMP TO DROP".
- Freefall (`descent_step`, game.c): 14 m/s down and 7 m/s forward with the stick neutral; forward dives (24 / 18 m/s), back brakes (10 m/s), sideways drifts 7 m/s. Body tilted 72° belly-down, arms and legs spread, head up.
- Parachute: opens by itself at `CHUTE_AUTO_OPEN_M` 55 m, unfolds over 1 s from the shoulders; 4.5 m/s down, 5–9 m/s forward, 4 m/s sideways. actors.bin v3: 62-tri canopy + 8 lines, drawn two-sided. Pose: hands up on the risers, legs relaxed.
- Camera: 5.5 m behind the falling soldier, 10 m behind under the canopy (canopy in frame); far view + far fog while high, blending back to the ground fog below 60 m.
- HUD: altitude bar on the right (fill = height left from the jump; gold tick = where the chute opens), marker with km/h and metres.
- Deep-water landings still move to the nearest wadeable ground (no swimming yet).
- Moved to M22: the gun in the soldier's hands per weapon type (fits with shooting).

### M21b — descent collision, ram-air parachute, open early (2026-12-06)

User feedback: the parachute landed the player inside buildings; improve the parachute; an option to open it earlier.

- **Collision in the descent:** the descent only knew terrain and upper floors, so a roof (baked SHOT | CAMERA only) was fallen through and walls were never checked. Now, in the game only (map.bin unchanged, VERIFY OK): flat roof slabs are walkable floors from load (`collider_mark_roof`) — land and stand on them; gable roofs slide the player down and off (`collide_gable_roof`, surface from the eaves + ridge boxes, 5 m/s) and block from the side; walls push the falling player away (`collide_resolve`).
- **Parachute:** ram-air wing (248 tris, actors.bin v3): arched span 7 m, 7 cells in alternating slate / olive that puff between the ribs, airfoil chord 3.6 m with dark open cell mouths at the front, closed tips, 16 lines to two risers at the shoulders. Camera 12.5 m back under the canopy.
- **PARACHUTE button** (gold, bottom right) during freefall opens it at any height; it still opens by itself at 55 m.
- Dev: `debug.sr.drop "x z h"` starts a descent h m above (x, z).

| Gate | Result |
|---|---|
| Self-tests: chute onto a flat roof lands on it (y 26.15), onto a gable roof slides off to the ground | PASS (player 0 failures) |
| Real map: drop onto a flat-roofed block | landed on the roof, y 44.1 ✅ |
| Real map: drop onto a gable roof | slid off, landed on the ground outside the house ✅ |
| Descent frame rate | 57.4 FPS, 13.6–14.5k tris ✅ |
| 2-touch, lifecycle, release build | PASS / PASS / VERIFY OK ✅ |

### M21c — landing transition (2026-12-06)

User feedback: the switch from the parachute to walking should happen gradually by zooming in.

- After landing the camera glides from the parachute camera (12.5 m back, high) to the shoulder camera over `LAND_BLEND_S` 1.4 s (smoothstep), and the view tilts up from looking down to about `LAND_PITCH_DEG` -8 deg. The player can walk and look during it.
- The canopy no longer vanishes: it stays where you landed and collapses over `CHUTE_COLLAPSE_S` 1.2 s, sinking and falling forward (away from the camera).
- Checked in slow motion on the phone (blend stretched to 6 s for the capture, then reverted). Self-tests, 2-touch, lifecycle and release build pass.

### M21d — window vault, better loot models (2026-12-06)

User feedback: make jumping in and out through windows possible; improve the loot a little.

- **Window vault:** windows have a 1 m sill and a 1 m opening, so a jump (0.9 m) cannot get through. Next to a window (pane within 1.1 m ahead, facing it within 60 deg, sill 0.4–1.45 m above the feet, opening at least 0.8 m tall and 0.7 m wide, landing spot free) JUMP turns gold and reads **VAULT**; it climbs onto the sill, across and drops on the other side in 0.75 s (crouched pose). Windows are found from the baked camera-only panes (`collide_find_window`); map.bin unchanged. Bunker firing slits are too small. Upper-floor windows work too (you fall to the ground outside).
- **Loot models:** ammo cans with a lid, label band and handle; helmets as stepped domes with a rim; vests with shoulder straps and three pouches; backpacks with flap, front and side pockets, sized by level; bandage roll; first-aid case with band, cross and handle; health shot as a syringe (barrel, blue dose, flange, plunger, needle).

| Gate | Result |
|---|---|
| Self-test: walking stops at the wall, VAULT offered facing the window (not with the back turned), vault ends on the floor beyond | PASS |
| Real map, east town: VAULT shown at a ground-floor window; vault x 819.5 -> 821.1 (wall at 820.4), inside the house | ✅ |
| 100 loot items on screen | 57.4 FPS, 16.0k tris ✅ |
| 2-touch, lifecycle, release build | PASS / PASS / VERIFY OK ✅ |

## M22 — weapons: hitscan, fire rate, reload, sights, per-gun recoil, flash, tracer (2026-12-06)

User decisions for M22: no over-the-shoulder ADS; a **SCOPE** button instead; **red dot, 2x and 4x** sights as loot; **iron sights on every gun**; **every gun its own recoil**.

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Full-auto frame rate | 57 | **57.4 FPS, 0 missed of 126 presents** holding FIRE with the RAPTOR | ✅ |
| Weapon CPU | ≤ 0.2 ms | sim step incl. weapon + rays 0.05 ms (overlay SIM) | ✅ |
| Programs / blending | ≤ 4; blend only flash + tracer | world + unlit reused (4 total); additive blend only for flash and tracers | ✅ |
| Self-tests | pass | weapons 7/7 (600 rpm auto, climb, recovery, reload, semi, sight, FOV order); inventory +5 (sight onto gun, bag, FIT swap, shotgun red dot only, dropped gun keeps magazine + sight); map, player 0 failures | ✅ |
| 2-touch, lifecycle, release | pass | PASS / PASS / VERIFY OK | ✅ |
| Weapon feel | user | screenshots `docs/shots/M22_*.png` | ⏳ user |

- **Guns** (`game/weapons.c`): the 11 weapons from PLAN 7.1 with fire mode (semi / auto / pump-bolt), RPM, magazine, reload time, hip and sight spread (×1.5 moving, ×2.5 in the air, ×0.8 crouched, bloom), and their own recoil: kick, climb over a burst, random side kick, steady drift left or right, the share that recovers after the burst, recovery speed and view punch. Guns are found empty; R reloads from the bag (auto when the magazine runs dry). Firing ends the sprint lock.
- **Hitscan**: from the camera (past the player) or the eye through a sight, cone spread, `world_raycast` against SHOT colliders and terrain, 400 m; shotguns 12 pellets. Damage comes in M23.
- **Sights**: SCOPE toggles; the camera eases to the eye (0.14 s), the soldier hides, the view narrows: iron sights (per gun 42–55° FOV), red dot (4° tighter), 2x (30°), 4x (15°); look speed scales with the zoom. HUD overlays: iron rear notch + front post, red dot housing ring + dot, 2x/4x black lens mask (quarter-circle textures in ui.bin v3) with cross / chevron + drop marks. Sights: red dot fits all; 2x SMG and up; 4x rifles, LMG, marksman, sniper. A picked-up sight goes onto a gun without one, else into the bag (FIT in the inventory panel swaps it on). A dropped gun keeps its magazine and sight. 18% of weapon spots hold a sight instead.
- **Visuals** (`render/fx.c`): the gun in hand is its own model from `weapon_shapes.h` posed by the rifle bone (with the fitted sight); muzzle flash, tracers (380 m/s streaks), impact puffs (dust / chips). ≤ 3 draws.
- **HUD**: rounds loaded / in the bag, RELOADING bar, hip crosshair whose gap shows the spread.
- Dev: `debug.sr.give "weapon_item [scope_item]"` puts a loaded gun in hand with 120 rounds (items: 1 VIPER .. 11 LONGBOW; sights 27 red dot, 28 2x, 29 4x).

### M22b — iron sights, one per gun (2026-12-06)

User feedback: the iron sights looked horrible; make them better and unique per gun (reference pictures given; own designs).

- New `ui/sights.c`: shaded vector art per gun in the UI batch. New primitive `batch_quad4` (any quad, a colour per corner: slopes and metal gradients); round apertures cut with the ui.bin lens mask; rings from the ring quarters.
- VIPER 9 three-dot U notch on the slide (serrations); COBRA stainless top-strap groove, red-insert ramp, hammer spur; HORNET hooded front ring + drum diopter with wings; MAMBA tan square notch, eared post; RAPTOR A-frame front tower, winged peep aperture, ribbed rail; FALCON hooded post, ring on the carry handle; HAWK globe front, diopter cup; GRIZZLY heavy guarded post, ladder leaf, ribbed cover; BULLDOG ghost ring, orange bead; JACKAL rib between the two barrels with a brass bead (no rear sight); LONGBOW thin eared post, low notch blade, olive receiver with rail.
- The sight jumps with each shot's recoil punch.
- All 11 captured on the phone: `docs/shots/M22b_iron_sights.png`. Frame rate unchanged (57.4). 2-touch: one run failed the inventory case after the dev-give test, three reruns (with and without a gun in hand) PASS; release VERIFY OK.

### M22c — realistic iron sights, baked (2026-12-06)

User feedback: the vector sights still looked cartoonish; make them more realistic.

- The baker renders each gun's sight picture offline (`tools/baker/sights.c`, `--sights-out assets/sights.bin`, `--sight-bmp N file` for a preview): own 3D designs from signed-distance primitives (rounded boxes, cylinders, spheres with holes and notches), ray-marched with parkerized / anodised / stainless / cerakote / polymer / wood materials, grain, worn bright edges, sun high and slightly ahead (faces toward the eye fall into shade), sky + ground ambient, soft shadows, ambient occlusion, metal reflections, 2x2 supersampling and depth of field focused on the front sight. Rows render in parallel (MSVC /openmp; output is per-pixel deterministic). ~25 s for all 11.
- `shared/sightsfile.h`: 11 pictures, 256 x 512 RGBA, the left half of each symmetric view (the game mirrors it), covering x 203..427, y 40..480 reference units.
- Game: `sights.bin` stays mapped (uncompressed in the APK); one 256 x 512 texture (texture 3 of 3) is updated with the gun in hand's picture when it changes; the HUD draws it in two quads (+2 draw calls while looking through iron sights). The vector sights (`ui/sights.c`) remain as the fallback if sights.bin is missing.
- Budgets: PSS 11.5 MB (the mapped sights.bin 5.7 MB is counted after its CRC check), APK 12.0 MB (≤ 30), 57.4 FPS. 2-touch, lifecycle, release VERIFY OK. Screens: `docs/shots/M22c_*.png`.

## M23 — damage, armour, hit marker, damage direction, meds, death (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Frame rate | no change | 57.4 FPS with 6 targets and firing | ✅ |
| Allocations | 0 | fixed state only (Health, 4-slot indicator ring) | ✅ |
| Self-tests | pass | damage 14/14 (falloff, head x2 / sniper x2.5, vest 40% + wear, break, bandage cap 75, first-aid 75, health shot +40/20 s, head / legs / crouch hit zones); map, player, inventory, weapons 0 failures | ✅ |
| Heal rules | user | | ⏳ user |
| 2-touch, lifecycle, release | pass | PASS / PASS / VERIFY OK | ✅ |

- `game/damage.c`: base x falloff x zone x (1 - armour); helmet guards the head, vest the torso; durability wears by the damage before reduction, the item breaks at 0; dropped armour keeps its durability. Soldier hit test: vertical cylinder (crouch lowers it), zones head > 1.5 m, legs < 0.9 m.
- Meds on MED: the best for the HP (first-aid kit at <= 45, else bandage under 75, health shot above); tap again to stop; firing, jumping, sprint lock or being hit interrupts; walking at 45% while healing. HUD: name + progress, the health-shot boost as gold ahead of the HP bar.
- Fall damage above 9.5 m/s at landing (about a 4.6 m drop), 9 HP per m/s more.
- Hit marker (white, yellow headshot, red kill), damage direction arcs on a radius-90 ring (1.6 s).
- Death: the soldier falls, "YOU DIED", time survived, PLAY -> start screen.
- Targets until the bots (M24): dev dummies take hits and respawn after 4 s. Dev: `debug.sr.hurt "damage bearing [zone]"`, `debug.sr.give "item count"` adds bag items.

## M24 — bots: pool, landing points, spawn, render, steering, LAND / LOOT / ROAM (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 20 bots round the player | 57 FPS | **57.4, 0 missed of 119 presents** both ways (12 soldiers drawn, 32 draws, 13.9k tris; heavy caps 90 / 18k) | ✅ |
| Bot AI | ≤ 1.5 ms | 0.4–0.6 ms/frame with 20 bots looting and roaming (0.03 ms holding) | ✅ |
| PSS | ≤ 70 MB | 9–19 MB | ✅ |
| Bots not stuck | user | 2.5-min match: all 20 moved between the 1.5- and 2.5-min dumps; 62 side-steps, 14 hidden teleports | ⏳ user |
| Map | landing check | 40 landing points on seed 48 (and seeds 1, 7, 12), none in water or within 1 m of a collider, all reachable; new hard check `landing`. Map v9 re-locked (user-approved at M20), terrain / buildings / loot unchanged, SHA-256 F0B90091… | ✅ |
| Self-tests, 2-touch, lifecycle, release | pass | all 0 failures; PASS; PASS; VERIFY OK | ✅ |

- Baker stage 15 (`landing.c`, stream FEAT_LANDING): points round the towns, farms and compound; `reach_ok` reuses the walkable flood fill. Map section 14 (8 B each).
- `game/bots.c`: 20 bots land on 20 of the 40 points at random times 5–60 s after PLAY (while the player is still in the helicopter). LOOT: nearest unclaimed ground-floor item within 80 m that the bot can use (claims prevent crowding); items indoors go through the building's door waypoint and the bot opens closed doors; pickups use the player's inventory rules. ROAM after 45–90 s or 4 pickups. ROAM: to another site; trips over 60 m follow the roads (`game/nav.c`: road polylines + site centres, built at load from baked data, A*).
- Movement: the player's physics, seek + feelers (±30°, 4 m), turn rate 240°/s. Progress = getting closer to the target, so wobbling counts as stuck: side-step at 2 s, new goal at 4 s, hidden teleport to a landing point at 8 s (only with the player > 80 m away).
- Decisions round-robin 10 Hz within 200 m, 2 Hz beyond; physics every step.
- Render: bots in front of the camera within the draw distance get a pose; gear and the gun in hand show what they looted. Shots hit bots (armour counts); a dead bot falls, drops everything it carried, and disappears after 12 s. HUD "ALIVE" counts the bots.
- Dev: `debug.sr.botsnear N` (N bots in a ring round the player, holding still; '' releases), `debug.sr.botdump <new value>` (every bot's state).

## M25 — bot perception and combat: INVESTIGATE / CHASE / ATTACK / FLEE, bot vs bot (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 4 bots fighting near the player | 57 (1% ≥ 45) | **57.4, 0 missed of 126 and of 118 presents**; PERF p99 27.6 ms (= one 2-interval frame) | ✅ |
| Perception | ≤ 0.6 ms | whole bot AI incl. line-of-sight rays 0.04–0.36 ms/frame (≤ 2 rays per decision) | ✅ |
| Bots hit the player | yes | 2 bots at ~20 m: 100 -> 16 HP in ~10 s, dead at 17.9 s (about 1 hit in 12 shots) | ✅ |
| Bot vs bot | yes | player 260 m away: 4 armed bots, 2 killed by bots, the rest kept fighting / chasing | ✅ |
| Fair fights | user | | ⏳ user |
| Self-tests, 2-touch, lifecycle, release | pass | 0 failures; PASS; PASS (PSS 18.8 MB); VERIFY OK | ✅ |

- Perception at each decision: the current target first, else the nearest enemy (player or bot) within 150 m in a 110° cone (all round within 12 m or just after a hit), one line-of-sight ray from the eye to the chest (shots, walls, terrain).
- ATTACK (every step): turn at 300°/s, react 0.5–0.9 s, stop-and-shoot bursts (auto 3–6, semi 1–3, pump/bolt 1), pause 0.4–0.9 s and strafe between bursts, close in beyond 1.2x the gun's full-damage range, back off inside 6 m; spread = the gun's (aimed beyond 40 m) x 2.5 + 0.6°, damage x 0.7; magazines and reloads from the bag; switches to the other gun when one is empty.
- CHASE to the last seen spot (10 s), INVESTIGATE shots heard within 120 m (the player's and other bots') and hits (go there, look round 5 s), FLEE below 30 HP or unarmed within 25 m (run 45 m, heal out of sight with its own meds).
- Bots' shots show as tracers / impact puffs within 250 m of the camera; hits on the player show the damage direction; bot kills drop all their gear (M24).
- Dev: `debug.sr.god 1` (bots cannot hurt the player), `debug.sr.botfight N` (N armed bots in a ring round the player), `botdump` shows the new states, kills, rays, shots.

### M25b — playtest fixes: loot, bots fighting back, match end, kills (2026-12-06)

User feedback: (1) loot very scarce; (2) bots not shooting back even after being shot; (3) the match kept going after 10 min; (4) killed a bot, still 20 alive.

1. **Loot**: each of the 150 baked points now holds a small cluster - 2 items (3 at tier 2-3, 40% one more, at most 4) at fixed spots round the point (the point first; an offset inside a wall falls back to the point); guns still bring their ammo. **~190 -> ~550 items per match** (e.g. 106 weapons, 215 ammo, 33 vests, 95 meds). The baked points are unchanged (map lock intact). `GAME_MAX_LOOT` 640.
2. **Bots fight back**: most bots had no gun with ammo (they picked whatever was nearest), so a hit only sent them to investigate. Bots now loot by need (a gun first, then its ammo, armour, meds; useless items skipped), go back to looting when under-equipped, ignore gunfire while unarmed, run when shot unarmed, and break off an attack when out of ammo. A 2-minute match: 19 of 20 bots armed, 442 shots, bots killing bots.
3. **Match end** (PLAN 7.4, brought forward from M27): alive at 10:00 -> **YOU SURVIVED**; every bot down -> **WINNER**; screen shows time and kills, PLAY -> start screen. The HUD clock now counts down (red in the last minute).
4. **Alive count**: it counts you plus the bots (21 at the start, as in PUBG). A **KILLS** counter now sits under it.
- Dev: `debug.sr.matchtime S`, `debug.sr.botkill N`; `botdump` shows magazine + reserve and vest.
- Self-tests, 2-touch, lifecycle, release: pass.

## M26 — AI LOD, hints, far duels, HUNT / last-bot rule, 20-bot gate (VC5) (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Typical (full match, 20 bots) | 57 | 41 PERF windows over ~3 min: **57.3–57.9 FPS**, 1–7 missed per 288 frames | ✅ |
| Heavy 1% | ≥ 28 | worst window p99 31.9 ms (≥ 31 FPS); heavy scene (town + 8 bots fighting) 0 missed of 120 presents | ✅ |
| CPU | ≤ 10 ms | mean 1.8–2.8 ms/frame; bot AI 0.15–0.24 ms | ✅ |
| Last bot comes for you | user | test: 19 bots removed -> the last bot looted a gun, followed the roads, a hidden hop when stuck, attacked; out of ammo -> looted -> fallback gun at 30 s -> attacked again | ⏳ user |
| Self-tests, 2-touch, lifecycle, release | pass | 0 failures; PASS; PASS (PSS 18.9 MB); VERIFY OK | ✅ |

- **Hints** (PLAN 7.3): first at 90 s, then every 60 ± 10 s (30 s with ≤ 3 bots left): K = 2 + t/120 armed bots that are not fighting get the player's position ± 30–60 m and investigate (along the roads when far).
- **Far duels**: two bots that meet more than 200 m from the player stop shooting and settle it in 3–8 s by HP x armour x gun x luck; the winner loses 10–55 HP and some ammo but always lives; the loser drops its gear. Cancelled into a real fight if the player comes within 160 m. Test: 6 duels in 20 s.
- **HUNT / last-bot rule** (PLAN 7.4): with one bot left (none still to land) it gets the player's exact position every 3 s, routes along the roads, closes in to 30 m, never flees, heals below 60 HP only out of sight; when stuck it hops (hidden, ≥ 80 m away) to the landing point nearest the player; unarmed, it loots for 30 s and then picks up a fallback rifle (so the last bot can always fight). Bot attrition never ends the match: a kill leaves the killer alive and duels always have a survivor.
- **AI LOD**: bots beyond 200 m move every other step with twice the time step; decisions 10 Hz near / 2 Hz far (staggered by bot), fights always 10 Hz.
- Stuck escalation now also covers INVESTIGATE / CHASE / FLEE (road route, then the hidden hop).
- Dev: `botkill N` now means "until N bots are left"; `botdump` adds hints, duels, hunt, fallback guns.

## M27 — timer, end screens, Home / Restart, reset (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 5 restarts: PSS growth | ≤ 0.5 MB | run 1: restart 1 → 5 16,787 → 16,709 KB (−0.08 MB); run 2: 19,950 → 17,219 KB (−2.7 MB). The first match warms up once (+4.7 MB in run 1: town meshes, sight texture, GL buffers first touched), after that it does not grow | ✅ |
| Restart | ≤ 1 s | new match ready in **2.3–3.3 ms** (loot roll + bots + flight), next frame is the helicopter | ✅ |
| Full match | user | YOU SURVIVED at 10:00, ELIMINATED, WINNER, HOME all reached on the phone; clock stops at the end | ⏳ |
| 2-touch, lifecycle, release | pass | PASS; PASS (PSS 18.8 MB); VERIFY OK | ✅ |

- **Pause menu**: the II button (now also in the helicopter and in the air), the BACK key and the MENU key open it during a match; losing focus (a call, the notification shade, home) pauses too. The simulation, bots and clock stop; the look is ignored; RESUME / RESTART / HOME. BACK on an end screen goes home; BACK on the start screen still closes the game.
- **End screens**: WINNER (#1 of 21, kills, time, "last one standing"), YOU SURVIVED (kills, 10:00, bots left), ELIMINATED (rank = 1 + bots alive at death, kills, time, "killed by a bot with <gun>" or "killed by the fall"). HOME and RESTART appear 1.5 s after the end. The dev overlay is hidden under menus and end screens.
- **Reset**: a new match also closes every door, clears tracers, puffs and the muzzle flash, the descent, weapon-slot holds, latched button presses, sprint lock, vault and hit-marker state (loot, inventory, bots, health, weapon were already reset).
- Shots: `docs/shots/M27_pause.png`, `M27_survived.png`, `M27_eliminated.png`, `M27_winner.png`, `M27_home.png`.

## M28 — adaptive quality + half-rate lock, settings page (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| Steps down | ≤ 2 s | phone, 25 ms dev CPU load: first step **0.74 s** after the load; then one step every 2.1 s down the ladder (720 → 640 → 569 → 480 → 427, 200 m, 170 m, half rate: 7 steps in 14.8 s). Host test: 0.54 s | ✅ |
| Restores after 10 s | 10 s | load removed: half → full after 10.1 s, then one level every 10–19 s back to 720×405 / 250 m / full (all 7 in 96 s) | ✅ |
| ≤ 1 change / 10 s | steady | step ups are ≥ 10 s apart; a step up that fails within 10 s blocks that level for 60 s (host test: up at 29.4 s, down at 31.6 s, next try at 91.6 s); no flapping in steady play | ✅ |
| Visible switches | user | shots `M28_fps.png` (720×405) and `M28_lowest.png` (427×240, 170 m, half) | ⏳ |
| Settings saved | across restarts | "settings: closed, saved" -> force-stop -> "settings: loaded" with the same values | ✅ |
| 2-touch, lifecycle, release | pass | PASS; PASS (PSS 18.9 MB); VERIFY OK | ✅ |

- First phone run found two problems, fixed: (1) the down check waited for a whole 2 s block (first step 2.1 s) -> rolling 2 s mean checked every frame; (2) step ups never finished because one missed frame in 10 s reset the clean stretch (normal play misses 1–7 per 5 s) -> up allows ≤ 2 % misses.
- Settings page: AUTO QUALITY, FPS CAP, RESOLUTION, VIEW DISTANCE, LOOK SENSITIVITY, SHOW FPS; each button steps its value and applies it at once; BACK (or the BACK key) saves `files/settings.bin` (12 bytes, checked). Opened from the start screen (bottom left) and the pause menu.
- Quality is not measured under the pause menu or the settings page. Shots: `M28_menu.png`, `M28_settings.png`, `M28_fps.png`, `M28_lowest.png`.

### M28b — red dot sight (user: "looks horrible") (2026-12-06)

- The red dot was a flat grey ring with a bar. It is now baked like the iron sights (sights.bin v2, 13 pictures): a reflex sight on a rail for rifles, SMGs, shotguns and the LMG (square black hood, rounded window, sunshade lip, LED emitter, side buttons, clamp, rail and receiver below) and a mini red dot cut into the slide for VIPER 9 and COBRA. The lens has a faint blue-violet coating, brighter at the top; the dot is a soft red glow with a bright core, drawn by the HUD at the aim point.
- sights.bin 6.8 MB (was 5.8 MB; outside the map lock). Same texture slot, no extra draws. 57.4 FPS while aiming. Shots `docs/shots/RD_raptor.png`, `RD_viper.png`.

### M28c — 854×480 in Settings (user) (2026-12-06)

| View | Resolution | FPS | Missed / frames | p99 | CPU |
|---|---|---|---|---|---|
| heaviest town (232 456) | 720×405 | 57.4 | 2 / 288 | 24.9 ms | 2.34 ms |
| heaviest town | 854×480 | 56.4 | 5 / 283 | 27.4 ms | 2.56 ms |
| heaviest town + 8 bots fighting | 854×480 | 56.4 | 5 / 283 | 28.1 ms | 2.76 ms |

- The settings' resolution button now starts the cycle at 854×480; 720×405 stays the default. Shot `docs/shots/RES_854.png`.

## M29 — lifecycle hardening, context loss, low memory, 30-min soak (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| 0 crashes | 0 | interruption test (3 rounds) 0, soak 31 min 0, lifecycle 0 | ✅ |
| Memory drift | ≤ 1 MB | soak: PSS 17.4–17.5 MB from minute 2 to 31; last 5 samples vs minutes 11–15: **−0.05 MB** | ✅ |
| GL rebuild | ≤ 2 s | context destroyed for real (`debug.sr.ctxlost`): rebuild 74–96 ms, first frame on screen 63–157 ms after the loss, 0 GL errors; in a town with a scoped gun, on the start screen, and while in the background | ✅ |
| Calls, lock screen | user | `scripts\interrupt_test.ps1 -Rounds 3`: home, screen off/lock screen, dialer opened on top (call), MENU, BACK each pause the match at that moment; position unchanged and clock frozen (pause t = t on return, 15/15); 3 context losses mid-match | ⏳ user |
| Killed in the background | clean restart | `am kill` -> process gone -> relaunch: start screen, "settings: loaded" | ✅ |
| BACK on the start screen | finish + relaunch | android_main exit, relaunch in the same process | ✅ |

Soak (`scripts\soak_test.ps1 -Minutes 31`, dev autopilot `debug.sr.soak 1`: PLAY, jump, wander, bursts, RESTART; god mode): 3 full 10-minute matches + the start of a 4th; 57.41 FPS in the first 5 minutes (1.10 % missed) and 57.41 FPS in the last 5 (1.51 % missed); lowest 5 s window 57.2 FPS; CPU 2.2 ms/frame; battery 30.4 °C -> 31.2 °C (peak 32.6 °C). Samples in `build/soak.csv`.

- LOW_MEMORY: nothing is allocated after load and most of the PSS is clean pages mapped from the APK (map.bin, sights.bin) that the kernel can drop and re-read by itself, so there is nothing to release; the event is logged with the memory figures. If Android kills the game in the background the match is lost and the next launch starts clean on the start screen (settings kept).
- The first version of the interruption test measured the clock across its own resume step and flagged every case; the pause logs now carry the match clock and the test compares against them.
- Shots: `M29_ctx_menu.png`, `M29_ctx_before.png`, `M29_ctx_after.png`, `M29_ctx_return.png`, `M29_soak.png`.

## M30 — optional OpenSL ES audio (2026-12-06)

| Gate | Target | Measured | Pass |
|---|---|---|---|
| CPU | ≤ 0.5 ms | town fight, 6 armed bots + the player, 16 voices busy (55 sounds/s): mixer (audio thread CPU) **0.19–0.29 ms per 17.4 ms of audio**, worst buffer 0.41–0.50; game side 0.004–0.010 ms/frame; 57.4 FPS. First version 0.31–0.39 ms (worst 0.62): the voice loop now runs without a bounds test and skips interpolation at rate 1 | ✅ |
| Memory | +≤ 3 MB | same fight, `dumpsys meminfo` TOTAL: no-audio build 18.56 MB, audio build 19.79 MB = **+1.23 MB** (.so mmap +0.95 for the system audio libraries, .apk mmap +0.47 for the sounds played, native heap ≈ 0). First version +2.74–3.04 MB: validating sounds.bin touched all its pages; they are now released after the check (clean pages of the uncompressed APK, mapped back on first play) | ✅ |
| On/off builds | both | `scriptsuild.ps1 -NoAudio` (FEATURE_AUDIO 0, no OpenSL ES linked) and the normal build, dev and release, both run; the build type stamp forces a full rebuild when the switch changes | ✅ |
| Lifecycle | — | interruption test 16/16, two-finger test PASS; the AudioTrack is active in the game and paused (P) after home | ✅ |

- Sounds are made by the baker (`--sounds-out assets/sounds.bin --sounds-wav previews/sounds`), mono 16-bit 22050 Hz, 31.7 s in all; WAV copies in `previews/sounds/` to listen to on the PC. Loops (helicopter, wind) are folded so the seam is inaudible (seam step ≤ the signal's 99th-percentile step).
- Settings v2 (13 bytes) adds SOUND; v1 files still load (sound = HIGH). The settings page is now 3 × 3 (shot `M30_settings_high.png`).
- Positional: 1/distance beyond a reference distance, panned by the bearing from the view; bot shots beyond 150 m use a distant report; a bot's bullet passing within 3 m of the player's head cracks by.

## M31 — full-match profiling + tuning (2026-12-06)

`scripts\match_profile.ps1`: the dev autopilot plays 3 whole matches (god mode); the `prof:` PERF line gives thread CPU per subsystem every 5 s (mean / worst frame), perception rays, draws and the triangle split (terrain / soldiers / loot / fx / HUD) of each window's heaviest frame; GPU fence timing every other minute (frame-rate figures use the other minutes).

| Budget (PLAN.md 3) | Target | Run 1 (after the loot rework) | Run 2 (+ LOD by height) | Pass |
|---|---|---|---|---|
| Frame rate per match | 57.4 | 57.41 / 57.41 / 57.41 | 57.41 / 57.40 / 57.41 | ✅ |
| 1% low (worst 5 s p99) | ≥ 28 FPS | ≥ 28.9 | ≥ 31.4 | ✅ |
| Input | 0.2 | 0.077 mean, 0.135 worst 5 s | 0.073 / 0.143 | ✅ |
| Sim without bots | 0.6 | 0.059 / 0.109 | 0.055 / 0.113 | ✅ |
| Bot FSM + steering | 1.5 | 0.093 / 0.308 | 0.084 / 0.348 | ✅ |
| Perception rays | 0.6 | 0.008 / 0.045 | 0.008 / 0.052 | ✅ |
| Loot / inventory logic | 0.1 | 0.040 / 0.089 | 0.038 / 0.074 | ✅ |
| Camera + culling + GL submit | 3.5 | 1.111 / 1.678 | 0.966 / 1.570 | ✅ |
| Dynamic batches (loot drawing) | 0.4 | 0.059 / 0.250 | 0.064 / 0.233 | ✅ |
| HUD | 0.5 | 0.128 / 0.140 | 0.129 / 0.140 | ✅ |
| Swap / driver | 1.0 | 0.421 / 0.491 | 0.425 / 0.499 | ✅ |
| Debug overlay | 0.3 | 0.237 / 0.282 | 0.238 / 0.281 | ✅ |
| Total thread CPU | 8.7 | 2.467 / 3.200 | 2.312 / 2.903 | ✅ |
| GPU (fence) | ≤ 8 ms | 4.70 mean, 6.26 worst 5 s | 4.57 / 7.23 | ✅ |
| Draws (heavy cap) | ≤ 90 | 57 | 60 | ✅ |
| Triangles (heavy cap) | ≤ 18,000 | 17,526 | **19,060** at a landing next to a town → fixed below | ✅ after fix |
| PSS | ≤ 100 MB | 22.2 | 21.8 | ✅ |
| Sound mixer | ≤ 0.5 ms | 0.074 / 0.172 | 0.074 / 0.189 | ✅ |

Tuning:
- **Loot** (first 3-minute run: 0.20–0.27 ms/frame, up to 3.7k triangles, a 7–23 ms hitch at every rebuild): 125 m cells pulled in items up to ~180 m away and every drop rebuilt the whole buffer. Now one VBO per 40 m cell: full models within 8 m of the cell, one plain box per item beyond; only the cells that gain items are rebuilt, nearest first, within 0.7 ms per frame; pickups still just collapse the item. Loot 3.7k → typically 0.1–0.6k triangles, loot logic 0.04 ms, worst frame 0.67 ms.
- **Terrain LOD** used the horizontal distance only: chunk LOD now uses the height above the chunk too (0 on the ground), and the full-detail radius is 60 m (not 80) under the parachute and while the landing camera eases in; loot is plain boxes during the descent. Drops from 140 m into the five busiest spots: peak 13.8k (was 19.1k).
- Windows that straddle a new match are left out of the analysis (the bots' counters restart); the game now resets its deltas too.

## After M31 — user requests (2026-12-06)

| Change | Checked on the phone | Cost |
|---|---|---|
| **Live map + minimap** (ui.bin v4: island picture baked into the UI texture, RGBA 512x512; roads/buildings/compound as vector shapes; marker on map, minimap edge and compass) | open/close, marker set/clear, route clipped, BACK closes | minimap first drew through a scissor with 2 extra flushes: HUD 1.08 ms/frame over a 3-match run; now clipped in code: **HUD 0.16 ms** |
| **Med picker** (column of carried meds, greyed when not usable, centre ring + seconds + CANCEL; sub-agent) | all choices, CANCEL keeps the item, greyed tap does nothing, fire cancels, walk with the column open; 15 new self-tests PASS | — |
| **Healing animations** (bandage wrap, first aid with knees bent, health shot into the thigh; gun put away; bots too) | front and side views | — |
| **Freefall / parachute animations** from the user's video (box pose, dive/brake/side, canopy deploy with overshoot, swing and bank; landing unchanged; sub-agent) | descent at 57.4 FPS, touchdown and zoom-in as before | actors.bin v4 |
| **Vault rework** (sub-agent; host sweep `scriptsault_test.ps1`: 0/642 clean before, 640/642 after; climb animation; camera through the window; vault from a crouch) | flat-block window in and out, crouched vault, self-test PASS | — |
| **UNCAPPED FPS option** | 250-300 frames/s rendered, 57 shown by the panel | more heat |
| **Button icons** (ui.bin v5: 14 baked icons; menus, PICK UP, CANCEL keep words) | all in-match buttons | none |
| **Parachute look** (9-cell ram-air wing, orange tips, line cascades; sub-agent) | under the canopy | 248 -> 584 tris, 1 draw |

3-match profile with all of the above (match 1 at 57; matches 2-3 the player switched to UNCAPPED on the phone): 0 crashes; every CPU line within budget except the HUD (minimap scissor, fixed: 0.16 ms in a 3-minute re-run); draws <= 62, triangles <= 16,652, GPU 5.0 ms mean (worst 5 s 6.5), PSS <= 21 MB, sound mixer 0.08 ms.
| **Tree look** (map re-locked on seed 48 with user approval; sub-agent): drooping irregular tiers, per-tree tint, lit tips / dark inner needles, tapered trunk, far model with 2 tiers matching the near one | forest from 4 spots | same triangles (18 / 24 / 6 per tree), heaviest view 11,202 tris (unchanged); only tree vertices and some chunk xz bounds differ in map.bin |

## Hand-made map, milestone 1 (2026-12-12)
| Check | Target | Result |
|---|---|---|
| Whole-map heaviest view (baker audit, 30,752 views) | <= 15k tris / 60 draws | 13,262 / 28 at Crossroads (296, 520) |
| Helicopter-height view | - | 11,850 tris / 28 draws |
| Map checks (water share, road grade, pads, reachability incl. the footbridge, loot, flight, landing) | PASS | PASS (road grade max 12.9 %) |
| map.bin | <= 25 MB | 8.68 MB (3,976 trees, 810 rocks, 93 buildings) |
| Map load on the phone | <= 3 s | 95 ms |
| Map self-test (9 damage cases) | pass | pass |
| Busiest town on the phone | <= 18k heavy | Crossroads 14.0k tris / 35 draws (854x480, uncapped by the user's setting) |
| Bridges (fix after the user's test) | rails solid, footbridge crossable | rails are MOVE colliders (road bridges stop the player at the rail on the phone: z 595.0 / 600.7 on a 597.9 deck); footbridge 2.8 m wide, ends run onto dry ground, trees kept clear; a floor in reach wins over the deep-water check and stepping off a deck is measured from the feet: host walk shore -> island interior -> back and across a road bridge without a stop; phone walk across and back; player self-test + vault sweep (99.2 %) pass; colliders 8,176 (limit raised 8,192 -> 16,384) |
| Lakeside resort | passes the map checks | lodge + 3 cabins + pool + loungers + umbrellas + jetty; audit 13.2k tris; colliders 8,284; 57 FPS on the phone at the resort (10.8-12.7k tris) |
| Grand Lakeside resort | <= 15k typical / <= 18k heavy | whole-map audit 13.2k; at the resort 12.6-16.0k tris / 33-35 draws on the phone, 55-57 FPS at the user's 854x480; colliders 8,615; vault sweep 98.6 % (refusals are the windows facing the 2 m hotel-wing gaps) |
| Three-storey hotel + joined wings | <= 18k heavy on the phone | phone split at the resort: before the loot fix 19.5k (terrain 12.5k, soldier 1.4k, loot 4.4k, fx 0.4k, HUD 0.8k); after: 14.8-16.2k (loot 1.1-1.5k); host walk: courtyard -> arch -> 3 flights -> roof (22.5 m, parapet stops at the edge), hotel -> both wings; self-test pass; vault sweep 99.4 %; audit 14.2k |
| Landmarks (HM2) | <= 15k audit, area cap 3,600 / 700 (not raised), <= 18k heavy on the phone | whole-map audit 14.26k / 28 draws; heaviest area 3,500 / 656 (the resort; command centre 3,368 / 656 after trimming back windows and a chimney); phone (854x480, uncapped): command centre front 16.85k (world 12.7k, soldier 1.4k, loot 1.7k, HUD 0.8k) 167 FPS, base yard 15.6k 204 FPS, hangars 16.6k 174 FPS, factory 7.9k 207 FPS, 0 missed frames; colliders 9,608; map.bin 8.9 MB; host walks: lighthouse, command tower, factory hall and office all climbed to the roof, hall/tower and hall/office passages crossed, hangar and warehouse entered; vault sweep 98.5% (misses are windows beside stairs); map self-test, player self-test, release VERIFY and lifecycle test pass |
| Military Base HQ (replaces the first command centre) | area cap 3,600 / 700, <= 18k heavy | HQ area 3,116 / 562; whole-map audit 14.5k; phone (854x480, uncapped): HQ front 15.3k 160 FPS, yard 16.0k 200 FPS, west side 16.5k 176 FPS, 0 missed frames; host walks: all five tower storeys to the roof, both wings entered from the tower on both floors; vault sweep and release VERIFY pass |
| Command centre roof + new stairs (back to the 3-storey layout) | area cap 3,600 / 700, <= 18k heavy | heaviest area 3,554 / 610 (resort: its stairs grew), command centre areas 2,422 / 360 and 2,624 / 592; audit 14.4k; phone (854x480, uncapped): command centre front 17.2k 175 FPS, side 12.9k 212 FPS, resort 16.3k 159 FPS, 0 missed frames; host walks: front stairs onto the podium, hall stairs to the roof hatch, catwalk, long stair to the raised helipad (y 30.6), steps down to the tower roof, tower stairs to the roof; a two-storey house and the hotel climbed with the new 0.2 m rises; vault sweep 97.9% (two side windows moved clear of the longer stairs), release VERIFY pass |
| Stairs along the walls, wider, railing posts | area cap 3,600 / 700, <= 18k heavy | heaviest area 3,576 / 608 (resort), audit 14.4k; phone: command centre front 17.3k 174 FPS, resort 16.2k 159 FPS, 0 missed frames; host climbs: hotel ground to roof on its new side-wall stairs, lighthouse to the roof, two-storey house, command tower to the roof; vault sweep 97.5%; release VERIFY pass |
| Older buildings restyled (HM2.5) | area cap 3,600 / 700, audit <= 15k, <= 18k heavy | worst area 3,576 / 608 (resort unchanged), audit 14.5k at the Military Base; phone (854x480, uncapped): Crossroads 16.8k 202 FPS, Westvale 12.7k 169 FPS, Southport 9.5k 278 FPS, Eastvale 13.4k 210 FPS, 0 missed frames; vault sweep 97.5%; release VERIFY pass |
| HM3 profile (partial: 2.7 of 3 matches, stopped by low PC memory) | PLAN.md section 3 | no crashes; CPU total 2.41 ms mean, 3.05 worst 5 s (budget 8.7); bots 0.33 worst 5 s; PSS 16 MB; draws 58 max; triangles 21.4k in the last seconds of parachute descents over towns (helicopter's 48 chunks + far plane kept to the ground) -> fixed: far plane, chunk cap (18 low .. 40 high) and LOD0 radius (40 m) close in with the fog; phone drops over the resort, Crossroads and Industrial now <= 15.6k. GPU in the profile was fence-timed at swap 0 (the user's Uncapped setting; invalid on this driver). Spot checks at swap 1: 720x405 6.0-7.2 ms at the command centre, Crossroads and resort (5.5 ms empty), 57.4 FPS; 854x480 (the user's setting) 13.6-15.8 ms, 56.4 FPS with ~5 missed per 5 s even in an empty spot (fill-bound, as at M28c) |
| After milestone 3: animations, electrolyte, melee, crates, new MED / BAG | budgets unchanged | phone: town 16.3k tris 161 FPS (uncapped), crate scene 14.2-16.7k; melee: 3 punches + 4 slashes landed on a held bot, knife kill made a crate; crate panel TAKE ALL took the gun, vest and the ammo that fitted; electrolyte 70 -> 84 HP within ~8 s; self-tests (map, player, inventory, weapons, damage), two-finger test (sprint check updated: FIRE with empty hands now punches and ends the lock), lifecycle test, release VERIFY pass |
| User requests: loaded guns, unload on drop, DETACH, vest room, hunters, bag / backpack / excavator looks, reload | budgets unchanged | phone: 15.6-16.6k tris, 160-180 FPS (uncapped); first hunter sent at 75 s; inventory shows the fitted sight with DETACH; self-tests (map, player, inventory - drop test now expects rounds and sight in the bag - weapons, damage), two-finger test (now with damage off: the hunters killed the test player), release VERIFY pass |
| M31 re-run (hand-made island, landmarks, hand-made sights) | PLAN.md section 3 | 3 matches, 854x480 (user setting), vsync forced on: 56.43-56.45 FPS, missed 1.3-1.7 %, 1% low >= 28.7 FPS, 0 crashes; CPU total 2.83 ms mean, 3.45 worst 5 s (8.7); bots 0.41 worst 5 s; draws 53 max; PSS 22.2 MB; triangles 19,336 max (terrain 13.1k + 2 near soldiers 3.6k) -> triangle governor: 17,802 max over a match; GPU fence 17.2 mean / 25.9 worst 5 s at 854x480 (fill-bound, known since M28c; 720x405 is 6-7 ms); HUD 0.55 ms only in the first seconds of a match (minimap and logo set up once), 0.25 in play. match_profile.ps1 now forces vsync (-Swap 1) and the dev override survives settings re-application |
| M32 acceptance (release build) | APK <= 30 MB, map.bin <= 25 MB, cold start <= 8 s (target 5), map load <= 3 s, PSS <= 100 MB, no permissions | APK 28.4 MB (sights.bin 14.7 stored uncompressed, compresses to 1.4 MB; map.bin 9.1; sounds 2.9; ui 1.05; lib 0.18); badging: no permissions, minSdk 21, target 23, armeabi-v7a, GLES 2.0, hasCode false, not debuggable; cold start 431-471 ms (4 runs), first frame 392-403 ms, map load 103.5 ms (validate+crc 80); PSS 21.0 MB on the ground in a match; two-finger test PASS, interruption test 22/22; VC6 sheet docs/shots/VC6_sheet.png |
| Sight compression (sights.bin v5) | APK <= 30 MB; no in-game cost | sights.bin 14.68 -> 2.77 MB (runs of non-zero pixels; 14/14 pictures byte-identical after decoding); release APK 28.4 -> 16.48 MB; cold start 341-398 ms (was 431-471); all 13 sights shown correctly through the scope on the A3; a picture is rebuilt only on a weapon change (memset + copy of about 0.2 MB into a fixed 1 MB buffer, then the same upload as before) |

## G1 — building finishes (2026-12-22)

Lava A3, 720x405, vsync on, dev build. Peak counters from 5 s profile windows, SurfaceFlinger samples of 126 intervals each (all single vsync), latest fence mean / maximum in ms. These are spot checks.

| View | Peak triangles / draws | Display FPS | GPU ms |
|---|---:|---:|---:|
| Open country (400 650 180) | 13,140 / 33 | 57.44 | 5.84 / 20.42 |
| Crossroads (303 499 70), arrival and 8 armed bots | 17,520 / 46 | 57.47 | 7.02 / 11.75 |
| Same, 20 armed bots | 17,832 / 48 | 57.42 | 6.83 / 14.40 |

Individual GPU peaks exceeded 8 ms. The first 8-bot run reached 18,164 triangles with all bots at minimum detail. Ground views now reserve the player and nearby bots before drawing scenery, switching the farthest detailed chunks to their baked low LOD when needed. The previous loot limit for heavy views still applies when this happens.

Combat PSS 9,821 KiB. Terrain VB+IB 8,376,948 bytes; detail texture 174,762 bytes (+131,058 over ETC1, which leaked panel lines into grass). Same texture count and one world sample. All 534,014 positions and all other map sections byte-identical to the previous version. Audit 14,500 / 28 across 30,752 views (legacy player estimate); area max 3,576 / 608. Player self-test passed, vault sweep 97.5%. Release VERIFY passed; APK 16,475,306 bytes, map 9,129,536 bytes, release cold start 730 ms, map load 100.9 ms, 0 GL init errors.

Native screenshots: [house before](shots/G1_house_before.png), [after](shots/G1_house.png), [cottage before](shots/G1_cottage_before.png), [after](shots/G1_cottage.png), [inside](shots/G1_inside.png), [street before](shots/G1_before.png), [after](shots/G1_after.png).

## G1b — doorways and window edges (2026-12-22)

Crossroads 20-bot spot check, A3 at 720x405: 17,466 triangles / 53 draws peak, 57.03 FPS (125/1/0/0), fence GPU 6.55 ms average / 10.38 peak. PSS 9,668 KiB; world VB+IB 8,344,188 bytes; RGB565 detail 174,762 bytes. Map audit 14,500 / 28, area 3,576 / 608. Vault sweep 97.5%. Release verified and installed: cold start 503 ms, map load 104.1 ms, no GL init errors. [House](shots/G1b_house.png), [threshold](shots/G1b_cottage.png), [inside](shots/G1b_inside.png), [window](shots/G1b_window.png).

## G2 — countryside and roads (2026-12-23)

Lava A3, vsync on, 18,000/60 typical and 20,000/90 heavy trial. SurfaceFlinger samples (126 gaps), dev profile window maxima. Crossroads: 20 armed bots at 303 499 70 and 19 at 280 520 180. GPU values are fence mean / peak in ms. The native combat tests were repeated without fences because the measurement slowed presentation.

| Scene | Resolution | Peak tris / draws | Display FPS | GPU ms |
|---|---|---:|---:|---:|
| Country 400 650 180 | 720x405 | 13,528 / 32 | 57.43 | 5.90 / 8.79 |
| Crossroads 20 | 720x405 | 19,268 / 48 | 57.42 | 7.26 / 12.18 |
| Crossroads 19 | 720x405 | 19,458 / 53 | 57.32 | 7.15 / 15.01 |
| Country | 854x480 | 13,568 / 34 | 56.52 | 13.47 / 29.60 |
| Crossroads 20 | 854x480 | 18,528 / 46 | 49.55 | 15.51 / 23.74 |
| Crossroads 19 | 854x480 | 19,540 / 51 | 50.99 | 14.34 / 21.85 |
| Crossroads 20, fences off | 854x480 | 18,654 / 48 | 56.52 | — |
| Crossroads 19, fences off | 854x480 | 19,474 / 52 | 56.09 | — |

GPU peaks exceeded 8 ms at both resolutions; native averages also exceeded it. Native 5.1 min autopilot: first and last 20 windows 56.43 FPS each, battery 24.8 to 26.1 C, 0 crash/ANR lines, PSS 10.4–11.8 MiB, peaks 16,762 triangles and 53 draws. World VB+IB 9,367,392 B (+1,023,204 B); detail texture 174,762 B unchanged. This short run covers part of one match.

Map audit: 30,752 views, max 16,546 / 28 with corrected player estimate (156 to 1,780). Area max 3,576 / 608. Only chunk metadata, world vertices, indices and report changed in map.bin. Player self-test passed, vault sweep 97.5%. Final bake includes the complete audit verdict. Release VERIFY passed; APK 17,466,538 B, map 10,119,984 B, cold start 381 ms, map load 124.7 ms, 0 GL init errors.

[Forest before](shots/G2_forest_before.png) / [after](shots/G2_forest.png), [rock before](shots/G2_stone_before.png) / [after](shots/G2_stone.png), [lane before](shots/G2_lane_before.png) / [after](shots/G2_lane.png), [junction before](shots/G2_road_before.png) / [after](shots/G2_road.png).

## G3 — industrial props, vehicles and bridges (2026-12-23)

Lava A3, vsync on. SurfaceFlinger FPS over 126 gaps, triangle and draw maxima from the last five-second profile window at each stop. All default-resolution samples had 126 single-refresh gaps. The native sample had 123 singles and three doubles. Short checks only; GPU peaks exceeded the 8 ms target.

| View | Resolution | Tris / draws | FPS | Fence mean / peak ms |
|---|---|---:|---:|---:|
| Quarry 806 604 45 | 720×405 | 11,810 / 38 | 57.45 | 6.01 / 10.77 |
| Cargo 795 854 55 | 720×405 | 12,054 / 36 | 57.42 | 5.94 / 15.23 |
| Footbridge 522 484 0 | 720×405 | 14,004 / 35 | 57.45 | 7.66 / 11.11 |
| Crossroads 280 520 180, 20 bots requested | 720×405 | 19,356 / 50 | 57.47 | 7.29 / 17.12 |
| Crossroads 303 499 70, 19 bots requested | 854×480 | 19,242 / 47 | 56.09 | off |

PSS 10,316 KiB; terrain VB + IB 9,420,072 B (+52,680 B), RGB565 detail texture 174,762 B unchanged. The first deck split exceeded the near area limit by 24 tris. Splitting only the walking surface reduced the maximum to 3,598 near / 608 far. Audit 30,752 views, 16,546 tris / 28 draws. Only map sections 2, 3, 4 and 15 changed against G2. Vault sweep 97.5%. Lock script now checks for both output checksums before writing. Verified release installed: APK 17,519,786 B, map 10,172,672 B, cold start 1,224 ms, map load 120.7 ms, zero GL init errors.

[G2 left, G3 right](shots/G3_compare.jpg) · [Crane](shots/G3_dock.png) · [Truck](shots/G3_truck.png) · [Silos](shots/G3_farm.png) · [Crates](shots/G3_yard.png)

## G4 — soldier and gear (2026-12-23)

[G3 above, G4 below](shots/G4_compare.png) · [Default view](shots/G4_back.png) · [Full gear](shots/G4_pack.png) · [Mixed gear](shots/G4_light.png)

Lava A3, full gear, vsync on. SurfaceFlinger over 126 intervals, profile maxima from settled five-second windows. Bot counts are requested at the start of the fight. Native measurements with and without timing are separate fights.

| View | Resolution | Tris / draws | FPS | Fence mean / peak ms |
|---|---|---:|---:|---:|
| Country 400 650 180 | 720×405 | 13,728 / 36 | 57.40 | 6.29 / 12.73 |
| Crossroads 280 520 180, 20 bots | 720×405 | 19,374 / 51 | 57.42 | 7.57 / 12.36 |
| Crossroads 303 499 70, 19 bots | 854×480 | 19,290 / 49 | 46.98 | 16.31 / 25.60 |
| Crossroads 303 499 70, 19 bots | 854×480 | 19,022 / 48 | 56.61 | off |
| Crossroads 280 520 180, 20 bots | 854×480 | 19,464 / 53 | 56.52 | off |

Default samples 126 single refreshes, native without timing 124 singles / two doubles. The 8 ms GPU target remains exceeded on peaks and on the native average. Spot checks only. PSS 9,926 KiB, world VB + IB 9,420,072 B and RGB565 atlas 174,762 B unchanged. Soldier 1,780 / 382 / 132 tris, one draw, 28 more near vertices (+336 B). Cloth uses a 128×80 region in the existing atlas. Only vertex UV bytes changed in map payloads. Skeleton, helicopter and chute identical to G3. Actor rebake and map verification passed, player self-test passed, vault sweep 97.5%. Release installed: APK 17,519,786 B, cold start 341 ms, map load 114.9 ms, zero GL init errors.

## 2026-12-23 — Roads (0.0.39-roads)

7,502 m across 21 connected paths, 28 shared junctions and seven rounded destination ends. Maximum grade 13.4%. Both meshes have the same 3,781 road triangles; no inverted triangles, broken boundaries or sampled terrain intrusions (91 samples per triangle per LOD). Audit: 30,752 views, peak 16,824 triangles / 28 draws, areas 3,598 / 672. Both gates retained, zero unreachable sites or doors. All 101 house and 107 door X/Z positions preserved. Four floor heights and 21 of 238 loot positions changed with the terrain and vegetation. Vault sweep 97.5%.

Map 10,292,832 B; world VB + IB 9,540,642 B, atlas 174,762 B. Dev PSS 9,481 KiB. [Map comparison](shots/Roads_compare.png), [Crossroads](shots/Roads_cross.png), [Southport](shots/Roads_port.png), [Westvale](shots/Roads_town.png).

Lava A3 Crossroads (280,520 facing south, botsnear 20), 720×405: 18,847 triangles / 48 draws. Both SurfaceFlinger samples 57.42 FPS, 126 single refreshes each. GPU 7.07–7.08 ms mean, 10.13 ms peak exceeds 8 ms. Spot checks only. Verified lock and installed release: 17,642,666 B APK, cold start 522 ms, map load 127 ms, zero GL init errors.

## 2026-12-23 — Military Base (0.0.40-base)

West road ends at (92,772), flush with the six-metre entrance. The full map and minimap use the wall colliders (34 pieces merged into six runs), replacing the 160 m square with the 140 × 116 m perimeter. Ring centreline distance from the southwest and southeast corners rose from 2.79 / 2.70 m to 7.17 / 9.37 m. Road half-width 3 m.

Map 10,291,616 B. All 21 paths connected, 3,760 road triangles at each LOD, zero inverted triangles or sampled terrain intrusions. Audit 16,885 triangles / 28 draws, areas 3,598 / 672. Both gates, zero unreachable sites or doors. House, door and landing X/Z unchanged. One outdoor loot point moved 3.4 m near the Southport approach, one fewer rock. Vault sweep 97.5%.

[Phone comparison](shots/Base_compare.png). A3 at (152,744) facing north, botsnear 20, 720×405 swap 1: SurfaceFlinger 57.45 FPS (126 singles), 18,912 triangles / 50 draws. GPU 7.27 ms mean, 10.07 ms peak over the 8 ms target. PSS 9,888 KiB, world VB + IB 9,539,502 B plus 174,762 B atlas. Verified and installed release, 17,638,570 B, cold start 558 ms, map load 132.7 ms, zero GL init errors.

## 2026-12-23 — East gate (0.0.41-eastgate)

[Map comparison](shots/EastRoad_compare.png), [junction](shots/EastRoad_join.png), [gate](shots/EastRoad_gate.png). Added 70 m of asphalt. All 22 paths connected at 29 junctions, grade 13.2% max, both LODs 3,794 pavement triangles with no sampled terrain intrusions. Areas 3,598 / 672, audit 16,797 / 28. Three fewer trees. Houses, loot and landing records byte-identical to the previous release. Vault sweep 97.5%.

Initial base stress sample exceeded 20k (20,210). Increased the reserve within the same cap for late draws and the full map; use heavy-view loot detail under the map. A3 (152,744) facing north, botsnear 20, 720×405 swap 1, gameplay / map / closed: 18,920 / 18,982 / 18,920 triangles, 50 draws; SurfaceFlinger 57.42 / 56.88 / 57.43 FPS. GPU means 7.30 / 8.83 / 7.27 ms, worst peak 16.27 ms. Map mean and peaks exceed 8 ms. Spot checks only.

PSS 9,834 KiB; VB + IB 9,537,630 B plus atlas 174,762 B. Verified lock, map 10,289,840 B. Installed release APK 17,638,570 B; start 545 ms, map 116.8 ms, zero GL init errors.

## 2026-12-23 — Trucks (0.0.42-trucks)

[Before and after](shots/Truck_compare.png), [Quarry](shots/Truck_yellow.png), [Industrial at distance](shots/Truck_far.png). Each truck adds 282 near / 74 far triangles. Audit 17,167 / 28, area maxima unchanged at 3,598 / 672. Only mesh, collision and stats sections changed. All 84 net additional colliders are local to the trucks. Checked the baked shot boxes at all four orientations: clear across the middle at 0.12, 0.30 and 0.50 m; solid tyres, axles, rails and deck. Wheel collision uses two overlapping boxes per tyre. Vault sweep 97.5%.

Lava A3, 720×405, swap 1, 126 singles per sample. Military Base (152,744 north, botsnear 20): 57.43 FPS, 19,206 triangles / 50 draws, GPU 7.38 / 11.35 ms mean / max. Industrial (760,818 north, player only in view): 57.41 FPS, 14,638 / 37, GPU 6.85 / 10.56 ms. Peaks still above 8 ms. PSS 9,591 KiB; world VB + IB 9,580,350 B plus atlas 174,762 B. Lock verified, map 10,334,080 B. Installed release 17,683,626 B; start 486 ms, map 122.7 ms, zero GL init errors.

## 2026-12-23 — Quarry excavators (0.0.43-quarry)

[Track comparison](shots/Quarry_compare.png). Each track wraps 40 steel shoes around two dished end wheels and six lower rollers. Raised cleats on exposed faces, baked ground contact, hydraulic rods, hinge pins, cab glazing and open buckets with five teeth. The initial bucket had 18 duplicate triangles per LOD. Replaced the overlapping faces with a separate liner and connected rim. Both baked shells have 24 vertices by position, 44 triangles, no duplicate triangles and two opposing uses of every edge. Identical shells at both LODs.

Map 10,434,160 B. Only the mesh, chunk and stats sections changed. The existing track patch in props.bin carries the new shoe pattern. Collision, navigation inputs, loot and landing data unchanged. Audit 17,167 triangles / 28 draws over 30,752 views; air peak 16,364. Area maxima 3,598 / 672. Vault sweep 97.5%.

[Bucket fix](shots/Quarry_bucket.png). Lava A3 at 720×405: 57.44 FPS facing the cab (126 single refreshes). Three Quarry views including nearby bots peaked at 17,867 triangles / 46 draws. GPU window means 6.49–7.60 ms, maximum 17.82 ms above the 8 ms target. Verified lock and installed release 17,781,930 B; startup 540 ms, map 123.4 ms, zero GL init errors. Startup PSS 9,662 KiB; world VB + IB 9,680,430 B plus atlas 174,762 B.

## 2026-12-23 - Jump animation (0.0.44-jump)

[Filmstrip](shots/Jump_strip.png) (top: standing, bottom: running; PC render of the game's own animation code). Replaces one fixed air pose and a landing crouch that snapped on in one frame. Jump height, speed and air time unchanged. Lowest sole on the flat test spot -0.4 cm standing, -1.2 cm running (from the run cycle). Player selftest 0 failures, vault sweep 97.5%.

Lava A3, 720x405, swap 1, 6 dummies (one hopping): 57.42 FPS, 126 single refreshes, 17,015 triangles / 44 draws maximum, actors 0.40 / 0.70 ms mean / max. Release 17,781,930 B, start 398 ms, zero GL init errors. The running jump was not captured on the phone.

## 2026-12-23 - Crouch while sprint locked (0.0.45-crouch)

The lock cleared the crouch on every frame; now only engaging it stands the player up. Lava A3 two-touch test: 8 / 8, crouched about 2.7 m/s with the lock on, about 7.4 m/s after standing up (rough: timed over adb; the game speeds are 2.5 and 6.6). No rendering change, frame rate not measured again.

## 2026-12-23 - Descent physics and animation (0.0.46-descent)

[Before and after on the phone](shots/Descent_compare.png). Motion and speeds follow the user's second reference video; nothing from it is in the game or the repo. Its speed readout is the vertical speed (checked against the altitude); the ground speed comes from tracking the minimap against its 100 m grid. Freefall is scaled by 0.40 and the canopy by 0.45: our drop is about a tenth as high and the island an eighth as wide.

| | Video down / forward, m/s | Before | Now |
|---|---|---|---|
| Freefall, no stick | not shown steady | 14 / 7 | 14 / 3 |
| Stick forward, looking level | 35 / 41 | 24 / 18 | 14 / 16.5 |
| Stick forward, looking down 55 deg or more | 65 / 0 to 2 | 24 / 18 | 26 / 1.5 |
| Canopy, no stick | 6.4 to 7.2 / 13 | 4.5 / 5 | 3.2 / 5.9 |
| Canopy, stick forward | 13 to 14.5 / 16 | 6 / 9 | 6.1 / 7.2 |
| ... and looking down | 17.2 / 11 to 13 | 6 / 9 | 7.7 / 5.4 |

Falling speed builds up and bleeds off gradually (9.3 m/s2, then eases in). Automatic opening at 40 m, was 55. PC simulation from 135 m: level glide then no stick 17.4 s and 177 m, stick forward throughout 13.0 s and 157 m, full dive 8.0 s and 24 m with 3.3 s under the canopy. No reference for stick back: brake speed unchanged, poses are our own.

Largest whole-body change per 1/57.42 s step while opening 5.75 deg from a full dive (10.3 with the old canopy code at the new speeds). Canopy hands over to the landing collapse exactly. Hands 3.5 cm from the toggles when hanging (16 before), up to 5.8 cm off partway through a pull. Under the canopy the camera flattens steep views (-60 shows as -44 deg), otherwise the wing hid the soldier for about 1 s. Player selftest 0 failures, vault sweep 97.5%, jumps unchanged.

Lava A3, scripted touches: level glide 13.9 / 15.7 m/s, dive 24.4 / 2.1 (still speeding up). 720x405, swap 1, four drops over Military Base, Industrial, the island centre and open ground: SurfaceFlinger 57.26 to 57.45 FPS, 16,563 triangles / 55 draws maximum, game CPU 2.4 to 3.0 ms mean. GPU time not measured.

## 2026-12-23 - Diagonal running (0.0.47-diagonal)

[Before and now](shots/Diagonal_compare.png) (PC render of the game's own animation code). Follows the ground part of the user's second reference video: a diagonal run there is the ordinary run with chest and head turned into the travel direction and leaning that way. Its legs are never in view and it has no pure sideways run; legs and 90 degrees are our own extension.

| Yaw at a 45 / 90 degree run | Pelvis | Chest | Head |
|---|---|---|---|
| Before | 14 / 21 | 9 / 14 | 0 / 0 |
| Now | 43 / 85 | 43 / 86 | 41 / 83 |
| Video at 48 (by eye, +-12) | not visible | 45 | 47 |

Aiming, shooting, hitting (and 0.45 s after) and running backwards keep the chest on the view as before. Empty hands: the elbow opens as the arm swings back. The change to a backwards run slows the stride and turns it round instead of reversing it in one frame. Foot sliding at 90 degrees 2.6 / 2.4 to 1.6 / 1.8 m/s (left / right foot, running right); unchanged at 45. Crouched soles still reach 12 cm into the ground, as before this change. Player selftest 0 failures, vault sweep 97.5%.

Lava A3, scripted touches, swap 1, open ground: 720x405 57.39 FPS from SurfaceFlinger, 15,320 triangles / 34 draws maximum, soldiers 0.11 ms CPU mean; at the 854x480 setting 56.5 FPS (56.4 in M28c). Measured before the 0.45 s hold was added. GPU time not measured.

## 2026-12-27 - Crownmere Hall (0.0.48-crownmere)

Replaces the hotel at Lakeside; its two projecting annexes are removed. The grounds, pool, fountain and surrounding buildings retain their meshes. Only terrain meshes (7,6) and (8,6) change at either detail level, and the heightmap, static placements, props atlas, UI map picture, flight paths and landing points match the previous bake byte for byte. Loot is rebaked, with points on all three mansion floors.

The mansion has four entrances (the main portico, two side doors on the courtyard facade and one from the lake), a central atrium, two switchback stair routes, four towers and a raised lake balcony. There are 51 open window panes. Ten other bays have open lattice to keep vault endpoints clear of the portico, stairs and balcony. The two step flights on each side run alongside each other for head clearance.

The player harness walked each entrance, all four towers, and both stair routes up and down with zero blocked frames. Scripted touches on the Lava reached all three floors (12.50, 16.69 and 20.88 m). [Phone screenshots](shots/Crownmere_Hall.png). Player self-test: 0 failures. Full vault sweep: 97.7%, no camera failures at Crownmere. The one remaining camera failure was at Military Base's command hall.

Locked map 10,443,984 B. Bake audit 17,167 triangles / 28 draws, area maxima 3,523 near / 681 far. Lava A3 at 720x405: courtyard 57.42 FPS, up to 17,310 triangles / 38 draws; 18-bot fight setup 57.47 FPS, up to 17,960 triangles / 43 draws across two windows. Present samples: courtyard 125 singles / 1 double, fight 126 singles. Combat GPU time 7.48 ms mean / 14.62 ms peak; peaks exceeded the 8 ms target. Courtyard PSS 10,088 KiB; world VB + IB 9,690,042 B uploaded, plus 174,762 B for the atlas. Map load 120.5 ms, zero GL init errors. Installed release 17,798,314 B, cold start 485 ms, lock verified.

## 2026-12-27 - Crownmere stairs (0.0.49-stairs)

[Lava entrance and middle landing](shots/Crownmere_Stairs.png). A central flight leads to two returns along the wings. Moved pickups into the side rooms. Both round trips, both ground-floor bypasses to the lake and four tower approaches had zero blocked frames in the host harness. Player self-test passed; vault sweep 97.7%. Scripted Lava climb reached 16.69 and 20.88 m. Only near meshes 103 and 104 changed; far meshes unchanged. Bake audit 17,167 triangles / 28 draws, area maxima 3,593 / 681, zero bad loot points.

Lava A3 at 720x405: SurfaceFlinger 57.45 FPS courtyard and 57.42 FPS combat (126 single refreshes each). Maxima 16,782 triangles / 34 draws and 18,054 / 44 respectively. Combat GPU 7.51 ms mean / 10.28 peak over 287 frames, above the 8 ms target at peak. PSS 10,046 KiB, world buffers 9,696,654 B plus 174,762 B atlas. Map 10,451,840 B loaded in 117.3 ms. Verified lock; installed release 17,806,506 B, cold start 522 ms.

## 2026-12-27 - Colour and grain (0.0.50-colour)

[Native phone crops at Crossroads and Crownmere](shots/Colour_compare.png). Adjusted vertex colour, sky and detail weights. No change to fog distances, texture samples, geometry or locked assets.

Lava A3, 720x405, swap interval 1: SurfaceFlinger 57.43 FPS at the entrance and 57.44 FPS with 18 bots fighting, 126 single-refresh intervals each. Up to 18,863 triangles and 49 draws across runs. Fence timing exceeded the 8 ms target: 8.91/16.63 ms mean/peak in the first combat window and 7.76/9.46 ms in the next. A separate window including startup reached 26.28 ms. Auto quality returned to 854x480 during one timing run (15.62/18.25 ms). Entrance PSS 10,319 KiB; world buffers 9,696,654 B plus 174,762 B detail atlas. Map lock verified. Installed release 17,806,506 B, cold start 488 ms, map load 114.3 ms, zero GL init errors.

## 2026-12-27 - Weapon effects (0.0.51-fx)

[Lava A3 captures](shots/Weapon_effects.png). The flash varies by weapon and shot. Impacts follow tracer travel time; hitscan damage is unchanged. Materials are inferred from terrain, collider shape and building ownership. Unclassified hard surfaces use stone chips. The approved dust and smoke use the existing unlit shader and dynamic buffer.

720x405, swap interval 1: SurfaceFlinger 57.41 FPS firing the LMG at Crownmere (126 singles), 57.46 FPS with 18 bots fighting (125 singles, one double). Combat up to 18,825 triangles / 46 draws. GPU above 8 ms: combat windows 8.81–9.26 ms mean, 16.66 ms worst peak; the second courtyard test before spawning the fight also exceeded budget at 8.80/15.32 ms. PSS 10,144 KiB, world buffers 9,696,654 B plus 174,762 B atlas, FX buffers 24,320 B. Player self-test passed. Map lock verified. Installed release 17,806,506 B, cold start 437 ms, map load 112.1 ms, zero GL init errors.

## 2026-12-27 - Fullscreen map (0.0.52-map)

The full map fits all 1,000 m on each axis to the landscape display and zooms up to 4× about the pinch centre. Drag pans within the map bounds. Marker taps use the same projection as drawing; lifting after a pinch or drag does not place a marker. The match and audio continue while the map is open.

Lava A3 at 720×405, swap interval 1, Military Base with 20 nearby bots: SurfaceFlinger 57.42 FPS with the map open (126 single-refresh intervals); 1 draw, up to 1,518 triangles. Map-only fence windows measured 1.96–3.12 ms mean and up to 4.70 ms peak. Same view after closing: 19,180 triangles / 49 draws, GPU 6.63–7.65 ms mean and up to 9.95 ms peak. PSS 10,119 KiB; world buffers 9,696,654 B plus 174,762 B detail atlas.

Verified edge taps, two-finger zoom in and out, one-finger pan, marker placement and clearing while zoomed, and closing via X and Back. Flight route and descent arrow both displayed. Native 854×480 release also passed pinch and marker placement. Map lock verified. Installed release 17,810,602 B, cold start 536 ms, map load 138.9 ms, zero GL init errors.

## 2026-12-27 - Full-height square map (0.0.53-map)

The map fits as a centered 480×480 square on the 854×480 display. The side areas show ocean; pinch zoom scales both axes equally and can use the full width once the zoomed map reaches it. Verified the square at 720×405 and native 854×480, including pinch out and back to fit, pan, marker placement and clearing while zoomed, and ignored marker taps outside the square.

Lava A3 at 720×405, swap interval 1, Military Base with 20 nearby bots: 57.41 FPS by SurfaceFlinger (125 singles, one double), 1 draw, up to 1,518 triangles, and 2.07–2.75 ms GPU mean with a 4.15 ms peak in the sampled map windows. PSS 10,244 KiB; world buffers 9,696,654 B plus 174,762 B detail atlas. Map lock verified. Installed release 17,810,602 B, cold start 524 ms, map load 129.8 ms, zero GL init errors.

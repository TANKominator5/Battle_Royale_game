# AGENTS.md — rules for every session on Survive Royale

Read this first, then `PLAN.md` (the full spec and milestone status table, section 12).

## Target (hard constraints)
- Lava A3: Android 5.1 / API 22, `low_ram=true`, 457 MB RAM, 4× Cortex-A7 at 1.3 GHz (NEON/VFPv4), **Mali-400 MP, OpenGL ES 2.0 only**, 854×480 landscape, **57.42 Hz** panel (17.415 ms), **touchscreen tracks only 2 fingers**: every gameplay action must work with ≤ 2 simultaneous touches.
- ABI `armeabi-v7a` only. minSdk 21, targetSdk 23. No permissions. Fully offline.
- FPS targets: full = 57.4, locked fallback = 28.7. Never below 28 FPS (1% lows) in heavy scenes.
- PSS ≤ 100 MB hard (target 60–80). **map.bin ≤ 25 MB** (user, 2026-11-29). APK ≤ 150 MB (target ≤ 30, follows the map budget; map.bin is stored uncompressed). Cold start ≤ 8 s. Map load ≤ 3 s. Map geometry lives in GL buffers, which use system RAM on Mali-400: report graphics memory alongside PSS.
- Per frame (budgets approved after M4, measured at 640×360; still hold at 720×405): typical scenes ≤ 12k tris / ≤ 60 draws; **heavy scenes (towns + combat) hard cap ≤ 18k tris / ≤ 90 draws**; our GPU work ≤ 8 ms (fence-timed); ≤ 4 shader programs; ≤ 3 textures (POT, ≤ 512²). Render at **720×405** by default (user choice at VC1); since M28c the player may pick native 854×480 in Settings (user, 56.4 FPS in the heaviest view). Any further change needs user approval.

## Non-negotiable rules
1. **C only, no engines, no third-party libraries**, no STL in hot paths, no Java/Kotlin (`hasCode="false"`).
2. **No runtime generation** of terrain, roads, trees, rocks, buildings, loot or landing positions, or textures. The game only loads baked `assets/map.bin` / `assets/props.bin`. Generation code lives only in `tools/baker/` and is never compiled into the APK.
3. **Zero malloc/new after load**: use the arena and fixed pools. Debug builds count allocations.
4. GLES2 limits: no highp in fragment shaders, no vertex texture fetch, 16-bit indices, POT textures, no instancing, don't rely on VAOs, no mid-frame FBO switches, no `glReadPixels` / `glFinish`, no `discard`, no dependent texture reads, no dynamic lights, shadows or post-processing.
5. Blending is allowed only for muzzle flash, tracer and HUD.
6. Every tunable goes in `src/config.h`.
7. If a feature conflicts with a budget, **cut the feature** (cut order in PLAN.md section 10) and say so.
8. Don't use the PUBG name, logos or assets. Use generic weapon names.
9. The process can outlive the activity, so `android_main` can run again in the same process. Keep no state in file-scope globals that assume a fresh process.
10. Render only when resumed **and** focused **and** a window exists (screen-off pauses without TERM_WINDOW).
11. **Pacing truth = SurfaceFlinger present times** (`scripts/pacing_test.ps1`), not app-side swap-return intervals (they jitter by several ms while presents are perfect). CPU budgets use thread CPU time; on Mali the wall time before the swap includes the vsync wait.
12. Locked half rate = `eglPresentationTimeANDROID`. Timestamps are **sticky** on the window: always go through `egl_swap()`, which resets them to AUTO.
13. Button masks are 32-bit and all 32 `ButtonId`s are used (BTN_MAP was the last): new tappable UI must reuse a button (change its rect/label per frame) or the panel mechanism (`Controls.panel_*`).
14. Never let the MENU key reach NativeActivity's default handling (it opens an empty panel that steals focus). Since M27 MENU and BACK open the pause menu during a match; BACK on the start screen closes the game. Test scripts must use `Unlock-Phone` (env.ps1), never a blind `keyevent 82`.
15. No printf/snprintf/stdio in the frame loop (bionic float formatting can allocate). Build per-frame text with `core/strbuf`, and read /proc with raw open()/read() into fixed buffers. The 5 s PERF log line is the only exception.
16. Every GL object belongs to `render/renderer.c` and must be recreatable: `renderer_gl_init` after a context is created, `renderer_gl_lost` after EGL_CONTEXT_LOST (no GL calls), `renderer_gl_shutdown` only while a context is current.

## Needs explicit user approval
- Changing any budget or FPS target (including after the M4 calibration).
- Any change to `tools/baker/` or `shared/` that alters the output **after the map is locked (M14b)**.
- Using the cut list. Blending exceptions (e.g. soft blob shadows).

Record approvals in `docs/decisions.md` with the date.

## Session protocol
1. Read AGENTS.md + PLAN.md; pick the next pending milestone (one per session).
2. Implement it (≈ ≤ 1,000–1,500 new lines).
3. `scripts\build.ps1` → `scripts\install.ps1` → `scripts\run.ps1` → measure the gate (`scripts\perf.ps1`, PERF log, `scripts\shot.ps1` for visual checkpoints).
4. Log gate numbers in `docs/perf_log.md` and update the PLAN.md status table.
5. Bump `versionName` in `AndroidManifest.xml` and `GAME_VERSION` in `src/config.h` (`0.0.<n>-m<n>`).
6. One commit `M<n>: <title>` (end the message with the Co-Authored-By trailer), then `git push origin main`.
7. Tell the user exactly what to test on the phone.

## Toolchain (pinned in scripts/env.ps1)
NDK r26d (26.3.11579264) · build-tools 34.0.0 (aapt v1) · android-33 jar · JDK 17 (**not** the Java 8 on PATH) · MSVC 2022 x64 for the baker · Windows PowerShell 5.1 scripts, **ASCII only**. Under `$ErrorActionPreference='Stop'`, run native tools through `Invoke-Tool` / `Get-ToolOutput` (PS 5.1 turns redirected stderr into terminating errors). PowerShell `-and`/`-or` share one precedence level, so always parenthesise. The phone's logcat ring buffer is 256 KB: stream long tests to a file. Pass git commit messages with `-F <file>`, not stdin.

Map pipeline: `scripts\bake.ps1` (builds `build\baker\baker.exe` with MSVC via `build_baker.ps1`, bakes `assets\map.bin` from the seed in `config\map_lock.txt`; preview in `previews\`). **The map is locked (M14b, seed 48):** `scripts\verify_map.ps1` rebakes and compares SHA-256 with the lock (run by `build.ps1 -Release` and the pre-commit hook from `scripts\install_hooks.ps1`, which every clone must install); an approved generator change is re-locked with `scripts\lock_map.ps1 -Seed 48`. `scripts\sweep.ps1 -From 1 -To 200` bakes and ranks seeds into `previews\index.html`. The format lives in `shared/mapfile.h` (offsets + LE helpers + CRC only); the loader in `src/world/map.c` validates everything and shows an error screen on failure. Rebake and commit `assets/map.bin` whenever the baker changes. The soldier (M15) is `assets/actors.bin` (`baker --actors-out`) the UI atlas + HUD font (M18) + the island map picture (v4, after M31; needs the seed run, which `bake.ps1` does) is `assets/ui.bin` (`baker --ui-out`) the baked iron sights (M22c) and red-dot views (M28b) are `assets/sights.bin` (`baker --sights-out`, preview `--sight-bmp N file.bmp`) and the sound effects (M30) are `assets/sounds.bin` (`baker --sounds-out`, WAV copies with `--sounds-wav previews/sounds`); all are written by `bake.ps1` and sit outside the map lock. Sound is OpenSL ES (`src/audio/`, `FEATURE_AUDIO`); `scriptsuild.ps1 -NoAudio` builds without it.

Test scripts: `calibrate.ps1` (M4 GPU/CPU calibration: fence-timed GPU ms, fill rate, headroom, CPU micro-benchmarks, `-Soak 300` thermal run; **never measure cost with swap interval 0**, because this driver busy-waits and caps near 85 FPS whatever the work), `pacing_test.ps1` (pacing/resolution matrix), `lifecycle_test.ps1` (lifecycle stress), `touch_test.ps1` (multitouch injection via `tools/touch_inject`, a host test tool that is never put in the APK), `twotouch_test.ps1` (M19: scripted two-finger gestures checked against `debug.sr.where` state logs). `interrupt_test.ps1` (M29: home, lock screen, dialer-as-call, MENU, BACK and context loss during a match, then a background kill and BACK/relaunch; checks the match is paused with its clock frozen) and `soak_test.ps1 -Minutes 30` (M29: autopilot soak, PSS and battery temperature every minute, frame rate first vs last 5 minutes). `match_profile.ps1` (M31: 3 autopilot matches; the dev `prof:` PERF line gives thread CPU per subsystem (mean / worst frame), perception rays, draws and the triangle split of the window's heaviest frame; GPU fence timing every other minute; checks every PLAN.md section 3 budget; `-Analyze <log>` re-reads a log). Touch input goes through `platform/input` (pointer table, event queue, stale reconciliation) and `ui/controls` (ownership); nothing else reads AInputEvent. Dev overrides via `adb shell setprop debug.sr.{res,swap,pace,load,ptime,tex,tp,scene,maptest,slopetest,raybench,dummies,gear,orbit,armed,lootseed,lootstress,where}` (`tex 565` = fallback texture, `tp "x z [yaw]"` = teleport, decimals allowed; from PowerShell quote it as `adb shell "setprop debug.sr.tp 'x z yaw'"`; `scene fly|m4|m3`; `maptest 1` / `slopetest 1` = self-tests, `raybench 1` = ray and collision timing, all in logcat; `dummies 0..6` = animated soldiers around the player (change the value to re-centre them; soldier CPU time logs every 300 frames); `gear "h v b"` = player helmet/vest/backpack level 0..3 (overrides the inventory; empty = inventory); `orbit deg` = camera yaw offset around the player to look at the soldier from any side; `armed 1` = player holds the rifle; `lootseed N` = re-roll the loot with seed N; `lootstress 1` = 100 items in front of the player, loot CPU logs every 300 frames; `where <new value>` = log the player state; `drop "x z h"` = start a parachute descent h m above (x, z); `give "weapon [scope]"` = loaded gun in hand + 120 rounds, items 1..11 weapons, 27..29 red dot / 2x / 4x, other items `give "item count"` into the bag; `hurt "damage bearing [zone]"` = take a hit; `botsnear N` = N bots in a ring round the player, holding still (`''` releases); `botdump <new value>` = log every bot; `god 1` = bots cannot hurt the player; `botfight N` = N armed bots round the player; `matchtime S` = set the match clock; `botkill N` = kill bots until N are left; `ctxlost <new value>` = destroy the GL context as a real loss would (M29); `soak 1` = autopilot plays match after match in god mode (M29 soak)); empty = default. Release builds ignore them. M20: the game starts on the start screen (PLAY); a `tp` teleport jumps straight to the ground phase. In dev builds FIRE casts the screen-centre ray (overlay line 8). The phone sleeps between runs: call `Unlock-Phone` before device tests.

## Privacy
The repo may be public. Never commit device serials, IMEIs, account data or other apps' names. `scripts/devinfo.ps1` allow-lists and redacts.

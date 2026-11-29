# Survive Royale

An offline, single-player, 10-minute survival game for very old Android phones (Mali-400 / OpenGL ES 2.0 / Android 5.1).
You drop from a helicopter onto a 1 km × 1 km map, loot gear, and outlast 20 bots or kill the last one.
Written in plain C with the Android NDK: no engine, no Java, no permissions, no network.

- **Plan / spec / status:** [PLAN.md](PLAN.md)
- **Rules for contributors and agents:** [AGENTS.md](AGENTS.md)
- **Measured results:** [docs/perf_log.md](docs/perf_log.md)

## Requirements (Windows)
- Android SDK with NDK **r26d (26.3.11579264)**, build-tools **34.0.0**, platform **android-33**, platform-tools
- JDK 11+ (auto-detected; set `SR_JDK_HOME` to override)
- Windows PowerShell 5.1
- MSVC 2022 x64 (for the map baker, from M5)

## Build and run
```powershell
scripts\build.ps1            # dev build  -> build\survive-royale.apk
scripts\build.ps1 -Release   # release build (LTO, not debuggable)
scripts\install.ps1          # adb install -r
scripts\run.ps1              # cold start, launch time, game log
scripts\perf.ps1             # PSS / memory of the running app
scripts\shot.ps1 -Name test  # landscape screenshot -> docs\shots\
scripts\devinfo.ps1          # device report -> docs\device\
scripts\pacing_test.ps1      # frame pacing / resolution matrix (SurfaceFlinger present times)
scripts\lifecycle_test.ps1   # home / screen-off / back stress test
scripts\touch_test.ps1       # multitouch injection stress test (stuck pointers)
scripts\bake.ps1             # build the map baker (MSVC) and rebake assets\map.bin + preview
```

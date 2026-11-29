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

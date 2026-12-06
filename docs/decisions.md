# Decisions and approvals

| Date | Decision | By |
|---|---|---|
| 2026-11-29 | Q1: FPS targets follow the 57 Hz panel: 57 full / 28.5 locked; heavy-scene 1% lows ≥ 28 FPS | user |
| 2026-11-29 | Q2: baker built with MSVC 2022 x64 ("use what's better") | user |
| 2026-11-29 | Q3: opaque blob shadows, no blending exception ("yes for now") | user |
| 2026-11-29 | Q4: bots fight each other (abstract duels when far) | user |
| 2026-11-29 | Q5: loot positions + tags baked; items rolled per match | user |
| 2026-11-29 | Q6: the last bot must fight the player (HUNT state; bot attrition can never auto-win); timer starts at Play | user |
| 2026-11-29 | Q7: map exactly 1000 m × 1000 m, 16×16 chunks of 62.5 m | user |
| 2026-11-29 | Name "Survive Royale", package `com.surviveroyale.game` | user |
| 2026-11-29 | Commit after each milestone and push to GitHub (`origin/main`) | user |
| 2026-11-29 | Touch panel tracks only 2 fingers: every action must work with ≤ 2 touches (M19 rule) | measured (M3), user |
| 2026-11-29 | M4 GO: full rate 57.4 FPS at 640×360; native 854×480 rejected | measured (M4) |
| 2026-11-29 | Budgets: typical 12k tris / 60 draws; heavy-scene hard cap 18k / 90; GPU ≤ 8 ms per frame | user (M4 approval) |
| 2026-11-29 | A/B 640×360 vs 720×405 at M8 (VC1); the user picks the default render size | user (M4 approval) |
| 2026-11-29 | VC1 approved; default render size **720×405** (GPU 3.76 ms vs 3.31 ms at 640×360) | user (M8) |
| 2026-11-29 | One camera only: third-person behind the player, no camera-mode option (shoulder offset kept as a config value) | user (M9) |
| 2026-11-29 | Characters must look like proper people (not blocky) and be animated (run/walk/idle/jump/crouch/aim). Limb animation is removed from the cut list. Delivered in M15 (VC3) | user (M9 feedback) |
| 2026-11-29 | map.bin budget raised to **≤ 25 MB** (was ≤ 8, hard 12); APK target follows to ≤ 30 MB (hard 150 unchanged). Graphics memory (GL buffers in system RAM) is reported alongside PSS | user (after M12) |
| 2026-11-29 | After M13: towns need variety and density like the genre. **M13b** reworks settlements: 6 original building types with colour variants, towns of 10–16 buildings in clusters along the roads + lone farms, ~90 buildings total | user |
| 2026-11-29 | **Openable doors**: hinged door leaves, OPEN button near a door, closed doors block movement and shots; bots will open them (AI milestones) | user (M13b) |
| 2026-11-29 | **Two-storey buildings with stairs**: walkable upper floors (standing on floor colliders, step-up stairs, falling off edges) | user (M13b) |
| 2026-12-05 | M14 polish: the map is an island (every edge slopes to a beach and the sea); proposed by the assistant to fix the land edge ending in a cut | assistant; **kept by the user at VC2 (2026-12-06)** |
| 2026-12-06 | VC2 approved. **Map locked to seed 48** (top of the 1–200 sweep, 169 PASS); `config/map_lock.txt`. The user plans minor map adjustments later: each generator change that alters the output is approved by the user first, then `scripts\lock_map.ps1 -Seed 48` re-locks | user (M14b) |
| 2026-12-06 | After M14b: **fixed joystick** (no longer floats to the touch point) and **sprint lock** (drag the stick forward onto a LOCK target and release: hands-free sprint at 6.6 m/s, run stays 5.5 m/s; touching the stick ends it) | user |
| 2026-12-06 | After M14b: **open door leaves are solid** for movement (the leaf at its current angle pushes characters off, also while swinging); shots and the camera still pass an open leaf | user |
| 2026-12-06 | **No live sun lighting on characters and no sun disc in the sky** for now (soldier lighting stays baked into vertex colours) | user (M15) |
| 2026-12-06 | M15: the soldier lives in a new `assets/actors.bin` (baker `--actors-out`), not props.bin, so the locked map.bin/props.bin stay byte-identical (verify_map OK); the rifle and the contact shadow are parts of the soldier mesh (one draw per soldier) | assistant |
| 2026-12-06 | After M15: **no shadow under soldiers** (the contact disc is removed) and the **third-person camera moves closer** (1.8 m behind, shoulder offset 0.3 m; was 3.6 m / 0.6 m) | user |
| 2026-12-06 | **PUBG-style movement** (user: "feels like Free Fire"): the player always faces the camera and turns with it; the stick moves relative to that facing, strafing at 80 % and backpedalling at 55 % of the forward speed (legs strafe / step backwards), sprint forward only | user |
| 2026-12-06 | Soldier graphics improved (user): stronger baked shading with a fill light, collar, backpack straps, belt pouches, radio and extra vest pouches, knee pads, cargo pockets, thigh holster; near model 1,030 tris (plan said 700–900; mid 262 and far 108 unchanged) | user / assistant |
| 2026-12-06 | **Default appearance = plain clothes** (no helmet, vest or backpack until equipped; equipping shows the item, tinted by level) and the soldier fixed after "looks somewhat broken": face features as geometry, rounded shoulders, elbow/knee joints, no floating straps, lighter level-3 gear, light from above so faces are lit; near model 1,126 tris | user |
| 2026-12-06 | Arms and hands redone (user: "hands and elbow look horrible"): overlapping upper arm / forearm instead of an elbow ball, shoulder caps sunk into the torso, bare hands with a thumb; **unarmed pose** (rifle hidden, arms hang and swing) until the player holds a weapon (`armed`), rifle poses only when armed; near model 1,218 tris | user |
| 2026-12-06 | Limbs rebuilt as **one blended tube each** (user: "elbow looks like two pipes joined", "cuts and sharp ends"): shoulder-elbow-wrist-fingertips and hip-knee-ankle, joint rings follow two parts (weight in the vertex alpha, P1 shader blends two 3x4 matrices); 8-sided limbs on the near model. Soldier 1,406 / 382 / 132 tris; 7 soldiers still 57.4 FPS, 0 missed, GPU 4.3 ms, CPU 0.30 ms | user |
| 2026-12-06 | M16 item list approved (5 weapons, 3 ammo, helmet/vest/backpack L1-L3, 3 meds = 20 items) and **the locked map changed to add loot points** (map v7, ~150 points instead of the plan's ~100; terrain, buildings, roads and trees unchanged); re-locked with `lock_map.ps1 -Seed 48` | user |
| 2026-12-06 | M18: the HUD font and UI atlas live in a new `assets/ui.bin` (baker `--ui-out`), not props.bin, so the locked map files stay byte-identical (no lock change). Weapon slots moved up to y 392 so the health bar fits below them; the dev overlay starts below the compass | assistant |
| 2026-12-06 | After M18 (user): **11 weapon types with own names** (VIPER 9, COBRA, HORNET, MAMBA, RAPTOR, FALCON, HAWK, GRIZZLY, BULLDOG, JACKAL, LONGBOW — invented, no real/PUBG names), **gun silhouettes** in the weapon slots and the HUD weapon display, and **recognisable gun models on the ground**, all from one shared profile table; ui.bin atlas grows to 256×512 | user |
| 2026-12-06 | M19: CROUCH is a toggle at the right edge above FIRE (812, 236); JUMP from a crouch only stands up, sprint lock stands up; crouched speed ×0.45 and the camera follows the head down. Inventory: tap DROP drops the whole stack/item; a backpack can only be dropped if the load fits without it; the dev overlay hides while the panel is open | assistant |
| 2026-12-06 | **Locked-map change approved for M20 flight paths and pre-approved for M24 bot landing points** (new map sections only; terrain, buildings, roads, trees and loot stay byte-identical; re-lock seed 48 each time) | user |
| 2026-12-06 | M22 (user): no over-the-shoulder ADS button; a SCOPE button instead. Sights: red dot, 2x, 4x as loot; iron sights on every gun. Every gun has its own recoil. | user |
| 2026-12-06 | M24: map v9 adds the bot landing points (section 14), re-locked on seed 48 under the M20 pre-approval; terrain, buildings, roads, trees, loot and flight paths unchanged. The roam graph is built at load from the baked roads (no map change). | user (pre-approved at M20) |
| 2026-12-06 | **Settings page (user, M28)**: the player controls auto quality (on/off), the FPS cap (57 / 28), resolution (720×405 … 427×240), view distance (250 / 200 / 170 m), look sensitivity (50–200 %) and an FPS counter; saved on the phone. Auto quality steps down from the chosen settings only. The Q7–Q8 bot reduction is left out until the user decides. | user |
| 2026-12-06 | **854×480 offered in Settings (user after M28b)**: the resolution setting now cycles 854×480 → 720×405 (default) → … → 427×240. Measured in the heaviest town view: 56.4 FPS at 854×480 (5 missed / 283 frames, also with 8 bots fighting) vs 57.4 at 720×405. With auto quality on, 854×480 is just the top of the ladder. | user |

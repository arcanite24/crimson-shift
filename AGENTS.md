# Crimson Shift — Forza Motorsport 4 (TU4, 4D530910) Agent & Contributor Rules

## Zero Guessing — 100% RE Source-of-Truth Only (MANDATORY)

Every renderer equation, shader constant, material flag, IBL/lighting/sky/fog/bloom/exposure formula, HUD/minimap/telemetry layout, digital gauge RT binding, rearview mirror projection, Autovista articulation/hotspot rule, audio mix parameter, physics offset, and guest memory offset MUST come **100% from verified retail reverse-engineering evidence** — **guessing is strictly prohibited**.

- **NEVER eyeball screenshots to invent or tune magic shader multipliers**, guessed chassis height offsets, floating cockpit gauge quads, heuristic `CCar` memory scans, hardcoded lap counts, synthetic velocity-diff collision SFX, or unverified struct/vtable offsets.
- **Before changing any rendering, HUD, physics, or audio behavior**, establish ground truth from retail sources on disk:
  1. **Xenos `.fxobj` microcode + live `FH1FRM01` dumps:** inspect exact retail FM4 `.fxobj` (`Media/Shaders/...` + per-track `bin.zip/*.fxobj`) with `tools/re/fxobj-inspect.py` (`XenosRecomp.exe`) and capture a live Xenos frame dump (`fh1_frame_dump_frame`) inspected via `tools/re/inspect-fh1-pixel.py` to read exact `c0..c255` constants, render states, and bound textures.
  2. **FM4 TU4 Ghidra + generated PPC C++:** trace CPU-side constant packing, struct offsets, vtables, and game logic in `%LOCALAPPDATA%\PinyonRE\ghidra-fm4\fm4.gpr` (`tools/re/ghidra-mcp.py`) and `.local/generated/default/`.
  3. **Retail asset bytes:** read exact `.rmb.bin`, `.pvs` (`FPVS 0x1B`), `.pvspatch`, `.stx.bin`, `.sh`, `.carbin`, `dash_*.bgf`, `TrackSettings*.xml`, `AudioEngineConfig.xml`, `gamedb.slt`, `*_merge.slt`, and `*_execute.sql` directly from `.local/game/disc/`, `.local/game/disc2-raw/` (or installed `content/0000000000000000/4D530910/00000002/`), `.local/game/update/`, and mounted DLC STFS packs.
- If a value or formula cannot be verified from those sources, **stop and trace it first** — never ship a "looks close enough" constant.
- **Clean-room boundary:** Write only our own independent analysis and code; never commit disassembly listings, decompiled code, or retail game bytes.

## Single Required Target — FM4 USA + Retail TU v4 (`4D530910`)

- **Target executable:** Xbox 360 *Forza Motorsport 4* (USA, Title ID `4D530910`, Media ID `26FF1101`) Disc 1 + Disc 2 + Title Update v4 (`tu00000008_00000000`, `8,245,248` B, SHA-256 `bbc7c2317931b3cd...`, patching `disc001/default.xex`, `SpeechFacade_default.xex`, `XMediaFacade_default.xex`, `disc001/media.zip`, and `disc001/Media/tracks/LeMans/patch_bin.zip`) + optional retail Marketplace DLC packs (16 unique packs including Launch Track Pack & Porsche Expansion Pack).
- **Multi-layer VFS alignment:** Pass `disc2_path`, `update_path` (TU v4 `disc001/media.zip` + `tu_mount.xml` `<looseZip>`), and DLC `00000002/` packs cleanly to `shift_forzatech_render` (ABI v25+, `SHIFT_TITLE_FM4`) and `shift_forzatech_audio` (ABI v7+). Filter out Xbox Live Avatar Awards (`0x00009000`), handle loose-directory `zipmount.xml` entries (Porsche `UI_pri_25034`, `EN_pri_25034`, `GameTunableSettings_pri_25034`), and prevent Disc 2 installer `Fonts.zip` from shadowing Disc 1.
- **Stage 4 readback safety:** Never globally suppress Xenos GPU->CPU readbacks for vinyl liveries (`2048x2048`/`1024x1024`), road strips, car thumbnails, or cockpit digital gauges; gate readback exemptions dynamically so Stage 4 `stage4_full_skip` reaches 0 Xenos draws/fences in steady driving without breaking menus, livery editor, or cockpit gauges.

## Guest-Authoritative Single-Subsystem Operating Model (MANDATORY)

- **Single Authority Rule:** The running FM4 TU4 PowerPC engine owns **what exists, where it is, how it animates, which LOD/pass/material/ribbon/TOD it uses, what lighting/HUD/audio mix is active, and when it is visible**. `shift-engine` (`shift_forzatech_render.dll` + `shift_forzatech_audio.dll`) owns high-resolution Vulkan residency, spec-exact retail decoding, `.fxobj`-family shading, and 4K/144fps Desktop + 1080p/60fps Android GPU execution.
- Keep guest scene-walk/cull bypasses (`src/guest_native/scene_cull.cpp`) gated **OFF by default** until Slice M3 proves Layer-1/4 visibility equivalence.
- **Zero Silent Fallbacks:** `placeholder_white_draws == 0` and `layer_fallback_draws == 0` are hard verification gates. Never silently substitute textures, drop `.stx.bin` bundle slots, or fabricate fallback actors/quads.
- **One Vertical Slice at a Time + 5-Layer Structural Xenos Oracle + Mandatory Negative Controls (`NC1–NC6`):**
  - Verify top-down across **5 Layers** via Paired Parity Bundles (`xenos.fh1frame` + `guest_state.json` + `native_manifest.json` + `native_depth.f32` + `bundle_meta.json`):
    1. **Layer 1:** Scene graph / entity & visibility equivalence (`AUTH_WORLD_OIDS` on `FPVS 0x1B`).
    2. **Layer 2:** `.fxobj` shader family & texture binding census (`0` placeholder/fallback draws).
    3. **Layer 3:** Live constant bank `c0..c255` parity (`<= 1e-3`).
    4. **Layer 4:** Reverse-Z depth + object-masked LDR-FLIP/CIEDE2000 visual parity.
    5. **Layer 5:** Temporal lifecycle & motion stability (`0` stutter/popping/leaks).
  - Every structural gate MUST pass all 6 negative controls (`NC1–NC6`) via `tools/re/runtime-parity-analyzer.py --negative-control`.
  - Whenever inspecting captured PNGs via `read_file`, run an honest **5-Axis Defect Audit**: (1) World/Track/Ribbon/Homespace Props & Layers, (2) Car Pose/Grid/Wheels/Autovista Articulation, (3) Lighting/IBL/Materials/Car Paint/Flicker, (4) HUD/Minimap/Digital Gauges/Transitions, (5) Live Audio Mix & Events.

## Save Safety, `.local/` Hygiene & Build Discipline

- **NEVER** move, delete, reset, or overwrite live user saves or pinned read-only seeds under `.local/seeds/*` (nor any sibling repo save such as `horizon1-recomp\.local\preview` or `E:\fh1-recomp\source\0.1.0\.local\preview`).
- Scripted render/parity tests MUST always run against private isolated copies of a read-only pinned seed (`--state-root`).
- Reuse a single scratch directory (`.local/parity-work/`) for iterative captures and prune superseded `.state` / run directories. Never recursively delete NTFS junctions (`.local\toolchain`).
- Record every verified FM4 TU4 address, vtable, singleton, function hook, and struct offset in `config/mod/fm4-symbols.toml` and keep `tests/fm4_symbols_tests.cpp` green.
- Whenever `config/analysis/*.toml` changes (e.g. adding a `host_overridden_functions` entry or `[[midasm_hook]]`), run codegen before compiling `crimson_shift`.
- After rebuilding `shift-engine`'s `shift_forzatech_render.dll` or `shift_forzatech_audio.dll`, always stage fresh DLLs into `out/build/win-amd64-release/` before testing `crimson_shift.exe`.

## Commit Messages

Use Conventional Commits: `<type>(optional-scope): <imperative lowercase summary <= 72 chars>` (`feat`, `fix`, `perf`, `refactor`, `test`, `docs`, `build`, `ci`, `chore`; no trailing period). Include a `Tests: <commands/result>` line in the body when validation ran. Never include `Co-Authored-By`, "Generated with", or any AI assistant attribution.

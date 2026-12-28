# AGENTS.md — MonsterAnimatorG

## Scope and project mission

These instructions apply to the entire repository. Read this file, the current README.md, relevant source files and any more specific AGENTS.md before changing code. Treat the current working tree and tests as the authority on implementation details; update this guide when architecture or build requirements change.

MonsterAnimatorG (MAG) is a native Windows 2D character/monster animation editor for spritesheet-based, skeletal and cutout animation. An animator should be able to import artwork, crop body parts, rig them once, author reusable clips against music, and export the same animation to games or media. It is not a web app, an Electron application, a 3D editor, or a Roblox Studio dependency.

Priorities, in order:

1. Never lose an animator's authored project, rig, keys or artwork references.
2. Keep existing MAGX projects usable and keep the editor, exports and Godot runtime visually consistent.
3. Make interactive rigging and animation responsive, predictable and easy to use with a mouse and keyboard.
4. Keep the portable Windows download self-contained and reproducible through GitHub Actions.
5. Favor small, maintainable, tested changes over speculative rewrites or new dependencies.

## Repository overview

| Path | Responsibility |
| --- | --- |
| README.md | User-facing workflow, features, keyboard shortcuts, downloads and known limitations. |
| CMakeLists.txt | C++20 targets, pinned dependencies, test registration and portable installation. |
| include/mag/ | Public interfaces and data types for the platform-independent animation core. |
| src/animation.cpp | Animation payload codec, sparse frame encoding, validation, atlas paths and spritesheet helpers. |
| src/editor.cpp | Key interpolation/easing, track editing/baking, pivots, binding, layer operations and spring simulation. |
| src/project.cpp | MAGX project container, shared rig definitions, default pose, clip metadata, IK, dials, meshes, follows, springs, rig mutations, retargeting and WAV analysis. |
| src/msm_import.cpp | Bounded MSM BIN/TexturePacker XML importer and native template-based exporter; AVIF/PNG discovery and layer-to-bone reconstruction. |
| src/moho_import.cpp | Bounded modern Moho ZIP/JSON importer, flattened layers, PNG atlas packing and editable smart dials. |
| src/gif.cpp | Streaming GIF89a encoder; palette, alpha transparency and frame compression. |
| src/ma_export.cpp | Roblox Monster Animator v3 conversion; sampled world poses, atlas IDs, bounds and layer conversion. |
| src/main.cpp | Windows entry point, initialization/shutdown, file association, startup/open-file handling and smoke-test entry point. |
| src/win/ | Native Win32 editor; GDI+ drawing, controls, input, project editing, playback and exports. |
| src/updater.cpp | Standalone native portable updater with downloaded-payload integrity checks and rollback. |
| src/version.rc | Windows executable version resource. |
| MonsterAnimatorG.gd | Standalone Godot 4 playback runtime and MAGX reader; distributed alongside the editor. |
| tests/animation_test.cpp | Core format, animation, constraints, track, GIF and interoperability fixtures. |
| tests/ma_export_test.cpp | Roblox MA format and bounds regression coverage, linked into mag_tests. |
| tests/editor_smoke.cpp | Windows integration tests compiled into the real editor, invoked with --smoke-test. |
| tests/godot/ | Headless Godot interoperability project and test script. |
| .github/workflows/build.yml | Windows CI: format, compile, test, verify, package, attest and publish. |
| MonsterAnimatorG.zip, MonsterAnimatorG.zip.sha256, update/ | Published build outputs and updater payloads; not editable source. |

### Native editor module map

The Windows code lives in namespace `magwin`. The shared internal interface, control IDs and state declarations are in `src/win/editor_internal.hpp`, with definitions in `state.cpp`. Search existing helpers before adding more.

| Module in src/win/ | Start here for |
| --- | --- |
| assets.cpp | PNG import, crop/source texture lookup, local texture registry, dimension-mismatch repair, relinking and bitmap reload. |
| controls.cpp, layout.cpp | Native control wrappers, themes, tabs, pane sizing, construction and responsive layout. |
| window.cpp | Window message routing, menu commands, shortcuts, mouse events and tool dispatch. |
| inspector.cpp | Inspector fields and refreshing selected object/pose settings. |
| pose_tools.cpp, rig_tools.cpp | Transform handles, canvas gestures, multi-selection, bone creation, parenting, structural rig edits and spring setup. |
| ik_tools.cpp | Target placement, pin/release, bend direction, IK dragging and preview integration. |
| smart_tools.cpp | Dials (smart controls), target links, visibility actions, drivers, preview values and global squash/stretch. |
| mesh_tools.cpp | Weighted/rigid mesh editing, binding and deformation interaction. |
| keyframes.cpp, curves.cpp | Set/delete/copy/paste keys and tracks, sprite groups, interpolation and easing graph editing. |
| timeline.cpp | Dope sheet rows, scrolling/zoom, key selection, multi-key moves and range clipboard. |
| project_io.cpp | Clip activation/switching, project import/save, default pose, MA options, history, snapshots and restoring state. |
| playback.cpp | Playback clock, reference audio import/preparation, WAV/MP3/OGG, waveform and beat snapping. |
| rendering.cpp | Canvas and clean preview rendering, mesh drawing, export dialog, PNG/GIF/MP4 output. |
| workspace.cpp | Recent/open projects, preferences, autosave/recovery and workspace persistence. |
| update_client.cpp | Integration between the editor and standalone updater. |

## Toolchain and build commands

- Primary platform: Windows 10/11 x64, Visual Studio 2022/MSVC, CMake 3.21 or newer.
- Language: standard C++20, no compiler extensions. Native Win32/GDI+ UI; Windows Media Foundation for MP4 encoding/MP3 decoding; stb_vorbis for OGG. The portable core uses zlib.
- CMake targets: `mag_format` (static core library), `mag_tests` (portable CTest executable), `MonsterAnimatorG` (Windows GUI), `MonsterAnimatorGUpdater` (Windows updater). The GUI and updater are only defined on Windows.
- Build dependencies are pinned in CMake: zlib v1.3.1 (system zlib may be used on non-Windows), stb, libavif v1.3.0 and AOM v3.12.1 on Windows. AOM uses the SHA-512-pinned official release archive with mirror fallback; declare it before libavif to override the unreliable Gitiles snapshot endpoint. Do not casually change pins or replace native media paths with an FFmpeg runtime dependency.

### Windows — PowerShell, from repository root

Run in an x64 Developer PowerShell for VS 2022 with C++ desktop tools, the Windows SDK, Ninja, and CMake available. Use the same Ninja Multi-Config generator/configuration as CI. If an existing build directory was configured with the Visual Studio generator, use a separate build directory or remove the old cache once; keep the new directory for incremental builds. Visual Studio generator builds remain supported and use /MP for both C and C++.

```powershell
cmake -S . -B build -G "Ninja Multi-Config" -DCMAKE_CONFIGURATION_TYPES=Release -DBUILD_TESTING=ON -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
cmake --build build --config Release --parallel --target MonsterAnimatorG MonsterAnimatorGUpdater mag_tests
ctest --test-dir build -C Release --output-on-failure

# Launch the editor
& .\build\Release\MonsterAnimatorG.exe

# Run after CTest, which writes the required fixture
$exe = Resolve-Path build/Release/MonsterAnimatorG.exe
$fixture = Resolve-Path build/interop.bin.magx.bin
$p = Start-Process -FilePath $exe -ArgumentList @('--smoke-test', ('"' + $fixture + '"')) -PassThru -Wait
if ($p.ExitCode -ne 0) { throw "Editor smoke test failed: $($p.ExitCode)" }
```

### Linux/macOS — portable core only

A native C++20 compiler, CMake and zlib development headers are recommended. If system zlib is unavailable, CMake attempts to fetch the pinned dependency; an offline environment may need it preinstalled.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel --target mag_tests
ctest --test-dir build --output-on-failure
```

A successful portable-core test is not a Windows GUI or Media Foundation test. Do not claim the Windows application built or ran when only these commands were executed.

### Formatting

Use the repository's `.clang-format` (LLVM-derived, four spaces, 100-column limit, attached braces, no automatic include sorting). CI uses clang-format 18.1.8. Format changed C/C++ sources and headers using the pinned version, rather than reformatting unrelated files by hand.

```powershell
python -m pip install clang-format==18.1.8
$files = git ls-files -- '*.c' '*.cc' '*.cpp' '*.cxx' '*.h' '*.hh' '*.hpp' '*.hxx'
clang-format --style=file --fallback-style=none --Werror -i @files
clang-format --style=file --fallback-style=none --dry-run --Werror @files
```

## Animation model and file compatibility

Read `include/mag/animation.hpp`, `include/mag/editor.hpp` and `include/mag/project.hpp` first for any change touching the data model.

- `Project` holds clips, active clip index, source-image paths and custom sprite bounds. Each `Clip` has its `Animation`, BPM and optional constraint/control/mesh metadata. An `Animation` contains atlas definitions, bones, sprites, sampled frames and optional authored tracks.
- `Pose` is local translation, rotation, X/Y scale and opacity. Internal rotations are radians; the UI may display degrees. Bone transforms are composed recursively in parent space. Distinguish atlas pixels, stage/world coordinates, parent-local coordinates, pivot-local geometry and screen coordinates.
- `mag::noBone` is the unsigned sentinel (0xffffffff), not a valid index. Validate selections before converting signed UI indices to unsigned model indices. Keep hierarchy acyclic, parent references valid, and bone/frame/track arrays consistent.
- `Frame::sprites` is explicit back-to-front draw order. A sprite absent from the frame is hidden; zero opacity is not necessarily the same as an absent pose. `KeyTrack` maps zero-based frame indices to optional poses, with a separate outgoing `Curve` per key. A null pose is a visibility key for a sprite, not a missing bone pose.
- Authored sparse keys and dense sampled frames are distinct. Rebuild samples with existing core helpers (e.g. `bakeTrack`, `trimTrack`, `captureTrack`, `sampleSegment`) instead of destroying sparse tracks or approximating curves. Moving/copying/deleting keys must carry curves, visibility and other applicable channels.
- Rig mutations are project-wide operations when using linked/shared rigs. Use the core helpers for deleting/reparenting bones, deleting/reordering sprites, binding and pruning metadata. Remap dependent indices and named references (IK, dials, meshes, follows, springs, selections and bounds where relevant); do not simply erase an entry from a vector and leave references dangling.
- The reserved `@mag/default-pose` clip is a one-frame editable rest rig, not a normal performance clip. Use `ensureDefaultPose` / `defaultPoseSource` / `syncSharedRig` and preserve unrelated clips' timing and keys. The absence of an explicit default pose in an older supported file must remain recoverable.
- Atlas crops and pivots have separate semantics from custom sprite bounds. Preserve the visual position when recropping, rebinding or changing a pivot. Test flipped/non-uniformly scaled sprites and non-centered pivots.

### MAGX serialization and runtime contract

- The editable BIN format is MAGX version 10; core internal payload helpers are not standalone import formats. Do not reintroduce unsupported legacy signatures as if they were current formats.
- The container stores shared compressed rig blocks, compressed sparse animation bodies and clip metadata. Pose channel deltas use bitwise XOR on IEEE float words plus unsigned LEB128; zlib compression is part of the format. Preserve ordering, signed-zero behavior, integer widths, length limits and exact frame counts.
- Optional extensions include SPR1 spring metadata, source paths (SRC1) and editor-only local bounds (BND1). Files created before supported optional metadata was added must still load. If a format evolution is necessary, define compatibility/migration deliberately, update the paired readers/writers and test older files without the new extension.
- BIN files store texture references, not the original texture/image bytes or reference audio. Runtime atlas paths are relative UTF-8 asset paths; editor source paths are separate local metadata. Use existing path validation and resolver functions; do not change a runtime atlas name merely to relink a local file.
- Validate magic/version, sizes, offsets, counts, index references, finite floats, names, topology, compressed data and paths before allocating or indexing. Retain existing payload/project limits and reject invalid/truncated data safely. A bad BIN must not silently overwrite the active project.
- `encodeProject`/`decodeProject` in project.cpp and payload routines in animation.cpp own the binary format. `exportProject` operates on a copy, bakes relevant derived actions into runtime samples and retains editor metadata. Keep undo/autosave snapshots distinct from the baked runtime export path.
- `MonsterAnimatorG.gd` is a real downstream consumer: it independently parses MAGX v10, decompresses rig/body data, plays clips, renders meshes, prepares spring caches and supplies playback APIs such as `load_bin`, `load_bytes`, `play_clip`, `blend_to`, `seek` and `set_speed`. Update it alongside any compatible on-disk or runtime behavior change, and add an interop fixture/test. Preserve standalone `preload()` support (including before global script classes are registered).
- Keep decoded Godot samples immutable/shared while per-instance playback clocks, blends and display state stay separate. Do not bake a constraint twice in the runtime or mutate authored tracks when evaluating it.

## Editor development rules

### State, undo, persistence and responsiveness

- The live active clip is represented by `magwin::model` plus live `boneKeys`, `spriteKeys`, `ikTracks`, mesh/follow/dial state. `savedProject()` merges it back into `project`; `activateClip()` restores it. Use this lifecycle when adding new editable data, and preserve the workspace on history restore where appropriate.
- Record one appropriate `remember()` history snapshot before a committed model edit. Drag preview must not make a history entry on every mouse move; commit at the end and cancel cleanly. Refresh dirty state, relevant inspector/lists/timeline, derived caches and repaint after a mutation. Undo/redo must restore the entire meaningful edit, not only the selected object's visible pose.
- Preserve project data on clip switching, save/reopen, scene selection, recovery and failed/canceled import/export. Keep atomic temporary-file/replace save and recovery behavior. Session-only audio stays session-only and should not be redecoded on every clip switch.
- Use existing wide-string/UTF-8 conversion and filesystem helpers. Support non-ASCII paths and avoid hardcoded developer paths or private asset directories in source/test fixtures.
- Do not block the UI with long audio imports, full-project decode/rebake or expensive redraws on each mouse event. Use the existing worker/cancellation and cache/invalidation paths where applicable; handle their lifetimes. Avoid unbounded resource growth and clean up GDI/GDI+, HWND, audio, COM/Media Foundation and file handles on all exits.

### Pose, rigging and constraints

- Read the active tool mode before interpreting a gesture: Pose, Move, Rotate, Scale, rig offsets, IK, crop/mesh and selection-filter behaviors are not interchangeable. Preserve the expected child/local vs. parent/world transformation and visual anchor of a drag.
- Evaluate preview poses through `previewFrame()` / `smartPreviewFrame()` and core constraint helpers rather than independently inventing an evaluation path in each panel/exporter.
- IK pins, smart-control actions, follow bindings, global squash/stretch and spring physics are derived constraints. Evaluate them without replacing the animator's authored local keys; preserve planted IK endpoints through squash/stretch and unrelated edits. Global squash excludes unbound artwork and shadow-only branches; compensate bound shadows in parent space. Springs are persistent, named, non-destructive constraints with preview/runtime caches; invalidate those caches on relevant authored, rig, timing or constraint changes.
- Smart dials use normalized 0..1 values. Neutral is normally 0; the reserved `@mag/global-squash` dial has its own neutral and percent conversion helpers. A dial may link multiple sprites/bones, switch variants, drive transform offsets or be driven by a bone. Keep authored base visibility, dial state and evaluated visibility separate. Preserve keys and sharing when renaming or changing linked parts.
- Mesh/deformation changes must preserve binds, normalized weights, deformation keys and sprite UVs. Test both weighted and rigid bindings, cropping, layer changes, selected meshes and runtime/export agreement.
- Use meaningful animation examples (e.g. blinking, opening a mouth, waving a fin, bouncing body with pinned feet) in tests instead of hardcoding monster-specific rig presets.

### Timeline, clipboard and interaction

- A timeline edit is not a rig deletion. Keep object selection separate from key selection and distinguish sprite, bone, dial, IK and deformation tracks.
- Preserve relative spacing when moving non-adjacent or multi-row selected keys; retain outgoing easing, hidden keys and ancillary track data. Handle clamping and collisions intentionally, including frame zero, final frame and short clips.
- Preserve copy/paste behavior at the destination playhead, replacing stale clipboard data on subsequent copies. Single-sprite pose copies may need visible size compensation when parent transforms differ.
- Keep zoom, scroll and visible span independent of total duration; do not collapse long clips into an unusable timeline. Respect current keyboard focus (input fields must still support ordinary text selection and editing).
- New commands normally need an ID in editor_internal.hpp, a handler in window.cpp, and the relevant control/menu/layout/shortcut/tooltip integration. Follow existing native controls and visual styles, including light and dark themes. Check small windows, DPI, splitters, pane visibility, keyboard navigation and readable labels.

### Output and export

- Keep **Save BIN** as the editable master workflow. Image/video and MA output must not mutate the source clip, authored keys, saved rig or default pose.
- Reuse the clean renderer/evaluated frames for PNG, GIF and MP4 rather than drawing UI overlays. PNG sequences and frame exports preserve transparency; GIF uses a transparent palette index; MP4 uses a white background and Windows H.264 encoding.
- Export dialog choices include Native, 360p, 480p, 720p, 1080p, 1440p and 2160p. Fit preset resolutions while preserving stage aspect ratio; handle portrait/landscape, small dimensions and even-size video codec padding. Keep original clip FPS; keep optional AAC audio in sync and honor loop/export quality options where applicable.
- Test export cancellation, partial/output cleanup and useful errors (unavailable encoders, file permissions, missing textures). Do not introduce an external encoder requirement for the portable download without an explicit product decision.
- MA conversion (`writeMA`) exports the selected clip as Roblox Monster Animator format v3 with numeric image IDs in atlas order. Respect stable layer handling, hidden sprite variants, project-wide padded bounds, atlas scaling and limitations for shear/mesh deformation. Keep the existing warnings when fidelity cannot be guaranteed; do not promise lossless conversion to a more limited format.
- Moho import lives in src/moho_import.cpp and include/mag/moho_import.hpp; the Win32 entry point is openMohoPath() in project_io.cpp. Keep ZIP/JSON reads bounded, restrict automatic image discovery to the source directory tree, preserve original files, deduplicate images and validate generated project data before replacing the editor state. Use source action UUIDs for virtual controllers, preserve declared empty dials, retain only hierarchy/binding-critical controller bones, and convert eligible IK target-only anchors to editable pins. Generated endpoint joints and the [Single IK] marker enable one-link constraints without rotating the rig root. Do not commit test rigs or private artwork.
- Texture size mismatch repair belongs in assets.cpp. Show stored and selected dimensions and offer resampling or a top-left canvas resize and alternate-file selection. Keep the existing runtime atlas name/dimensions and all rig/crop/key data; only publish new PNG copies and update editor source mappings after they decode successfully. Noninteractive reloads must never open dialogs or write repairs.
- MSM import lives in src/msm_import.cpp and include/mag/msm_import.hpp; openMsmPath() routes detected source BINs without overwriting game files. Preserve explicit source layer IDs, topologically sorted parents, trim and rotation transforms, 60 FPS sampling, independently validated sparse linear/Bezier tracks, explicit holds and independent clip dimensions. Build a project-wide sprite-variant catalog before converting clips: match unique source-layer names within the same atlas, union artwork (including static cross-clip differences), keep a stable neutral and identical visibility intervals, and retain clip-specific keys and pivots. Fall back to local dials for ambiguous identities. Infer mutually exclusive sprite-switch dials using existing visibility intervals; never normalize away explicit imported Linear/Bezier or IK Hold curves during clip activation; use conservative planted two-link IK with verified solver error, never reparent native source layers merely to guess a constraint. Keep the default pose independently editable and preserve exact source sampling as an export comparison baseline. Prefer AVIF even when XML says PNG; fall back to valid PNG; native Windows AVIF decoder must keep alpha. Default pose should use Idle and retain hidden matching variants. Native export uses an original BIN template, copies untouched records exactly, reconstructs the same shared variant catalog, accepts legacy local-only sprite tables, rebakes edited layers and rejects unsupported structural changes. Never overwrite game files and do not export the MAG-only default pose. Test synthetic XML/PNG/AVIF fixtures and edited/unedited native BIN round trips; do not commit game artwork or BIN samples.
- For new import/conversion tools, treat external input as untrusted; do not execute embedded scripts, trust arbitrary local paths, or silently overwrite the source. Keep import and export formats explicit.

## Testing and verification

Add focused regression coverage for changes, with synthetic rigs/fixtures so tests do not depend on private spritesheets, network access or a particular monster project. The standard build enables CTest and currently runs `animation_format` (the `mag_tests` executable), which produces interoperability, export and Windows smoke fixtures.

| Change | Required checks when available |
| --- | --- |
| Codec, persistence, transforms, keys, IK, mesh, dials, spring or rig logic | Extend core tests; test encode/decode round trips, old supported data, invalid input, numerically meaningful poses and unchanged authored keys. |
| UI commands, drag behavior, timeline, clip switches, relinking or history | Add to tests/editor_smoke.cpp where feasible; exercise the actual command/gesture, verify resulting data, undo/redo, selection/state and canceled behavior. Run Windows smoke and manually inspect interaction. |
| MA export | Add assertions in tests/ma_export_test.cpp, including bounds across clips, visible order, IK and source immutability as applicable. |
| PNG/GIF/MP4/audio | Exercise existing rendering/export/smoke fixtures, decoding or inspecting the resulting media; check geometry, alpha or background, FPS, duration and audio sync. CI additionally decodes GIF/PNG using pinned Pillow. |
| MAGX or Godot playback | Generate a BIN using mag_tests, run the headless Godot test against it and check for expected output / no parse or script errors. |
| Portable packaging/updater | Validate complete package, exact file contents/hashes, failure and rollback behavior; never bypass verification. |

Godot interoperability, using an installed Godot 4.4.1 Windows console executable (substitute its actual path):

```powershell
Copy-Item MonsterAnimatorG.gd tests/godot/MonsterAnimatorG.gd -Force
$fixture = Resolve-Path build/interop.bin
$godot = 'C:\Path\To\Godot_v4.4.1-stable_win64_console.exe'
& $godot --headless --path tests/godot --quit-after 300 --script test.gd -- $fixture
```

CI removes the generated .godot cache before this standalone preload test. Ensure exit code 0 and `MAG_INTEROP_OK` in the output, with no `SCRIPT ERROR` or `Parse Error`. Do not commit the copied runtime or Godot cache from tests/godot.

For manual Windows validation, prioritize this end-to-end flow if the change affects it: New → import PNG → crop/rename/place parts → bind bones → default pose → animate a clip with keys/easing/dial/IK → scrub/play → save BIN → reopen → undo/redo → clean preview → export. Recheck a second clip linked to the same rig. For UI fixes, inspect at realistic window sizes; passing a compile is not proof that a control is visible or works.

If a test fails, inspect the first meaningful error, fix its root cause and rerun. Never remove tests, weaken assertions, disable warnings or claim an unavailable test passed just to get green CI. Report specifically which tests ran and which were blocked by platform, toolchain, network or other limitations.

## CI, releases and update safety

- `.github/workflows/build.yml` runs on Windows Server 2022. It triggers on main pushes (excluding generated ZIP/checksum/update-only pushes), PRs targeting main and manual dispatch. It formats with pinned clang-format 18.1.8, builds Release x64 using Ninja Multi-Config and caches pinned native dependency source/build directories and Ninja logs under an exact compiler, runner image and CMake configuration key. Cache hits may configure FetchContent offline; explicit editor/core outputs are always fresh and all verification steps still run. It runs CTest and native smoke tests, validates exports, and verifies Godot 4.4.1 with a checked download hash.
- It installs/packages exactly `MonsterAnimatorG.exe`, `MonsterAnimatorG.gd` and `MonsterAnimatorGUpdater.exe` at the portable ZIP root. It verifies installed/extracted bytes, scans with Microsoft Defender, computes SHA-256, attests build provenance and uploads the `MonsterAnimatorG` Actions artifact.
- Main-branch publication is performed by the workflow, not by hand. It checks that main has not advanced, stages generated outputs and formatted sources, verifies the actual staged Git blobs, then commits/pushes with a [skip ci] message. A docs-only main push can still start this workflow.
- Do not hand-edit or regenerate committed `MonsterAnimatorG.zip`, `MonsterAnimatorG.zip.sha256`, `update/MonsterAnimatorG.exe`, `update/MonsterAnimatorG.gd`, `update/MonsterAnimatorGUpdater.exe` or `update/manifest.txt` as a workaround for a failing build. Modify the source runtime at the repository root. Let verified CI publish the distribution.
- The updater manifest is `MAGUPDATE1` followed by three SHA-256 hashes in EXE, GDScript, updater EXE order. The updater uses a fixed HTTPS origin, bounded downloads, staging, checksum verification and rollback; preserve those guarantees, avoid arbitrary-provided URLs, shells, elevation and unverified execution.
- Preserve .gitattributes byte-exact handling of update/ and the ZIP; newline conversion can invalidate downloaded hashes. Keep action/dependency pins, minimal permissions, integrity verification and provenance checks. Do not use tokens in logs or commits.
- For local testing of the portable install (Windows): `cmake --install build --config Release --prefix dist --component editor`. Keep the three installed files together; test on a clean folder before touching publication.
- Review relevant workflow results after publishing code, where available. Do not describe the download as rebuilt or released until the corresponding workflow succeeds and the generated publication is confirmed.

## How to work on this repository

1. Read the requested task, current code and existing tests. Inspect the diff/status before modifying files; preserve unrelated work.
2. Identify all affected layers: portable core, native editor, file format, Godot runtime, exports, tests, README and packaging. Avoid changes outside the request, broad refactors and needless dependencies.
3. Implement the smallest complete behavior in the proper module. Add clear validation and error reporting. Prefer existing functions and data types, keep UI strings consistent, and avoid placeholders/stubs masquerading as working features.
4. Add/adjust regression tests, run applicable formatting and builds, and inspect behavior and generated output. On MSVC, resolve actual declaration/include/link errors and intentional numeric conversions; do not hide warnings with blanket suppression.
5. Update README.md for user-visible features, shortcuts, setup or format limitations; update AGENTS.md if architecture/build instructions changed. No need to bump the version or modify release metadata unless required for the task.
6. Review the final diff: no local builds, caches, secrets, private artwork, temporary audio files, generated test fixtures, accidental binaries or unrelated formatting. Respect .gitignore and existing generated distribution files.
7. Commit/publish only as requested and summarize changes, actual test evidence, compatibility impacts, and any remaining limitation. Never force-push, overwrite unrelated commits or mark unfinished work as complete.

The animator's existing work and a dependable Windows editor are more important than adding features quickly.

### Effects
Animation owns per-clip named emitters and tint tracks. src/project.cpp handles deterministic sampling, remapping and optional MFX1 metadata after SPR1. Keep Godot sampling and MA baked slot ordering aligned with the editor. Pose and Effects commands live in src/win/rig_tools.cpp.

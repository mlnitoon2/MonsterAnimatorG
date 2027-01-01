# MonsterAnimatorG

MonsterAnimatorG (MAG) is a Windows animation editor for creating 2D monster and character animations from spritesheets. Rig your artwork once, then bring it to life with bones, keyframes, expressions, dials, and music.

**[Download MonsterAnimatorG](https://github.com/mlnitoon2/MonsterAnimatorG/raw/refs/heads/main/MonsterAnimatorG.zip)**

## Getting started

1. Download the ZIP and extract **all** of its contents into a folder.
2. Open `MonsterAnimatorG.exe`.
3. Click **New** to start a project, or **Open BIN** to continue an existing one.
4. Use **Help → Check for updates** to check for a newer version.

Keep the extracted files together. You don't need Roblox Studio to animate in MAG.

## Import a Moho rig

Choose **File → Import Moho project…** (or drop a modern `.moho` / `.mohoproj` file onto the editor). Extract the project and its external PNG sprites first, keeping them in the same project folder or a nearby `Sprites/` subfolder. MAG looks for exact local image paths and then unique matching PNG filenames; missing or ambiguous filenames are reported instead of being substituted silently.

MAG flattens group and switch layers into normal editable sprites, preserves supported bone parenting, transforms, visibility, timing, one- and two-link IK targets, the main animation and regular actions, and creates a separate one-frame default pose. Reused PNGs occupy just one crop in a single transparent atlas, written beside the original project as `<name>_MAG_atlas.png` (with a unique suffix if needed). The original project and sprites are not modified. Use **Save BIN** to save the converted project and keep the atlas with it.

Declared Smart Bone Actions become named, keyable 0–100% dials, including transform offsets and switch-layer visibility intervals where supported. MAG uses the explicit Moho clockwise/counterclockwise action UUIDs (with a name-based fallback for older files); both directions are kept, and unused or unsupported actions remain editable dials with no effect. Controller-only bones are removed from the visible skeleton; artwork-bound, hierarchy-critical or constraint-linked bones are retained. Master actions propagate supported child-dial effects. MAG samples original driver rotations into dial keys in imported clips.

Target-only IK anchor bones become editable world-space pin tracks rather than extra skeleton bones. A bone tip without a matching child joint gets a generated endpoint. Independent root-bone targets use a one-link solve; supported two-link targets preserve animated coordinates and release keys. IK locks without an explicit target hold the sampled tip position approximately. A conversion report lists limitations before replacing the current workspace.

This is a best-effort modern image-layer import, not a full Moho renderer: nonlinear smart-bone curves, overlapping/nested switch actions, masks, vectors, arbitrary meshes/flexi weights, advanced bone constraints, camera animation, 3D, physics and layer effects can differ or be unsupported. Verify the rig in Default pose, test dials, and check imported clips before exporting. Legacy text/binary Anime Studio formats and non-PNG image layers are not supported.

## Faster Windows source builds

From an x64 Developer PowerShell for Visual Studio 2022 (C++ desktop tools, Windows SDK, CMake and Ninja installed):

```powershell
cmake -S . -B build-fast -G "Ninja Multi-Config" -DCMAKE_CONFIGURATION_TYPES=Release -DBUILD_TESTING=ON -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
cmake --build build-fast --config Release --parallel --target MonsterAnimatorG MonsterAnimatorGUpdater mag_tests
ctest --test-dir build-fast -C Release --output-on-failure
```

On later edits, run only the build command (CMake automatically regenerates when needed). Keep the build directory so unchanged translation units and third-party libraries are reused. The original Visual Studio generator remains supported; use a separate build directory when changing generators. Windows CI uses Ninja file-level parallelism and a toolchain/configuration-keyed dependency cache, without skipping tests, package verification or security scans. The AVIF decoder uses the same pinned AOM version, from its hash-verified release archive with mirrors rather than the unreliable Gitiles snapshot endpoint.

## Import a My Singing Monsters BIN

Use **File → Import My Singing Monsters BIN…**, **Open BIN**, or drag a supported game BIN onto the editor. MAG recognizes the source table instead of treating it as a MAGX file. The default Steam folder is:

```text
C:\Program Files (x86)\Steam\steamapps\common\My Singing Monsters\data
```

Select a BIN from `xml_bin`. MAG reads its named sources, finds the XML in the sibling `xml_resources` directory, and follows its `imagePath` (normally `gfx/monsters/*.png`). The Steam XML may still say PNG even when the installed image is AVIF: MAG prefers the matching AVIF, then falls back to PNG, including if the AVIF is unreadable or has incorrect dimensions. AVIF decoding is built into the Windows editor and preserves transparency; no separate Windows codec is needed. Other Steam libraries work when you select a BIN directly from their installation. For copied files, put the XML and AVIF/PNG beside the BIN or choose the missing resource in the prompt. Incorrect texture sizes display the XML's required dimensions and the selected dimensions before offering another file.

The importer preserves all named clips, including empty clips, independent stage sizes, source layer hierarchy, anchors, signed scales, rotations, opacity and artwork variants. The original sheet stays intact: rotated TexturePacker regions are corrected by sprite transforms and high-resolution/trim offsets are applied. A bone is reconstructed for each source layer with its actual parent; variants share that layer's bone. The importer samples the motion at 60 FPS, then fits sparse editable linear and custom Bezier curves. Each candidate is verified at every sampled frame (0.15 stage pixels per translation axis, 0.001 radians/scale/opacity per channel). Explicit holds, sudden changes, and artwork transitions are preserved; complex motion keeps as many keys as needed rather than forcing a smooth curve. Default pose is taken from the first frame of Idle (case-insensitive) when available, or the first available nonempty rig. Before converting any animation, MAG collects artwork variants from **all clips**. Matching uniquely named layers using the same atlas source get the union of their artwork and the same visibility-range dial, including artwork originally used only in a different clip and static variants that never changed within one animation. The Idle/default-pose state defines the common zero position when available; each animation keeps independent dial keys and its own layer pivot. An absent layer cannot receive a dial, and ambiguously named or different-atlas layers are not forcibly merged. The default pose includes every shared variant of its matching layers. Each clip retains its own rig definitions, so changing clips does not structurally reparent native layers. The importer also looks for planted foot/hand/anchor targets on compatible two-link chains and creates IK hold/release keys only when their original joint motion can be reproduced. Rooted or reversed limb hierarchies remain intact instead of being forcibly reparented. The import report shows transform-key reduction, shared dial groups, per-clip dial instances and inferred IK tracks. Save BIN as a **new MAGX project**, not over the game file.

This is an importer for the compact little-endian MSM BIN layout used by the tested Steam samples, not a game runtime or universal revision converter. RGB tints, custom blending and polygon atlas meshes are approximated or omitted, partial loop points become whole-clip loops, and the exact original IK/smart-bone setup cannot be recovered from baked data; automatic controls are heuristic, not a restoration of the original authoring rig. Missing sprite regions are reported and hidden rather than substituted. The original animation XML, spritesheet and BIN are never automatically changed.

### Export back to the game format

**File → Export My Singing Monsters BIN…** opens the original native BIN as a template (the last imported BIN is suggested). Choose a **new** output filename. Regular **Save BIN** still creates MAGX, preserving editable keys and controls; native export does not store the editor-only Default pose. Untouched native clips/layers are copied byte-for-byte. Changed layers write evaluated local transforms, scale, rotation, opacity and artwork switches at the edited sample times, including alternate artwork discovered in another clip of the same source atlas; supported IK, smart dials and springs are baked. Source layer IDs, XML paths, anchors, blend fields, unchanged tint/interpolation records and original loop offsets are preserved where possible. Existing stage sizes, clip names, layer hierarchy, sprite bindings and atlas crops must remain intact. Meshes, new layers/clips, reordered artwork, multiple visible variants on one layer, per-sprite geometric offsets and changed crop geometry cannot be exported as native edits. Export rejects unsupported changes rather than guessing a new file layout. The original game file is never overwritten. Back up the original and test the exported copy in the game before replacing anything.

### Native BIN structure (observed Steam layout)

These files are compact little-endian records, not MAGX, XML, or a ZIP. The observed layout has no magic/version header:

- **Source table:** 32-bit count, aligned length-prefixed NUL-terminated XML filenames, 16-bit source IDs/dimensions and padding.
- **Clip table:** 32-bit count, then name, packed 16-bit stage width/height, floating-point loop offset in seconds (negative = no loop, zero = whole clip, positive = partial loop), centered flag and layer count.
- **Layer record:** name, type/blend fields, packed 16-bit parent and layer IDs (parent `0xffff` = root), source ID and logical dimensions, anchor X/Y, metadata string and key count. Native layers are front-to-back.
- **Key records:** an initial full transform followed by deltas at floating-point times in seconds. Position is local to the parent's top-left, scale and opacity are percentages, rotation is degrees. Individual transform channels use observed modes `0` (linear), `1` (hold), `255` (unchanged/unset). Sprite names switch the displayed atlas region; numbered variants can interpolate. Delta records can also include tint. Layers terminate with `0xffffffff`.
- **Separate atlas XML:** image path, atlas dimensions, named rectangles, trimmed offsets, rotation and high-resolution flags. Pixel data lives in the matching AVIF/PNG rather than the BIN or XML.

This is a reverse-engineered description of supported samples, not an official complete format specification. A native layer hierarchy is recoverable; missing original IK constraints, source rig control bones and smart actions are not. Re-exported edits are sampled, not a lossless reconstruction of original authoring curves. The game runtime is not part of the test suite.

Global squash/stretch skips unbound artwork and shadow-named components (case-insensitive). Shadow-only branches retain their original transforms and shared rig shadows are compensated in parent space; arbitrary shear is approximated because MAG poses do not contain a shear channel.

## Your first animation

### 1. Import your artwork

- Click **Import PNG** and choose your spritesheet.
- In the sprite sheet view, choose **Crop** and drag a rectangle around a single body part.
- To adjust existing artwork, select its sprite and choose **Sprites → Edit crop**. Drag a yellow edge or corner to expand or trim the selection. Each release saves one undoable change. Press **Esc** to finish. The pivot adjusts to keep overlapping sheet pixels in place across the animation. Drag away from the edges to redraw the rectangle.
- Repeat for the body, eyes, mouth, arms, legs, and any other parts you want to animate separately.
- Arrange the pieces on the canvas to assemble your character.
- Use the **Sprites** scene list to rename parts and change their drawing order with **Up**, **Down**, **To front**, and **To back**.

Use the **Stage** width and height controls and **Set size** to change your canvas size. The stage is your working area, not the size of your spritesheet.

> Tip: Give each part a clear name, such as Body, Left pupil, Right arm, or Shadow. It makes the timeline much easier to navigate.

### 2. Make a default pose

Before animating, arrange your character in a neutral, relaxed pose. Use **Default pose** to work on the rig's resting pose separately from your animation clips.

Save the project as a BIN with **Ctrl+S**. Keep your original PNG files nearby; if a texture goes missing, use **Assets → Relink selected texture**.

If a selected or automatically located PNG has different dimensions from the existing atlas, MAG displays the required and actual sizes. Choose **Resize image to required size** to resample the entire sheet, **Resize canvas only** to keep pixels at their original top-left coordinates (transparent padding or cropping on the right/bottom), **Choose another PNG**, or **Cancel**. Both repair options save a new PNG and automatically link it to the existing atlas; no source file, sprite crop, pivot, bone or animation key is overwritten. Use the repaired PNG in your exported game's original runtime texture location and save BIN to retain its editor-side path. If the layout itself changed, verify sprite crops after repairing. Required sizes are also shown in the Textures list.

### 3. Animate!

1. Choose the animation clip you want to work on.
2. Set its **Frames** and **FPS**, then click **Apply**. You can also use **+1 sec** to make it longer.
3. Select a sprite or bone at the first frame and arrange it how you want.
4. Move to a later frame on the timeline.
5. Move, rotate, or resize the selected part to create its next pose. Canvas edits create keyframes; use **Set key** when entering a pose through the inspector.
6. Press **K** to play your animation.

MAG creates the movement between your keyframes for you. You don't need to pose every frame individually.

For a musical animation, 24 FPS is a useful starting point. At that rate, 24 frames equal one second.

## Moving things around

Choose a tool from the mode dropdown near the top of the editor.

| Mode | When to use it |
| --- | --- |
| Pose | Normal posing, moving artwork and rotating limbs. |
| Move | Freely translate individual sprites or bones, especially eyes and mouths. |
| Rotate | Rotate the selected part. |
| Scale | Make the selected part larger or smaller. |
| Rig offsets | Adjust joint placement and rig proportions. |

You can also drag the handles around a selected part to resize or rotate it.

- **Ctrl-click or Shift-click** sprites to select multiple parts.
- Drag selected sprites together to move the group.
- Hold **Q** before dragging a bone to translate the selected joint without rotating it or changing the current tool. Hold **Shift** as well to lock an axis. Existing IK targets remain pinned.
- Hold **Shift** while moving to constrain movement horizontally or vertically.
- Hold **Shift** while resizing to preserve proportions, or while rotating to snap the angle.
- Hold **Ctrl** while dragging a resize handle to resize around the center.

Use the **Sprites only** or **Bones only** selection filter if you're having trouble selecting a particular object.

## Rigging with bones

Bones let you move connected body parts together instead of animating every sprite separately.

1. Open the **Bones** scene tab and choose **Add bone**.
2. Click on the canvas where the joint should be, such as a shoulder or hip.
3. With auto-connect enabled, create the next joint to form a chain. Ctrl-click to start an independent root.
4. Select a sprite and choose its bone using **Attach to bone** in the inspector.
5. Return to the **Pose** tool and test the rig.

For example, an arm might have a shoulder, elbow, and wrist. Attaching the upper arm, forearm, and hand to their respective bones lets you animate them together while still posing each joint.

Use **Move** for small independent movements, such as a pupil looking left or a mouth moving upward. Use **Unbind** if a sprite is attached to the wrong bone.

### IK and planted feet

IK helps you position the end of a limb without manually rotating every joint.

- Build a connected limb with a shoulder or hip, elbow or knee, and hand or foot.
- Select the end joint and use **Pin foot / IK**, or use the **IK target** tool.
- Drag the gold target to position the limb.
- Use **Release IK** when you no longer want the target to control that limb.

This is particularly useful for keeping a monster's feet on the ground while its body bounces.

## Expressions and action dials

Dials are sliders that control one or more parts of your character. They're useful for blinking, opening mouths, waving fins, moving a crank, or changing an expression.

### Pick one random target per blink

Select multiple sprites, choose **Hide sprite** or **Show sprite**, and name the dial `Blink [Random]`. The trailing space and bracketed suffix enable random selection. Key 0%, 100%, then 0%. The 100% key's frame picks one target for the approach, hold and release. Another 100% key makes a new draw, which can repeat. Scrubbing, replay and export use the same choices. For a full-strength blink on adjacent frames, leave the first key held until the next desired draw.

### Make a simple movement dial

1. Select the sprite or bone you want to control.
2. Open the **Dials** inspector.
3. Enter a name for your dial, such as **Fin wave**.
4. Choose **Transform offsets**.
5. Enter the movement you want at full strength. For example, a rotation of 20 degrees, or a height multiplier of 0.5.
6. Click **New dial**.
7. Move the slider between 0% and 100% to test the action.

To control additional parts with the same dial, select the next part, choose its settings, and click **Link selected**.

For a blinking dial, you could use **Show sprite** for an eyelid and **Hide sprite** for an open eye. For several mouth drawings, try **Visible interval** or **Sprite sequence** to switch between them at different dial values.

| Dial option | What it does |
| --- | --- |
| Transform offsets | Moves, rotates, stretches, or fades a part. |
| Capture poses | Creates an action from two poses you've already made. |
| Show sprite / Hide sprite | Reveals or hides artwork. |
| Visible interval | Shows artwork only within a chosen percentage range. |
| Sprite sequence | Cycles through selected sprite variants. |

### Animate your dials

Move to a frame and adjust the dial slider. Releasing the slider saves its value at that frame. Move to another frame and change the value again to animate the action.

For example, a quick blink can go from 0% to 100% and back to 0% within a few frames.

The **Global squash/stretch** slider is also available for adding bounce to the entire character. 100% is its normal size.

## Working with the timeline

Use **Show tracks** or **View → Toggle dope sheet** to see individual sprite, bone, and dial tracks. The diamonds are keyframes.

- Click a keyframe to select it.
- Drag a selected keyframe to change its timing.
- Ctrl-click or Shift-click to select separate keyframes, even on different tracks and frames.
- Hold Ctrl or Shift and drag across the timeline to add a group of keys to the selection.
- Drag selected keys together to move them without changing their spacing.
- Use the **All** row to work with multiple tracks at once.
- Use **Fit time** to see the full animation.

**Copy key** copies the current frame. **Copy track** copies a whole track. **Copy range** in the timeline copies the selected range or group of keys. Move the playhead to your destination before pasting.

### Easing

Open the **Easing** inspector to change how a movement travels between keyframes. Linear motion moves at a constant rate; smooth easing accelerates and slows down. Hold keeps a pose until the next key, which is useful for switching drawings.

Try smooth easing for body bounces and hold transitions for mouth or eye sprite swaps.

## Music and animation clips

Use **File → Import audio** to load reference music. The waveform helps you line up movements and expressions with the beat. The **Setup** inspector contains audio and workspace settings, including BPM. The authored timeline uses 120 BPM as its baseline. Setting BPM to 60 plays at half speed, 120 at normal speed and 180 at 1.5x. The preview speed dropdown applies an additional multiplier. Beat snap uses the authored beat spacing (one beat every half-second of authored frames), and the waveform and audio seek position follow the tempo-scaled preview time. Import reference audio at the target BPM; it plays at its original speed when the preview speed dropdown is 1x. Non-1x dropdown settings mute reference audio. Saved frame counts, FPS, keys and export timing are unchanged, so a game can independently apply its island tempo.

Keep different animations in separate clips within one project. For example:

- **idle** — the monster's normal repeating movement.
- **mute** — its movement while not singing.
- **1_1** — a musical performance.
- **1_2** — an alternate musical performance.

Use **New clip** to start another animation and **Clone clip** to reuse an existing one. Turn on **Loop** for clips you want to repeat when previewing.

## Saving and exporting

Open **File > Export...** or the **Export...** button in the Clip panel to choose a format and its settings. Save BIN and Export to MA also remain directly available for editing and Roblox workflows.

| Option | Use it for |
| --- | --- |
| Save BIN | Your editable project. Keep this as your main working file. |
| Export to MA | Transfer the current animation into Roblox Monster Animator. |
| Export animated GIF | Share a quick animation preview. |
| Export MP4 video | Share the current clip as a compact H.264 video. |
| Export Frame | Save only the current frame as a transparent PNG at the stage resolution. |
| Export PNG sequence | Export individual transparent frames for editing or compositing elsewhere. |

The Export dialog offers Native, 360p, 480p, 720p, 1080p, 1440p (2K/QHD) and 2160p (4K/UHD) resolution choices for images and video. Presets fit the canvas into the chosen resolution while preserving its aspect ratio, including portrait projects. PNG output stays transparent; GIF has its own loop checkbox.

MP4 uses Windows H.264 encoding, with Compact (default), Balanced and High bitrate targets and an estimated file size. It keeps the clip's original FPS, exports one pass with a white background, and optionally includes imported WAV, MP3 or OGG audio as synchronized 96 kbps AAC. Native video is limited to the 4K bounding box; small or odd-sized videos are padded for codec compatibility. Higher resolutions and frame rates depend on the available Windows encoder. No FFmpeg installation is needed.

For **Export to MA**, enter the Roblox image asset ID for your spritesheet. The export is copied to your clipboard, ready to import into Monster Animator. Clipping guides are baked into pixel-aligned atlas crops at the chosen atlas scale. Rotated cuts use a limited number of non-overlapping strips; the edge is conservative and can be stepped at low texture resolutions. The same clipped layers are retained across clips, with unused pieces transparent. Re-export all clips for a rig together when updating an older clipped export.

Some complex bends or sheared artwork may look different in MA, so check the imported animation before using it. Keep your original BIN so you can make changes without losing your rig.

Use **Clean preview** to see your animation without editing handles or bones before exporting.

## Useful keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+S | Save BIN |
| Ctrl+O | Open BIN |
| Ctrl+N | New project |
| Ctrl+Z / Ctrl+Y | Undo / Redo |
| K | Play / pause |
| V | Pose tool |
| Shift+K | Set key |
| Left / Right | Previous / next frame |
| Ctrl+C | Copy key |
| Ctrl+Shift+C | Copy track |
| Ctrl+V | Paste |
| Ctrl+D | Duplicate sprite |
| Ctrl+T | Add one second |
| Ctrl+Up / Down | Move sprite forward / backward |
| F | Fit views |

You can change shortcuts under **Edit → Keyboard shortcuts**.

## Having trouble?

| Problem | Try this |
| --- | --- |
| A sprite is missing | Check its opacity, visibility, and texture. Relink the PNG if necessary. |
| The wrong object gets selected | Switch to Sprites only or Bones only. |
| A joint rotates instead of moving | Switch to Move mode. |
| A limb doesn't follow the body | Check its bone parent and sprite attachment. |
| The animation jumps or looks stiff | Check your keyframes and easing. |
| The timeline is too crowded | Fit time, zoom the timeline, or scroll through the tracks. |
| A GIF takes a while to export | Use the export progress window; cancel if needed. |
| An exported MA animation looks different | Check the asset ID, bounds, and any complex bends or squash/stretch. |

**Most importantly: save often, start with a simple rig, and animate in small steps.** A few well-placed keyframes can make a character feel more alive than dozens of unnecessary ones.

Spring physics is a persistent, non-destructive bone constraint. Open **Effects → Spring physics** to add, edit or remove it, including in the one-frame default pose. Preview and Godot playback evaluate derived motion without overwriting authored keys; BIN saves the settings, and MA export samples the resulting motion. Older MAGX v10 files without constraints still open; files with SPR1 require the updated editor/runtime.

Spring physics has a **Motion preset** dropdown with Leaf, Antenna, Ear, Tail, Hair / tuft, Feather, Tentacle / vine, Loose limb, Dangling accessory and Heavy / stiff part options. Presets fill stiffness, damping and maximum swing while preserving the rig's virtual tip length and direction. All values remain editable.

## Bone particles and animated sprite color

1. Crop a sprite such as a steam puff. Set its pivot to the point that should sit on the vent. Hide the original sprite if you only want to see its emitted copies.
2. Select the vent bone and click **Particles** in Pose or **Effects → Bone particles**. Pick the source sprite and a Steam, Smoke, Sparks, Bubbles or Splash template. Edit rate, lifetime, speed, angle, spread, gravity, start/end scale, spin and opacity. Click Apply, then scrub or play. Reopen the dialog to edit or remove the emitter.
3. To change color, select the source sprite at any frame and click **Color** in Pose. Choose RGB and confirm to insert or overwrite a color key. The button shows the evaluated hex value and says Key on keyed frames. **Effects → Delete color key** removes the current key. White (255,255,255) preserves the artwork. Tint multiplies texture RGB independently of opacity. Colors interpolate linearly from implicit white at frame zero and hold after the last key. Key white explicitly to delay or reset a change.

Each clip has independent settings. Clone a clip to reuse them. Each bone can have one emitter, up to 32 per clip and 256 simultaneous particles per emitter. Emission is continuous and prewarmed. Particles follow the current bone transform, fade with age, draw above the rig and use the source crop, pivot and animated color even when hidden. They ignore source mesh and pose transforms. Scrubbing and looping restart at the same deterministic sample. Color keys are separate from pose keys and do not move with pose selections.

Older MAGX v10 projects still load. Projects using these effects include optional MFX1 metadata and require an updated editor and Godot player. Native MSM BIN export does not carry these effects.

### MA v3 renderer changes

Regular sprite rest poses and keyframes now carry RGB bytes in `color`. Apply after sampling, including when reusing a pooled image. For old data default to white.

```lua
local rgb = pose.color or {255, 255, 255}
imageLabel.ImageColor3 = Color3.fromRGB(rgb[1], rgb[2], rgb[3])
```

Each particle slot is a separate sprite layer marked `"particle":true` with ordinary atlas crops, zIndex, world-space poses and transparency. Render once like any other sprite. No emitter simulation is required in Roblox. Sample particle keys discretely at the clip FPS to avoid interpolating across respawns. More particles increase JSON size and layer count.

### Timeline and workspace shortcuts

- Press **Ctrl+G** or click the current frame number. Type a one-based frame number and press **Enter** to jump or **Esc** to cancel. Change Go to frame under Edit → Keyboard shortcuts.
- **Prev key** and **Next key** visit both pose and color keys on the selected sprite. Small color swatches below the pose diamonds mark independent color keys. The dark timeline slider also indicates key positions.
- Select multiple sprites with Ctrl or Shift to set a shared color in one undoable edit. **Clear color key** removes only the selected sprites' color keys on this frame. **Effects → Key white** inserts white to end a tint without removing earlier keys.
- Look for **FX** in the Bones list to find emitters. The Pose and Bones inspectors both provide particle and spring controls.
- Press **Enter** to apply a sprite, bone or clip name, or BPM. Hiding tracks clears the timeline selection so edits cannot silently affect an invisible range.

# Majic Event Layout in Unreal

The MajicTruss plugin reads and writes the shared Majic Event Layout file (the same file
Blender and Fusion use, format in `majic-layout-format/docs/FORMAT.md`).

## Use

1. Place a **Majic Event Layout** actor (`AMajicEventLayoutActor`) in the level.
2. In its Details panel press **Import Event Layout** and pick a file. Every stage, truss,
   drape, MBP wall and video wall in the file is built in one go, each with its name, position and rotation.
   Supported light mounts are built after truss.
3. Press **Export Event Layout** to write the level's stages, trusses, drapes, MBP walls and video walls to a
   file. Item types Unreal does not build (and control drapes) already in that file are kept.

Both are also callable from Blueprint or C++ as `ImportLayoutFile` / `ExportLayoutFile`.

Importing again skips items whose id is already in the level. Every built actor carries a
`MajicLayoutStamp` component with the item id and the params from the file, so export writes the
same ids back and keeps fields Unreal cannot show. Changes you make to an actor (size, heights,
rails, panels) are read live on export.

Export removes an item from the file only when this level has had it and you have since deleted
it. The list of items the level has had is saved on the Event Layout actor, so **save the level**
after importing or exporting. If part of the level is not loaded or shown, nothing is removed. A duplicated actor gets its own id on export. For straight runs and
rectangles, the exported height is the height setting plus how far the actor was moved off the
floor, and a file with no height builds on the floor.

## Placement

The file's floor is x to house right, y away from the audience. The Unreal actors are authored
with their front toward -Y, so the world puts the audience at +Y: world X = x, world Y = -y, and
every actor is turned 180 degrees (yaw = 180 - rotation). A column index that counts left to right in
the file therefore counts right to left in the actor; the importer flips stage columns, MBP
columns and end caps, and swaps left and right rails and steps.

An item's position is its origin point: the front-left corner of the footprint for stage and
truss, the footprint centre for a tower, the left end of the run for a drape and the left end of
a wall.

### Imported lights

The importer uses the same light actors and fixture Blueprints as manual light
placement. It mirrors the event Y axis and converts meters to centimeters, then
places the actor at the recorded clamp bore center. Local X follows the signed
chord direction and local Z points away from the chord. A matching truss ID
attaches the light so it follows the truss. Without a match, the light keeps
the recorded world pose.

Floor uplights use `floor_light` records. Unreal places the light at `floor_point_m`,
mirrors Y and `yaw_deg`, and keeps the fixture separate from the truss.

**Event Layout → Lighting → Layout Light Assets** maps stable fixture keys to
Unreal Blueprints and optional mount offsets, rotations, and scales. Aura,
Axiom, Lustr, Outpost Ranger, and Skybox have default Blueprint mappings. Add a fixture Blueprint for
`shape-shifter`, `leko`, or `source-4` to enable those fixtures. Use
`half-cheese-burger` to map a standalone clamp Blueprint. The importer reports
unmapped entries and continues. Tune the fit with the placement controls on an
imported light, then put the same adjustments in its mapping for future imports.

The same mappings select the Unreal DMX fixture type and mode. Aura Standard,
Axiom Basic, Lustr Direct and the existing Outpost Ranger 9 Channel Mode have defaults.
Each new mapped light gets its own patch in the first contiguous block that fits
its mode within the configured local universes of **Layout DMX Library**.
If the library already holds a patch for that light's layout ID, fixture type and
mode (for example from an import into another level), the import reuses it.
For Skybox, configure a matching fixture type and mode in the library
to enable automatic patching. Missing profiles or available space are reported
with the import results. Save the level and DMX library to keep the assignments.

Reimporting the same ID updates the actor's pose and preserves any patch already
assigned to it, including a manual assignment. Give a replacement model a new
ID. Both kinds of light records remain in the JSON on Unreal export. The export
does not write changes to imported lights back into those records.

### Shapeshifter sections

`BP_MovingMatrix` drives its seven sections from the Shapeshifter C1 79 channel mode.
Channel 11 is the master dimmer, 10 the shutter (closed below 24, strobe to 229, open from 230),
9 the random strobe and 8 the color function. The center uses 26-31 (red, green, blue, function,
dimmer). Outer section n starts at 32 + 8(n-1): pan, tilt, red, green, blue, function, dimmer.
Each section has its own visible cone and casts shadows (the head itself does not). Outer sections move 18 degrees each way. Strobe and color cycle speeds are estimates; turn on
Realtime in the viewport to see them.

Channel 17 (PositionEffect) moves the outer sections: 8-69 flower, 70-131 wave, 132-193 circle,
194-255 swirl. Channel 18 sets the speed (stopped below 4). While an effect is on it replaces the
section pan and tilt faders. These patterns are our own; a real light runs its factory macros for
the same values.

Not modelled: channel 5 (on the real light it must be 128-187 for sections to move on their own),
channels 6-7, the effect crossfade (19), the other preset macros (14-16, 20-22) and the indigo
highlighter.

## What does not carry over

| Item | Limit |
|---|---|
| Stage heights | The file's 20 in deck uses Unreal's "24 in" preset, and back again on export. 27.5 in uses "27 in". |
| Stage steps | Unreal has only the Stage Right steps (black carpet is noted and ignored) and always puts the stairs on the last row (the back), not the front row. |
| Stage skirt | `skirt: true` turns on Unreal's automatic skirt and turns off its debug single skirt. |
| Truss | T-top towers are built as plain towers. Rectangles take `length_bays`/`width_bays` (center support lines, 1 to 20 each); lights snap to any run, including the center runs (see free light mounting in the truss actor). |
| Drape | Control drapes are skipped (and kept in the file); height is clamped to 6 to 18.33 ft. |
| MBP | Custom panels have no web style and are left out on export. Rows other than 3 ft high are not supported by the importer. |
| Video wall | InfiLED DB2.6 only. A ground wall always stands on the floor; a flown wall keeps its bottom height. |

## Tests

Headless, from the project folder:

```
UnrealEditor-Cmd.exe UnrealTruss.uproject -ExecCmds="Automation RunTests Majic.EventLayout; Quit" -unattended -nullrhi
```

`Majic.EventLayout.Parse`, `.Merge`, `.Placement` and `.Actors` check reading, writing, merging,
the placement maths, and a full import then export in the editor world.
`.LightMounts` checks truss and floor fixture import, exact poses, attachment,
DMX allocation, and patch reuse on reimport. Pass `-MajicLightLayoutSample=...` to also verify a Blender
export containing mapped lights and their truss.

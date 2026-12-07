# Video walls in the Unreal Event Layout (approved 2026-12-07)

**Why:** Carl starts layouts in Fusion for measured drawings and needs the same video walls in Unreal without rebuilding them.

**Goal:** `AMajicEventLayoutActor` imports and exports `video_wall` items as `AVideoWallActor`, at the same left front corner and rotation as Fusion and Blender. Format: `majic-layout-format/docs/FORMAT.md`, section `video_wall`.

**Non-goals:** new meshes, docking locks, video content, other panel models. Nothing pushed.

**Approaches:** a fifth type on the existing layout actor (chosen; reuses its buttons, ids, merge and placement) versus a separate importer (duplicates all of that).

**Decided:**
- All wall settings carry across: columns, rows, ground/flown, tower spacing, H-tubes, right-edge tower. Flown walls hang at `bottom_height_ft`.
- H-tubes match Fusion and Blender: one only where neighbouring towers are 1000 or 1500 mm apart, in that length.
- Work goes on the `layouts` branch.

**Must be verified, not assumed:** which way the Unreal wall meshes face.

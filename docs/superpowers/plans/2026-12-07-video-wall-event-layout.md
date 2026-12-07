# Unreal Video Wall Event Layout Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The Event Layout actor imports and exports video walls.

**Architecture:** Extend `MajicEventLayoutActor.cpp` the way MBP walls are handled; one rule change in `VideoWallActor.cpp`.

**Tech Stack:** UE 5.8 C++, automation tests.

**Spec:** `docs/superpowers/specs/2026-12-07-video-wall-event-layout-design.md`

## Global Constraints
- Paths below are under `Plugins/MajicTruss/Source/MajicTrussRuntime/`.
- Item type `video_wall`, id prefix `video_wall`. Params and defaults exactly as in FORMAT.md; `support_spacing` is the string "1.0" or "1.5".
- Preserve params this plugin does not use (start from the stamped params on export).
- Build with the editor closed: `"C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" UnrealTrussEditor Win64 Development -Project="C:\Users\Carl\unreal-truss\UnrealTruss.uproject" -WaitMutex`
- Test: `UnrealEditor-Cmd.exe UnrealTruss.uproject -ExecCmds="Automation RunTests Majic; Quit" -unattended -nullrhi`
- Commit on `layouts`, only the files named here. Do not push.

## Review Focus
- A file with another panel model: that item fails with a message, the rest import.
- Importing twice adds nothing; a duplicated actor exports with its own id; a deleted one leaves the file.
- A level that never held a video wall must not remove the file's video walls on export.
- A hand-changed `PanelWidthCm` or `bCenterOnActor` must not shift the exported corner.
- A ground wall lifted off the floor exports on the floor with a note.

---

### Task 1: H-tube rule

**Files:** Modify `Private/VideoWallActor.cpp` (`BuildHTubeRuns`); test in `Private/Tests/MajicEventLayoutTests.cpp`.

- [ ] **Step 1:** Test `Majic.VideoWall.HTubes`: in a `FScopedLayoutTestWorld`, spawn a wall with `Columns=4, Rows=2, SupportSpacing=OnePointFiveMeters, bAddRightEdgeTower=true`, rebuild, and assert every component named `VideoWall_HTubeOuter_*` has 1 instance (today 2). With `Columns=5` (towers 0/150/250) assert 2, the second at the 1000 mm offsets.
- [ ] **Step 2:** Build and run; it fails.
- [ ] **Step 3:** Per gap: skip unless the span is 100 or 150 cm (tolerance 0.1); choose the assembly and inner-part offsets from that span rather than `SupportSpacing`.
- [ ] **Step 4:** Build and run; it passes. Commit.

### Task 2: Import and export

**Files:** Modify `Private/MajicEventLayoutActor.cpp`, `Public/MajicEventLayoutActor.h` (comments), `docs/majic-event-layout.md`; tests as above.

**Interfaces (in the anonymous namespace):**
```cpp
bool ApplyVideoWall(AVideoWallActor& Actor, const FObj& Params, TArray<FString>& Notes, FString& OutError);
FObj ReadVideoWall(const AVideoWallActor& Actor, const FObj& Stamped);
FVector VideoWallOrigin(AVideoWallActor& Actor); // local: the corner the audience sees as bottom-left, front face, Z 0
```

- [ ] **Step 1: Find the facing.** In a test, spawn a default ground wall and log the local bounds of the panel components and of `VideoWall_SupportSky_*`. Supports toward +Y means the front is -Y like the other actors: origin X = panel max X, Y = panel min Y, standard `ActorTransformForOrigin`. Supports toward -Y means the front is +Y: origin X = panel min X, Y = panel max Y, add 180 degrees on import and subtract it on export. Record which in a code comment.
- [ ] **Step 2: Failing test** `Majic.EventLayout.VideoWall`: write a file with a ground wall (4x2, x 10, y 20, rotation 90), a flown wall (5x2, bottom 8 ft), a `model: "DB3.9"` wall and one unknown item. Import and assert: two `AVideoWallActor`s with matching columns, rows, mode, spacing, flags; the world position of each wall's origin is (x*30.48, -y*30.48) within 0.5 cm; the flown wall's lowest panel is at 243.84 cm within 0.5; panels sit on the far side of the front face from the audience (+Y world at rotation 0); the bad model is reported. Import again: still two. Export and assert both items round-trip within 0.001 ft, and the other items are unchanged.
- [ ] **Step 3:** Build and run; it fails.
- [ ] **Step 4:** Implement. Set actor properties, then `RebuildVideoWall()`. After the transform, set actor Z: flown `bottom_height_ft * 30.48 - lowest panel local Z`, ground 0; export inverts this. Reject vendor other than InfiLED or model other than DB2.6.
- [ ] **Step 5:** Add `AVideoWallActor` everywhere `AMBPWallActor` is listed: the import dispatch, `ExportActors`, the `Replaced` set, `RememberItems`, `MayHaveUnseenActors`.
- [ ] **Step 6:** Build and run all `Majic` tests; they pass. Commit.

### Task 3: Check against Fusion

- [ ] **Step 1:** Export a moved, rotated ground wall and a flown wall from Fusion.
- [ ] **Step 2:** With the editor open, import the file (Unreal MCP). Compare panel bounds with Fusion's, within 1 cm, and screenshot the front and back.
- [ ] **Step 3:** Carl imports the same file and confirms position and facing.

# Shapeshifter Segments Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The seven sections of `BP_MovingMatrix` take their own color and light from DMX, and the outer six tilt on their own pivots.

**Architecture:** A pure decoder turns channel values into seven section states. A component in `MajicTrussRuntime` applies those states to pivots, spotlights and lens materials. `ALightFixtureActor` forwards the DMX values it already receives.

**Tech Stack:** UE 5.8 C++, DMXRuntime, unreal-mcp for Blueprint and asset edits.

**Spec:** `docs/superpowers/specs/2026-12-08-shapeshifter-segments-design.md`

## Global Constraints

- Profile "Mode 1", 79 channels. Channels are 1-based within the fixture.
- Master dimmer 11. Center: R/G/B 26/27/28, dimmer 30. Outer section n (1-6), base `32 + 8*(n-1)`: pan +0, tilt +1, R +2, G +3, B +4, dimmer +6 (+5 ignored).
- Section range ±30° by default, editable in the Blueprint. Center never moves.
- Sections 1-6 run counter-clockwise seen from the front, starting top right.
- Out of scope: strobe/shutter, effects, macros, color mix and zone modes, speed, base lights.
- Do not touch Black Pipe files or hunks. Commit only when Carl asks.
- Build with the editor closed: `& "C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat" UnrealTrussEditor Win64 Development -Project="C:\Users\Carl\unreal-truss\UnrealTruss.uproject" -WaitMutex`

## Review Focus

- A newly imported light with no DMX yet: sections sit straight, not at the end of travel.
- A light on a different mode or profile that has the component: it does nothing and does not crash.
- Level reopen or construction rerun: no duplicate spotlights.
- Patch reassigned or removed: sections follow the new patch only.
- Other fixtures (Aura, Axiom) behave exactly as before.

---

### Task 1: Channel decoder

**Files:**
- Create: `Plugins/MajicTruss/Source/MajicTrussRuntime/Public/ShapeshifterSegments.h`
- Create: `Plugins/MajicTruss/Source/MajicTrussRuntime/Private/ShapeshifterSegments.cpp`
- Test: `Plugins/MajicTruss/Source/MajicTrussRuntime/Private/Tests/ShapeshifterSegmentsTests.cpp`

**Produces:**
```cpp
struct FShapeshifterSection { float Pan = 0.f; float Tilt = 0.f; FLinearColor Color = FLinearColor::Black; float Dimmer = 0.f; };
struct FShapeshifterState { FShapeshifterSection Sections[7]; }; // 0 = center, 1-6 = outer
// ByChannel holds 0..1 values keyed by a function's first channel.
FShapeshifterState DecodeShapeshifter(const TMap<int32, float>& ByChannel, float RangeDegrees);
```

- [ ] **Step 1: Write the failing test** `Majic.Shapeshifter.Decode`, with the same flags as `Majic.EventLayout.Parse`. For each n in 1..6, set only that section's channels (pan 1.0, tilt 0.0, R 1.0, dimmer 0.5) and channel 11 = 0.5, with range 30. Assert section n has Pan 30, Tilt -30, Color red, Dimmer 0.25, and every other section has Pan 0, Tilt 0, Dimmer 0. Then assert an empty map gives all zeros, and channels 26/30/11 = 1 make section 0 red at Dimmer 1 with Pan/Tilt 0.
- [ ] **Step 2: Build.** Expected: fails, `DecodeShapeshifter` not defined.
- [ ] **Step 3: Implement.** Missing pan/tilt counts as 0.5 (straight). Missing color or dimmer counts as 0. Section dimmer = own dimmer × channel 11.
- [ ] **Step 4: Build, then run** `UnrealEditor-Cmd.exe UnrealTruss.uproject -ExecCmds="Automation RunTests Majic.Shapeshifter; Quit" -unattended -nullrhi`. Expected: PASS.

### Task 2: Driver component and DMX forwarding

**Files:**
- Modify: the three files from Task 1
- Modify: `Plugins/MajicTruss/Source/MajicTrussRuntime/Private/LightFixtureActor.cpp` (`PushDMXValuesToSpawnedFixture`)

**Consumes:** `DecodeShapeshifter`.

**Produces:** `UShapeshifterSegmentsComponent : UActorComponent` (BlueprintSpawnableComponent) with
`void ApplyDMX(UDMXEntityFixturePatch* Patch, const FDMXNormalizedAttributeValueMap& Values);`
and editable `float SectionRangeDegrees = 30`, `float SectionIntensityMax = 300`, `float SectionDistanceMax = 1000`, `float BeamAngle = 25`, `FRotator BeamRotation`, `int32 LensMaterialSlot = 0`, `UMaterialInterface* LensMaterial`.

It finds the owner's scene components by name: `SectionCenter`, `SectionPivot1`..`SectionPivot6`.

- [ ] **Step 1: Write the failing test** `Majic.Shapeshifter.Apply`: spawn an actor with those seven scene components and the driver, make a transient fixture type whose mode has one function per channel in Global Constraints, patch it, and call `ApplyDMX` with section 2 at pan 1, R 1, dimmer 1, channel 11 = 1. Assert pivot 2 turned 30°, the others did not, its spotlight is red with intensity 300, and a second call leaves exactly 7 spotlights. Then call it with a patch whose mode has one channel and assert nothing changes.
- [ ] **Step 2: Build.** Expected: fails, class not defined.
- [ ] **Step 3: Implement.** Build `ByChannel` from `Patch->GetActiveMode()->Functions` (`Channel`, `Attribute`) looked up in `Values.Map`. Ignore modes whose last channel is not 79. Create one transient spotlight and one dynamic lens material per section, once. Pan is yaw and tilt is pitch, added to the pivot's authored rotation. Hide the owner's `Fixture SpotLight`. In play, also bind the owner's `UDMXComponent::OnFixturePatchReceived`.
- [ ] **Step 4: Forward** from `ALightFixtureActor::PushDMXValuesToSpawnedFixture` to the spawned actor's driver, if it has one, passing `BoundFixturePatch`.
- [ ] **Step 5: Build and run** `Majic.Shapeshifter` and `Majic.EventLayout`. Expected: all PASS.

### Task 3: Blueprint pivots and visual check

**Files:**
- Modify: `Content/Majic_Gear/Lighting/BP_MovingMatrix.uasset` (copy it to the scratchpad first)
- Create: `Content/Majic_Gear/Lighting/M_ShapeshifterLens.uasset`

**Consumes:** the component names and properties from Task 2.

Section centers in mesh space (Y = -3.49 for all):

| Mesh | X | Z |
|---|---|---|
| Inner_Lights | -80.67 | 13.43 |
| Outer_Ring | -72.55 | 25.51 |
| Outer_Ring__1_ | -88.60 | 25.58 |
| Outer_Ring__2_ | -93.92 | 13.55 |
| Outer_Ring__3_ | -88.79 | 1.35 |
| Outer_Ring__4_ | -72.74 | 1.29 |
| Outer_Ring__5_ | -67.42 | 13.32 |

- [ ] **Step 1:** List the Blueprint's components and find the one using each mesh above.
- [ ] **Step 2:** Look at the head from the front and number the outer meshes counter-clockwise from the top right.
- [ ] **Step 3:** Add `SectionCenter` and `SectionPivot1..6` under `Housing`, each at (mesh component location + center above). Parent each mesh to its pivot at location (mesh component location − pivot location), so nothing moves visually.
- [ ] **Step 4:** Add the driver. Make `M_ShapeshifterLens` with an emissive vector parameter `Color`, pick the lens slot, and set `BeamRotation` so beams leave the front face.
- [ ] **Step 5:** Compile and save. Spawn a fresh copy and confirm the positions took effect (tool edits to templates have misled us before).
- [ ] **Step 6:** Delete and reimport the Shapeshifter. In the DMX Control Console raise `Dimmer`, then one section at a time, and take a close-up screenshot. Confirm order, tilt about the section's own center, and beam direction. Carl confirms against the real light.
- [ ] **Step 7:** Add a short "Shapeshifter sections" paragraph with the channel table to `docs/majic-event-layout.md`.

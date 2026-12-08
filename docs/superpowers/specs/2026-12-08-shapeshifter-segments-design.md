# Shapeshifter segments: design

## Why
Close-up renders with moving, individually colored sections now. Later, program a show in
Unreal and run it on the real fixture, so the channel layout must match the real light.

## Approaches
- **A (chosen): pivots in `BP_MovingMatrix`, small C++ driver component.** Pivots are visible
  and adjustable; channel handling can be tested. Behavior changes need a rebuild.
- **B: all in Blueprint nodes.** Editable visually, but large and repetitive, and it is
  unchecked whether Blueprint can tell the repeated Pan/Tilt channels apart.

## What gets built
- Six pivot components at the centers of the outer sections, each holding its mesh.
- A driver component in `MajicTrussRuntime` that reads the light's patch by channel offset.
- A glowing face and one spotlight for each of the 7 sections, replacing the single matrix
  spotlight.

| Channels (profile "Mode 1", 79 ch) | Drives |
|---|---|
| 1-2, 3-4 | Head pan (±270°) and tilt (±110°), as today |
| 11-12 | Master dimmer |
| 26-31 | Center section: red, green, blue, dimmer (29 ignored). No movement |
| 32-79, 8 per section | Outer sections 1-6: pan, tilt, red, green, blue, dimmer |

## Not in this version
Effects, macros, strobe/shutter, color mix modes, zone mode, movement speed, base lights.

## Assumptions to check against the real light
- Section movement range: the profile gives none. Starting at ±30°, adjustable in the Blueprint.
- Channels 26-31 are the center section, and 11-12 (not 25) is the master dimmer.
- Sections 1-6 run counter-clockwise seen from the front (confirmed). Starting at the top right
  is still a guess. Order is adjustable.
- Hinge depth inside the head, and which direction each channel turns.

## Done when
- A test shows each section's channels move and color only that section.
- Raising faders in the DMX Control Console does the same in the level.
- A close-up shows each section tilting about its own center.

## Later changes

Sections move 18 degrees each way, not 30. Strobe, color functions and four position effects were added afterwards; docs/majic-event-layout.md describes the current behavior.

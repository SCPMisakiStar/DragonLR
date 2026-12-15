# DualShock Custom assets

Place the original transparent PNG assets for the fourth Android touch-control style in this directory.

## Required filenames

| File | Meaning |
|---|---|
| cross.png | Cross face button (X) |
| circle.png | Circle face button (O) |
| square.png | Square face button (□) |
| triangle.png | Triangle face button (△) |
| l1.png | Left shoulder button 1 |
| l2.png | Left shoulder button 2 |
| l3.png | Left analog-stick click |
| r1.png | Right shoulder button 1 |
| r2.png | Right shoulder button 2 |
| r3.png | Right analog-stick click |
| joystick_base.png | Fixed base/ring artwork, shared by both analog sticks |
| joystick_knob.png | Movable stick artwork, shared by both analog sticks |
| dpad.png | Complete four-direction D-pad artwork |
| select.png | SELECT button (rectangle artwork) |
| start.png | START button (sideways triangle artwork) |

## Dual analog sticks

The left and right analog sticks use the same two image assets (joystick_base.png and joystick_knob.png) but must be implemented as two independent controls. Each stick needs its own screen position, size, touch tracking, movement radius, and analog output. Moving or releasing one stick must not affect the other.

## D-pad

The preferred asset is one complete cruceta image named dpad.png. Its four directional touch regions must be handled independently so each direction can trigger its corresponding game action.

If the artwork is instead supplied as four separate directional images, use these filenames:
- dpad_up.png
- dpad_down.png
- dpad_left.png
- dpad_right.png

Use either the single-image or four-image arrangement according to the actual artwork; do not require both.

Keep the individual PNG files at their original resolution and preserve their alpha transparency. Do not recreate the supplied artwork in code. Do not use a full-layout reference image as a runtime control texture.

The two analog sticks must remain independently configurable in the control editor, including position and size.

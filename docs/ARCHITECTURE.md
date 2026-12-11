# Architecture Guide

How the Day-Night Village Simulation works, module by module, in plain language. Written to help you understand the code, write the report, and answer questions in the viva.

Numbers quoted here come from the code itself (constants, triangle counts, object counts) or from your own measurements, and are labelled as such.

---

## 1. The big picture

The program is one executable (`daynight`) built from nine small C files. Each file has one job:

| File | Job | Lines |
|---|---|---|
| `main.c` | Creates the window, owns the callbacks, decides the order things are drawn each frame | ~350 |
| `camera.c/h` | Where the viewer is and where they look; keyboard, mouse and orbit mode | ~460 |
| `daynight.c/h` | The clock, sky colour, sun and moon lights, stars | ~540 |
| `models.c/h` | The 3D models (houses, trees, lamps, fences) and the three ways of drawing them | ~880 |
| `scene.c/h` | Where everything stands, plus drawing, shadows, glow and culling | ~910 |
| `perf.c/h` | The optimization switches, FPS counter, VSync control | ~160 |
| `hud.c/h` | The 2D text overlay | ~195 |
| `bench.c/h` | The automated benchmark | ~280 |
| `common.h` | Shared types (`Vec3`, `Color4`), constants and small macros | ~110 |

### Who talks to whom

```
                     main.c
        (callbacks, per-frame draw order)
   +-------+-------+-------+-------+--------+
   |       |       |       |       |        |
camera  daynight  scene    hud    bench    perf
                   |        |       |        ^
                   v        +-------+--------+   (hud and bench read
                models                          perf's toggles and stats;
                                                bench also drives scene,
                                                camera and daynight)
```

`scene` uses `models` to draw, `camera` for the viewer position, `daynight` for the sun direction and lamp brightness, and `perf` for the toggles. Nothing depends on `main.c`, which keeps the modules testable on their own.

### One frame, step by step

GLUT calls two functions in a loop.

**`idle()`** advances the simulation:
1. Measure `dt`, the real seconds since the last frame (capped at 0.1 s so window drags don't cause jumps).
2. `daynight_update(dt)` moves the clock and updates the sky colour.
3. `camera_move(dt)` moves the camera (skipped while the benchmark runs).
4. Ask GLUT to redraw.

**`display()`** draws one frame, in this order. The order matters:

| Step | What | Why this order |
|---|---|---|
| 1 | Clear colour, depth and stencil buffers | Start from a clean slate |
| 2 | `camera_apply()` (`gluLookAt`) | Sets the view transform |
| 3 | `daynight_apply_lighting()` | Light positions are transformed by the current matrix when set, so they must come **after** the camera to stay fixed in the world |
| 4 | Back-face culling on or off | Controlled by the F7 toggle |
| 5 | Sky objects: stars, sun, moon | Drawn first with depth writes off, so the village always draws in front |
| 6 | `scene_draw()` | Island, roads, plaza, pond, then all objects |
| 7 | `scene_draw_shadows()` | After the opaque geometry, because shadows are blended on top of it |
| 8 | `scene_draw_glow()` | After shadows, so light pools brighten shadowed ground |
| 9 | `hud_draw()` | 2D overlay always goes last |
| 10 | `glutSwapBuffers()`, then `perf_frame_tick()` and `bench_frame()` | Show the frame, then count it |

---

## 2. Module by module

### `common.h`: shared basics

- `Vec3` (x, y, z) and `Color4` (r, g, b, a) value types.
- Macros `LERPF` (linear interpolation), `CLAMPF`, `DEG2RAD`, `RAD2DEG`.
- `M_PI` is defined here because strict C99 does not provide it on MinGW.
- `MAX_OBJECTS` (60,000) is the size of the object array.
- `TOD_SPEED` is the default day speed: one simulated hour per real second, so a day lasts 24 seconds.

### `camera.c`: the viewer

**State:** position, `yaw` (turning left and right, in degrees), `pitch` (looking up and down), a speed, and a few flags.

**The direction the camera faces** comes from yaw and pitch:
```
forward = ( sin(yaw)*cos(pitch),  sin(pitch),  -cos(yaw)*cos(pitch) )
```
`-Z` is "forward" in OpenGL, which is why the Z term is negative. Strafing uses a flat "right" vector `(cos(yaw), 0, sin(yaw))` so sidestepping never changes height. W and S use the full forward vector, including pitch, which is what makes it a *noclip* camera: look down and press W and you dive.

**Smooth movement.** Key presses are stored in a table of held keys, and every frame the camera moves by `speed * dt`. Multiplying by `dt` makes the speed independent of frame rate.

**Mouse look.** The cursor is hidden and warped back to the window centre each frame. How far the cursor moved from the centre becomes the yaw and pitch change. Pitch is clamped to +-89 degrees so the camera cannot flip over.

**Stuck-key protection (Windows).** GLUT only reports a key release while the window has focus, so alt-tab can leave a key "held". Every frame the camera asks Windows what is physically pressed (`GetAsyncKeyState`) and clears any key that isn't, and clears everything when the window is not active.

**Bounds.** The camera is kept inside a box (+-600 on X and Z, widened for large tile grids, and 2 to 400 on Y) so it cannot fly off into nothing.

**Orbit mode (`O`).** The camera moves on a circle around the village centre:
```
x = R * sin(angle),   z = R * cos(angle),   y = height + small bob
```
It always aims at the centre. The radius and height *ease* toward their targets and the view direction is smoothed, so switching it on from anywhere is a gentle glide, not a jump. Orbit speed follows the camera speed setting. Any movement key hands control back, keeping the current position and view.

### `daynight.c`: time, sky and light

**The clock.** `g_timeOfDay` runs from 0 to 24 and wraps. It advances by `dt * speed` each frame unless paused.

**Keyframes.** Sky colour, light colour and ambient colour are each defined at five times: midnight (0), dawn (6), noon (12), dusk (18) and midnight again (24). For any hour the code finds the two surrounding keyframes and blends linearly between them. Hour 24 repeats hour 0, so the wrap-around is seamless.

**Where the sun is.**
```
angle = (hour - 6) * 2*pi / 24
sun = ( cos(angle),  sin(angle)*cos(tilt),  -sin(angle)*sin(tilt) )      tilt = 20 degrees
```
At 06:00 the sun is on the horizon in the east (+X), at 12:00 it is high overhead, at 18:00 it sets in the west. The tilt stops it passing exactly over the village centre. The moon is simply `-sun`, the exact opposite point of the sky.

**Two lights, crossfading.** The sun is `GL_LIGHT0` and the moon is `GL_LIGHT1`, both *directional* lights (position with `w = 0`, meaning infinitely far away). Each light's strength is a smooth ease (`smoothstep`) of its body's height above the horizon, rising from slightly below the horizon to slightly above it. Around dawn and dusk both are partly on, so the lighting blends from one direction to the other.

> An earlier version used a single light that jumped from the sun's direction to the moon's at exactly 06:00 and 18:00, which caused a visible pop. Giving each body its own light that fades with elevation removed it.

`GL_LIGHT0` also carries the ambient fill, so the shadowed sides of buildings never go fully black during the handover.

**Other helpers.**
- `daynight_night_factor()`: 1 at midnight, 0 at noon (a cosine curve). Used to fade the stars.
- `daynight_lamp_factor()`: 0 in daylight, 1 at night, easing over the sun's elevation (from +0.20 to -0.05). Lamps and windows use this, so they come on in the late afternoon, not at an exact clock time.
- `daynight_sun_dir()`: the sun direction, used by the shadows.

**Stars.** 500 points on the upper half of a sphere, generated once from a fixed seed so the sky is identical every run. They are drawn translated to the camera position, so they have no parallax and seem infinitely far away. They are drawn with depth writes off, so the village always appears in front.

### `models.c`: the 3D objects

**What is modelled.** Three house types, a tree, a street lamp and a fence segment. Each is built from *sub-objects*: a house is walls + roof + chimney + door + windows, a tree is a trunk + three stacked foliage cones, a lamp is a pole + bulb + hood.

| Model | Triangles at full detail |
|---|---|
| House A (cottage, gable roof) | 114 |
| House B (two storeys) | 174 |
| House C (hip roof) | 92 |
| Tree | 106 |
| Lamp | 52 |
| Fence | 60 |

The program prints the full-detail and simplified counts for every model at startup.

**Primitives.** Every model is made from three building blocks: `prim_box`, `prim_frustum` (cylinder, cone or pyramid depending on the radii and the number of sides) and a gable-roof prism. Every face is wound **counter-clockwise** as seen from outside and has a normal, which lighting and back-face culling both rely on. A test of the recorded geometry confirmed that no triangle's winding disagrees with its normal.

**Three ways to draw the same model** (this is the core of the project):

| Mode | How it works |
|---|---|
| **Immediate** (baseline) | `glBegin` / `glVertex3f` / `glEnd`, one function call per vertex, every frame |
| **Display list** | The drawing commands are recorded once into a list (`glNewList`) and replayed with one call (`glCallList`) |
| **Vertex arrays** | The geometry is stored in arrays; `glVertexPointer` plus `glDrawElements` draws a whole group in one call |

**Groups.** Colours and glow vary per object (each house has its own wall colour and its own moment of lighting up), but display lists and arrays freeze geometry. So each model is split into groups that are recorded separately:

| Group | Contains | Colour comes from |
|---|---|---|
| fixed | roof, chimney, door, trunk, pole | stored in the group |
| tint | walls, foliage, fence boards | set per object before drawing |
| glass | windows, lamp bulb | colour and emission set per object |
| shadow | all geometry, no colour | the caller (flat black) |

**The recorder.** To fill the arrays without writing every model twice, the drawing functions call small wrappers (`m_vertex`, `m_translate` and so on). Normally these call OpenGL directly. When recording, they instead apply a small software matrix stack to each vertex and append it to an array. Quads become two triangles (indices 0,1,2 and 0,2,3). The same model code therefore produces the immediate-mode output, the display lists and the arrays, and a test confirmed the recorded vertex count equals what the immediate path emits.

**Level of detail.** Each model also has a simplified version (LOD 1): no chimneys or doors, fewer sides on cylinders, one cone for the tree, one solid board for the fence. Windows are kept on every wall as flat lit quads, so distant houses still glow at night.

### `scene.c`: the village

**Layout** (all generated at startup from a fixed random seed, so it is identical on every run):
- A 200 x 200 square island: grass top, a 3-unit soil band and a tapering rock underside.
- Three roads each way (at -50, 0, +50), 8 wide, with dashed centre lines, making a 4 x 4 block grid.
- A stone plaza with a fountain at the central crossing, and a circular pond (radius 14) in one block surrounded by trees.
- In the other blocks: 4 houses, a fence in front of each, and trees. Lamps line the roads, alternating sides.
- Total: **309 objects per village** (19 + 24 + 17 houses, 85 trees, 44 lamps, 120 fences).

**Tiling (stress mode).** The same village can be copied into an N x N grid, 240 units apart. With 1, 2, 3, 5, 7 and 9 per side the scene has 309, 1,236, 2,781, 7,725, 15,141 and 25,029 objects. Every object stores its type, position, rotation, scale, colour and bounding-sphere radius.

**Lamp and window glow.** A lit window or bulb uses `GL_EMISSION`, a material property that makes a surface give off light regardless of the scene lights. On top of that, each lamp gets:
- a **halo**: a soft disc around the bulb that always faces the camera (a "billboard", built from the camera's right and up vectors, read out of the modelview matrix), and
- a **light pool**: a soft disc on the ground below it.

Both use **additive blending** (`GL_SRC_ALPHA, GL_ONE`): the glow's colour is added to what is already on screen, which brightens it like real light. Each is a triangle fan whose centre is opaque and whose rim is transparent, so the falloff comes free from interpolation. They do not write depth, but are still hidden by geometry in front.

Fixed-function OpenGL has only 8 lights, and the sun and moon use two, so giving each of the 44 lamps (per village) a real light is impossible. This is the reason for the fake lighting.

**Houses light up one by one.** Each house gets a pseudo-random "bedtime" from a hash of its position, so as the lamp factor rises some houses light up early in the evening and others only once it is properly dark.

**Planar shadows.** A shadow on flat ground is just the object squashed flat along the light direction. For a light direction `L` and a ground plane at height `H`, a point `P` lands at
```
P' = P - L * (P.y - H) / L.y
```
which is a linear map, so it fits in a 4x4 matrix. The code multiplies that matrix onto the modelview matrix, redraws every object (using the colour-free shadow group) in translucent black, and the objects are flattened as they are drawn. A numerical test checked the matrix against this formula. Details:
- **Direction:** the sun by day, the moon by night. Shadows fade out as the light drops toward the horizon, and the longest shadow is capped at 4x the object's height.
- **Plane height 0.40**, above the road, plaza and pond layers, so shadows show on them.
- **Stencil buffer, two jobs.** First the island tops are written into the stencil buffer, so shadows only appear on the island and never in the sky. Then each shadow pixel is allowed to draw once and bumps the stencil value, so overlapping shadows do not darken twice.

**Frustum culling.** The camera sees a truncated pyramid bounded by six planes. The planes are read directly from the combined projection x modelview matrix: each plane is the matrix's 4th row plus or minus one of the other three rows (the Gribb-Hartmann method), then normalised. A sphere is outside if its centre is farther behind any plane than its radius. Each object's bounding sphere is tested, and so is each island tile as a whole. Shadow casters use a sphere inflated by the longest possible shadow, because a shadow can reach into view from an object that is itself off screen. The extraction was tested against a brute-force projection of 800,000 random points, with no mismatches and no wrongly culled spheres.

**Level of detail** is chosen per object: beyond 170 units from the camera, the simplified model is used.

**Which draw path is used.** Vertex arrays if that toggle is on, otherwise display lists, otherwise immediate. The environment (island, roads, plaza, pond) is compiled into one display list that is used whenever the display-list toggle is on.

### `perf.c`: switches and statistics

- `g_cfg` holds the six switches (display lists, vertex arrays, back-face culling, frustum culling, LOD, shadows).
- `g_stats` holds FPS, frame time, object and triangle counts, updated by the scene each frame.
- FPS is counted over 500 ms windows to hide the coarse timer resolution and keep the numbers steady.
- `perf_set_vsync()` turns VSync on or off through the `wglSwapIntervalEXT` extension (Windows). VSync locks the frame rate to the monitor refresh, which would hide any speed-up.

### `hud.c`: the overlay

Text is drawn by switching to an orthographic projection where one unit equals one pixel (`gluOrtho2D`), turning off lighting, depth testing and culling, drawing translucent panels and bitmap text, and then restoring everything. It uses `glPushAttrib` / `glPopAttrib` and pushes and pops both matrices, so it never disturbs the 3D state.

### `bench.c`: the benchmark

A small state machine advanced once per frame.
- **Run list:** sizes (outer loop) x shadows on/off x seven configurations. Changing the size rebuilds the scene, so it is the slowest axis.
- **Each measurement:** 2 s warm-up (frames not counted), then 10 s timed. Average FPS is frames divided by elapsed time.
- **Fair conditions:** fixed camera preset 4 (the fountain view), noon, clock paused, VSync forced off, and all input ignored except abort.
- **Safe:** the CSV is written run by run, and everything it changed (toggles, tile count, VSync, clock, camera, mouse) is restored at the end or on abort.

---

## 3. Your measured results

Hand-measured frame rates at noon, camera at (0, 50, 55) looking at the fountain, VSync off. Midpoints of the ranges you recorded, in FPS. "On/off" refers to shadows.

| Configuration | 1x1 (on / off) | 5x5 (on / off) | 9x9 (on / off) |
|---|---|---|---|
| Baseline | 84 / 108 | 7.6 / 12.5 | 2.1 / 3.4 |
| Display lists | 97 / 119 | 8.9 / 15.6 | 2.6 / 4.2 |
| Vertex arrays | 121 / 140 | 25 / 35 | 5.4 / 11.9 |
| Back-face culling | 85 / 109 | 7.4 / 12.1 | 2.0 / 3.3 |
| Frustum culling | 99 / 117 | 48 / 86 | 45 / 84 |
| LOD | 85 / 106 | 15 / 22 | 5.0 / 8.3 |
| All together* | 109 / 129 | 72 / 110 | 71 / 97 |

\*Measured before the draw-path priority changed. "All" then used display lists for the models; it now uses vertex arrays, which should be faster. The benchmark CSV supersedes this table.

### What the results say

1. **Frustum culling gives by far the largest gain** (about 22x at 9x9 with shadows). With culling, 5x5 and 9x9 run at almost the same speed (45 to 48 FPS), so the cost depends on what is visible and not on how big the world is.
2. **Vertex arrays beat display lists** here (about 3.3x against 1.2x at 5x5), against the usual expectation. Two *possible* explanations, neither tested: each object still makes several `glCallList` and colour or material calls, so per-call overhead remains; and the graphics driver may optimize vertex arrays much more heavily than replayed lists. The numbers are valid either way.
3. **Back-face culling shows no measurable gain.** It only saves GPU rasterization work, and this scene is limited by CPU and driver call overhead, not rasterization.
4. **LOD roughly doubles speed at large scale.** It cuts the number of vertices submitted. It does nothing at 1x1, because every object is within 170 units of the camera.
5. **Shadows are expensive** (they redraw every object), about 50 ms per frame at 5x5 in the baseline, but only about 9 ms once frustum culling is on.
6. **The optimizations compound.** All together gives about 9.5x at 5x5 and 34x at 9x9 over the baseline, with shadows on.

---

## 4. Design decisions and trade-offs

| Decision | Reason | Cost |
|---|---|---|
| Fixed-function OpenGL, no shaders | Matches the syllabus and textbook | No per-pixel lighting, 8-light limit |
| Fake lamp lighting (emission, halos, pools) | Only 8 real lights exist | Lamps don't actually illuminate walls |
| Planar shadows | Simple, cheap, works with the fixed pipeline | Only onto the ground; no self-shadowing |
| Models split into groups | Lets lists and arrays keep per-object colour and glow | More bookkeeping in `models.c` |
| One recorder for lists and arrays | One definition of each model | A small software matrix stack |
| Vertex arrays win over display lists when both are on | Measured faster on the development machine | Results may differ on another GPU |
| Tiling the village for stress tests | Same models and layout at any scale, fair comparison | Large grids are repetitive |
| Deterministic layout from a fixed seed | Reproducible benchmarks | Layout never varies |
| Camera preset for benchmarks | Identical view every run | One view may favour some techniques over others |

---

## 5. Syllabus mapping

| Unit | Topics used in the project |
|---|---|
| 1 | OpenGL/GLUT setup, coordinate frames, primitives (points for stars, triangles and quads for everything else) |
| 2 | Fill-area primitives, **vertex arrays**, **display lists**, display-window reshape function, OpenGL state variables, colour functions, attributes |
| 3 | Geometric transformations: translate, rotate, scale, matrix stack, composite transformations, and the shadow projection matrix as a custom transformation |
| 4 | Viewport and orthographic projection (`gluOrtho2D` for the HUD); the idea of clipping, applied here as culling against the view volume. (The Cohen-Sutherland, Liang-Barsky and Sutherland-Hodgman algorithms are not implemented.) |
| 5 | The 3D viewing pipeline (`gluLookAt`, perspective projection, viewport transformation), 3D clipping against the view frustum |

### How it lines up with the AAT rubric

| Criterion | Where to point |
|---|---|
| Animation and rendering | Day-night cycle, moving sun and moon, shadows that rotate, glow, orbit mode |
| Model complexity | Sub-object models (walls, roof, chimney, door, windows; trunk and layered foliage; pole, bulb and hood), 309 objects per village, two levels of detail |
| Graphic design and visual appearance | Keyframed sky and lighting, stars, lamp halos, shadows, island diorama |
| Documentation and presentation | This guide, the README, the benchmark CSV and charts |

---

## 6. Likely viva questions

**Why is the light position set after `gluLookAt`?**
OpenGL multiplies a light's position by the current modelview matrix at the moment it is set. Setting it after the camera transform means it is expressed in world space, so the sun stays fixed in the sky instead of moving with the camera.

**What does `w = 0` in a light position mean?**
It makes the light directional: the position is treated as a direction toward an infinitely distant source, like the sun. Rays are parallel.

**Why two lights instead of one?**
One light that switched from the sun's direction to the moon's caused a visible jump. With one light per body, each fading with its height above the horizon, the lighting blends smoothly through dawn and dusk.

**Why can't every street lamp be a real light?**
Fixed-function OpenGL supports only 8 lights, and two are used by the sun and moon. The lamps use emissive materials plus additive halos and ground pools instead.

**What does additive blending do?**
`glBlendFunc(GL_SRC_ALPHA, GL_ONE)` adds the source colour (scaled by its alpha) to the colour already on screen, so overlapping glows get brighter, like light does.

**How do the shadows work?**
Each object is flattened onto the ground plane along the light direction by a projection matrix, then drawn in translucent black. A stencil buffer keeps shadows on the island and stops overlaps from darkening twice.

**Why do you need a stencil buffer?**
Without it, two overlapping shadow triangles would both blend, making the overlap darker than the rest of the shadow. The stencil value lets each pixel be shadowed only once, and also confines shadows to the island.

**What is frustum culling and how are the planes found?**
The view volume is a truncated pyramid with six planes. Anything entirely outside one plane cannot be seen and need not be drawn. The planes come from the 4th row of the projection x modelview matrix plus or minus each of the other rows. For a bounding sphere, if its centre is farther behind a plane than its radius, it is skipped.

**Why use bounding spheres?**
A sphere test is just one dot product per plane, which is much cheaper than testing every vertex, and slightly conservative: it may keep an object that is barely off screen, but never discards a visible one.

**What is the difference between display lists and vertex arrays?**
A display list records a sequence of commands once and replays it, so the commands are not re-issued by your code each frame. Vertex arrays keep the vertex data in arrays and draw it in a single call. Both remove the per-vertex function calls of immediate mode.

**Why did vertex arrays beat display lists in your tests?**
We measured it but did not isolate the cause. Plausible reasons: each object still issues several list calls and colour or material changes, and drivers often optimize vertex arrays more heavily. The result may differ on other hardware.

**Why does back-face culling make no difference?**
It only saves rasterization work on the GPU. This scene is limited by the CPU and driver cost of submitting objects, so the GPU savings don't show up.

**Why does LOD help so much at large scale but not at 1x1?**
LOD reduces the number of vertices submitted for distant objects. At 1x1 every object is within the 170-unit threshold of the camera, so nothing is simplified.

**Why is VSync turned off for the benchmark?**
VSync caps the frame rate at the monitor's refresh rate (often 60). A scene that could run at 120 FPS would read 60, hiding the differences between configurations.

**Why a warm-up period?**
The first frames after a change include driver and cache effects. Discarding the first 2 seconds gives steadier numbers.

**Why are the model groups split into fixed, tint, glass and shadow?**
Display lists and arrays freeze the geometry, but colour and glow differ per object. Separating the parts that vary lets the caller set colour and emission between pre-recorded draws.

**Why do you multiply movement by `dt`?**
So the camera moves at the same speed whatever the frame rate. At 30 FPS each step is bigger than at 120 FPS, but the speed in units per second is the same.

**How does the HUD draw text on top of a 3D scene?**
It switches to a pixel-space orthographic projection, disables lighting, depth test and culling, draws the text and panels, then restores the previous state.

**Why are the stars translated to the camera position?**
So they move with the camera and show no parallax, which makes them look infinitely far away.

---

## 7. Limitations and future work

- Real light sources for the nearest lamps (using the six spare lights) would light nearby walls properly.
- Shadows are planar. Shadow maps or shadow volumes would allow shadows on walls and between objects, but need techniques beyond fixed-function OpenGL.
- Fog and drifting clouds were planned as optional visual extras and are not implemented.
- A spatial grid or tree would let culling skip whole groups of objects at once, instead of testing every object each frame.
- Moving to vertex buffer objects and shaders (modern OpenGL) would remove most of the per-call overhead the benchmark exposes.
- The benchmark uses one camera view. Several views would give a fuller picture.

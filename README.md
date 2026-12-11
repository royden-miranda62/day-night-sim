# Day-Night Village Simulation

**Course:** Computer Graphics (23CS5PECGH), BMS College of Engineering, Semester 5
**Textbook:** Hearn & Baker, *Computer Graphics with OpenGL*
**Language / API:** C99, OpenGL 1.x fixed-function pipeline, GLU, freeglut. No shaders, no GLEW/GLFW, no textures, no external libraries.

## What it is

A small floating village you can fly around like a spectator camera, while a full 24-hour day-night cycle plays out: the sun and moon cross the sky, the light changes colour, stars appear, street lamps and house windows switch on one by one, and every building casts a shadow that rotates with the sun.

## Problem statement

> Rendering large animated scenes with immediate-mode OpenGL (`glBegin`/`glEnd`, one call per vertex) is slow. We build a day-night village simulation and show, with measured results, how vertex arrays, display lists, culling and level of detail raise the frame rate.

The simulation is the workload. The optimizations are the "solution", and each one can be switched on and off while the program runs. An automated benchmark measures every combination and writes the results to a CSV file.

## Features

**Simulation**
- 24-hour clock with pause, speed control and jumps to dawn / noon / dusk / midnight
- Sun and moon on opposite sides of a tilted arc, each with its own directional light that fades in and out through twilight (no sudden switch)
- Keyframed sky colour, light colour and ambient light; 500 stars that fade in at night
- Lit windows and glowing street lamps (emissive materials), with soft halos and light pools on the ground
- Planar shadows from the sun by day and the moon by night, using a stencil buffer
- Free-fly "noclip" camera, plus an automatic orbit mode for demos

**Optimizations (toggle live)**
- Display lists
- Vertex arrays
- Back-face culling
- View-frustum culling
- Level of detail (LOD)

**Tools**
- On-screen HUD: FPS, frame time, object and triangle counts, toggle states
- Stress mode: tile the village into up to 9 x 9 copies (25,029 objects)
- Automated benchmark with CSV output

## Requirements

Developed and tested on Windows with MSYS2 (UCRT64), CMake and VS Code.

- A C compiler (GCC from MSYS2 UCRT64)
- CMake 3.20 or newer
- freeglut and OpenGL/GLU headers and libraries
- A GPU driver with OpenGL support

With MSYS2, install the toolchain from a UCRT64 shell:

```
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-make mingw-w64-ucrt-x86_64-freeglut
```

Two features are Windows-only: turning VSync on and off (`V` key, and forced off during the benchmark) and the stuck-key protection in the camera. On other systems the program still builds and runs, but VSync control prints a message and does nothing.

## Build and run

In VS Code with the CMake Tools extension, select the **daynight** target and build. Or from a terminal at the project root:

```
cmake -S . -B build
cmake --build build --target daynight
build\daynight.exe
```

- Build only the `daynight` target. The other targets in `examples/` are separate small programs.
- After adding or removing a `.c` file, re-run the configure step (`cmake -S . -B build`) so the file list is refreshed.
- The program must compile with zero warnings (`-Wall -Wextra -std=c99`).

## Controls

| Key | Action |
|---|---|
| **W / S** | Fly forward / backward along the look direction |
| **A / D** | Strafe left / right |
| **Space / E** | Fly up |
| **C / Q / Ctrl** | Fly down |
| **Shift** | Speed boost (3x) |
| **Mouse** | Look around (while captured) |
| **Tab** | Release / recapture the mouse (a left click also recaptures) |
| **Mouse wheel, [ ]** | Camera speed (also the orbit speed) |
| **1 2 3 4** | Camera presets (4 is the fountain view used by the benchmark) |
| **O** | Orbit camera (any movement key leaves it) |
| **P** | Pause / resume the day-night cycle |
| **+ / -** | Faster / slower day-night cycle |
| **F1 F2 F3 F4** | Jump to dawn / noon / dusk / midnight |
| **, / .** | Fewer / more villages (1, 2, 3, 5, 7, 9 per side) |
| **F5** | Toggle display lists |
| **F6** | Toggle vertex arrays |
| **F7** | Toggle back-face culling |
| **F8** | Toggle frustum culling |
| **F9** | Toggle level of detail |
| **G** | Toggle shadows |
| **V** | Toggle VSync (Windows) |
| **H** | Show / hide the help panel |
| **B / Shift+B** | Run the benchmark (standard / full). Esc or B aborts it |
| **Esc** | Quit |

## The HUD

The top-left panel shows:

- **FPS and frame time** (averaged over half a second) and the VSync state
- **Objects:** total, drawn and culled, so you can see frustum culling working
- **Triangles (est):** triangles submitted per frame, including shadows and glow
- **Scene:** the current tile count
- **Time, camera position and speed, camera mode and mouse state**
- **The six toggles** with their keys

When both display lists and vertex arrays are on, the models use vertex arrays and display lists serve only the environment, which the HUD notes next to the toggle.

## Running the benchmark

1. Close other programs and plug the laptop in.
2. Press **b** (standard: 1x1, 5x5, 9x9 villages, about 8.4 minutes) or **Shift+B** (full: 1, 2, 3, 5, 7, 9, about 17 minutes).
3. Leave the window visible and in front, and don't touch the keyboard or mouse.

For every size it measures seven configurations (baseline, display lists, vertex arrays, back-face culling, frustum culling, LOD, all five together), each with shadows on and then off. Each measurement is 2 seconds of warm-up followed by 10 seconds timed. Conditions are held fixed: the fountain camera view, noon, the day-night clock paused, and VSync forced off. Your settings are restored afterwards.

Results are written as the run goes to `project/results/benchmark_results.csv` (the previous file is kept as `benchmark_results_prev.csv`):

| Column | Meaning |
|---|---|
| `tilesPerSide` | Villages per side (1 = one village) |
| `objects` | Total objects in the scene |
| `config` | `baseline`, `display_lists`, `vertex_arrays`, `backface_cull`, `frustum_cull`, `lod` or `all` |
| `shadows` | 1 = on, 0 = off |
| `vsync` | 0 = VSync was off. If this is 1 the result is capped at the monitor refresh rate |
| `avgFPS`, `avgFrameMs` | Average over the 10-second window |
| `objectsDrawn` | Objects actually drawn per frame (after culling) |
| `triangles` | Estimated triangles per frame |

If the `vsync` column shows 1, set "Vertical sync" to Off in your GPU control panel and run again.

## Project layout

```
COMP-GRAPHICS/
|-- CMakeLists.txt        build definition (targets: daynight, plus the examples)
|-- README.md             this file
|-- examples/             small stand-alone test programs
|-- build/                CMake output (not committed)
`-- project/
    |-- src/              all source files of the simulation
    |   |-- main.c        GLUT setup, callbacks, frame order
    |   |-- camera.c/h    free-fly camera, orbit mode, input
    |   |-- daynight.c/h  clock, sky, sun/moon lights, stars
    |   |-- models.c/h    procedural models, display lists, vertex arrays, LOD
    |   |-- scene.c/h     village layout, drawing, shadows, glow, frustum culling
    |   |-- perf.c/h      optimization toggles, FPS counter, VSync
    |   |-- hud.c/h       2D text overlay
    |   |-- bench.c/h     automated benchmark
    |   `-- common.h      shared types and constants
    |-- docs/
    |   `-- ARCHITECTURE.md   how each module works, with viva notes
    `-- results/          benchmark CSV files
```

`ARCHITECTURE.md` explains each module in plain language and is the best starting point for understanding or presenting the code.

## Tuning

Most behaviour is controlled by named constants at the top of the relevant file:

| Constant | File | Effect |
|---|---|---|
| `CAM_MOVE_SPEED`, `CAM_MOUSE_SENS` | `camera.h` | Flying speed and mouse sensitivity |
| `ORBIT_DEG_PER_SEC`, `ORBIT_BOB` | `camera.h` | Orbit speed and height drift (0 turns the bob off) |
| `LOD_DISTANCE` | `scene.c` | Distance beyond which simplified models are used |
| `SHADOW_ALPHA_SUN`, `SHADOW_ALPHA_MOON` | `scene.c` | Shadow darkness |
| `POOL_RADIUS`, `HALO_RADIUS` | `scene.c` | Size of the lamp light pools and halos |
| `MOON_LIGHT_R/G/B` | `daynight.c` | Moonlight colour and brightness |
| `LIGHT_FADE_LO`, `LIGHT_FADE_HI` | `daynight.c` | How long the sun/moon handover lasts |
| `TOD_SPEED` | `common.h` | Day length (default: 24 real seconds per simulated day) |
| `k_sizesStd`, `k_sizesFull` | `bench.c` | Village sizes the benchmark visits |

## Troubleshooting

- **Shadows never appear:** the window may have no stencil buffer. The program requests one with `GLUT_STENCIL`, so check your GPU driver settings.
- **FPS stuck near 60 (or your refresh rate):** VSync is on. Press `V`, or turn it off in the GPU control panel.
- **A movement key seems stuck:** on Windows the camera re-checks the real keyboard state every frame, so this should clear itself. Click the window to give it focus.
- **The mouse escaped the window:** press `Tab` to release it and click the window to recapture it.
- **Build error about missing `.c` files after adding one:** re-run the CMake configure step.
- **Compiler errors in `examples/`:** build only the `daynight` target.

## Limitations

- Fixed-function OpenGL allows only eight lights, and two are used by the sun and moon, so street lamps and windows are lit with emissive materials, additive halos and ground light pools rather than real lights.
- Shadows are planar projections onto the ground. Objects do not shadow each other or the walls of buildings.
- Performance results depend on the GPU and driver. On the development machine vertex arrays beat display lists, which is not the usual expectation. See `project/docs/ARCHITECTURE.md` for the measured results and how the numbers should be interpreted.
- VSync control and the stuck-key protection are Windows-only.

## References

- D. Hearn and M. P. Baker, *Computer Graphics with OpenGL*, 4th ed., Pearson, 2012
- F. S. Hill and S. M. Kelley, *Computer Graphics using OpenGL*, 3rd ed., Pearson, 2007
- OpenGL 1.x specification and the freeglut documentation

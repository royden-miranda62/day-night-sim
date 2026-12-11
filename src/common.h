/*
 * common.h  —  Shared types, constants, and utility macros
 *
 * Include this in every .c file in the project.  It defines:
 *   - M_PI (safe for C99 strict mode, which does not expose it by default)
 *   - Vec3, Color4 value types
 *   - Project-wide numeric constants (#defines, so no ODR issues in C)
 *   - LERPF / CLAMPF / DEG2RAD / RAD2DEG  macro utilities
 *
 * Include guards prevent the file being processed twice per translation unit.
 */
#ifndef COMMON_H
#define COMMON_H

/*
 * M_PI is a POSIX / GNU extension. With -std=c99 on MinGW/GCC it is NOT
 * exposed by <math.h> unless _GNU_SOURCE or _USE_MATH_DEFINES is defined.
 * We define it ourselves here so the rest of the code can use M_PI freely.
 */
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#include <math.h>    /* sinf, cosf, sqrtf, fabsf, floorf … */
#include <stdio.h>   /* printf, fprintf, snprintf … */
#include <stdlib.h>  /* malloc, free, rand, srand … */

/* =========================================================================
 * Window defaults
 * ====================================================================== */
#define WINDOW_WIDTH   800
#define WINDOW_HEIGHT  600
#define WINDOW_TITLE   "Day-Night Town Simulation"

/* =========================================================================
 * Day-night timing
 *
 * TOD_SPEED: simulated hours per real second.
 *   1.0 → full day (24 h) completes in 24 real seconds — fast enough to see
 *   the sky change during a demo, slow enough to appreciate transitions.
 *   Phase 2 will add run-time speed-up/down controls.
 *
 * TOD_HOURS_PER_DAY: used when converting g_timeOfDay to a 0-1 fraction.
 * ====================================================================== */
#define TOD_SPEED         1.0f
#define TOD_HOURS_PER_DAY 24.0f

/* =========================================================================
 * Scene limits
 * ====================================================================== */
#define MAX_OBJECTS  60000   /* absolute upper bound on the Object array    */

/* =========================================================================
 * Utility macros
 *
 * Macros instead of static-inline functions to avoid -Wunused-function
 * warnings when a translation unit includes common.h but doesn't call
 * every helper.  The (float) casts keep the results float-typed.
 * ====================================================================== */

/* Linear interpolation: 0 → a, 1 → b */
#define LERPF(a, b, t)  ((float)((a) + ((b) - (a)) * (t)))

/* Clamp x into [lo, hi] */
#define CLAMPF(x, lo, hi) \
    ((float)((x) < (lo) ? (lo) : ((x) > (hi) ? (hi) : (x))))

/* Degrees ↔ radians */
#define DEG2RAD(d)  ((float)((d) * M_PI / 180.0))
#define RAD2DEG(r)  ((float)((r) * 180.0 / M_PI))

/* =========================================================================
 * Value types
 * ====================================================================== */

/*
 * Vec3 — a 3-component float vector.
 * Used for positions, directions, and normals throughout the project.
 */
typedef struct {
    float x, y, z;
} Vec3;

/*
 * Color4 — RGBA colour with each channel in [0, 1].
 * Used for sky keyframes, material properties, etc.
 */
typedef struct {
    float r, g, b, a;
} Color4;

#endif /* COMMON_H */

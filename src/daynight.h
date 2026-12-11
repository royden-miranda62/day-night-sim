/*
 * daynight.h  —  Time-of-day, sky colour, sun/moon, stars, and GL_LIGHT0
 *
 * Phase 2 full implementation:
 *   - Global clock g_timeOfDay [0, 24) with pause and speed controls
 *   - Smooth keyframe interpolation for sky colour and directional light
 *   - Sun and moon spheres travelling on opposite points of a 3D arc
 *   - GL_LIGHT0 directional light (w=0) following the sun by day, moon by night
 *   - ~500 stars on an upper hemisphere, alpha-blended, fading with night factor
 *   - Night factor helper [0, 1] for emissive windows/lamps (used in Phase 5)
 */
#ifndef DAYNIGHT_H
#define DAYNIGHT_H

#include "common.h"

/* =========================================================================
 * Constants
 * ====================================================================== */
#define STAR_COUNT              500     /* number of stars on the sky dome   */
#define STAR_DOME_RADIUS        450.0f  /* radius of star hemisphere         */
#define CELESTIAL_ORBIT_RADIUS  380.0f  /* sun/moon orbital radius           */
#define SUN_RADIUS              16.0f   /* visual radius of the sun sphere   */
#define MOON_RADIUS             11.0f   /* visual radius of the moon sphere  */

#define TOD_SPEED_MIN           0.125f  /* slowest simulation speed (x)      */
#define TOD_SPEED_MAX           16.0f   /* fastest simulation speed (x)      */

#define DAWN_HOUR               6.0f
#define NOON_HOUR               12.0f
#define DUSK_HOUR               18.0f
#define MIDNIGHT_HOUR           0.0f

/* =========================================================================
 * Global state (defined in daynight.c)
 * ====================================================================== */
extern float g_timeOfDay;   /* simulated hour in [0, 24) */
extern int   g_timePaused;  /* 1 = clock paused, 0 = running */
extern float g_timeSpeed;   /* simulated hours per real second */

/* =========================================================================
 * Public API
 * ====================================================================== */

/* Reset clock to dawn, initialise speed/pause, and generate star positions */
void   daynight_init(void);

/*
 * Advance g_timeOfDay by dt real seconds (unless paused), then push the
 * interpolated sky colour to glClearColor().
 * Call once per frame from the idle callback.
 */
void   daynight_update(float dt);

/*
 * Configure two directional lights (w=0): GL_LIGHT0 = sun, GL_LIGHT1 = moon.
 * Each fades with its body's height above the horizon, so the light
 * crossfades through dawn and dusk instead of snapping between the two.
 * GL_LIGHT0 also carries the keyframed ambient fill.
 *
 * IMPORTANT: Call AFTER camera_apply() (gluLookAt) so OpenGL transforms the
 * light direction into eye space relative to the world, not relative to the
 * camera.
 */
void   daynight_apply_lighting(void);

/*
 * Draw the sky objects (stars, sun, moon).
 * Translated by camPos so stars and celestial bodies appear infinitely far
 * as the camera flies around.  Lighting is temporarily disabled for these
 * unlit/self-luminous objects and restored afterwards.
 */
void   daynight_draw_sky_objects(const Vec3 *camPos);

/* Return the RGBA sky colour for the current g_timeOfDay */
Color4 daynight_get_sky_color(void);

/*
 * Night factor: 1.0 at midnight, 0.0 at noon (smooth cosine curve).
 * Used for star alpha fade and (in Phase 5) emissive lamps/windows.
 */
float  daynight_night_factor(void);

/*
 * How strongly the sun (GL_LIGHT0) and moon (GL_LIGHT1) are shining, 0..1.
 * Based on each body's height above the horizon, with an overlapping fade
 * through twilight. Shadows use these to fade out smoothly.
 */
float  daynight_sun_strength(void);
float  daynight_moon_strength(void);

/* Unit vector from the world origin toward the sun (moon is the negative) */
Vec3   daynight_sun_dir(void);

/*
 * Lamp factor: 0.0 in daylight, 1.0 at night, with a smooth ramp around
 * sunset/sunrise (driven by the sun's elevation, not the clock). Street lamps
 * and house windows use this to switch on and off.
 */
float  daynight_lamp_factor(void);

/* ---- Time controls ---------------------------------------------------- */
void   daynight_toggle_pause(void);
void   daynight_speed_up(void);
void   daynight_speed_down(void);
void   daynight_set_time(float hour);

#endif /* DAYNIGHT_H */

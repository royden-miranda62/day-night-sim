/*
 * daynight.c  —  Time-of-day clock, sky keyframes, sun/moon, stars, GL_LIGHT0
 *
 * KEYFRAME INTERPOLATION
 * ======================
 * Both sky colour (glClearColor) and directional light colours (ambient and
 * diffuse) are driven by 5 keyframes:
 *   0h (midnight) → 6h (dawn) → 12h (noon) → 18h (dusk) → 24h (midnight)
 * Hour 24 duplicates hour 0 so the 24-hour wrap is completely seamless.
 *
 * CELESTIAL ARC
 * =============
 * The sun moves along a tilted circular arc in 3D:
 *   - 06:00 (dawn)     : eastern horizon  (+X)
 *   - 12:00 (noon)     : high overhead    (+Y, slightly tilted in -Z)
 *   - 18:00 (dusk)     : western horizon  (-X)
 *   - 00:00 (midnight) : below horizon    (-Y)
 * The moon sits at the exact opposite point (-sunDir), so at midnight it is
 * high overhead.
 *
 * STARS
 * =====
 * 500 stars are generated once at startup on the upper unit hemisphere
 * using a fixed-seed LCG.  When drawn, the star dome is translated to the
 * camera position so stars appear infinitely far away (zero parallax).
 */

#include <GL/freeglut.h>
#include "daynight.h"

/* =========================================================================
 * Orbit & star constants
 * ====================================================================== */
#define ORBIT_TILT_DEG   20.0f   /* tilt of sun/moon plane from vertical   */
#define STAR_SEED        1337u   /* fixed seed for deterministic starfield */
#define STAR_MIN_Y       0.04f   /* keep stars slightly above the horizon  */
#define STAR_POINT_SIZE  2.0f

/* Sun/moon light fades over this range of body elevation (sin of angle).
 * Slightly below the horizon to slightly above, so the two lights overlap
 * during twilight. */
#define LIGHT_FADE_LO   -0.12f
#define LIGHT_FADE_HI    0.15f

/* Moonlight colour (cool blue-white) */
#define MOON_LIGHT_R     0.20f
#define MOON_LIGHT_G     0.25f
#define MOON_LIGHT_B     0.42f

/* =========================================================================
 * Global state (declared extern in daynight.h)
 * ====================================================================== */
float g_timeOfDay  = DAWN_HOUR;
int   g_timePaused = 0;
float g_timeSpeed  = TOD_SPEED;

/* =========================================================================
 * Keyframe tables (sky colour, light diffuse, light ambient)
 * ====================================================================== */
#define KF_COUNT 5

typedef struct {
    float h;
    float r, g, b;
} ColorKeyframe;

static const ColorKeyframe s_skyKF[KF_COUNT] = {
    {  0.0f, 0.02f, 0.02f, 0.10f },  /* midnight:  deep navy          */
    {  6.0f, 0.80f, 0.42f, 0.18f },  /* dawn:      warm orange-pink   */
    { 12.0f, 0.38f, 0.62f, 0.90f },  /* noon:      clear sky blue     */
    { 18.0f, 0.72f, 0.30f, 0.08f },  /* dusk:      burnt orange       */
    { 24.0f, 0.02f, 0.02f, 0.10f },  /* midnight2: matches hour 0     */
};

/* Directional light diffuse colour (moonlight at night, warm sun by day) */
static const ColorKeyframe s_lightDiffuseKF[KF_COUNT] = {
    {  0.0f, 0.18f, 0.22f, 0.38f },  /* midnight:  cool dim moonlight */
    {  6.0f, 0.90f, 0.55f, 0.30f },  /* dawn:      golden-orange      */
    { 12.0f, 1.00f, 0.96f, 0.88f },  /* noon:      bright warm white  */
    { 18.0f, 0.92f, 0.45f, 0.22f },  /* dusk:      deep amber         */
    { 24.0f, 0.18f, 0.22f, 0.38f },  /* midnight2: matches hour 0     */
};

/* Global ambient light so shadowed faces are never pitch black */
static const ColorKeyframe s_lightAmbientKF[KF_COUNT] = {
    {  0.0f, 0.08f, 0.09f, 0.16f },  /* midnight:  deep blue-grey     */
    {  6.0f, 0.28f, 0.20f, 0.16f },  /* dawn:      warm dim           */
    { 12.0f, 0.35f, 0.36f, 0.38f },  /* noon:      bright sky fill    */
    { 18.0f, 0.26f, 0.16f, 0.14f },  /* dusk:      warm dim           */
    { 24.0f, 0.08f, 0.09f, 0.16f },  /* midnight2: matches hour 0     */
};

/* =========================================================================
 * Starfield storage
 * ====================================================================== */
typedef struct {
    Vec3  dir;         /* unit direction on the upper hemisphere */
    float brightness;  /* [0.5, 1.0] for subtle twinkle variety  */
} Star;

static Star s_stars[STAR_COUNT];

/* =========================================================================
 * Internal helpers
 * ====================================================================== */

/*
 * eval_keyframes
 *   Generic linear interpolation across a 5-entry ColorKeyframe table.
 *   Reused for sky, diffuse light, and ambient light so there is no
 *   duplicated bracket-search logic.
 */
static Color4 eval_keyframes(const ColorKeyframe *kf, float hour)
{
    Color4 out;
    float  t;
    int    i;

    for (i = 0; i < KF_COUNT - 1; i++) {
        if (hour < kf[i + 1].h) break;
    }
    if (i >= KF_COUNT - 1) {
        i = KF_COUNT - 2;
    }

    t = (hour - kf[i].h) / (kf[i + 1].h - kf[i].h);
    t = CLAMPF(t, 0.0f, 1.0f);

    out.r = LERPF(kf[i].r, kf[i + 1].r, t);
    out.g = LERPF(kf[i].g, kf[i + 1].g, t);
    out.b = LERPF(kf[i].b, kf[i + 1].b, t);
    out.a = 1.0f;
    return out;
}

/*
 * compute_sun_direction
 *   Returns a unit vector pointing from the world origin toward the sun.
 *   At 06:00 sunAngle=0 (+X east); at 12:00 sunAngle=pi/2 (+Y zenith).
 */
static Vec3 compute_sun_direction(float hour)
{
    Vec3  dir;
    float sunAngle = (hour - DAWN_HOUR) * (2.0f * (float)M_PI / TOD_HOURS_PER_DAY);
    float tiltRad  = DEG2RAD(ORBIT_TILT_DEG);

    dir.x =  cosf(sunAngle);
    dir.y =  sinf(sunAngle) * cosf(tiltRad);
    dir.z = -sinf(sunAngle) * sinf(tiltRad);
    return dir;
}

/*
 * lcg_next_float
 *   Simple deterministic pseudo-random generator in [0, 1) using a local
 *   state so we never disturb the C stdlib rand() sequence.
 */
static float lcg_next_float(unsigned int *state)
{
    *state = (*state * 1664525u) + 1013904223u;
    return (float)(*state >> 8) / 16777216.0f;
}

/*
 * generate_stars
 *   Distribute STAR_COUNT points uniformly on the upper hemisphere using
 *   spherical coordinates (azimuth theta in [0, 2pi), height y in [STAR_MIN_Y, 1]).
 */
static void generate_stars(void)
{
    unsigned int rng = STAR_SEED;
    int i;

    for (i = 0; i < STAR_COUNT; i++) {
        float theta = lcg_next_float(&rng) * 2.0f * (float)M_PI;
        float y     = STAR_MIN_Y + lcg_next_float(&rng) * (1.0f - STAR_MIN_Y);
        float rXZ   = sqrtf(CLAMPF(1.0f - y * y, 0.0f, 1.0f));

        s_stars[i].dir.x = rXZ * cosf(theta);
        s_stars[i].dir.y = y;
        s_stars[i].dir.z = rXZ * sinf(theta);
        s_stars[i].brightness = 0.50f + 0.50f * lcg_next_float(&rng);
    }
}

/* =========================================================================
 * Public API
 * ====================================================================== */

void daynight_init(void)
{
    g_timeOfDay  = DAWN_HOUR;
    g_timePaused = 0;
    g_timeSpeed  = TOD_SPEED;
    generate_stars();
}

void daynight_update(float dt)
{
    Color4 sky;

    if (!g_timePaused) {
        g_timeOfDay += dt * g_timeSpeed;

        /* Wrap strictly into [0, 24) */
        while (g_timeOfDay >= TOD_HOURS_PER_DAY) {
            g_timeOfDay -= TOD_HOURS_PER_DAY;
        }
        while (g_timeOfDay < 0.0f) {
            g_timeOfDay += TOD_HOURS_PER_DAY;
        }
    }

    sky = daynight_get_sky_color();
    glClearColor(sky.r, sky.g, sky.b, 1.0f);
}

/*
 * smoothstep: 0 below lo, 1 above hi, with an S-shaped ease in between.
 */
static float smooth_step(float lo, float hi, float x)
{
    float t = CLAMPF((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/*
 * Sun and moon strength follow their height above the horizon (not the
 * clock). Each light fades in as its body rises and out as it sets, and the
 * two fades overlap around the horizon. That overlap is what removes the
 * old pop, where one light switched direction in a single frame.
 */
float daynight_sun_strength(void)
{
    return smooth_step(LIGHT_FADE_LO, LIGHT_FADE_HI,
                       compute_sun_direction(g_timeOfDay).y);
}

float daynight_moon_strength(void)
{
    return smooth_step(LIGHT_FADE_LO, LIGHT_FADE_HI,
                       -compute_sun_direction(g_timeOfDay).y);
}

/*
 * GL_LIGHT0 = sun, GL_LIGHT1 = moon. Both are directional (w = 0).
 * The ambient fill stays on LIGHT0 and follows the keyframes, so shadowed
 * faces never go black while the two lights trade places.
 */
void daynight_apply_lighting(void)
{
    Color4  amb   = eval_keyframes(s_lightAmbientKF, g_timeOfDay);
    Color4  diff  = eval_keyframes(s_lightDiffuseKF, g_timeOfDay);
    Vec3    sun   = compute_sun_direction(g_timeOfDay);
    float   sunK  = daynight_sun_strength();
    float   moonK = daynight_moon_strength();
    GLfloat ambient[4], sunDiffuse[4], sunSpecular[4], sunPos[4];
    GLfloat moonDiffuse[4], moonPos[4];
    GLfloat black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    ambient[0] = amb.r; ambient[1] = amb.g; ambient[2] = amb.b; ambient[3] = 1.0f;

    /* Sun: keyframe colour (amber at dawn/dusk, white at noon) x strength */
    sunDiffuse[0] = diff.r * sunK;
    sunDiffuse[1] = diff.g * sunK;
    sunDiffuse[2] = diff.b * sunK;
    sunDiffuse[3] = 1.0f;
    sunSpecular[0] = diff.r * 0.45f * sunK;
    sunSpecular[1] = diff.g * 0.45f * sunK;
    sunSpecular[2] = diff.b * 0.45f * sunK;
    sunSpecular[3] = 1.0f;

    /* Moon: cool blue-white x strength, no specular (not harsh) */
    moonDiffuse[0] = MOON_LIGHT_R * moonK;
    moonDiffuse[1] = MOON_LIGHT_G * moonK;
    moonDiffuse[2] = MOON_LIGHT_B * moonK;
    moonDiffuse[3] = 1.0f;

    /* w = 0 marks a light as directional (infinitely far) */
    sunPos[0]  =  sun.x; sunPos[1]  =  sun.y; sunPos[2]  =  sun.z; sunPos[3]  = 0.0f;
    moonPos[0] = -sun.x; moonPos[1] = -sun.y; moonPos[2] = -sun.z; moonPos[3] = 0.0f;

    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);

    glLightfv(GL_LIGHT0, GL_AMBIENT,  ambient);
    glLightfv(GL_LIGHT0, GL_DIFFUSE,  sunDiffuse);
    glLightfv(GL_LIGHT0, GL_SPECULAR, sunSpecular);
    glLightfv(GL_LIGHT0, GL_POSITION, sunPos);

    glLightfv(GL_LIGHT1, GL_AMBIENT,  black);
    glLightfv(GL_LIGHT1, GL_DIFFUSE,  moonDiffuse);
    glLightfv(GL_LIGHT1, GL_SPECULAR, black);
    glLightfv(GL_LIGHT1, GL_POSITION, moonPos);

    /* Let glColor* set ambient and diffuse material properties */
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT, GL_AMBIENT_AND_DIFFUSE);

    /* Keep surface normals unit-length even when objects are scaled */
    glEnable(GL_NORMALIZE);
}

void daynight_draw_sky_objects(const Vec3 *camPos)
{
    Vec3  sunDir  = compute_sun_direction(g_timeOfDay);
    Vec3  moonDir = { -sunDir.x, -sunDir.y, -sunDir.z };
    float nf      = daynight_night_factor();
    float starAlpha;
    int   i;

    /*
     * Stars, sun, and moon are self-luminous (unlit).  We also disable depth
     * writes (glDepthMask(GL_FALSE)) and draw them BEFORE the ground/town so
     * that terrain and buildings always render cleanly in front of them.
     */
    glDisable(GL_LIGHTING);
    glDepthMask(GL_FALSE);

    glPushMatrix();
    /* Translate to camera position so celestial objects have zero parallax */
    glTranslatef(camPos->x, camPos->y, camPos->z);

    /* ---- Stars (alpha-blended GL_POINTS, fade in at night) ----------- */
    starAlpha = CLAMPF((nf - 0.35f) / 0.45f, 0.0f, 1.0f);
    if (starAlpha > 0.01f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glPointSize(STAR_POINT_SIZE);

        glBegin(GL_POINTS);
        for (i = 0; i < STAR_COUNT; i++) {
            float b = s_stars[i].brightness;
            glColor4f(b, b, b * 0.95f + 0.05f, starAlpha);
            glVertex3f(s_stars[i].dir.x * STAR_DOME_RADIUS,
                       s_stars[i].dir.y * STAR_DOME_RADIUS,
                       s_stars[i].dir.z * STAR_DOME_RADIUS);
        }
        glEnd();

        glDisable(GL_BLEND);
    }

    /* ---- Sun sphere (skip when well below horizon) -------------------- */
    if (sunDir.y > -0.10f) {
        /* Shift sun colour from warm orange at horizon to bright yellow at noon */
        float elev = CLAMPF(sunDir.y, 0.0f, 1.0f);
        glPushMatrix();
        glTranslatef(sunDir.x * CELESTIAL_ORBIT_RADIUS,
                     sunDir.y * CELESTIAL_ORBIT_RADIUS,
                     sunDir.z * CELESTIAL_ORBIT_RADIUS);
        glColor3f(1.0f, LERPF(0.55f, 0.95f, elev), LERPF(0.15f, 0.65f, elev));
        glutSolidSphere(SUN_RADIUS, 20, 16);
        glPopMatrix();
    }

    /* ---- Moon sphere (skip when well below horizon) ------------------- */
    if (moonDir.y > -0.10f) {
        glPushMatrix();
        glTranslatef(moonDir.x * CELESTIAL_ORBIT_RADIUS,
                     moonDir.y * CELESTIAL_ORBIT_RADIUS,
                     moonDir.z * CELESTIAL_ORBIT_RADIUS);
        glColor3f(0.84f, 0.88f, 0.96f);
        glutSolidSphere(MOON_RADIUS, 16, 12);
        glPopMatrix();
    }

    glPopMatrix();

    /* Restore depth writing and lighting for the 3D scene */
    glDepthMask(GL_TRUE);
    glEnable(GL_LIGHTING);
}

Color4 daynight_get_sky_color(void)
{
    return eval_keyframes(s_skyKF, g_timeOfDay);
}

float daynight_night_factor(void)
{
    float angle = 2.0f * (float)M_PI * (g_timeOfDay / TOD_HOURS_PER_DAY);
    float c     = cosf(angle);
    return CLAMPF((c + 1.0f) * 0.5f, 0.0f, 1.0f);
}

Vec3 daynight_sun_dir(void)
{
    return compute_sun_direction(g_timeOfDay);
}

/*
 * Lamps start fading in when the sun is 0.20 above the horizon (late
 * afternoon) and are fully on once it is 0.05 below it. smoothstep gives a
 * gentle ease at both ends instead of a linear ramp.
 */
float daynight_lamp_factor(void)
{
    float elev = compute_sun_direction(g_timeOfDay).y;
    float t    = CLAMPF((0.20f - elev) / 0.25f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* =========================================================================
 * Time controls
 * ====================================================================== */

void daynight_toggle_pause(void)
{
    g_timePaused = !g_timePaused;
}

void daynight_speed_up(void)
{
    g_timeSpeed *= 2.0f;
    if (g_timeSpeed > TOD_SPEED_MAX) {
        g_timeSpeed = TOD_SPEED_MAX;
    }
}

void daynight_speed_down(void)
{
    g_timeSpeed *= 0.5f;
    if (g_timeSpeed < TOD_SPEED_MIN) {
        g_timeSpeed = TOD_SPEED_MIN;
    }
}

void daynight_set_time(float hour)
{
    while (hour >= TOD_HOURS_PER_DAY) hour -= TOD_HOURS_PER_DAY;
    while (hour < 0.0f)               hour += TOD_HOURS_PER_DAY;
    g_timeOfDay = hour;
}

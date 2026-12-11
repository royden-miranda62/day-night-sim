/*
 * camera.c  -  Free-fly ("noclip") camera implementation
 *
 * Forward vector from yaw/pitch (standard FPS math):
 *   fx =  sin(yaw) * cos(pitch)
 *   fy =  sin(pitch)
 *   fz = -cos(yaw) * cos(pitch)     (-Z is "forward" in OpenGL)
 * Right vector (horizontal only, so strafing never changes height):
 *   rx = cos(yaw),  rz = sin(yaw)
 */

#include <GL/freeglut.h>
#include <ctype.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "camera.h"

Camera g_camera;
int    g_keyState[256];
float  g_camBoundXZ = CAM_BOUND_XZ;

/* Benchmark presets: aerial viewpoints of the 200x200 village. */
static const struct {
    Vec3  pos;
    float yaw;
    float pitch;
} s_presets[CAM_PRESET_COUNT] = {
    { {   0.0f, 150.0f, 170.0f },   0.0f, -41.0f },  /* 0: high overview   */
    { { 150.0f,  90.0f, 150.0f }, 315.0f, -23.0f },  /* 1: corner diagonal */
    { {   0.0f,  25.0f, 140.0f },   0.0f, -10.0f },  /* 2: low approach    */
    { {   0.0f,  50.0f,  55.0f },   0.0f, -41.5f },  /* 3: fountain (benchmark view) */
};

/* True if the key is currently held (case-insensitive). */
static int held(int c)
{
    return g_keyState[tolower(c)] || g_keyState[toupper(c)];
}

void camera_init(void)
{
    int i;
    for (i = 0; i < 256; i++) g_keyState[i] = 0;

    g_camera.pos.x = 0.0f;
    g_camera.pos.y = 120.0f;
    g_camera.pos.z = 200.0f;
    g_camera.yaw   = 0.0f;
    g_camera.pitch = -30.0f;     /* looking down at the village */
    g_camera.speed = CAM_MOVE_SPEED;
    g_camera.boost = 0;
    g_camera.captured = 0;
    g_camera.orbit = 0;
}

/* Set the view transform. Must run BEFORE glLightfv(GL_LIGHT0, GL_POSITION)
 * because OpenGL multiplies light positions by the current modelview matrix
 * at the moment they are set. */
void camera_apply(void)
{
    float yr = DEG2RAD(g_camera.yaw);
    float pr = DEG2RAD(g_camera.pitch);
    float fx =  sinf(yr) * cosf(pr);
    float fy =  sinf(pr);
    float fz = -cosf(yr) * cosf(pr);

    gluLookAt(g_camera.pos.x,      g_camera.pos.y,      g_camera.pos.z,
              g_camera.pos.x + fx, g_camera.pos.y + fy, g_camera.pos.z + fz,
              0.0f, 1.0f, 0.0f);
}

/* =========================================================================
 * ORBIT MODE
 *
 * The camera travels on a circle around the village centre and keeps
 * looking at it:
 *      x = R * sin(angle),   z = R * cos(angle),   y = height (+ small bob)
 * The radius and height EASE toward their targets, and the view direction is
 * smoothed too, so switching orbit on from anywhere is a gentle swing and
 * never a jump.
 * ====================================================================== */

/* Shortest signed difference between two angles in degrees, in [-180, 180] */
static float angle_diff(float from, float to)
{
    float d = fmodf(to - from, 360.0f);
    if (d >  180.0f) d -= 360.0f;
    if (d < -180.0f) d += 360.0f;
    return d;
}

void camera_set_orbit(int on)
{
    float r, maxR;

    if (!on) { g_camera.orbit = 0; return; }

    /* Start the orbit from where the camera is now */
    r    = sqrtf(g_camera.pos.x * g_camera.pos.x + g_camera.pos.z * g_camera.pos.z);
    maxR = g_camBoundXZ - 20.0f;

    g_camera.orbitAngle  = RAD2DEG(atan2f(g_camera.pos.x, g_camera.pos.z));
    g_camera.orbitRadius = r;
    g_camera.orbitRadiusTarget = (r < ORBIT_MIN_RADIUS) ? ORBIT_DEFAULT_RADIUS : r;
    if (g_camera.orbitRadiusTarget > maxR) g_camera.orbitRadiusTarget = maxR;

    g_camera.orbitHeight = g_camera.pos.y;
    g_camera.orbitHeightTarget = CLAMPF(g_camera.pos.y, ORBIT_MIN_HEIGHT, ORBIT_MAX_HEIGHT);
    g_camera.orbitTime   = 0.0f;
    g_camera.orbit       = 1;
}

void camera_toggle_orbit(void)
{
    camera_set_orbit(!g_camera.orbit);
}

/* Ease 'cur' toward 'target', but never faster than maxStep per call. The cap
 * stops the glide-in from starting with a sudden lurch. */
static float approach(float cur, float target, float k, float maxStep)
{
    float d = (target - cur) * k;
    if (d >  maxStep) d =  maxStep;
    if (d < -maxStep) d = -maxStep;
    return cur + d;
}

static void update_orbit(float dt)
{
    float k     = 1.0f - expf(-ORBIT_EASE * dt);
    float kLook = 1.0f - expf(-ORBIT_LOOK_EASE * dt);
    float dx, dy, dz, targetYaw, targetPitch;

    g_camera.orbitTime  += dt;
    /* Orbit speed follows the camera speed setting (wheel / [ ]) */
    g_camera.orbitAngle += ORBIT_DEG_PER_SEC * (g_camera.speed / CAM_MOVE_SPEED) * dt;
    if (g_camera.orbitAngle > 360.0f) g_camera.orbitAngle -= 360.0f;

    g_camera.orbitRadius = approach(g_camera.orbitRadius, g_camera.orbitRadiusTarget, k, ORBIT_MAX_APPROACH * dt);
    g_camera.orbitHeight = approach(g_camera.orbitHeight, g_camera.orbitHeightTarget, k, ORBIT_MAX_APPROACH * dt);

    g_camera.pos.x = g_camera.orbitRadius * sinf(DEG2RAD(g_camera.orbitAngle));
    g_camera.pos.z = g_camera.orbitRadius * cosf(DEG2RAD(g_camera.orbitAngle));
    g_camera.pos.y = g_camera.orbitHeight
                   + ORBIT_BOB * sinf(g_camera.orbitTime * ORBIT_BOB_RATE);
    g_camera.pos.y = CLAMPF(g_camera.pos.y, CAM_BOUND_Y_MIN, CAM_BOUND_Y_MAX);

    /* Aim at the village centre, turning smoothly */
    dx = -g_camera.pos.x;
    dy = ORBIT_TARGET_Y - g_camera.pos.y;
    dz = -g_camera.pos.z;
    targetYaw   = RAD2DEG(atan2f(dx, -dz));
    targetPitch = RAD2DEG(atan2f(dy, sqrtf(dx * dx + dz * dz)));

    g_camera.yaw  += angle_diff(g_camera.yaw, targetYaw) * kLook;
    g_camera.pitch += (targetPitch - g_camera.pitch) * kLook;
    g_camera.pitch  = CLAMPF(g_camera.pitch, CAM_PITCH_MIN, CAM_PITCH_MAX);
}

/*
 * Stuck-key protection (Windows).
 *
 * GLUT only reports a key release if the window is focused at that moment.
 * Alt-tab, the Windows key, a notification, or Ctrl+key combinations can make
 * the release event never arrive, leaving a key "held" forever. So every frame
 * we ask Windows what is really pressed and clear any key that is not, and we
 * clear everything if the window is not the active one. Shift/Ctrl are read
 * directly here too, which is more reliable than GLUT's special-key events.
 */
static void sync_keys(void)
{
#ifdef _WIN32
    static const struct { char key; int vk; } k_map[] = {
        { 'w', 'W' }, { 'a', 'A' }, { 's', 'S' }, { 'd', 'D' },
        { 'e', 'E' }, { 'q', 'Q' }, { 'c', 'C' }, { ' ', VK_SPACE }
    };
    int i;

    if (GetActiveWindow() == NULL) {          /* window lost focus */
        for (i = 0; i < 256; i++) g_keyState[i] = 0;
        g_camera.boost = 0;
        return;
    }
    for (i = 0; i < (int)(sizeof(k_map) / sizeof(k_map[0])); i++)
        if (!(GetAsyncKeyState(k_map[i].vk) & 0x8000))
            g_keyState[(int)k_map[i].key] = 0;

    g_camera.boost = (GetAsyncKeyState(VK_SHIFT)   & 0x8000) ? 1 : 0;
    g_keyState[0]  = (GetAsyncKeyState(VK_CONTROL) & 0x8000) ? 1 : 0;  /* Ctrl flag */
#endif
}

/* Apply held keys, scaled by dt so speed is frame-rate independent. */
void camera_move(float dt)
{
    float yr, pr, fx, fy, fz, rx, rz, spd;

    sync_keys();
    if (dt > CAM_DT_MAX) dt = CAM_DT_MAX;

    if (g_camera.orbit) {          /* orbit mode drives the camera itself */
        update_orbit(dt);
        return;
    }

    yr = DEG2RAD(g_camera.yaw);
    pr = DEG2RAD(g_camera.pitch);
    fx =  sinf(yr) * cosf(pr);
    fy =  sinf(pr);
    fz = -cosf(yr) * cosf(pr);
    rx =  cosf(yr);
    rz =  sinf(yr);

    spd = g_camera.speed * (g_camera.boost ? CAM_BOOST_MULT : 1.0f) * dt;

    if (held('w')) { g_camera.pos.x += fx * spd; g_camera.pos.y += fy * spd; g_camera.pos.z += fz * spd; }
    if (held('s')) { g_camera.pos.x -= fx * spd; g_camera.pos.y -= fy * spd; g_camera.pos.z -= fz * spd; }
    if (held('a')) { g_camera.pos.x -= rx * spd; g_camera.pos.z -= rz * spd; }
    if (held('d')) { g_camera.pos.x += rx * spd; g_camera.pos.z += rz * spd; }
    if (held(' ') || held('e'))            g_camera.pos.y += spd;
    if (held('c') || held('q') || g_keyState[0]) g_camera.pos.y -= spd;
    /* g_keyState[0] is used as the "Ctrl held" flag, see camera_special_*. */

    /* Keep the camera inside the world box */
    g_camera.pos.x = CLAMPF(g_camera.pos.x, -g_camBoundXZ, g_camBoundXZ);
    g_camera.pos.z = CLAMPF(g_camera.pos.z, -g_camBoundXZ, g_camBoundXZ);
    g_camera.pos.y = CLAMPF(g_camera.pos.y, CAM_BOUND_Y_MIN, CAM_BOUND_Y_MAX);
}

void camera_set_preset(int index)
{
    if (index < 0 || index >= CAM_PRESET_COUNT) return;
    g_camera.orbit = 0;
    g_camera.pos   = s_presets[index].pos;
    g_camera.yaw   = s_presets[index].yaw;
    g_camera.pitch = s_presets[index].pitch;
}

/* ---- Keyboard ---------------------------------------------------------- */

/* Store keys lowercase. On key-up clear BOTH cases: if you release Shift
 * before W, GLUT reports 'w' going up after 'W' went down, which would
 * otherwise leave the key stuck. */
void camera_key_down(unsigned char key)
{
    int k = tolower(key);

    /* Any movement key hands control back to the player */
    if (g_camera.orbit &&
        (k == 'w' || k == 'a' || k == 's' || k == 'd' ||
         k == ' ' || k == 'e' || k == 'q' || k == 'c'))
        g_camera.orbit = 0;

    g_keyState[k] = 1;
}

void camera_key_up(unsigned char key)
{
    g_keyState[tolower(key)] = 0;
    g_keyState[toupper(key)] = 0;
}

/* Shift and Ctrl arrive as "special" keys in freeglut 3.x. Ctrl is stored
 * in slot 0 (NUL is never a real typed key). */
void camera_special_down(int key)
{
    if (key == GLUT_KEY_SHIFT_L || key == GLUT_KEY_SHIFT_R) g_camera.boost = 1;
    if (key == GLUT_KEY_CTRL_L  || key == GLUT_KEY_CTRL_R)  g_keyState[0] = 1;
}

void camera_special_up(int key)
{
    if (key == GLUT_KEY_SHIFT_L || key == GLUT_KEY_SHIFT_R) g_camera.boost = 0;
    if (key == GLUT_KEY_CTRL_L  || key == GLUT_KEY_CTRL_R)  g_keyState[0] = 0;
}

/* ---- Speed ------------------------------------------------------------- */

void camera_adjust_speed(int dir)
{
    if (dir > 0) g_camera.speed *= CAM_SPEED_STEP;
    else         g_camera.speed /= CAM_SPEED_STEP;
    g_camera.speed = CLAMPF(g_camera.speed, CAM_SPEED_MIN, CAM_SPEED_MAX);
}

void camera_on_wheel(int wheel, int dir, int x, int y)
{
    (void)wheel; (void)x; (void)y;
    camera_adjust_speed(dir);
}

/* ---- Mouse capture and look -------------------------------------------- */

/* Capturing hides the cursor and warps it to the window centre. Every frame
 * we measure how far the cursor moved from the centre, turn that into
 * yaw/pitch, then warp it back. */
void camera_set_capture(int on)
{
    g_camera.captured = on ? 1 : 0;
    if (on) {
        glutSetCursor(GLUT_CURSOR_NONE);
        glutWarpPointer(glutGet(GLUT_WINDOW_WIDTH) / 2,
                        glutGet(GLUT_WINDOW_HEIGHT) / 2);
    } else {
        glutSetCursor(GLUT_CURSOR_LEFT_ARROW);
    }
}

void camera_toggle_capture(void)
{
    camera_set_capture(!g_camera.captured);
}

/* Register this for BOTH glutPassiveMotionFunc and glutMotionFunc. */
void camera_on_passive_motion(int x, int y)
{
    int cx, cy, dx, dy;

    if (!g_camera.captured) return;

    cx = glutGet(GLUT_WINDOW_WIDTH)  / 2;
    cy = glutGet(GLUT_WINDOW_HEIGHT) / 2;
    dx = x - cx;
    dy = y - cy;
    if (dx == 0 && dy == 0) return;   /* the event caused by our own warp */

    if (g_camera.orbit) {             /* orbit owns the view: just keep the cursor centred */
        glutWarpPointer(cx, cy);
        return;
    }

    g_camera.yaw   += (float)dx * CAM_MOUSE_SENS;
    g_camera.pitch -= (float)dy * CAM_MOUSE_SENS;   /* screen-down = look down */
    g_camera.pitch  = CLAMPF(g_camera.pitch, CAM_PITCH_MIN, CAM_PITCH_MAX);

    glutWarpPointer(cx, cy);
}

/* ---- Legacy adapters (so the old main.c still compiles) ---------------- */

void camera_on_mouse_button(int button, int state, int x, int y)
{
    (void)button; (void)state; (void)x; (void)y;   /* look is now capture-based */
}

void camera_on_mouse_motion(int x, int y)
{
    camera_on_passive_motion(x, y);
}

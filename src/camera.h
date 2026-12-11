/*
 * camera.h  -  Free-fly ("noclip") camera: position, orientation, input
 *
 * yaw   : rotation about world Y (degrees). 0 = looking toward -Z.
 * pitch : up/down angle (degrees), positive = look up, clamped to +-89.
 *
 * Controls:
 *   W / S             move along the full 3D look direction
 *   A / D             strafe left / right (horizontal)
 *   Space / E         fly straight up
 *   C / Q / Ctrl      fly straight down
 *   Shift             speed boost
 *   Mouse             look (while captured)
 *   Mouse wheel / +/- change base speed
 *   Tab               capture / release the mouse
 *   O                 orbit mode: circle the village automatically
 *                     (any movement key leaves it; wheel / [ ] = orbit speed)
 *   1 / 2 / 3         jump to benchmark presets
 */
#ifndef CAMERA_H
#define CAMERA_H

#include "common.h"

/* ---- Tuning constants -------------------------------------------------- */
#define CAM_MOVE_SPEED     30.0f   /* default base speed, units per second   */
#define CAM_SPEED_MIN       2.0f
#define CAM_SPEED_MAX     400.0f
#define CAM_SPEED_STEP      1.15f  /* multiplier per wheel notch / +/- press */
#define CAM_BOOST_MULT      3.0f   /* Shift multiplier                       */
#define CAM_MOUSE_SENS      0.15f  /* degrees per pixel                      */
#define CAM_PITCH_MIN     -89.0f
#define CAM_PITCH_MAX      89.0f
#define CAM_DT_MAX          0.1f   /* ignore huge frame gaps (window drags)  */

/* Camera is kept inside this box so you cannot fly off into nothing */
#define CAM_BOUND_XZ      600.0f
#define CAM_BOUND_Y_MIN     2.0f
#define CAM_BOUND_Y_MAX   400.0f

#define CAM_PRESET_COUNT    4

/* ---- Orbit mode -------------------------------------------------------- */
#define ORBIT_DEG_PER_SEC     8.0f   /* at the default camera speed (45 s per lap) */
#define ORBIT_DEFAULT_RADIUS  230.0f /* used when entering from near the centre    */
#define ORBIT_MIN_RADIUS       60.0f
#define ORBIT_MIN_HEIGHT       25.0f
#define ORBIT_MAX_HEIGHT      300.0f
#define ORBIT_TARGET_Y          5.0f /* the point the camera looks at (village centre) */
#define ORBIT_BOB              10.0f /* gentle up/down drift, 0 to disable          */
#define ORBIT_BOB_RATE          0.4f /* radians per second                          */
#define ORBIT_EASE              1.5f /* how fast radius/height settle (per second)  */
#define ORBIT_LOOK_EASE         5.0f /* how fast the view turns toward the centre   */
#define ORBIT_MAX_APPROACH     45.0f /* top speed (units/s) when easing radius/height */

/* ---- Camera state ------------------------------------------------------ */
typedef struct {
    Vec3  pos;
    float yaw;
    float pitch;
    float speed;        /* current base speed (units/s)                  */
    int   boost;        /* 1 while Shift is held                         */
    int   captured;     /* 1 while the mouse is captured for look        */

    /* Orbit mode state */
    int   orbit;                /* 1 while orbiting                       */
    float orbitAngle;           /* degrees around the village centre      */
    float orbitRadius;          /* current radius (eases to the target)   */
    float orbitRadiusTarget;
    float orbitHeight;          /* current height (eases to the target)   */
    float orbitHeightTarget;
    float orbitTime;            /* seconds in orbit, drives the height bob */
} Camera;

extern Camera g_camera;

/* Key state indexed by ASCII (lowercase). Written by camera_key_down/up. */
extern int g_keyState[256];

/* Half-extent of the area the camera may roam on X and Z. Starts at
 * CAM_BOUND_XZ; scene.c widens it when the village is tiled. */
extern float g_camBoundXZ;

/* ---- Public API -------------------------------------------------------- */
void camera_init(void);
void camera_apply(void);                 /* call after glLoadIdentity()     */
void camera_move(float dt);              /* call from idle                  */
void camera_set_preset(int index);

/* Input adapters (call from the GLUT callbacks in main.c) */
void camera_key_down(unsigned char key); /* glutKeyboardFunc                */
void camera_key_up(unsigned char key);   /* glutKeyboardUpFunc              */
void camera_special_down(int key);       /* glutSpecialFunc (Shift/Ctrl)    */
void camera_special_up(int key);         /* glutSpecialUpFunc               */
void camera_on_passive_motion(int x, int y); /* glutPassiveMotionFunc AND
                                                glutMotionFunc               */
void camera_on_wheel(int wheel, int dir, int x, int y); /* glutMouseWheelFunc */
void camera_adjust_speed(int dir);       /* +1 faster, -1 slower            */
void camera_set_capture(int on);
void camera_toggle_capture(void);

/* Orbit mode: start / stop / flip. Leaving keeps the current position and view. */
void camera_set_orbit(int on);
void camera_toggle_orbit(void);

/* Legacy adapters kept so the old main.c still compiles */
void camera_on_mouse_button(int button, int state, int x, int y);
void camera_on_mouse_motion(int x, int y);

#endif /* CAMERA_H */

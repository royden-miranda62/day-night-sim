/*
 * main.c  -  GLUT entry point and all rendering / input callbacks
 *
 * Current state:
 *   - Free-fly (noclip) camera with captured-mouse look
 *   - Floating village island (see scene.c) with day-night lighting
 *   - HUD with FPS, frame time, object/triangle counts and toggle states
 *   - Optimization toggles (back-face culling live; others come later)
 *
 * MODULES USED
 *   camera.c   position, orientation, key/mouse input
 *   daynight.c simulated clock, sky colour keyframes, lighting
 *   scene.c    village layout and drawing      models.c  procedural models
 *   perf.c     toggles, FPS counter, vsync     hud.c     2D text overlay
 *
 * BUILD
 *   cmake --build build --target daynight
 *
 * RUN  (from workspace root)
 *   build\daynight.exe
 *
 * CONTROLS
 *   W / S              fly forward / backward along the look direction
 *   A / D              strafe left / right
 *   Space / E          fly up
 *   C / Q / Ctrl      fly down
 *   Shift              speed boost
 *   Mouse              look (while captured)
 *   Tab                release / recapture the mouse (left click also recaptures)
 *   Mouse wheel, [ ]   camera speed
 *   1 / 2 / 3 / 4      jump to camera preset (4 = fountain, the benchmark view)
 *   O                  orbit camera (any movement key leaves it)
 *   B / Shift+B        run the automated benchmark: standard / full (Esc aborts)
 *   P                  pause / resume day-night cycle
 *   + / -              speed up / slow down day-night cycle
 *   F1 / F2 / F3 / F4  jump to Dawn / Noon / Dusk / Midnight
 *   , / .              fewer / more villages (stress test)
 *   F5 - F9            toggle: display lists, vertex arrays, back-face cull,
 *                      frustum cull, LOD
 *   G                  toggle shadows
 *   V                  toggle vsync (Windows)
 *   H                  show / hide help panel
 *   Escape             quit cleanly
 */

#include <GL/freeglut.h>
#include <stdio.h>

#include "common.h"
#include "camera.h"
#include "daynight.h"
#include "scene.h"
#include "perf.h"
#include "hud.h"
#include "bench.h"

/* =========================================================================
 * Forward declarations of all static (file-private) functions
 * ====================================================================== */
static void display(void);
static void reshape(int w, int h);
static void idle(void);
static void keyboard_down(unsigned char key, int x, int y);
static void keyboard_up(unsigned char key, int x, int y);
static void special_down(int key, int x, int y);
static void special_up(int key, int x, int y);
static void mouse_button(int button, int state, int x, int y);
static void mouse_motion(int x, int y);

/* =========================================================================
 * GLUT CALLBACKS
 * ====================================================================== */

/*
 * display
 *   Main render callback.
 *
 *   Call order matters:
 *     1. glClear           - erase last frame
 *     2. glLoadIdentity    - reset modelview
 *     3. camera_apply      - apply view transform (gluLookAt)
 *     4. lighting          - set light position in world space
 *     5. draw scene
 *     6. HUD               - 2D overlay, always last
 *     7. glutSwapBuffers   - present the finished frame
 *     8. perf_frame_tick   - count the frame
 */
static void display(void)
{
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    /* View transform first; GL_LIGHT0 position is set after it so the light
     * stays fixed in world space instead of moving with the camera. */
    camera_apply();
    daynight_apply_lighting();

    /*
     * Back-face culling optimization: skip triangles facing away from the
     * camera. Works because all models wind counter-clockwise (glFrontFace
     * is GL_CCW). If something turns see-through when this is ON, that
     * model has a winding bug.
     */
    if (g_cfg.backfaceCull) glEnable(GL_CULL_FACE);
    else                    glDisable(GL_CULL_FACE);

    /* ---- Draw scene ---------------------------------------------------- */
    daynight_draw_sky_objects(&g_camera.pos);
    scene_draw();
    scene_draw_shadows();   /* planar shadows, after opaque geometry */
    scene_draw_glow();      /* night halos + light pools, additive, after opaque */

    /* 2D overlay (turns culling off itself and restores state after) */
    hud_draw();

    glutSwapBuffers();
    perf_frame_tick();
    bench_frame();          /* advances the benchmark state machine */
}

/*
 * reshape
 *   Resets the viewport and perspective projection on window resize.
 */
static void reshape(int w, int h)
{
    if (h == 0)
        h = 1;

    glViewport(0, 0, w, h);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();

    /*
     * gluPerspective(fovy, aspect, zNear, zFar)
     *   fovy   = 60 deg vertical field of view
     *   zNear  = 1.0  - larger near plane = less depth flicker on road layers
     *   zFar   = 2000 - raise to ~4000 for the biggest stress-test grids
     */
    gluPerspective(60.0, (double)w / (double)h, 1.0, 2000.0);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    /* If the mouse is captured, re-centre it for the new window size */
    if (g_camera.captured)
        camera_set_capture(1);
}

/*
 * idle
 *   Simulation heartbeat: advance time, move camera, request a redraw.
 */
static void idle(void)
{
    static int s_lastMs = -1;
    int nowMs;
    float dt;

    nowMs = glutGet(GLUT_ELAPSED_TIME);

    if (s_lastMs < 0)
    {
        s_lastMs = nowMs;
        return;
    }

    dt = (float)(nowMs - s_lastMs) / 1000.0f;
    s_lastMs = nowMs;

    /* Cap dt at 100 ms so window drags or breakpoints don't teleport things */
    if (dt > 0.1f)
        dt = 0.1f;

    daynight_update(dt);
    if (!bench_active())    /* the benchmark owns the camera while it runs */
        camera_move(dt);

    glutPostRedisplay();
}

/*
 * keyboard_down
 *   ASCII key press: records held keys for the camera and handles one-shot
 *   actions.
 */
static void keyboard_down(unsigned char key, int x, int y)
{
    (void)x;
    (void)y;

    camera_key_down(key);

    /* While benchmarking, every key is ignored except abort (Esc or B) */
    if (bench_active()) {
        if (key == 27 || key == 'b' || key == 'B') bench_stop();
        return;
    }

    switch (key)
    {
    case 27:  glutLeaveMainLoop();                   break; /* Escape        */
    case 9:   camera_toggle_capture();               break; /* Tab           */
    case '1': camera_set_preset(0);                  break;
    case '2': camera_set_preset(1);                  break;
    case '3': camera_set_preset(2);                  break;
    case '4': camera_set_preset(3);                  break; /* fountain view */
    case 'o':
    case 'O': camera_toggle_orbit();                 break; /* orbit camera  */
    case 'b': bench_start(0);                        break; /* standard run  */
    case 'B': bench_start(1);                        break; /* full run      */
    case 'p':
    case 'P': daynight_toggle_pause();               break;
    case '+':
    case '=': daynight_speed_up();                   break;
    case '-':
    case '_': daynight_speed_down();                 break;
    case ']': camera_adjust_speed(1);                break; /* faster camera */
    case '[': camera_adjust_speed(-1);               break; /* slower camera */
    case '.': scene_tiles_step(1);                   break; /* more villages */
    case ',': scene_tiles_step(-1);                  break; /* fewer villages*/
    case 'v':
    case 'V': perf_set_vsync(g_vsync != 1);          break; /* toggle vsync  */
    case 'h':
    case 'H': hud_toggle_help();                     break;
    case 'g':
    case 'G': perf_toggle(PERF_SHADOWS);             break; /* shadows       */
    default:  break;
    }
}

static void keyboard_up(unsigned char key, int x, int y)
{
    (void)x;
    (void)y;
    camera_key_up(key);
}

/*
 * special_down
 *   Function keys, Shift, Ctrl. F1-F4 jump the clock; F5-F9 toggle the
 *   optimizations (indices 0-4 in perf.h).
 */
static void special_down(int key, int x, int y)
{
    (void)x;
    (void)y;

    camera_special_down(key);
    if (bench_active()) return;   /* no toggles while benchmarking */

    switch (key)
    {
    case GLUT_KEY_F1: daynight_set_time(DAWN_HOUR);     break;
    case GLUT_KEY_F2: daynight_set_time(NOON_HOUR);     break;
    case GLUT_KEY_F3: daynight_set_time(DUSK_HOUR);     break;
    case GLUT_KEY_F4: daynight_set_time(MIDNIGHT_HOUR); break;
    case GLUT_KEY_F5: perf_toggle(PERF_DISPLAY_LISTS);  break;
    case GLUT_KEY_F6: perf_toggle(PERF_VERTEX_ARRAYS);  break;
    case GLUT_KEY_F7: perf_toggle(PERF_BACKFACE_CULL);  break;
    case GLUT_KEY_F8: perf_toggle(PERF_FRUSTUM_CULL);   break;
    case GLUT_KEY_F9: perf_toggle(PERF_LOD);            break;
    default:          break;
    }
}

static void special_up(int key, int x, int y)
{
    (void)x;
    (void)y;
    camera_special_up(key);
}

/* A left click recaptures the mouse if it was released with Tab */
static void mouse_button(int button, int state, int x, int y)
{
    (void)x;
    (void)y;
    if (bench_active()) return;
    if (button == GLUT_LEFT_BUTTON && state == GLUT_DOWN && !g_camera.captured)
        camera_set_capture(1);
}

/* Mouse moved with a button held: keep looking */
static void mouse_motion(int x, int y)
{
    camera_on_passive_motion(x, y);
}

/* =========================================================================
 * ENTRY POINT
 * ====================================================================== */

int main(int argc, char **argv)
{
    Color4 initSky;

    glutInit(&argc, argv);

    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB | GLUT_DEPTH | GLUT_STENCIL);
    glutInitWindowSize(WINDOW_WIDTH, WINDOW_HEIGHT);
    glutInitWindowPosition(100, 100);
    glutCreateWindow(WINDOW_TITLE);

    /* ---- Global OpenGL state ------------------------------------------ */
    glEnable(GL_DEPTH_TEST);
    glShadeModel(GL_SMOOTH);

    /* CCW winding is front-facing. Culling is switched per frame by F7. */
    glFrontFace(GL_CCW);

    /* ---- Subsystem init ----------------------------------------------- */
    camera_init();
    daynight_init();
    scene_init();
    perf_init();            /* needs the GL context; sets vsync ON */

    initSky = daynight_get_sky_color();
    glClearColor(initSky.r, initSky.g, initSky.b, 1.0f);

    /* ---- Register GLUT callbacks --------------------------------------- */
    glutDisplayFunc(display);
    glutReshapeFunc(reshape);
    glutIdleFunc(idle);
    glutKeyboardFunc(keyboard_down);
    glutKeyboardUpFunc(keyboard_up);
    glutSpecialFunc(special_down);
    glutSpecialUpFunc(special_up);
    glutMouseFunc(mouse_button);
    glutMotionFunc(mouse_motion);
    glutPassiveMotionFunc(camera_on_passive_motion);
    glutMouseWheelFunc(camera_on_wheel);

    camera_set_capture(1);

    printf("=== Day-Night Village Simulation ===\n");
    printf("  Press H in the window to show/hide the controls help.\n");
    printf("  Sky cycles every %.0f real seconds at 1.0x.\n",
           TOD_HOURS_PER_DAY / TOD_SPEED);

    glutMainLoop();
    return 0;
}

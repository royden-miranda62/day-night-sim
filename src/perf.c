/*
 * perf.c  -  Optimization toggles, FPS / frame-time counter, VSync control
 */

#include <GL/freeglut.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "perf.h"

Settings  g_cfg   = { 0, 0, 0, 0, 0, 1 };   /* shadows start ON */
PerfStats g_stats = { 0.0f, 0.0f, 0, 0, 0, 0L };
int       g_vsync = -1;

/* Which switches the renderer currently honours (updated as phases land) */
static const int k_implemented[PERF_TOGGLE_COUNT] = { 1, 1, 1, 1, 1, 1 };

void perf_init(void)
{
    perf_set_vsync(1);   /* start with a known state */
}

/*
 * Count frames and every PERF_WINDOW_MS milliseconds compute the average.
 * Averaging over a window hides the coarse 1 ms resolution of
 * glutGet(GLUT_ELAPSED_TIME) and stops the HUD numbers flickering.
 */
void perf_frame_tick(void)
{
    static int s_frames = 0;
    static int s_windowStart = -1;
    int now = glutGet(GLUT_ELAPSED_TIME);

    if (s_windowStart < 0) { s_windowStart = now; return; }

    s_frames++;
    if (now - s_windowStart >= PERF_WINDOW_MS) {
        float ms = (float)(now - s_windowStart);
        g_stats.fps     = (float)s_frames * 1000.0f / ms;
        g_stats.frameMs = ms / (float)s_frames;
        s_frames = 0;
        s_windowStart = now;
    }
}

void perf_toggle(int which)
{
    switch (which) {
        case PERF_DISPLAY_LISTS: g_cfg.useDisplayLists = !g_cfg.useDisplayLists; break;
        case PERF_VERTEX_ARRAYS: g_cfg.useVertexArrays = !g_cfg.useVertexArrays; break;
        case PERF_BACKFACE_CULL: g_cfg.backfaceCull    = !g_cfg.backfaceCull;    break;
        case PERF_FRUSTUM_CULL:  g_cfg.frustumCull     = !g_cfg.frustumCull;     break;
        case PERF_LOD:           g_cfg.useLOD          = !g_cfg.useLOD;          break;
        case PERF_SHADOWS:       g_cfg.shadows         = !g_cfg.shadows;         break;
        default: break;
    }
}

int perf_get(int which)
{
    switch (which) {
        case PERF_DISPLAY_LISTS: return g_cfg.useDisplayLists;
        case PERF_VERTEX_ARRAYS: return g_cfg.useVertexArrays;
        case PERF_BACKFACE_CULL: return g_cfg.backfaceCull;
        case PERF_FRUSTUM_CULL:  return g_cfg.frustumCull;
        case PERF_LOD:           return g_cfg.useLOD;
        case PERF_SHADOWS:       return g_cfg.shadows;
        default:                 return 0;
    }
}

int perf_is_implemented(int which)
{
    if (which < 0 || which >= PERF_TOGGLE_COUNT) return 0;
    return k_implemented[which];
}

/*
 * VSync locks the frame rate to the monitor refresh (often 60), which hides
 * any speed-up from the optimizations. On Windows it is controlled through
 * the WGL_EXT_swap_control extension, looked up at run time. Your GPU control
 * panel can also override it (set "Vertical sync" to "Off" there if the toggle
 * seems to have no effect).
 */
void perf_set_vsync(int on)
{
#ifdef _WIN32
    typedef BOOL (WINAPI *SwapIntervalFn)(int);
    SwapIntervalFn fn = (SwapIntervalFn)(void *)wglGetProcAddress("wglSwapIntervalEXT");

    if (fn) {
        fn(on ? 1 : 0);
        g_vsync = on ? 1 : 0;
        printf("VSync %s\n", on ? "ON" : "OFF");
    } else {
        printf("VSync control not available on this driver\n");
    }
#else
    (void)on;
    printf("VSync toggle is only implemented for Windows\n");
#endif
}

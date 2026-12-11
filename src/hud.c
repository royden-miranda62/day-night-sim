/*
 * hud.c  -  2D text overlay
 *
 * To draw 2D text on top of a 3D scene we temporarily:
 *   1. switch to an orthographic projection where 1 unit = 1 pixel
 *   2. turn off lighting, depth test and culling (text is flat and must
 *      always be on top)
 *   3. draw, then restore everything.
 */

#include <GL/freeglut.h>
#include <stdio.h>
#include "hud.h"
#include "common.h"
#include "camera.h"
#include "daynight.h"
#include "scene.h"
#include "perf.h"
#include "bench.h"

#define HUD_FONT      GLUT_BITMAP_9_BY_15
#define HUD_LINE_H    17
#define HUD_PAD       8
#define HUD_CHAR_W    9

static int s_showHelp = 1;   /* visible on first launch */

void hud_toggle_help(void) { s_showHelp = !s_showHelp; }

/* Print a string with its baseline-left corner at pixel (x, y) */
static void put(int x, int y, const char *s)
{
    glRasterPos2i(x, y);
    glutBitmapString(HUD_FONT, (const unsigned char *)s);
}

/* Translucent dark rectangle behind text so it is readable on any sky */
static void panel(int x, int y, int w, int h)
{
    glColor4f(0.0f, 0.0f, 0.0f, 0.55f);
    glBegin(GL_QUADS);
        glVertex2i(x,     y);
        glVertex2i(x + w, y);
        glVertex2i(x + w, y + h);
        glVertex2i(x,     y + h);
    glEnd();
    glColor3f(1.0f, 1.0f, 1.0f);
}

static const char *onoff(int v) { return v ? "ON " : "OFF"; }

/* Left panel: performance, scene, time, camera, toggles */
static void draw_stats(int winH)
{
    static const char *k_names[PERF_TOGGLE_COUNT] = {
        "Display lists ", "Vertex arrays ", "Back-face cull", "Frustum cull  ", "LOD           ",
        "Shadows       "
    };
    static const char *k_keys[PERF_TOGGLE_COUNT] = { "F5", "F6", "F7", "F8", "F9", "G" };
    char buf[160];
    int  i, y;
    int  hh = (int)g_timeOfDay;
    int  mm = (int)((g_timeOfDay - (float)hh) * 60.0f);
    int  lines = 14;
    const char *vs = (g_vsync < 0) ? "?" : (g_vsync ? "ON" : "OFF");

    panel(HUD_PAD / 2, winH - HUD_PAD / 2 - lines * HUD_LINE_H - HUD_PAD,
          58 * HUD_CHAR_W, lines * HUD_LINE_H + HUD_PAD);

    y = winH - HUD_PAD - HUD_LINE_H + 4;

    snprintf(buf, sizeof buf, "FPS: %6.1f   Frame: %6.2f ms   VSync: %s [V]",
             g_stats.fps, g_stats.frameMs, vs);
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Objects: %d total / %d drawn / %d culled",
             g_stats.objectsTotal, g_stats.objectsDrawn, g_stats.objectsCulled);
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Triangles (est): %ld", g_stats.triangles);
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Scene: %d x %d villages   [, .] to change", g_tiles, g_tiles);
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Time: %02d:%02d  speed x%.2f %s", hh, mm,
             g_timeSpeed, g_timePaused ? "(PAUSED)" : "");
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Cam: (%.0f, %.0f, %.0f)  speed %.0f%s",
             g_camera.pos.x, g_camera.pos.y, g_camera.pos.z, g_camera.speed,
             g_camera.boost ? " BOOST" : "");
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    snprintf(buf, sizeof buf, "Mode: %s [O]   Mouse: %s [Tab]",
             g_camera.orbit ? "ORBIT" : "FREE ",
             g_camera.captured ? "captured" : "released");
    put(HUD_PAD, y, buf); y -= HUD_LINE_H;

    put(HUD_PAD, y, "Optimizations:"); y -= HUD_LINE_H;
    for (i = 0; i < PERF_TOGGLE_COUNT; i++) {
        const char *note = perf_is_implemented(i) ? "" : "  (not yet)";
        /* With both on, models use arrays; lists then serve the environment only */
        if (i == PERF_DISPLAY_LISTS && g_cfg.useDisplayLists && g_cfg.useVertexArrays)
            note = "  (environment only)";
        snprintf(buf, sizeof buf, "  [%-2s] %s %s%s", k_keys[i], k_names[i],
                 onoff(perf_get(i)), note);
        put(HUD_PAD, y, buf); y -= HUD_LINE_H;
    }

    put(HUD_PAD, y, "H: help");
}

/* Bottom-left panel with the controls */
static void draw_help(void)
{
    static const char *k_lines[] = {
        "CONTROLS",
        "W/S fly   A/D strafe   Space/E up   C/Q/Ctrl down",
        "Shift boost   Wheel or [ ] camera speed",
        "Mouse look   Tab release/capture mouse   O orbit camera",
        "1 2 3 camera presets   Esc quit",
        "P pause   + / - time speed   F1-F4 dawn/noon/dusk/midnight",
        ", .  fewer / more villages (stress test)",
        "F5-F9 optimizations  G shadows  V vsync  H hide help"
    };
    int n = (int)(sizeof(k_lines) / sizeof(k_lines[0]));
    int i, y;

    panel(HUD_PAD / 2, HUD_PAD / 2, 62 * HUD_CHAR_W, n * HUD_LINE_H + HUD_PAD);
    y = HUD_PAD + (n - 1) * HUD_LINE_H;
    for (i = 0; i < n; i++, y -= HUD_LINE_H)
        put(HUD_PAD, y, k_lines[i]);
}

/* Bottom-left banner shown while the benchmark runs */
static void draw_bench_banner(void)
{
    char lines[3][96];
    int  i, pw = 52 * HUD_CHAR_W;

    if (!bench_status(lines)) return;
    panel(HUD_PAD / 2, HUD_PAD / 2, pw, 3 * HUD_LINE_H + HUD_PAD);
    for (i = 0; i < 3; i++)
        put(HUD_PAD, HUD_PAD + (2 - i) * HUD_LINE_H, lines[i]);
}

void hud_draw(void)
{
    int w = glutGet(GLUT_WINDOW_WIDTH);
    int h = glutGet(GLUT_WINDOW_HEIGHT);

    /* Save enable flags, current colour and blend state */
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_COLOR_BUFFER_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    /* Pixel-space projection: (0,0) bottom-left, (w,h) top-right */
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0.0, (double)w, 0.0, (double)h);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glColor3f(1.0f, 1.0f, 1.0f);
    draw_stats(h);
    if (s_showHelp && !bench_active()) draw_help();
    draw_bench_banner();

    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glPopAttrib();
}

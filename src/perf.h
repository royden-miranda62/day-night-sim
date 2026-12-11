/*
 * perf.h  -  Optimization toggles, frame statistics, VSync control
 *
 * g_cfg   : the five optimization switches (read by the renderer)
 * g_stats : numbers the HUD shows and the benchmark will log
 */
#ifndef PERF_H
#define PERF_H

#include "common.h"

#define PERF_WINDOW_MS  500    /* FPS is averaged over this many ms */

typedef struct {
    int useDisplayLists;
    int useVertexArrays;
    int backfaceCull;
    int frustumCull;
    int useLOD;
    int shadows;        /* planar shadows (a rendering feature, not an optimization) */
} Settings;

/* Indices for perf_toggle() and the HUD */
enum {
    PERF_DISPLAY_LISTS = 0,
    PERF_VERTEX_ARRAYS,
    PERF_BACKFACE_CULL,
    PERF_FRUSTUM_CULL,
    PERF_LOD,
    PERF_SHADOWS,
    PERF_TOGGLE_COUNT
};

typedef struct {
    float fps;
    float frameMs;          /* average milliseconds per frame        */
    int   objectsTotal;
    int   objectsDrawn;
    int   objectsCulled;
    long  triangles;        /* estimated triangles submitted/frame   */
} PerfStats;

extern Settings  g_cfg;
extern PerfStats g_stats;
extern int       g_vsync;   /* 1 = on, 0 = off, -1 = unknown         */

void perf_init(void);                 /* call once after the window exists */
void perf_frame_tick(void);           /* call once per frame, after swap   */
void perf_toggle(int which);          /* flip one optimization switch      */
int  perf_get(int which);             /* read one switch by index          */
int  perf_is_implemented(int which);  /* 1 if the renderer honours it      */
void perf_set_vsync(int on);          /* Windows only                      */

#endif /* PERF_H */

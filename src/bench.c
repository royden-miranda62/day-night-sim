/*
 * bench.c  -  Automated benchmark mode
 *
 * HOW A RUN IS ORGANISED
 *   run index -> (size, shadows on/off, configuration)
 *   sizes (outer loop) -> shadows (on, then off) -> 7 configurations
 *   Changing the size rebuilds the scene, so it is the slowest axis.
 *
 * HOW ONE MEASUREMENT WORKS
 *   WARMUP  (2 s):  frames are drawn but not counted, so driver caches, lazy
 *                   allocations and the frame pacing settle
 *   MEASURE (10 s): frames are counted; average FPS = frames / elapsed time
 *   The state machine is advanced by bench_frame(), called once per frame
 *   after the buffers are swapped, so each counted frame includes the swap.
 */

#include <GL/freeglut.h>
#include <stdio.h>
#include <string.h>
#include "bench.h"
#include "common.h"
#include "scene.h"
#include "perf.h"
#include "camera.h"
#include "daynight.h"

#ifndef RESULTS_DIR
#define RESULTS_DIR "."
#endif

#define WARMUP_MS     2000
#define MEASURE_MS   10000
#define BENCH_PRESET     3      /* camera preset 3: (0,50,55) looking at the fountain */

/* ---- What gets measured ----------------------------------------------- */
typedef struct {
    const char *name;
    int dl, va, bfc, frustum, lod;
} BenchConfig;

static const BenchConfig k_conf[] = {
    { "baseline",      0, 0, 0, 0, 0 },
    { "display_lists", 1, 0, 0, 0, 0 },
    { "vertex_arrays", 0, 1, 0, 0, 0 },
    { "backface_cull", 0, 0, 1, 0, 0 },
    { "frustum_cull",  0, 0, 0, 1, 0 },
    { "lod",           0, 0, 0, 0, 1 },
    { "all",           1, 1, 1, 1, 1 }
};
#define CONF_COUNT ((int)(sizeof(k_conf) / sizeof(k_conf[0])))

static const int k_sizesStd[]  = { 1, 5, 9 };
static const int k_sizesFull[] = { 1, 2, 3, 5, 7, 9 };

/* ---- State ------------------------------------------------------------ */
enum { PHASE_WARMUP = 0, PHASE_MEASURE };

static int        s_active = 0;
static const int *s_sizes;
static int        s_nSizes;
static int        s_totalRuns, s_run;
static int        s_phase, s_phaseStartMs, s_frames;
static FILE      *s_csv = NULL;
static char       s_csvPath[512];

/* Everything we change, saved so it can be restored afterwards */
static Settings s_savedCfg;
static int      s_savedTiles, s_savedPaused, s_savedVsync, s_savedCapture;
static float    s_savedTime, s_savedYaw, s_savedPitch;
static Vec3     s_savedPos;

int bench_active(void) { return s_active; }

/* Split a run index into its three coordinates */
static void decode(int run, int *sizeIdx, int *shadowsOn, int *confIdx)
{
    int perSize = 2 * CONF_COUNT;
    int r = run % perSize;
    *sizeIdx   = run / perSize;
    *shadowsOn = (r / CONF_COUNT) == 0;       /* shadows ON first, then OFF */
    *confIdx   = r % CONF_COUNT;
}

/* Configure the program for run number 'run' and start its warm-up */
static void begin_run(int run)
{
    int sizeIdx, shadowsOn, confIdx;
    const BenchConfig *c;

    decode(run, &sizeIdx, &shadowsOn, &confIdx);
    c = &k_conf[confIdx];

    if (g_tiles != s_sizes[sizeIdx]) scene_set_tiles(s_sizes[sizeIdx]);

    g_cfg.useDisplayLists = c->dl;
    g_cfg.useVertexArrays = c->va;
    g_cfg.backfaceCull    = c->bfc;
    g_cfg.frustumCull     = c->frustum;
    g_cfg.useLOD          = c->lod;
    g_cfg.shadows         = shadowsOn;

    camera_set_preset(BENCH_PRESET);

    s_phase        = PHASE_WARMUP;
    s_phaseStartMs = glutGet(GLUT_ELAPSED_TIME);
    s_frames       = 0;
}

static void restore_state(void)
{
    g_cfg = s_savedCfg;
    if (g_tiles != s_savedTiles) scene_set_tiles(s_savedTiles);
    g_timePaused = s_savedPaused;
    daynight_set_time(s_savedTime);
    g_camera.pos   = s_savedPos;
    g_camera.yaw   = s_savedYaw;
    g_camera.pitch = s_savedPitch;
    if (s_savedVsync == 1) perf_set_vsync(1);
    camera_set_capture(s_savedCapture);
}

static void finish(int completed)
{
    if (s_csv) { fclose(s_csv); s_csv = NULL; }
    restore_state();
    s_active = 0;
    if (completed) printf("Benchmark complete. Results: %s\n", s_csvPath);
    else           printf("Benchmark aborted. Partial results: %s\n", s_csvPath);
}

void bench_start(int fullRun)
{
    char prevPath[512];

    if (s_active) return;

    camera_set_orbit(0);   /* the benchmark needs a fixed camera */

    s_sizes  = fullRun ? k_sizesFull : k_sizesStd;
    s_nSizes = fullRun ? (int)(sizeof(k_sizesFull) / sizeof(k_sizesFull[0]))
                       : (int)(sizeof(k_sizesStd)  / sizeof(k_sizesStd[0]));
    s_totalRuns = s_nSizes * 2 * CONF_COUNT;
    s_run = 0;

    /* Save what we are about to change */
    s_savedCfg     = g_cfg;
    s_savedTiles   = g_tiles;
    s_savedPaused  = g_timePaused;
    s_savedTime    = g_timeOfDay;
    s_savedVsync   = g_vsync;
    s_savedCapture = g_camera.captured;
    s_savedPos     = g_camera.pos;
    s_savedYaw     = g_camera.yaw;
    s_savedPitch   = g_camera.pitch;

    /* Fair conditions: no VSync cap, fixed time of day, no stray input */
    if (g_vsync != 0) perf_set_vsync(0);
    camera_set_capture(0);
    g_timePaused = 1;
    daynight_set_time(NOON_HOUR);

    /* Keep the previous results file, then start a new one */
    snprintf(s_csvPath, sizeof s_csvPath, "%s/benchmark_results.csv", RESULTS_DIR);
    snprintf(prevPath,  sizeof prevPath,  "%s/benchmark_results_prev.csv", RESULTS_DIR);
    remove(prevPath);
    rename(s_csvPath, prevPath);

    s_csv = fopen(s_csvPath, "w");
    if (s_csv) {
        fprintf(s_csv, "tilesPerSide,objects,config,shadows,vsync,avgFPS,avgFrameMs,objectsDrawn,triangles\n");
        fflush(s_csv);
    } else {
        fprintf(stderr, "Benchmark: cannot write %s (results will only be printed)\n", s_csvPath);
    }

    printf("Benchmark started: %d runs, about %.1f minutes. Do not touch the window.\n",
           s_totalRuns, (double)s_totalRuns * (WARMUP_MS + MEASURE_MS) / 60000.0);
    if (g_vsync != 0)
        printf("WARNING: VSync could not be turned off, results may be capped at the refresh rate.\n");

    s_active = 1;
    begin_run(0);
}

void bench_stop(void)
{
    if (s_active) finish(0);
}

/* Write and print the result of the run that just finished */
static void record_result(int elapsedMs)
{
    int    sizeIdx, shadowsOn, confIdx;
    double fps, ms;

    decode(s_run, &sizeIdx, &shadowsOn, &confIdx);
    fps = (double)s_frames * 1000.0 / (double)elapsedMs;
    ms  = (double)elapsedMs / (double)s_frames;

    if (s_csv) {
        fprintf(s_csv, "%d,%d,%s,%d,%d,%.2f,%.3f,%d,%ld\n",
                g_tiles, g_objectCount, k_conf[confIdx].name, shadowsOn, g_vsync,
                fps, ms, g_stats.objectsDrawn, g_stats.triangles);
        fflush(s_csv);   /* keep partial results safe if the run is aborted */
    }
    printf("[%2d/%d] %dx%d shadows=%-3s %-13s %8.2f FPS  %8.2f ms  drawn %d/%d\n",
           s_run + 1, s_totalRuns, g_tiles, g_tiles, shadowsOn ? "on" : "off",
           k_conf[confIdx].name, fps, ms, g_stats.objectsDrawn, g_objectCount);
}

void bench_frame(void)
{
    int now, elapsed;

    if (!s_active) return;
    now = glutGet(GLUT_ELAPSED_TIME);
    elapsed = now - s_phaseStartMs;

    if (s_phase == PHASE_WARMUP) {
        if (elapsed >= WARMUP_MS) {
            s_phase = PHASE_MEASURE;
            s_phaseStartMs = now;
            s_frames = 0;
        }
        return;
    }

    s_frames++;
    if (elapsed >= MEASURE_MS) {
        record_result(elapsed);
        s_run++;
        if (s_run >= s_totalRuns) finish(1);
        else                      begin_run(s_run);
    }
}

int bench_status(char lines[3][96])
{
    int    sizeIdx, shadowsOn, confIdx, now;
    double secs;

    if (!s_active) return 0;
    decode(s_run, &sizeIdx, &shadowsOn, &confIdx);
    now  = glutGet(GLUT_ELAPSED_TIME);
    secs = (double)(now - s_phaseStartMs) / 1000.0;

    snprintf(lines[0], 96, "BENCHMARK  run %d / %d   (Esc or B aborts)", s_run + 1, s_totalRuns);
    snprintf(lines[1], 96, "%dx%d villages | shadows %s | %s", g_tiles, g_tiles,
             shadowsOn ? "ON" : "OFF", k_conf[confIdx].name);
    if (s_phase == PHASE_WARMUP)
        snprintf(lines[2], 96, "warming up... %.1f / %.0f s", secs, WARMUP_MS / 1000.0);
    else
        snprintf(lines[2], 96, "measuring... %.1f / %.0f s%s", secs, MEASURE_MS / 1000.0,
                 g_vsync == 1 ? "  (VSYNC ON: capped!)" : "");
    return 1;
}

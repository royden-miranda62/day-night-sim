/*
 * bench.h  -  Automated benchmark mode
 *
 * Press 'b' for the standard run (1x1, 5x5, 9x9 villages) or Shift+B for the
 * full run (1, 2, 3, 5, 7, 9). For every size it measures 7 configurations
 * (baseline, each optimization alone, and all together), each with shadows ON
 * and OFF. Every measurement is 2 s warm-up + 10 s timed, from the same fixed
 * camera at noon with the day-night clock paused, with VSync forced off.
 *
 * Results are written to RESULTS_DIR/benchmark_results.csv as the run goes, so
 * an aborted run keeps what it already measured. The previous file is kept as
 * benchmark_results_prev.csv.
 */
#ifndef BENCH_H
#define BENCH_H

int  bench_active(void);
void bench_start(int fullRun);   /* begin a run (ignored if one is active)   */
void bench_stop(void);           /* abort and restore the previous state     */
void bench_frame(void);          /* call once per frame, right after swap    */

/* Fill three lines of HUD text. Returns 0 (and leaves them alone) if no
 * benchmark is running. */
int  bench_status(char lines[3][96]);

#endif /* BENCH_H */

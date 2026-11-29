/*
 * Survive Royale - M4 CPU micro-benchmarks (dev builds only). Synthetic but
 * shaped like the planned work: 513x513 u16 heightmap, 1 km map with a
 * 32x32 grid of 31.25 m cells holding 4,000 colliders (trees = cylinders,
 * walls = boxes), perception rays, and a 20-bot + player simulation step.
 * Results go to logcat (SRPerf "bench:") for re-baselining PLAN.md budgets.
 */
#ifndef SR_M4_BENCH_H
#define SR_M4_BENCH_H

void m4_bench_run(void);

#endif /* SR_M4_BENCH_H */

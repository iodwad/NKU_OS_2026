#ifndef UCORE_CHALLENGE_H
#define UCORE_CHALLENGE_H
#include <sched.h>
extern struct sched_class fifo_sched_class, sjf_sched_class, srtf_sched_class;
extern struct sched_class priority_sched_class, hrrn_sched_class, cfs_sched_class;
#ifdef CHALLENGE_BENCH
void bench_select(struct sched_class *policy);
void bench_park(struct proc_struct *p);
void bench_tick(void);
void bench_switch(void);
void bench_run(void);
#endif
#endif

// Lab6 Challenge benchmark, 朱泽帅 2411560. Only linked in test builds.
#ifdef CHALLENGE_BENCH
#include <challenge.h>
#include <default_sched.h>
#include <proc.h>
#include <clock.h>
#include <sync.h>
#include <stdio.h>
#include <assert.h>

enum { N = 3, WINDOW = 24 };
struct job {
    unsigned arrival, service, weight;
    unsigned first, finish, used, share;
    int pid;
    struct proc_struct *parked;
};
static struct job jobs[N];
static volatile bool active;
static size_t start;
static unsigned switches, charged;

void bench_switch(void) {
    if (active) switches++;
}

void bench_tick(void) {
    if (!active) return;
    for (int i = 0; i < N; i++) {
        struct job *j = &jobs[i];
        if (j->parked && ticks - start >= j->arrival) {
            wakeup_proc(j->parked);
            j->parked = NULL;
        }
    }
    if (current != initproc && charged < WINDOW) {
        for (int i = 0; i < N; i++) {
            if (current->pid == jobs[i].pid) {
                jobs[i].share++;
                charged++;
                break;
            }
        }
    }
}

static int worker(void *arg) {
    struct job *j = arg;
    j->first = ticks - start;
    // Kernel threads do not take the user-return preemption path.
    for (;;) {
        while (current->cpu_ticks < j->service && !current->need_resched) {}
        bool flag;
        local_intr_save(flag);
        if (current->cpu_ticks >= j->service) {
            j->finish = ticks - start;
            j->used = current->cpu_ticks;
            local_intr_restore(flag);
            return 0;
        }
        if (current->need_resched) schedule();
        local_intr_restore(flag);
    }
}

static void run_case(struct sched_class *policy, const char *name,
                     const struct job *spec) {
    bool flag;
    local_intr_save(flag);
    bench_select(policy);
    for (int i = 0; i < N; i++) {
        jobs[i] = spec[i];
        int pid = kernel_thread(worker, &jobs[i], 0);
        assert(pid > 0);
        struct proc_struct *p = find_proc(pid);
        p->burst_hint = jobs[i].service;
        p->lab6_priority = jobs[i].weight;
        jobs[i].pid = pid;
        if (jobs[i].arrival) {
            bench_park(p);
            jobs[i].parked = p;
        }
    }
    switches = charged = 0;
    start = ticks;
    active = 1;
    for (int i = 0; i < N; i++) assert(do_wait(0, NULL) == 0);
    active = 0;
    local_intr_restore(flag);
    for (int i = 0; i < N; i++) {
        struct job *j = &jobs[i];
        assert(j->used == j->service && j->first >= j->arrival);
        assert(j->finish >= j->first + j->used);
        cprintf("JOB %s %s %d %d %d %d %d %d %d %d\n", policy->name,
                name, i, j->arrival, j->used, j->weight, j->first,
                j->finish, j->share, switches);
    }
}

void bench_run(void) {
    static const struct job mixed[] = {{0,12,2}, {0,6,1}, {0,3,3}};
    static const struct job late[] = {{0,14,1}, {3,2,3}, {3,5,2}};
    static const struct job weighted[] = {{0,24,1}, {0,24,2}, {0,24,3}};
    struct sched_class *policies[] = {
        &fifo_sched_class, &sjf_sched_class, &srtf_sched_class,
        &priority_sched_class, &hrrn_sched_class, &default_sched_class,
        &stride_sched_class, &cfs_sched_class,
    };
    for (unsigned i = 0; i < sizeof(policies)/sizeof(policies[0]); i++) {
        run_case(policies[i], "mixed", mixed);
        run_case(policies[i], "late", late);
        run_case(policies[i], "weighted", weighted);
    }
    cprintf("BENCH PASS\n");
}
#endif

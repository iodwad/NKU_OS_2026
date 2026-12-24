// Lab6 Challenges 1 & 2, 朱泽帅 2411560
#include <sched.h>
#include <proc.h>
#include <clock.h>
#include <assert.h>

// Stable ties follow insertion order. No estimate means one default quantum.
static unsigned estimate(struct proc_struct *p) {
    return p->burst_hint ? p->burst_hint : MAX_TIME_SLICE;
}

static unsigned remaining(struct proc_struct *p) {
    unsigned used = p->cpu_ticks;
    return used < estimate(p) ? estimate(p) - used : 1;
}

static void init(struct run_queue *q) {
    list_init(&q->run_list);
    q->proc_num = 0;
    q->min_vruntime = 0;
}

static void enqueue(struct run_queue *q, struct proc_struct *p) {
    assert(!p->rq && list_empty(&p->run_link));
    p->ready_since = ticks;
    list_add_before(&q->run_list, &p->run_link);
    p->rq = q;
    q->proc_num++;
}

static void dequeue(struct run_queue *q, struct proc_struct *p) {
    assert(p->rq == q && q->proc_num && !list_empty(&p->run_link));
    list_del_init(&p->run_link);
    p->rq = NULL;
    q->proc_num--;
}

static bool shorter(struct proc_struct *a, struct proc_struct *b) {
    return estimate(a) < estimate(b);
}

static bool less_left(struct proc_struct *a, struct proc_struct *b) {
    return remaining(a) < remaining(b);
}

static bool higher(struct proc_struct *a, struct proc_struct *b) {
    return a->lab6_priority > b->lab6_priority;
}

static bool higher_ratio(struct proc_struct *a, struct proc_struct *b) {
    // Compare 1 + waiting/service without rounding.
    size_t now = ticks;
    return (now - a->ready_since) * estimate(b) >
           (now - b->ready_since) * estimate(a);
}

static bool earlier(struct proc_struct *a, struct proc_struct *b) {
    return a->vruntime < b->vruntime;
}

typedef bool (*before_fn)(struct proc_struct *, struct proc_struct *);
static struct proc_struct *best(struct run_queue *q, before_fn before) {
    struct proc_struct *winner = NULL;
    list_entry_t *head = &q->run_list;
    for (list_entry_t *it = list_next(head); it != head; it = list_next(it)) {
        struct proc_struct *p = le2proc(it, run_link);
        if (!winner || before(p, winner)) winner = p;
        if (!before) break;
    }
    return winner;
}

static struct proc_struct *fifo(struct run_queue *q) { return best(q, NULL); }
static struct proc_struct *sjf(struct run_queue *q) { return best(q, shorter); }
static struct proc_struct *srtf(struct run_queue *q) { return best(q, less_left); }
static struct proc_struct *priority(struct run_queue *q) { return best(q, higher); }
static struct proc_struct *hrrn(struct run_queue *q) { return best(q, higher_ratio); }
static struct proc_struct *cfs(struct run_queue *q) { return best(q, earlier); }

static void nonpreempt(struct run_queue *q, struct proc_struct *p) {
    // Keep running until yield, block or exit.
}

static void srtf_tick(struct run_queue *q, struct proc_struct *p) {
    struct proc_struct *next = srtf(q);
    if (next && less_left(next, p)) p->need_resched = 1;
}

// Place new and waking tasks at or above the monotone virtual time floor.
static void fair_enqueue(struct run_queue *q, struct proc_struct *p) {
    if (p->vruntime < q->min_vruntime) p->vruntime = q->min_vruntime;
    enqueue(q, p);
}

static void fair_tick(struct run_queue *q, struct proc_struct *p) {
    uint32_t weight = p->lab6_priority ? p->lab6_priority : 1;
    p->vruntime += (1ULL << 32) / weight;
    struct proc_struct *left = cfs(q);
    uint64_t floor = p->vruntime;
    if (left && left->vruntime <= floor) {
        floor = left->vruntime;
        p->need_resched = 1;
    }
    if (floor > q->min_vruntime) q->min_vruntime = floor;
}

#define POLICY(id, put, tick)                                  \
    struct sched_class id##_sched_class = {                    \
        .name = #id, .init = init, .enqueue = put,             \
        .dequeue = dequeue, .pick_next = id, .proc_tick = tick \
    }

POLICY(fifo, enqueue, nonpreempt);
POLICY(sjf, enqueue, nonpreempt);
POLICY(srtf, enqueue, srtf_tick);
POLICY(priority, enqueue, nonpreempt);
POLICY(hrrn, enqueue, nonpreempt);
POLICY(cfs, fair_enqueue, fair_tick);

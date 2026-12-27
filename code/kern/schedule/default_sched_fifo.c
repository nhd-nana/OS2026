#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 challenge1 2412799: FIFO (先来先服务, 非抢占)
/* FIFO scheduler (non-preemptive first-come-first-served).
 * 与 RR 的唯一区别：proc_tick 什么都不做，进程不会被时钟抢占。
 * 只有进程主动让出 CPU（yield/exit/wait）时才发生切换。
 *
 * 注意：本文件是 Challenge 1 的可选扩展，不影响 default_sched_class / stride_sched_class
 * 的 .name 断言（test_lab6.c 只引用那两个）。 */

static void
FIFO_init(struct run_queue *rq) {
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
FIFO_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    assert(list_empty(&(proc->run_link)));
    list_add_before(&(rq->run_list), &(proc->run_link));   /* 队尾 */
    proc->time_slice = rq->max_time_slice;
    proc->rq = rq;
    rq->proc_num++;
}

static void
FIFO_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
FIFO_pick_next(struct run_queue *rq) {
    list_entry_t *le = list_next(&(rq->run_list));
    if (le == &(rq->run_list)) {
        return NULL;
    }
    return le2proc(le, run_link);
}

static void
FIFO_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    (void)rq;
    (void)proc;
    /* FIFO 不抢占：时间片耗尽也不打 need_resched */
}

struct sched_class fifo_sched_class = {
    .name = "fifo_scheduler",
    .init = FIFO_init,
    .enqueue = FIFO_enqueue,
    .dequeue = FIFO_dequeue,
    .pick_next = FIFO_pick_next,
    .proc_tick = FIFO_proc_tick,
};
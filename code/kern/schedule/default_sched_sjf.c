#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 challenge1 2412799: SJF (最短作业优先, 非抢占)
/* SJF scheduler (non-preemptive shortest-job-first).
 *
 * 难点：内核并不知道一个进程"还要运行多久"。经典 SJF 需要 burst 估计。
 * 本实现复用已有的 lab6_priority 字段作为"期望 CPU 用量"的提示
 * （由用户程序通过 lab6_setpriority 提供，值越小 = 作业越短，越先被选）。
 * 这与 Stride 里 priority 越大=分到越多 CPU 的语义相反，是 Challenge 的
 * 约定，不影响默认的 RR / Stride。
 *
 * pick_next 从就绪链表里挑 lab6_priority 最小的那个（线性扫描，O(n)）。
 * 非抢占：proc_tick 不做任何事，和 FIFO 一样靠进程主动让出 CPU。 */

static void
SJF_init(struct run_queue *rq) {
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
SJF_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    assert(list_empty(&(proc->run_link)));
    list_add_before(&(rq->run_list), &(proc->run_link));
    proc->time_slice = rq->max_time_slice;
    proc->rq = rq;
    rq->proc_num++;
}

static void
SJF_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
SJF_pick_next(struct run_queue *rq) {
    list_entry_t *le = list_next(&(rq->run_list));
    if (le == &(rq->run_list)) {
        return NULL;
    }

    /* 找 lab6_priority 最小的（= 预计 CPU 用量最短） */
    struct proc_struct *best = le2proc(le, run_link);
    for (le = list_next(le); le != &(rq->run_list); le = list_next(le)) {
        struct proc_struct *p = le2proc(le, run_link);
        if (p->lab6_priority < best->lab6_priority) {
            best = p;
        }
    }
    return best;
}

static void
SJF_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    (void)rq;
    (void)proc;
    /* 非抢占：不在时钟中断里打 need_resched */
}

struct sched_class sjf_sched_class = {
    .name = "sjf_scheduler",
    .init = SJF_init,
    .enqueue = SJF_enqueue,
    .dequeue = SJF_dequeue,
    .pick_next = SJF_pick_next,
    .proc_tick = SJF_proc_tick,
};
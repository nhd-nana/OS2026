#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

    /* 选调度算法：默认 Stride（lab6 功能模块三）。
     * 换算法只需改下面的 ALGO 宏，其余代码一律不动 —— 这正是可插拔框架的体现。
     *
     *   ALGO=0 : &default_sched_class  (Round-Robin，时间片轮转)
     *   ALGO=1 : &stride_sched_class   (Stride，按优先级分配 CPU)
     *   ALGO=2 : &fifo_sched_class     (Challenge 1，先来先服务，非抢占)
     *   ALGO=3 : &sjf_sched_class      (Challenge 1，最短作业优先，非抢占)
     */
#ifndef SCHED_ALGO
#define SCHED_ALGO 0
#endif
#if SCHED_ALGO == 0
    sched_class = &default_sched_class;
#elif SCHED_ALGO == 1
    sched_class = &stride_sched_class;
#elif SCHED_ALGO == 2
    sched_class = &fifo_sched_class;
#elif SCHED_ALGO == 3
    sched_class = &sjf_sched_class;
#else
#error "unknown SCHED_ALGO"
#endif

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            if (proc != current)
            {
                sched_class_enqueue(proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

// lab4 请补充你在lab4中的代码
// lab6 2412799: schedule() 委托给调度类（这一步材料里没有 YOUR CODE 标记，但必须重写）

/* schedule - 选下一个进程并切换。
 *
 * 与 lab5 的三个差别：
 *   ① 选进程不再自己扫 proc_list，而是 sched_class_pick_next(rq)
 *   ② 当前进程要先 sched_class_enqueue 放回队列（lab5 里它一直留在链表里）
 *   ③ 选中的进程要 sched_class_dequeue 从队列摘除
 *
 * 为什么必须 enqueue/dequeue：lab5 的 proc_list 是"所有进程"的集合，状态靠 state 区分；
 * lab6 的 rq 是"可运行进程"的集合 —— 进了 rq 就等于"可运行"。不维护进出会重复入队
 * （RR_enqueue 里的 assert(list_empty(&proc->run_link)) 会挂）。
 */
void schedule(void)
{
    bool intr_flag;
    struct proc_struct *next;

    local_intr_save(intr_flag);
    {
        current->need_resched = 0;

        /* 当前进程仍是 RUNNABLE，就放回就绪队列（出队后又被选中的情形由 pick/dequeue 处理） */
        if (current->state == PROC_RUNNABLE)
        {
            sched_class_enqueue(current);
        }

        /* 让调度类挑一个；挑中后从队列里摘掉，因为它马上要运行了 */
        if ((next = sched_class_pick_next()) != NULL)
        {
            sched_class_dequeue(next);
        }

        /* 没有任何可运行进程时用 idleproc 兜底，否则 current 就悬空了 */
        if (next == NULL)
        {
            next = idleproc;
        }

        next->runs++;
        if (next != current)
        {
            proc_run(next);
        }
    }
    local_intr_restore(intr_flag);
}

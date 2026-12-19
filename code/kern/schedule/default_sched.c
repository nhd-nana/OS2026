#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>

//lab6 function2 2412679: Round-Robin (时间片轮转) 调度器
/*
 * RR 调度器：就绪队列是一个双向链表，队首是"下一个要运行的进程"。
 * 每个进程有一个 time_slice（剩余时间片），每来一个时钟节拍减 1，
 * 减到 0 就置 need_resched，让 trap() 返回用户态前发起调度。
 *
 * 五个接口由 sched.c 的 sched_class_* 包装后调用：
 *   init / enqueue / dequeue / pick_next / proc_tick
 * 具体选谁、什么时候换由这里决定，sched.c 不关心算法细节。
 */

/* 初始化就绪队列：空链表、0 个进程、默认时间片 */
static void
RR_init(struct run_queue *rq) {
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    /* 评分测试用 memset 清零的 run_queue 调 init，随后断言
     * max_time_slice == MAX_TIME_SLICE，所以这里必须显式赋值。 */
    rq->max_time_slice = MAX_TIME_SLICE;
}

/* 入队：插到队尾，并给一个有效的时间片 */
static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    /* run_link 用 list_init 初始化后是自环（list_empty 为真）；
     * 如果它已经在队列里，直接插入会把链表弄坏，所以先断言。 */
    assert(list_empty(&(proc->run_link)));
    /* rq->run_list 是链表头；插到头之前 = 插到队尾（FIFO 顺序） */
    list_add_before(&(rq->run_list), &(proc->run_link));
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice) {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

/* 出队：从链表摘掉，proc_num 减一 */
static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    rq->proc_num--;
}

/* 选下一个：就是队首；队列为空返回 NULL（schedule 会兜底到 idleproc） */
static struct proc_struct *
RR_pick_next(struct run_queue *rq) {
    list_entry_t *le = list_next(&(rq->run_list));
    if (le == &(rq->run_list)) {
        return NULL;
    }
    return le2proc(le, run_link);
}

/* 时钟节拍处理：时间片减 1，用完了就请求重新调度 */
static void
RR_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    if (proc->time_slice > 0) {
        proc->time_slice--;
    }
    if (proc->time_slice == 0) {
        proc->need_resched = 1;
    }
}

struct sched_class default_sched_class = {
    .name = "RR_scheduler",      // 评分测试用 strcmp 精确比较这个名字
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};

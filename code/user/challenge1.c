#include <ulib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Challenge 1 quantitative comparison program.
 *
 * 4 children, each does a finite amount of CPU work and exits.
 * priority = i+1:
 *   - SJF: smaller priority = shorter job, scheduled first
 *   - RR/Stride: priority = weight (bigger = more CPU)
 *
 * Child prints its own start/finish time with gettime_msec(), so the parent
 * doesn't need to read child memory (fork copies the address space).
 *
 * NOTE: non-preemptive schedulers (FIFO/SJF) only switch when the running
 * child calls exit() or yield(); the child therefore must not spin forever.
 */

#define NCHILD 4
#define WORK_BASE 200000

static void
spin_work(int rounds) {
    volatile int j;
    for (int i = 0; i < rounds; ++i) {
        for (int k = 0; k < 50; ++k) j = !j;
    }
    (void)j;
}

int
main(void) {
    int pids[NCHILD];
    int i, status;

    cprintf("challenge1: start, NCHILD=%d\n", NCHILD);

    /* fork 顺序故意倒过来：先 fork 工作量最大的（prio=NCHILD），
     * 最后 fork 工作量最小的（prio=1）。
     * 这样 FIFO（按到达顺序）会先跑长作业，而 SJF（按 priority 小的先）
     * 会先跑短作业 —— 两者的差别才看得出来。 */
    for (i = NCHILD - 1; i >= 0; --i) {
        lab6_setpriority(i + 1);     /* 先设优先级，让 fork 出的子进程继承 */
        int pid = fork();
        if (pid == 0) {
            unsigned int st, en;
            st = gettime_msec();
            spin_work(WORK_BASE * (i + 1));   /* 工作量 = WORK_BASE * priority */
            en = gettime_msec();
            cprintf("child %d prio %d: start %u end %u\n",
                    getpid(), i + 1, st, en);
            exit(0);
        }
        assert(pid > 0);
        pids[i] = pid;
    }

    for (i = 0; i < NCHILD; ++i) {
        status = 0;
        waitpid(pids[i], &status);
    }

    cprintf("challenge1: done\n");
    return 0;
}

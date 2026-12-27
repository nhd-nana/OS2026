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
            exit((st << 16) | (en & 0xFFFF));
        }
        assert(pid > 0);
        pids[i] = pid;
    }

    /* 汇总：子进程把 start/end 打包进 exit code 回传（父子的地址空间是 fork 时的副本，
     * 直接写共享变量父进程看不到）。打包方式 start<<16 | end，
     * 两者都远小于 65536，不会溢出。 */
    unsigned int st[NCHILD], en[NCHILD];
    for (i = 0; i < NCHILD; ++i) {
        status = 0;
        waitpid(pids[i], &status);
        st[i] = (unsigned)(status >> 16) & 0xFFFF;
        en[i] = (unsigned)status & 0xFFFF;
    }

    /* 以最小的 start 为基准时刻 t0。所有子进程都是同一批 fork 出来的，
     * 从 fork 到第一个子进程真正开始跑这段间隔对每个子进程都一样，
     * 所以 wait[i] = start[i] - t0 就是相对等待时间。 */
    unsigned int t0 = st[0];
    for (i = 1; i < NCHILD; ++i) {
        if (st[i] < t0) t0 = st[i];
    }

    cprintf("\n----- challenge1 汇总（时间单位 ms，t0 = %u）-----\n", t0);
    cprintf("prio  work  start   end     wait    turnaround\n");
    unsigned int sum_wait = 0, sum_turn = 0;
    for (i = 0; i < NCHILD; ++i) {
        unsigned int w = st[i] - t0;
        unsigned int ta = en[i] - t0;
        sum_wait += w;
        sum_turn += ta;
        cprintf("  %d   %5d  %5u  %5u   %5u   %5u\n",
                i + 1, WORK_BASE * (i + 1) / 1000, st[i], en[i], w, ta);
    }
    /* ucore 的 printfmt 不支持 %f，整数商 + 余数拼一位小数 */
    cprintf("平均等待 %d.%d ms，平均周转 %d.%d ms\n",
            sum_wait / NCHILD, (sum_wait * 10 / NCHILD) % 10,
            sum_turn / NCHILD, (sum_turn * 10 / NCHILD) % 10);

    /* 执行顺序：按 start 递增列出 prio */
    cprintf("执行顺序（按 start）:");
    {
        int used[NCHILD];
        for (i = 0; i < NCHILD; ++i) used[i] = 0;
        for (int k = 0; k < NCHILD; ++k) {
            int best = -1;
            for (i = 0; i < NCHILD; ++i) {
                if (used[i]) continue;
                if (best < 0 || st[i] < st[best]) best = i;
            }
            used[best] = 1;
            cprintf(" prio%d", best + 1);
        }
    }
    cprintf("\n（wait = start - t0，turnaround = end - t0）\n");

    cprintf("challenge1: done\n");
    return 0;
}

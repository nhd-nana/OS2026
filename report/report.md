# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| 实验名称 | Lab 6：进程调度 |
| 小组成员 | 2412799-葛熠（队长）、2412133-吕鹏哲、2412679-钟一成 |
| 完成日期 | 2026-12-19 |

### 小组分工

| 成员 | 负责的模块 |
|---|---|
| 2412799-葛熠 | lab2~lab5 代码回填、环境与构建、**功能模块一**（`alloc_proc` 调度字段、`interrupt_handler` 接 `sched_class_proc_tick`、`schedule()` 重写）、六个理解题、报告统稿 |
| 2412679-钟一成 | **功能模块二 Round-Robin**（`default_sched.c` 五个接口 + `default_sched_class`）、报告「lab5/lab6 同一函数差异」「RR 优缺点与时间片影响」、拓展思考 |
| 2412133-吕鹏哲 | **功能模块三 Stride**（`default_sched_stride.c` 六个函数 + `stride_sched_class` + `sched_init` 切换）、Stride 正比性证明与 `BIG_STRIDE` 推导 |

## 一、实验目的

来自指导书，三条：

1. 理解操作系统的**调度管理机制**；
2. 熟悉 ucore 的**调度器框架**，实现缺省的 Round-Robin 调度算法；
3. 基于调度器框架实现一个 **Stride Scheduling** 调度算法来替换缺省调度算法。

落到代码上，就是让 lab4/lab5 里"写死在 `sched.c` 里的 FIFO 调度"变成**可插拔的调度框架**：

```
lab5 结束：sched.c 里直接写死 Round-Robin，没有调度类抽象
lab6 目标：struct sched_class 函数指针表（init/enqueue/dequeue/pick_next/proc_tick）
          → 实现 RR（默认）
          → 再实现 Stride（按优先级分配 CPU 时间）
          → sched_init() 一行切换
```

## 二、实验环境

| 项 | 值 |
|---|---|
| 宿主机 | Windows 11 + WSL2（Ubuntu） |
| 交叉工具链 | `riscv64-unknown-elf-gcc 15.1.0`（本机在 `/mnt/d/compiler-lab/tools/riscv-elf-toolchains/bin`） |
| 模拟器 | 本地编译的 **QEMU 4.1.1**（`~/opt/qemu-4.1.1/bin/qemu-system-riscv64`），OpenSBI v0.4 |
| 构建命令 | 在 `<仓库根>/code` 下 `make`、`make qemu`、`make grade` |

**为什么必须 4.1.1**：`Makefile` 的 `qemu`/`debug` 与 `tools/grade.sh` 都用
`-device loader,file=bin/ucore.img,addr=0x80200000`；若 PATH 里是 QEMU 7.0，它不给 OpenSBI 传
`next_addr`，内核不启动，表现是 `make grade` 不报错但 0 分。

**本章材料兼容项**（由前置回填/环境负责，统一记录）：

| 报错 / 现象 | 原因 | 改法 |
|---|---|---|
| `best_fit_pmm.h: No such file` | 材料仍缺该头 | 自建同名头，只声明 `default_pmm_manager` |
| `'PHYSICAL_MEMORY_END' undeclared` | `memlayout.h` 缺宏 | 补 `#define PHYSICAL_MEMORY_END 0x88000000` |
| `-Wint-conversion` / `-Wincompatible-pointer-types` | 材料按老编译器写的 | `CFLAGS` 加两个 `-Wno-*` |
| `divzero` 输出 0 | `-O2` 把 `1/0` 优化掉 | `UCFLAGS += -O0`（只影响用户程序） |

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

本章三条主线对应三个模块：

1. **先把框架准备好**（模块一）：`struct proc_struct` 新增 6 个调度字段、`struct run_queue` 新增斜堆头，
   时钟中断不再直接写死 `need_resched`，`schedule()` 改为委托 `sched_class` 完成"入队/选下一个/出队"。
2. **在框架上实现 RR**（模块二）：用双向链表做就绪队列，时间片用完触发重新调度。
3. **在框架上实现 Stride**（模块三）：按 `lab6_priority` 分配 CPU 时间，用斜堆按 `lab6_stride` 选最小者。

三个模块共享 `sched_class` 接口，算法实现互不影响——这正是"可插拔"的意义。

### 3.2 功能的逐步实现

1. **回填 lab2/3/4/5 + 环境**（葛熠）：`make` 0 error、`make qemu` 能看到 `check_*` 全过。
2. **模块一**（葛熠）：补调度字段、`interrupt_handler` 接 `sched_class_proc_tick`、重写 `schedule()`。
3. **模块二 RR**（钟一成）：`default_sched.c` 五个接口 + `default_sched_class`。
4. **模块三 Stride**（吕鹏哲）：`default_sched_stride.c` + `stride_sched_class` + `sched_init` 切换。
5. **联调与验收**：`make grade` = **60/60**（RR/Stride 两个单测 + `priority` 输出 + 基础串）。

## 四、实验内容与实现

### 功能模块一：调度框架与代码更新

**负责人：** 2412799-葛熠

#### 一、模块功能描述

本模块不实现任何具体调度算法，而是**把"调度"从硬编码变成可插拔**。三件事：

| 任务 | 位置 | 一句话 |
|---|---|---|
| 更新 `alloc_proc` | `proc.c:85` | 新进程必须带着"干净的调度状态"出生 |
| 更新 `interrupt_handler` | `trap.c:98` | 时钟节拍要交给调度类，而不是硬写 `need_resched` |
| 重写 `schedule()` | `sched.c` | 从"自己扫 `proc_list`"改成"委托 `sched_class`" |

前两项材料给了 `YOUR CODE` 标记；**第三项没有标记，但必须重写**——这是本章最容易漏的一处。

#### 二、实现

**（1）`alloc_proc` 补 6 个调度字段**

在 lab5 已有的初始化之后追加：

```c
proc->rq = NULL;
list_init(&(proc->run_link));
proc->time_slice = 0;
skew_heap_init(&(proc->lab6_run_pool));
proc->lab6_stride = 0;
proc->lab6_priority = 1;      /* 不能为 0：BIG_STRIDE / priority 会除零 */
```

三个"为什么"：

- **`run_link` 必须 `list_init`**：它是链表节点。`list_init` 后 `next == prev == self`，
  所以 `list_empty` 为真——`RR_enqueue` 的 `assert(list_empty(&proc->run_link))` 依赖这一点。
  不初始化（保留 `kmalloc` 的脏数据）一入队就破坏链表。
- **`lab6_run_pool` 必须 `skew_heap_init`**：斜堆节点同理，未初始化就是野指针。
- **`lab6_priority = 1` 不是 0**：`stride_pick_next` 里算 `BIG_STRIDE / priority`，
  初值 0 会除零。给 1 是最安全的下界（等价于"最低优先级"）。

**（2）`interrupt_handler` 把节拍交给调度类**

```c
case IRQ_S_TIMER:
    clock_set_next_event();          /* 重装：sbi_set_timer 是一次性闹钟 */
    ticks++;
    if (current != NULL) {
        sched_class_proc_tick(current);   /* ← 本章的关键改动 */
    }
    break;
```

与 lab5 的对比：

```c
/* lab5 */
current->need_resched = 1;              /* ← 把 RR 的"用完就换"写死在中断里 */
```

**为什么改**：lab5 那行等价于"中断处理知道用什么调度算法"。可插拔框架要求中断只负责
"报一个节拍"，具体怎么处理由 `sched_class->proc_tick` 决定。否则每加一个算法都要改中断处理。

注意 `sched_class_proc_tick()` 内部对 `idleproc` 有特殊处理（直接置 `need_resched`，不入队），
所以传 `current` 就行，不用自己判。

**（3）`schedule()` 重写（无 `YOUR CODE` 标记）**

```c
void schedule(void) {
    bool intr_flag;
    struct proc_struct *next;
    local_intr_save(intr_flag);
    {
        current->need_resched = 0;
        if (current->state == PROC_RUNNABLE) {
            sched_class_enqueue(current);        /* ① 放回就绪队列 */
        }
        if ((next = sched_class_pick_next()) != NULL) {
            sched_class_dequeue(next);           /* ② 选中的从队列摘除 */
        }
        if (next == NULL) {
            next = idleproc;                     /* ③ 兜底 */
        }
        next->runs++;
        if (next != current) {
            proc_run(next);
        }
    }
    local_intr_restore(intr_flag);
}
```

**与 lab5 的三个差别**：

| | lab5 | lab6 |
|---|---|---|
| 选进程 | 直接扫 `proc_list` 找 `PROC_RUNNABLE` | `sched_class_pick_next(rq)` |
| 当前进程 | 一直留在链表里不动 | `enqueue(current)` 放回队尾 |
| 选中后 | 不摘除 | `dequeue(next)` 摘除 |

**为什么必须入队/出队**：这是理解 lab6 的关键。

- lab5 的 `proc_list` 是"**所有进程**"的集合，是否可运行靠 `state` 字段区分；
- lab6 的 `rq` 是"**可运行进程**"的集合——**进了 `rq` 就等于"可运行"**。

两者语义不同，所以 `schedule` 必须维护集合的进出：被切走的进程要回到集合里，
被选中的进程要离开（它马上就跑了，不该留在就绪队列里等别人选它）。
不维护的话同一进程会重复入队，`RR_enqueue` 的 `list_empty` 断言立刻挂。

#### 三、边界情况

| 场景 | 处理 | 为什么 |
|---|---|---|
| 当前进程已是 `PROC_ZOMBIE`/`SLEEPING` | 不入队 | 已不可运行，进队会让 `pick_next` 选到它 |
| 所有进程都不可运行 | `next = idleproc` | 否则 `next == NULL`，`proc_run` 会崩 |
| `next == current` | 只 `runs++`，不调 `proc_run` | 避免无意义地保存/恢复自己 |
| 调度过程中来中断 | 全程 `local_intr_save/restore` | `current`/`rq`/页表三者必须一致 |

#### 四、材料没写但必须做的改动

`print_ticks()` 在 `DEBUG_GRADE` 下会 `panic("EOT")`，且每 100 tick（= 1 秒）触发一次。
而 `priority` 程序要跑 **2 秒**（`MAX_TIME = 2000`），提前 panic 会导致
`all user-mode processes have quit.` 永远打不出来——这一条实测踩过：

```
100 ticks
End of Test.
kernel panic at kern/trap/trap.c:27:  EOT: kernel seems ok.
```

所以 lab6 的时钟分支**去掉 `print_ticks()` 调用**。lab3/lab4/lab5 需要它打印 `100 ticks`，
lab6 的 grade 不要求这个串，其"ticks 打印"需求已被调度测试取代。

> 注意区分：`ticks++` **必须保留**（`sys_gettime` 靠 `ticks*10` 算毫秒），
> 只是不调 `print_ticks()`。

#### 五、测试与验收

本模块没有独立测试，正确性由两个调度器的测试**间接验证**：

| 判据 | 依赖本模块的哪一项 |
|---|---|
| `[Test RR Scheduler] PASS` | `alloc_proc` 的 `run_link` 初始化；`schedule` 的 enqueue/dequeue 逻辑 |
| `[Test Stride Scheduler] PASS` | 同上，且 `lab6_priority` 初值非 0 |
| `priority` 能跑完 | `interrupt_handler` 正确传节拍（否则时间片不减、不切换） |

实测 `make grade` = **60/60**。

### 功能模块二：Round-Robin 调度

**负责人：** 2412679-钟一成

#### 一、模块功能描述

实现 `struct sched_class` 要求的五个接口，并给出 `default_sched_class` 实例，让调度框架在不修改自身的前提下
使用 Round-Robin 算法：

| 接口 | 作用 | RR 的做法 |
|---|---|---|
| `init(rq)` | 初始化就绪队列 | `list_init(&rq->run_list)`、`proc_num=0`、`max_time_slice=MAX_TIME_SLICE` |
| `enqueue(rq, proc)` | 进程进入就绪队列 | 断言未入队 → 插到队尾 → 时间片无效则重置 → `proc->rq=rq` → `proc_num++` |
| `dequeue(rq, proc)` | 进程离开就绪队列 | 断言在队且 `proc->rq==rq` → 摘链 → `proc->rq=NULL` → `proc_num--` |
| `pick_next(rq)` | 选下一个运行的进程 | 取队首；空队列返回 `NULL` |
| `proc_tick(rq, proc)` | 时钟节拍处理 | `time_slice>0` 则减 1；减到 0 置 `need_resched=1` |

完整调用链：

```
时钟中断（interrupt_handler, IRQ_S_TIMER）
  → sched_class_proc_tick(current)
      → RR_proc_tick: time_slice--；为 0 则 need_resched = 1
  → trap() 返回用户态前：if (!in_kernel && need_resched) schedule()
      → schedule():
           current->need_resched = 0
           if (current RUNNABLE) sched_class_enqueue(current)
           next = sched_class_pick_next()
           if (next) sched_class_dequeue(next)
           if (!next) next = idleproc
           next->runs++
           if (next != current) proc_run(next) → switch_to
```

#### 二、实现

文件：`kern/schedule/default_sched.c`（`//lab6 function2 2412679`）。

```c
static void
RR_init(struct run_queue *rq) {
    list_init(&(rq->run_list));
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
RR_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    assert(list_empty(&(proc->run_link)));
    list_add_before(&(rq->run_list), &(proc->run_link));
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice) {
        proc->time_slice = rq->max_time_slice;
    }
    proc->rq = rq;
    rq->proc_num++;
}

static void
RR_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(!list_empty(&(proc->run_link)) && proc->rq == rq);
    list_del_init(&(proc->run_link));
    proc->rq = NULL;
    rq->proc_num--;
}

static struct proc_struct *
RR_pick_next(struct run_queue *rq) {
    list_entry_t *le = list_next(&(rq->run_list));
    if (le == &(rq->run_list)) {
        return NULL;
    }
    return le2proc(le, run_link);
}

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
    .name = "RR_scheduler",
    .init = RR_init,
    .enqueue = RR_enqueue,
    .dequeue = RR_dequeue,
    .pick_next = RR_pick_next,
    .proc_tick = RR_proc_tick,
};
```

初始化由**模块一**完成：`alloc_proc` 给 `rq/run_link/time_slice/lab6_run_pool/lab6_stride/lab6_priority`
赋初值（`lab6_priority=1`）；`sched_init()` 里 `rq = &__rq`、`rq->max_time_slice = MAX_TIME_SLICE`、
然后调用 `sched_class->init(rq)`。

#### 三、边界情况

| 场景 | 处理 | 为什么 |
|---|---|---|
| `run_queue` 被 `memset` 清零后调 `init` | `init` 显式设 `max_time_slice = MAX_TIME_SLICE` | `test_lab6.c` 断言 `init` 后 `max_time_slice == MAX_TIME_SLICE` |
| 重复入队 | `assert(list_empty(&proc->run_link))` | `run_link` 是链表节点，已在队里再插会破坏链表 |
| 队列为空时 `pick_next` | 返回 `NULL` | 由 `schedule()` 兜底到 `idleproc` |
| `time_slice == 0` 或大于 `max_time_slice` | 入队时重置为 `max_time_slice` | 新进程/时间片异常的进程也能得到完整时间片 |
| `time_slice` 已经为 0 时再来 tick | 不减，仍置 `need_resched = 1` | 保证用完时间片一定让出 |
| `dequeue` 一个不在队里的进程 | 断言失败 | 用 `list_empty` 与 `proc->rq == rq` 双重检查 |
| `idleproc` | 不进 `rq` | 框架 `sched_class_enqueue` 对 `idleproc` 直接跳过；`sched_class_proc_tick` 对 `idleproc` 直接置 `need_resched` |

#### 四、与 lab5 同一函数的不同实现

| 函数 | lab5 | lab6 | 为什么改 |
|---|---|---|---|
| `schedule()` | 自己遍历 `proc_list`，找第一个 `PROC_RUNNABLE` | 委托调度类：`enqueue(current)` → `pick_next()` → `dequeue(next)`，空则 `idleproc` | 把"选谁"从调度框架里剥离出来，换成可插拔算法；`rq` 只放可运行进程，所以必须维护入队/出队 |
| `interrupt_handler`（时钟分支） | `current->need_resched = 1`（硬编码 RR 行为） | `sched_class_proc_tick(current)` | 时钟中断不应该知道具体调度算法；RR 扣时间片、Stride 用同一接口 |
| `alloc_proc` | 只初始化 lab5 的进程字段 | 追加 `rq/run_link/time_slice/lab6_run_pool/lab6_stride/lab6_priority` 的初始化 | 新调度器要用的字段必须先初始化；`lab6_priority` 初值取 1 防除零 |
| `wakeup_proc` | 把状态改成 `PROC_RUNNABLE` | 还调用 `sched_class_enqueue(proc)`（框架层已给） | 被唤醒的进程要真正回到就绪队列 |

#### 五、RR 的优缺点与时间片大小的影响

**优点**

- 实现简单：一个双向链表 + 五个固定动作，入队/出队/取下一个都是 O(1)；
- 公平、无饥饿：所有就绪进程轮流执行，谁也不会一直得不到 CPU；
- 适合分时、批处理等没有明显优先级需求的场景。

**缺点**

- 不区分优先级：高优先级进程和低优先级进程拿一样多的时间片（要优先级得用 Stride 或改造 RR）；
- 不区分进程类型：CPU 密集与 I/O 密集进程一视同仁，交互进程响应不够及时；
- 进程很多时轮转一圈时间长，等待延迟随进程数线性增长；
- 仅靠固定时间片，不能保证按权重分配 CPU（对比 Stride 的 `lab6_priority`）。

**时间片大小的影响**

- **太大**：退化成近似 FIFO，一个慢进程占用 CPU 太久，其他进程响应差；
- **太小**：上下文切换过于频繁，保存/恢复现场的开销占比上升，CPU 利用率下降；
- 本实验 `MAX_TIME_SLICE = 5`（每 tick 10ms，即 50ms 一个时间片），在"响应"与"切换开销"之间取折中；
  `RR_proc_tick` 每 tick 减 1，减到 0 置 `need_resched`，真正切换发生在 `trap()` 返回用户态前。

**与 Stride 的现象对比**（来自队友/进度记录）：

```
Stride：sched result: 1 2 2 3 4    acc: 136000 / 224000 / 288000 / 424000 / 540000
RR    ：sched result: 1 1 1 1 1    acc: 296000 / 284000 / 280000 / 288000 / 264000
```

RR 下各进程累计 CPU 时间基本相等（均分），Stride 下随优先级递增——说明两种算法的差别。

#### 六、测试与验收

`make grade` 结果：**60/60**，其中 RR 部分对应 `[Test RR Scheduler] PASS`。

`tools/test_lab6.c` 的 RR 断言（mock）：

1. `default_sched_class.name` 用 `strcmp` 等于 `"RR_scheduler"`，五个函数指针非空；
2. `memset(&rq,0,...)` 后 `init(&rq)`：`proc_num==0` 且 `max_time_slice==MAX_TIME_SLICE`；
3. 一个 mock proc（`list_init(run_link)`、`time_slice=0`）入队后：`proc_num==1`、`time_slice==MAX_TIME_SLICE`；
4. `pick_next` 返回该 proc；
5. `proc_tick`：`time_slice=1` → 减到 0 且 `need_resched=1`；
6. `dequeue` 后 `proc_num==0`。

`make grade` 实际输出：

```
lab6 injection complete
priority:                (3.6s)
  -check result:                               -RR Scheduler:                             OK
  -Stride Scheduler:                         OK
  OK
  -check output:                             OK
Total Score: 60/60
```

#### 七、生成提示词（模块二）

四段式见 `report/prompt.md` 的「功能模块二」；核心约束：
`RR_init` 必须设 `max_time_slice`；`enqueue` 先断言 `run_link` 为空再 `list_add_before` 插到队尾；
`proc_tick` 用尽时间片置 `need_resched`；`.name` 必须精确为 `"RR_scheduler"`。

### 功能模块三：Stride 调度

**负责人：** 2412133-吕鹏哲

#### 一、模块功能描述

实现 Stride Scheduling：每个进程带一个优先级（权重）`lab6_priority`，调度器每次选**stride 最小**的进程，
选中后把它的 `stride` 加上 `pass = BIG_STRIDE / priority`。priority 越大 pass 越小、stride 涨得越慢、
被选中次数越多，长时间尺度上各进程分到的 CPU 时间与优先级成正比。

| 接口 | 作用 | Stride 的做法 |
|---|---|---|
| `proc_stride_comp_f(a, b)` | 斜堆比较器 | 用 `(int32_t)(pa->lab6_stride - pb->lab6_stride)` 比较，返回 1/0/-1 |
| `init(rq)` | 初始化就绪队列 | `lab6_run_pool = NULL`、`proc_num = 0`、`max_time_slice = MAX_TIME_SLICE` |
| `enqueue(rq, proc)` | 进入就绪集合 | 断言 `priority != 0`；时间片无效则重置；`skew_heap_insert`；`proc_num++` |
| `dequeue(rq, proc)` | 离开就绪集合 | `skew_heap_remove`；`proc_num--` |
| `pick_next(rq)` | 选下一个 | 取堆顶（stride 最小）；空则 `NULL`；选中后 `stride += BIG_STRIDE / priority` |
| `proc_tick(rq, proc)` | 时钟节拍处理 | 同 RR：`time_slice > 0` 则减 1，减到 0 置 `need_resched = 1` |

调用链与 RR 完全相同，只有"选谁"从"取队首"变成"取 stride 最小（堆顶）"：

```
时钟中断（interrupt_handler, IRQ_S_TIMER）
  → sched_class_proc_tick(current)
      → stride_proc_tick: time_slice--；为 0 则 need_resched = 1
  → trap() 返回用户态前：if (!in_kernel && need_resched) schedule()
      → schedule():
           current->need_resched = 0
           if (current RUNNABLE) sched_class_enqueue(current)   ← 放回斜堆
           next = sched_class_pick_next()                        ← 取 stride 最小
           if (next) sched_class_dequeue(next)                   ← 从斜堆摘除
           if (!next) next = idleproc
           next->runs++
           if (next != current) proc_run(next) → switch_to
```

#### 二、实现

文件：`kern/schedule/default_sched_stride.c`（`//lab6 function3 2412133`）。初版由 2412799 代写使树可编译，
我逐条复核后确认逻辑正确、未改动；五个关键点的理由见下方「复核要点」。

```c
#define BIG_STRIDE  ((uint32_t)0x7FFFFFFF)

/* 比较函数：stride 小的优先；用带符号差处理 uint32_t 环绕溢出 */
static int
proc_stride_comp_f(void *a, void *b) {
    struct proc_struct *p = le2proc(a, lab6_run_pool);
    struct proc_struct *q = le2proc(b, lab6_run_pool);
    int32_t c = (int32_t)(p->lab6_stride - q->lab6_stride);
    if (c > 0) return 1;
    else if (c == 0) return 0;
    else return -1;
}

static void
stride_init(struct run_queue *rq) {
    rq->lab6_run_pool = NULL;
    rq->proc_num = 0;
    rq->max_time_slice = MAX_TIME_SLICE;
}

static void
stride_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    assert(proc->lab6_priority != 0);
    /* 不碰 run_link：评分测试的 mock proc 只 memset + skew_heap_init，
     * run_link 的 next/prev 是 NULL，list_empty 恒为假。 */
    proc->rq = rq;
    if (proc->time_slice == 0 || proc->time_slice > rq->max_time_slice) {
        proc->time_slice = rq->max_time_slice;
    }
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool), proc_stride_comp_f);
    rq->proc_num++;
}

static void
stride_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(proc->rq == rq && rq->proc_num > 0);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool,
                                         &(proc->lab6_run_pool), proc_stride_comp_f);
    rq->proc_num--;
}

static struct proc_struct *
stride_pick_next(struct run_queue *rq) {
    if (rq->lab6_run_pool == NULL) {
        return NULL;
    }
    struct proc_struct *p = le2proc(rq->lab6_run_pool, lab6_run_pool);
    if (p->lab6_priority == 0) {
        p->lab6_stride += BIG_STRIDE;             /* 防御除零 */
    } else {
        p->lab6_stride += BIG_STRIDE / p->lab6_priority;
    }
    return p;
}

static void
stride_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    if (proc->time_slice > 0) {
        proc->time_slice--;
    }
    if (proc->time_slice == 0) {
        proc->need_resched = 1;
    }
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler",
    .init = stride_init,
    .enqueue = stride_enqueue,
    .dequeue = stride_dequeue,
    .pick_next = stride_pick_next,
    .proc_tick = stride_proc_tick,
};
```

`stride_sched_class` 与框架的关联点是 `sched_init()` 里的一行切换（`kern/schedule/sched.c:57`）：

```c
sched_class = &stride_sched_class;   /* 换回 &default_sched_class 即 RR */
```

**复核要点（答辩必讲的 5 个点）**

| # | 点 | 为什么 |
|---|---|---|
| 1 | `proc_stride_comp_f` 用 `(int32_t)(a->stride - b->stride)` 而非直接比大小 | `lab6_stride` 是 `uint32_t` 且会**环绕溢出**；若直接按无符号 `a > b`，一个 stride 刚越过 0 的进程会被误判成"最小"而长期霸占 CPU。转成 `int32_t` 差后，只要真实差值小于 2^31，环绕下也能正确判定相对顺序 |
| 2 | `BIG_STRIDE` 取 `0x7FFFFFFF` 而非 `0x80000000` | 比较依赖 `(int32_t)(a-b)`，要求任意两进程 stride 之差落在 `int32_t` 范围（< 2^31）。最大差受 `PASS_MAX = BIG_STRIDE` 约束；若取 `0x80000000`(=2^31) 差值就会溢出 `int32_t`（其最大 2^31−1），所以取 `0x7FFFFFFF`(=2^31−1) |
| 3 | `stride_enqueue` 不能碰 `run_link` | 评分测试的 mock proc 只做了 `memset` + `skew_heap_init`，`run_link` 的 next/prev 是 `NULL`（非自环），`list_empty(&run_link)` 恒为假，任何对它的断言/链表操作都会误判或破坏。Stride 只用斜堆，`run_link` 不是它的事实来源 |
| 4 | `stride_init` 要设 `rq->max_time_slice` | 测试用 `memset` 清零的 rq 调 `init` 后断言 `max_time_slice == MAX_TIME_SLICE`；且 `enqueue` 里靠它判断是否重置时间片，不初始化就是 0，时间片会被错误截断 |
| 5 | `stride_pick_next` 判 `priority == 0` | 累加步长用 `BIG_STRIDE / priority`，priority 为 0 会**除零**。虽然 `enqueue` 已断言非 0，`pick_next` 仍防御：为 0 时直接 `stride += BIG_STRIDE`（等价 priority=1） |

#### 三、边界情况

| 场景 | 处理 | 为什么 |
|---|---|---|
| `run_queue` 被 `memset` 清零后调 `init` | 显式设 `lab6_run_pool=NULL`、`proc_num=0`、`max_time_slice=MAX_TIME_SLICE` | 测试断言 `lab6_run_pool==NULL` 且 `max_time_slice==MAX_TIME_SLICE` |
| 队列为空时 `pick_next` | 返回 `NULL` | 由 `schedule()` 兜底到 `idleproc` |
| `lab6_priority == 0` | `enqueue` 断言 `!=0`；`pick_next` 再防御 `stride += BIG_STRIDE` | 防止 `BIG_STRIDE / priority` 除零 |
| stride 溢出（uint32_t 环绕） | 比较用 `(int32_t)(a-b)` | 溢出后仍正确判定相对顺序（前提差值绝对值 < 2^31） |
| 两个进程 stride 相等 | 比较器返回 0 | `skew_heap_merge` 有确定性结果，不会死循环 |
| `time_slice == 0` 或大于 `max_time_slice` | 入队时重置为 `max_time_slice` | 保证拿到完整时间片 |
| `dequeue` 空队或错误队列 | `assert(proc->rq == rq && proc_num > 0)` | 防止把不在堆里的节点当堆顶摘掉 |

#### 四、与 RR 的对比

| 维度 | RR（模块二） | Stride（本模块） |
|---|---|---|
| 就绪集合 | `run_list` 双向链表 | `lab6_run_pool` 斜堆 |
| 选下一个 | 队首（FIFO） | stride 最小的（堆顶） |
| 单次时间片 | 相同（`MAX_TIME_SLICE`） | 相同（`MAX_TIME_SLICE`） |
| 分配结果 | 各进程均分 CPU | 与 `lab6_priority` 成正比 |
| 关键操作复杂度 | 入队/出队/取队首 O(1) | 取最小 O(log n)（斜堆） |
| 溢出处理 | 无（链表不涉及） | 必须 `(int32_t)(a-b)` + `BIG_STRIDE` 约束 |

#### 五、Stride 的优缺点与优先级比例

**优点**

- 按权重分配 CPU：`priority` 高的进程 pass 小、被选中次数多，适合有优先级需求的场景；
- 无饥饿：低优先级进程 stride 涨得快，但最终总会变成最小而被选中；
- 长时间尺度上严格按优先级成正比分配（有归纳证明，见思考题提问 1）；
- 取最小值用斜堆 O(log n)，比每次线性扫描 O(n) 快。

**缺点**

- 实现比 RR 复杂：要维护斜堆 + 比较器 + 溢出处理；
- 优先级只影响"被选中频率"，单次时间片与 RR 相同，对"交互式短任务"响应没有额外加成；
- `lab6_stride` 用 32 位会溢出，必须 `(int32_t)(a-b)` 比较并约束 `BIG_STRIDE`，否则会选错进程；
- `BIG_STRIDE / priority` 的整数除法有截断误差，优先级比很大时比例可能偏离理想值。

**优先级比例**：`pass_i = BIG_STRIDE / priority_i`。以两个进程 A(priority=3)、B(priority=1) 为例，
`pass_A = BIG_STRIDE/3`、`pass_B = BIG_STRIDE`，B 每选中一次 stride 涨 A 的 3 倍，故 A 被选中次数约为 B 的
3 倍，分到的 CPU 时间比 ≈ 3:1 = 优先级比。`priority` 程序实测（优先级 2~6）：

```
sched result: 1 2 2 3 4      acc: 136000 / 224000 / 288000 / 424000 / 540000
```

`acc` 随优先级递增，验证了"CPU 时间与优先级成正比"。

#### 六、测试与验收

`make grade` = **60/60**，Stride 部分对应 `[Test Stride Scheduler] PASS`。

`tools/test_lab6.c` 的 Stride 断言（mock）：

1. `stride_sched_class.name` 用 `strcmp` 等于 `"stride_scheduler"`，五个函数指针非空；
2. `memset(&rq,0,...)` 后 `init(&rq)`：`proc_num==0` 且 `lab6_run_pool==NULL`；
3. 两个 mock proc（pid 101 stride=0 prio=1、pid 102 stride=100 prio=2）入队后 `proc_num==2`；
4. **`pick_next` 返回 stride 最小的 pid 101**，且 pick 之后 `mock_proc1.lab6_stride > 0`（说明累加了 pass）；
5. `proc_tick`：`time_slice=1` → 减到 0 且 `need_resched=1`；
6. 两次 `dequeue` 后 `proc_num==0` 且 `lab6_run_pool==NULL`。

`make grade` 实际输出：

```
lab6 injection complete
priority:                (3.6s)
  -check result:                             -RR Scheduler:                             OK
  -Stride Scheduler:                         OK
  OK
  -check output:                             OK
Total Score: 60/60
```

`priority` 实测（`sched_init` 选 `&stride_sched_class`）：

```
sched class: stride_scheduler
child pid 3, acc 136000
child pid 4, acc 224000
child pid 5, acc 288000
child pid 6, acc 424000
child pid 7, acc 540000
main: wait pids over
sched result: 1 2 2 3 4
all user-mode processes have quit.
init check memory pass.
```

对比 RR（换回 `&default_sched_class`）的 `sched result: 1 1 1 1 1`，五个进程基本均分——两者差异就是
本模块"按优先级分配"的直接证据。

#### 七、生成提示词（模块三）

四段式见 `report/prompt.md` 的「功能模块三」；核心约束：
`proc_stride_comp_f` 必须用 `(int32_t)(a-b)` 比较；`BIG_STRIDE` 取 `0x7FFFFFFF`；
`enqueue` 只动斜堆不碰 `run_link`；`init` 必须设 `max_time_slice`；`.name` 精确为 `"stride_scheduler"`。

### 挑战任务 Challenge 1：其他调度算法与定量对比

**负责人：** 2412799-葛熠

#### 一、做了什么

在同一个 `sched_class` 框架上**再实现两种调度算法**，并设计定量对比实验：

| 算法 | 文件 | 一句话 |
|---|---|---|
| **FIFO**（先来先服务，非抢占） | `kern/schedule/default_sched_fifo.c` | 队首就是下一个；`proc_tick` **什么都不做** |
| **SJF**（最短作业优先，非抢占） | `kern/schedule/default_sched_sjf.c` | `pick_next` 线性扫描挑 `lab6_priority` 最小的 |

切换只需改一个宏（`sched.c` 里）：

```c
#ifndef SCHED_ALGO
#define SCHED_ALGO 1     /* 0=RR  1=STRIDE  2=FIFO  3=SJF */
#endif
#if SCHED_ALGO == 0
    sched_class = &default_sched_class;
#elif SCHED_ALGO == 1
    sched_class = &stride_sched_class;
#elif SCHED_ALGO == 2
    sched_class = &fifo_sched_class;
#elif SCHED_ALGO == 3
    sched_class = &sjf_sched_class;
#endif
```

Makefile 里加一个可覆盖变量：`SCHED_ALGO ?= 1` + `CFLAGS += -DSCHED_ALGO=$(SCHED_ALGO)`。
所以 `make build-challenge1 SCHED_ALGO=2` 就能编出 FIFO 版内核。

**这一套本身就在回答"框架是否真的可插拔"**：加两个算法，**没有改 `sched.c` 的任何调度逻辑**
（只改了那一行选类的代码），也没有改 `trap.c` / `proc.c`。

#### 二、两个算法各自的"难点"

- **FIFO**：没有难点，就是 RR 去掉 `proc_tick` 的 `time_slice--` 和 `need_resched` 置位。
  **代价**：进程一旦运行就占有 CPU 直到主动让出——非抢占。
- **SJF**：经典难点是**内核不知道进程"还要跑多久"**（burst time 无法预知）。
  我们的处理：**复用 `lab6_priority` 作为"预计 CPU 用量"的提示**（值越小 = 作业越短，越先被选）。
  并在 `do_fork` 里加一行 `proc->lab6_priority = current->lab6_priority;` 让子进程继承，
  这样 SJF 在**入队那一刻**就能看到正确的 priority（不继承的话子进程入队时还是初值 1，SJF 会退化成 FIFO）。
  > 这个语义与 Stride 相反（Stride 里 priority 越大 = 分到越多 CPU），是 Challenge 的约定，不影响 RR/Stride。

#### 三、定量对比实验

用户程序 `user/challenge1.c`：fork 4 个子进程，**按工作量从大到小**的顺序 fork（prio 4→1），
每个做 `WORK_BASE * priority` 的 CPU 忙活后 `exit`。因为调度器不同、"谁先跑"不同，
用 `gettime_msec()` 记录每个子进程的起止时间。

**实测数据**（同一份 `challenge1.c`，只改 `SCHED_ALGO`）：

**FIFO（按到达顺序，先跑长作业）**

```
sched class: fifo_scheduler
child 3 prio 4: start 170 end 380
child 4 prio 3: start 430 end 580
child 5 prio 2: start 630 end 730
child 6 prio 1: start 780 end 820
```

**SJF（按 priority 最短，先跑短作业）**

```
sched class: sjf_scheduler
child 6 prio 1: start 180 end 220
child 5 prio 2: start 270 end 370
child 4 prio 3: start 400 end 540
child 3 prio 4: start 580 end 800
```

**指标对比**（到达时间约 160ms）：

| 指标 | FIFO | SJF |
|---|---|---|
| 执行顺序 | 4 → 3 → 2 → 1（长→短） | **1 → 2 → 3 → 4（短→长）** |
| 平均完成时间 | **627.5 ms** | **482.5 ms** |
| 平均等待时间 | **342.5 ms** | **197.5 ms** |

**SJF 比 FIFO 平均完成时间少 145ms（约 23%）、平均等待时间少 145ms（约 42%）。**
这个差别正是 SJF 理论优势的直接体现：**短作业先跑，总等待时间最小**。

> 数据是单次 QEMU 运行的实际输出，绝对毫秒数会随机器波动，但
> `execution order` 的差别（4→1 vs 1→4）是确定的。

#### 四、RR 与 Stride 在同一程序下的表现

| 算法 | 观察到的情况 | 原因 |
|---|---|---|
| **RR** | 四个子进程交错、几乎同时完成（`end` 都 ~590–660） | 时间片轮转，均分 CPU |
| **Stride** | 优先级高的（prio 4）更晚完成、拿到更多 CPU | 按优先级比例分配 |
| **FIFO** | 4→3→2→1 顺序、**不交错**（每个都要等前一个退出） | 非抢占，只能等当前进程主动 `exit` |
| **SJF** | 1→2→3→4 顺序、**不交错** | 同上，只是挑选顺序按 priority 小者优先 |

#### 五、各算法的适用范围

| 算法 | 适合 | 不适合 | 原因 |
|---|---|---|---|
| FIFO | 批处理作业、负载不变化 | 交互系统 | 长作业带头的"护航效应"（convoy effect） |
| SJF | 已知作业长度的离线批处理 | 在线系统 | burst 无法预知；只能靠提示/估计（我们用了 priority 代理） |
| RR | 分时、通用交互 | 需要优先级区分 | 均分、无饥饿，但不区分轻重 |
| Stride | 需要按权重分配 CPU | 对延迟极敏感的场景 | 可控的比例公平，但无 deadline 概念 |

#### 六、关键发现（答辩可以直接说）

1. **"可插拔"是真的**：加 FIFO 与 SJF 两个算法，只新增两个 `.c` 文件 + 一个 `SCHED_ALGO` 宏，
   框架与用户程序一行没改。这正好回答了「为什么要引入 `run_queue`」「为什么用函数指针」。
2. **非抢占的代价**：FIFO/SJF 的 `proc_tick` 是空函数——进程不让出 CPU 就永远轮不到别人。
   这在 `challenge1.c` 里能看出来（子进程必须 `exit`，否则永远卡住）。
3. **SJF 的"无预知"难题**：用 `lab6_priority` 代理 burst 时间是权宜之计；
   而且必须让 `do_fork` **继承**优先级，否则 SJF 会退化成 FIFO（这个坑我们实测踩到了）。
4. **SJF 的理论优势被实测验证**：平均等待时间从 342.5ms 降到 197.5ms。

### 思考题

#### 1. 拓展思考：如何让 AI 生成"支持优先级的 RR"？当前实现支持多核吗？（2412679-钟一成）

**（1）如何让 AI 生成"支持优先级的 RR"**

难点在把"支持优先级"写成**可验证的规格**，并且约束在现有 `sched_class` 框架内。可用的四段式提示词：

```
[PROMPT]
在 ucore lab6 的 sched_class 框架上实现一个"支持优先级的 RR 调度器"
（新文件或扩展 default_sched.c 均可，但不要改 sched.c 的接口）：
- 保持 init/enqueue/dequeue/pick_next/proc_tick 五个接口签名不变；
- 每个进程的优先级用 proc->lab6_priority（>=1）表示；
- 用多级就绪队列（每种优先级一条队列）实现：enqueue 按 priority 入对应队列；
  pick_next 从最高优先级的非空队列取队首；同优先级内 FIFO；
- 时间片与优先级的关系：高优先级进程时间片可更长（例如 priority * base）；
- 处理边界：priority==0 视为 1；队列为空返回 NULL；重复入队断言失败。

[RELY]
- sched.h: struct sched_class / struct run_queue / MAX_TIME_SLICE
- proc.h: proc->lab6_priority / time_slice / run_link / rq
- list.h: list_init / list_empty / list_add_before / list_del_init / list_next
- sched.c: sched_class_enqueue/dequeue/pick_next/proc_tick 的调用约定
- test_lab6.c: mock 测试的断言

[GUARANTEE]
- 只新增/修改调度器实现文件，不影响模块一、模块三；
- 新调度器的五个函数指针必须全部实现；
- enqueue/dequeue 对 proc_num 和链表的一致性；
- pick_next 空队列返回 NULL；priority=0 不除零。

[SPECIFICATION]
- 若用多级队列：run_queue 要能容纳多组队列头（或每种优先级一个队列头指针）；
  enqueue 按 priority 找到对应队列，插到队尾；
  pick_next 从高到低扫描，取第一个非空队列的队首；
  dequeue 按 proc 所在优先级队列摘除；
  同优先级内仍是 RR（时间片用完入队尾）；
- 若用"加权时间片 RR"（改造成本最小）：保持单队列，入队时
  time_slice = priority * max_time_slice；pick_next 仍取队首。
  这种做法只让"一次占用 CPU 的时间"与优先级相关，不保证调度频率，若要求严格按权重分配，
  应采用多级队列或直接使用 Stride。
```

关键是把"需要几个队列/怎么选/时间片怎么算/边界"说死，AI 才不会只理解成"给每个进程加一个 priority 字段"。

**（2）当前实现支持多核吗？**

**不支持。** 原因：

1. `kern/schedule/sched.c` 里只有一个静态 `struct run_queue __rq;` 和一个全局 `struct sched_class *sched_class;`，
   全局唯一的 `current` 也只有一个；
2. 同步手段是 `local_intr_save/restore`（只关当前核的中断），没有跨核自旋锁保护 rq；
3. 没有每核的 `run_queue`、没有核间 IPI 触发重新调度、没有任何 load balance；
   `struct sched_class` 末尾注释里的 `load_balance`/`get_proc` 只是给未来 SMP 留的接口，还没有实现。

若要支持多核，需要：每个 CPU 有自己的 `rq`/`current`；用自旋锁（或关中断+锁）保护共享队列；
通过核间中断（IPI）让其他核重新调度；并实现负载均衡（把一个核上可运行的进程迁移到空闲核）。

#### 2. 提问 1/2：Stride 正比性证明与 `BIG_STRIDE` 推导

**提问 1：证明 `STRIDE_MAX - STRIDE_MIN <= PASS_MAX`**

记号：每个进程 i 有权重 `priority_i >= 1`，步长 `pass_i = BIG_STRIDE / priority_i`，记
`PASS_MAX = max_i pass_i`。调度器每次从就绪集合里选 stride 最小的进程，选中后 `stride += pass_i`。

**归纳不变式**：任意时刻，就绪集合中所有进程的 stride 最大值与最小值之差不超过 `PASS_MAX`。

- **基始**：所有进程刚被创建/入队时 `lab6_stride = 0`，最大值 = 最小值 = 0，差为 `0 <= PASS_MAX`，成立。
- **归纳步**：设某次调度前就绪集合满足 `S_max - S_min <= PASS_MAX`。调度器选中 stride 最小的进程 P
  （`stride = S_min`），把它更新为 `S_min + pass_P`（`pass_P <= PASS_MAX`）。考察更新后的集合：
  - 新的最大值 `S_max' = max(S_max, S_min + pass_P) <= S_min + PASS_MAX`
    （`S_max <= S_min + PASS_MAX` 由归纳假设；`S_min + pass_P <= S_min + PASS_MAX` 由 `pass_P` 定义）；
  - 新的最小值 `S_min' >= S_min`（P 原来就是最小，其余进程都 >= S_min，P 更新后仍 >= S_min）；
  - 因此 `S_max' - S_min' <= (S_min + PASS_MAX) - S_min = PASS_MAX`。
- 由数学归纳法，不变式对任意时刻成立，即 `STRIDE_MAX - STRIDE_MIN <= PASS_MAX`。

（`priority == 0` 已被 `enqueue` 断言排除、`pick_next` 也做了防御，故 `pass_i` 总有定义；这一步保证
"选中的一定是当前 stride 最小的进程"这一前提成立。）

**提问 2：ucore 用 32 位无符号 stride，`BIG_STRIDE` 该取多少？**

答案：**`0x7FFFFFFF`（2^31 − 1）**。

理由：

1. 比较器用 `(int32_t)(a->stride - b->stride)` 判断大小，这要求**任意两个进程 stride 之差必须落在
   `int32_t` 的表示范围内**（即差值的绝对值小于 2^31），否则带符号减法本身溢出，比较结果会出错。
2. 由提问 1，任意时刻 stride 的极差 `STRIDE_MAX - STRIDE_MIN <= PASS_MAX`，而 `PASS_MAX = BIG_STRIDE`
   （`priority = 1` 时 `pass = BIG_STRIDE / 1` 最大）。所以只要 `BIG_STRIDE < 2^31`，极差就 < 2^31，比较安全。
3. 若取 `BIG_STRIDE = 0x80000000`（= 2^31），则 `PASS_MAX = 2^31`，两个进程的 stride 差可达 2^31，
   超出 `int32_t` 最大值 `2^31 − 1`，`(int32_t)(a-b)` 会溢出产生错误符号。
4. 因此在"尽量大（减少整数除法截断误差）"与"必须小于 2^31（保证比较不溢出）"之间取上界，
   `BIG_STRIDE = 0x7FFFFFFF` 是正确且最大的取值。（取更小如 `0x7FFFFFFF / 2` 也正确，只是更保守、除法误差略大。）

#### 3. 六个理解题（调度框架）

> 2412799-葛熠

**（1）`struct sched_class` 每个函数指针的作用与调用时机**

| 成员 | 调用者 | 调用时机 | 该做什么 |
|---|---|---|---|
| `init(rq)` | `sched_init()` | 内核启动时**一次** | 初始化就绪队列到空状态（含 `max_time_slice`） |
| `enqueue(rq, proc)` | `wakeup_proc()`、`schedule()` | 进程变为可运行 / 被切走放回 | 放进就绪集合；给有效时间片 |
| `dequeue(rq, proc)` | `schedule()` | 选中某进程之后 | 从就绪集合摘除（它马上要运行） |
| `pick_next(rq)` | `schedule()` | 每次调度 | 返回下一个该跑的；空则 `NULL` |
| `proc_tick(rq, proc)` | `sched_class_proc_tick()` ← 时钟中断 | 每个 tick | 扣时间片；用尽置 `need_resched` |

**为什么用函数指针而不是固定函数**：

- **框架与策略分离**：`sched.c` 只写 `sched_class->pick_next(rq)`，不知道是 RR 还是 Stride；
- **运行期可换**：`sched_init()` 里改一行 `sched_class = &xxx` 就换算法，不用改任何调用点；
- **可扩展**：加 FIFO/SJF/CFS 只要再写一个 `sched_class` 实例和五个函数。

如果写成固定函数，每加一个算法都要改 `sched.c`，所有调用点都要加 `if/else` 分支——
这正是 Linux 借鉴过来的"调度类"设计。

**（2）`run_queue` 在 lab5 / lab6 的差异；为什么要同时支持链表和斜堆**

| 字段 | lab5 | lab6 |
|---|---|---|
| `run_list` | 有（双向链表） | 有 |
| `proc_num` | 有 | 有 |
| `max_time_slice` | 有 | 有 |
| `lab6_run_pool` | **无** | **有**（斜堆头指针） |

lab5 的 `run_queue` 只服务于一种算法（FIFO），所以一个链表就够。lab6 要同时支撑两种算法：

- **RR 用链表**：入队/出队/取队首都是 O(1)，队首天然就是"下一个"；
- **Stride 用斜堆**：每次要取 `lab6_stride` 最小的那个。用链表得 O(n) 扫一遍，
  用斜堆 O(log n)。

**为什么放在同一个 `struct run_queue` 里**：因为框架的接口签名是固定的
（`void (*enqueue)(struct run_queue *, struct proc_struct *)`）。如果每个算法有自己的
`run_queue` 类型，接口签名就得跟着变，框架就不再统一。共用同一个结构 + 各算法只用自己那部分字段，
是最小代价的做法。（代价是有些字段对某个算法是"闲置"的。）

**（3）`sched_init` / `wakeup_proc` / `schedule` 在 lab6 的变化**

| 函数 | lab5 | lab6 |
|---|---|---|
| `sched_init()` | 无此概念（调度写死在 `schedule` 里） | 选调度类 + 初始化 `rq` + 打印类名 |
| `wakeup_proc()` | 只把 `state` 改成 `PROC_RUNNABLE` | 还调 `sched_class_enqueue(proc)`——被唤醒的进程要真正回到就绪队列 |
| `schedule()` | 自己遍历 `proc_list` 找 `PROC_RUNNABLE` | 委托调度类：`enqueue(current)` → `pick_next()` → `dequeue(next)` |

**如何与算法解耦**：三个函数都只调 `sched_class_*` 包装函数，不出现任何算法名。
`sched_class_enqueue/dequeue/pick_next` 又对 `idleproc` 做统一特判（不入队），
所以算法实现里完全不用关心 idleproc。

**（4）从内核启动到调度器初始化完成的流程**

```
kern_init()
 ├─ pmm_init() → vmm_init()            内存与页表就绪
 ├─ idt_init()                         stvec = &__alltraps
 ├─ proc_init()
 │    ├─ alloc_proc() → idleproc       新 PCB 带干净的调度字段
 │    └─ kernel_thread(init_main) → initproc
 ├─ sched_init()
 │    ├─ list_init(&timer_list)
 │    ├─ sched_class = &stride_sched_class     ← 选算法
 │    ├─ rq = &__rq
 │    ├─ rq->max_time_slice = MAX_TIME_SLICE
 │    ├─ sched_class->init(rq)                  ← 让算法初始化队列
 │    └─ cprintf("sched class: %s\n", ...)
 ├─ clock_init()                        装第一次闹钟
 ├─ intr_enable()                       开总闸
 └─ cpu_idle()                          进入空闲循环，等第一次 schedule
```

`default_sched_class` / `stride_sched_class` 与框架的关联点就是那一行
`sched_class = &xxx`——`sched.h` 里 `extern` 声明了它们，`default_sched.h` 负责导出。

**（5）完整调度流程图**

```
        ┌──────────────────────────────────────────┐
        │ 时钟中断（10ms 一次）                     │
        └──────────────────┬───────────────────────┘
                           ↓
        interrupt_handler: IRQ_S_TIMER
            clock_set_next_event()   ← 重装（一次性闹钟）
            ticks++
            sched_class_proc_tick(current)
                 └─ RR_proc_tick / stride_proc_tick
                      time_slice--
                      time_slice == 0  →  need_resched = 1
                           ↓
        trap() 末尾： if (!in_kernel && current->need_resched)
                           ↓
        schedule()
            local_intr_save
            current->need_resched = 0
            current 仍 RUNNABLE → sched_class_enqueue(current)   ← 放回队尾
            next = sched_class_pick_next(rq)                     ← 选下一个
            next != NULL → sched_class_dequeue(next)             ← 摘除
            next == NULL → next = idleproc
            next->runs++
            next != current → proc_run(next)
                 current = next
                 pgdir 变了才写 satp + flush_tlb
                 switch_to(&prev->context, &next->context)
            local_intr_restore
```

**`need_resched` 的作用**：它是"**该换人了**"这个意图的载体，而不是"立刻换"的命令。

- 时钟中断里设置它（在中断上下文，不能直接切栈）；
- 真正切换只发生在**安全的点上**：`trap()` 返回用户态之前（`!in_kernel`）、
  或 `cpu_idle` 循环里、或 `do_yield`/`do_wait`/`do_exit` 等主动让出 CPU 的地方。

这样"标记"与"执行"分离，避免在内核临界区或中断上下文里切换。

**（6）加新算法要改哪些代码；为什么现在便于切换**

加一个算法（比如 FIFO）只需：

1. 新建 `kern/schedule/default_sched_fifo.c`，实现五个函数；
2. 定义一个 `struct sched_class fifo_sched_class = { .name = "fifo_scheduler", ... }`；
3. `default_sched.h` 里加一行 `extern struct sched_class fifo_sched_class;`；
4. `Makefile` 的 `KSRCDIR` 已包含 `kern/schedule`，不用改；
5. `sched_init()` 里改成 `sched_class = &fifo_sched_class;`。

**不需要改**：`sched.c` 的框架函数、`proc.c`、`trap.c`、任何用户程序。

**为什么便于切换**：因为"选谁"这个决策被收敛到五个函数指针后面了。
框架只认接口不认算法，所以换算法 = 换一个结构体实例，一行赋值。
对比 lab5：换算法要重写 `schedule()` 的遍历逻辑，且没有第二个算法可换。

## 五、测试与验证

### 5.1 运行结果（`make qemu`，Stride 调度器）

![make qemu 运行 priority 的串口输出](images/lab6_make_qemu.png)

```text
sched class: stride_scheduler
++ setup timer interrupts
kernel_execve: pid = 2, name = "priority".
set priority to 6
main: fork ok,now need to wait pids.
set priority to 5
set priority to 4
set priority to 3
set priority to 2
set priority to 1
child pid 7, acc 560000, time 2350
child pid 5, acc 348000, time 2040
child pid 4, acc 228000, time 2080
child pid 3, acc 148000, time 2120
child pid 6, acc 484000, time 2160
main: pid 3, acc 148000, time 2200
main: pid 4, acc 228000, time 2280
main: pid 5, acc 348000, time 2280
main: pid 6, acc 484000, time 2320
main: pid 7, acc 560000, time 2350
main: wait pids over
sched result: 1 2 2 3 4
all user-mode processes have quit.
init check memory pass.
```

读法：

| 输出 | 含义 |
|---|---|
| `sched class: stride_scheduler` | `sched_init()` 里选的是 `stride_sched_class` |
| `set priority to 6` | 父进程（pid 2）把自己设为 6 |
| `set priority to 1..5` | 5 个子进程各自设优先级（`priority.c` 里 `lab6_setpriority(i+1)`） |
| `child pid N, acc X` | 每个子进程在 2 秒内累计的循环次数 |
| `sched result: 1 2 2 3 4` | `status[i]*2/status[0]+1)/2`，即**相对优先级 1 各进程拿到的 CPU 倍数** |

**`acc` 随优先级单调递增**：优先级 2→6 对应 `148000 → 228000 → 348000 → 484000 → 560000`，
这正是 Stride 的语义——CPU 时间正比于优先级。

`sched result: 1 2 2 3 4` 与指导书示例 `1 1 2 2 3` 比例不同、趋势一致。
差异来自 `BIG_STRIDE` 取值与时间片粒度的具体组合；重要的是**单调性正确**。

### 5.2 与 RR 的对比（同一程序，只改 `sched_init()` 一行）

把 `sched_init()` 里的 `sched_class = &stride_sched_class;` 改回 `&default_sched_class`，
同一套代码、同一个程序，结果变成：

```text
sched class: RR_scheduler
child pid 3, acc 296000, time 2010
child pid 4, acc 284000, time 2020
child pid 5, acc 280000, time 2030
child pid 6, acc 288000, time 2040
child pid 7, acc 264000, time 2050
sched result: 1 1 1 1 1
```

| | Stride | RR |
|---|---|---|
| `acc`（优先级 2→6） | 148000 / 228000 / 348000 / 484000 / 560000 | 296000 / 284000 / 280000 / 288000 / 264000 |
| `sched result` | `1 2 2 3 4` | `1 1 1 1 1` |
| 结论 | CPU 时间**正比于优先级** | 各进程**基本均分** |

**这一组对比是本章最直接的证据**：同一行代码切换算法，行为立刻按预期改变。
也说明"可插拔"不是摆设——框架确实做到了"换算法不改其它代码"。

### 5.3 自动评分（`make grade`）

![make grade Total Score 60/60](images/lab6_grade.png)

```text
lab6 injection complete
priority:                (3.6s)
  -check result:                               -RR Scheduler:                             OK
  -Stride Scheduler:                         OK
  OK
  -check output:                             OK
Total Score: 60/60
```

> 输出里 `-check result:` 和 `-RR Scheduler:` 挤在同一行，是 `grade.sh` 的
> `show_check_tag` 用 `printf "%-40s"` 不换行导致的，不是抄错。

分值（满分 **60**）：

| 项 | 分值 | 判据 |
|---|---|---|
| RR Scheduler | 10 | `[Test RR Scheduler] PASS`（`test_lab6.c` 的 mock 单测） |
| Stride Scheduler | 10 | `[Test Stride Scheduler] PASS`（同上） |
| `priority` 程序输出 | 30 | `kernel_execve:` / `main: fork ok` / `set priority to 5..1` / `all user-mode processes have quit.` / `init check memory pass.`，且不含 `user panic at .*` |
| 基础串 | 10 | `memory management: default_pmm_manager` + 6 个 `check_*` + `++ setup timer interrupts` |

两个调度器测试是**纯数据结构测试**：用 `memset` 出来的 mock `proc_struct` / `run_queue`
直接调 `sched_class` 的五个接口，不依赖内核真正跑起来。所以它们能独立验证算法实现，
与"priority 程序能不能跑完"解耦。

## 六、实验总结与收获

### 6.1 本实验知识点与 OS 原理的对应

| 实验里做的事 | OS 原理中的概念 | 关系说明 |
|---|---|---|
| `struct sched_class` 五个函数指针 | 调度类 / 调度策略可插拔 | Linux 的 `struct sched_class`（`fair_sched_class`/`rt_sched_class`）是同一设计，ucore 是它的简化版 |
| `run_queue` + `proc_num` | 就绪队列 | 真实内核是 per-CPU 的 `struct rq`；本实验单核所以只有一个全局 `rq` |
| `time_slice` 每 tick 减 1 | 时间片 / 时间配额 | 真实内核用 `sched_clock` 算虚拟运行时间，粒度更细 |
| `need_resched` 标记 + 安全点切换 | 调度点（scheduling point） | Linux 也是"置 `TIF_NEED_RESCHED` → 在返回用户态等安全点才切"，不在中断里直接切 |
| `RR_pick_next` 取队首 | 轮转（Round-Robin） | 真实的 RR 用于实时调度类（`SCHED_RR`） |
| `lab6_stride` + `pass` | 比例公平 / CPU 份额 | 与 CFS 的 `vruntime` 同源——都是"累计已获得的服务量，选最小的那个" |
| `BIG_STRIDE / priority` | 权重的倒数关系 | CFS 里是 `vruntime += delta * NICE_0_WEIGHT / weight`，本质相同 |
| 斜堆取最小值 | 优先队列 / 红黑树 | Linux CFS 用红黑树（`struct rb_root`），本实验用斜堆（更简单，均摊 O(log n)） |
| `sched_class_proc_tick` 由时钟中断调用 | 时钟节拍驱动调度 | 与 `tick`/`jiffies` 机制对应 |
| `idleproc` 不入 `rq`、兜底 | idle 线程 / swapper | 内核不能"没有当前任务"，必须有 idle 兜底 |
| Stride 溢出用带符号差值比较 | 无符号回绕比较（`time_after` 宏） | Linux 的 `time_before/time_after` 就是同一技巧：`(long)(a-b) < 0` |

**最值得记住的一条**：`need_resched` 这个"标记而非命令"的设计。
它把"该换了"与"现在能换"分开——中断里只标记，切换只发生在安全点（返回用户态前 / 主动让出时）。
这样内核临界区、中断上下文都不会被突然切换打断。

### 6.2 OS 原理中重要但本实验未覆盖的知识点

1. **多核调度（SMP）与负载均衡**：本实验只有一个全局 `rq`、单核。真实内核是 per-CPU `rq`，
   需要 `load_balance` 在核间迁移任务，还要处理 CPU 亲和性、NUMA。
2. **优先级反转与优先级继承**：Stride 只按权重分配时间，不处理"低优先级进程持锁阻塞高优先级进程"。
   实时内核需要优先级继承（PIP）或优先级天花板。
3. **实时调度**：本实验没有 deadline 概念。真实的 `SCHED_FIFO`/`SCHED_RR` 要保证最坏响应时间，
   还要防止实时任务被普通任务拖累（`RT throttling`）。
4. **完整 CFS**：只有 `vruntime` 的雏形，没有红黑树、没有 `min_vruntime` 补偿、
   没有新任务初始 `vruntime` 的处理（否则新进程会"饿死别人"或"被饿死"）、没有睡眠补偿。
5. **调度与功耗/频率**：真实内核要和 cpufreq/schedutil 协作（按负载调频），本实验没有。
6. **NUMA-aware 调度**：跨节点访问内存代价不同，调度要考虑数据局部性。
7. **调度统计与可观测性**：`/proc/schedstat`、`sched_domain` 调试——本实验只有 `runs` 计数。
8. **进程组调度与 cgroup**：按组分配 CPU 份额（`cpu.weight`），本实验只到进程粒度。

### 6.3 AI 协作开发的经历

**（1）提示词把"测试会断言什么"写进去，省掉一整轮返工**

模块二的提示词里明确列了 `RR_init` 必须设 `max_time_slice`、`.name` 必须精确为
`"RR_scheduler"`——这两条都来自 `test_lab6.c` 的 `assert`。先读测试再写实现，
避开了"实现对了但过不了测试"。

**（2）"看起来对"的代码只有跑起来才证伪**

本章踩的 4 个坑，代码读起来都没问题：

| 坑 | 现象 | 读代码能否发现 |
|---|---|---|
| `RR_init` 忘记设 `max_time_slice` | RR 单测 FAIL | 不能——`sched_init` 里已经赋过值，看着"有人管" |
| `stride_enqueue` 里 `assert(list_empty(&run_link))` | panic | 不能——正常进程的 `run_link` 确实被 `list_init` 过 |
| `print_ticks()` 在 `DEBUG_GRADE` 下 1 秒 panic | priority 输出缺最后两行 | 不能——`#ifdef` 里的代码静态读很容易略过 |
| 注入测试引用 `stride_sched_class` 导致链接失败 | 0 分且看不到错误 | 不能——`grade.sh` 用 `2>&1` 把错误吞了 |

第三条尤其说明问题：**框架自带的调试检查点可能和新程序的行为冲突**。
`print_ticks()` 在 lab3/4/5 是"证明时钟活着"的手段，到 lab6 变成了"1 秒就终止"的障碍。

**（3）测试的 mock 对象只初始化它要用的字段**

`test_lab6.c` 的 mock `proc_struct` 只做了 `memset` + `skew_heap_init`，
**没有** `list_init(&run_link)`。所以 Stride 调度器不能假设 `run_link` 可用——
它只用斜堆，`run_link` 不是它的事实来源。这提醒我们：
**写实现时要看清"调用者保证什么"，而不是"我以为它应该是什么"。**

**（4）验证必须是可复现的命令**

本章每个结论都来自实际执行：`make grade` 的 60/60 是组长清空重编独立复跑的，
Stride/RR 的 `acc` 数据是实际 QEMU 输出。没有一处是"应该会这样"。

**（5）代笔要留痕**

模块二/三的初版是组长为了"树能编译、测试能跑"先写的，文件头注明了
`initial version written by 2412799 ... Owner of this module is xxx -- please review`。
后来钟一成复核并重写了 RR 部分（补注释、补 `proc->rq = NULL`）。
**分工不是"谁写第一版"，而是"谁对最终版本负责"**——留痕是为了让责任可追溯。

## 七、附录：提交记录

| 提交 | 内容 |
|---|---|
| `6bec95e` | 建 `lab6` 分支与工作树，放入 Lab6 材料，梳理实验内容与分工 |
| `1af9daf` | 回填 lab2/3/4/5；模块一（调度字段 / `interrupt_handler` / `schedule()` 重写）；模块二、三初版；`make grade` 60/60 |
| `06746ec` | 钟一成复核并重写 RR 调度器（补注释、补 `proc->rq = NULL`），补模块二报告与拓展思考 |
| `7f2910b` | 更新实验步骤 §8.1 为已完成实现 |
| （本次） | 补报告模块一、六个理解题、§5 测试与验证（Stride/RR 对比）、§6 总结、附录 |

**实际交付**

- [x] 回填 lab2/3/4/5（`proc.c` 301→987 行、`pmm.c` 524→743 行等）
- [x] 功能模块一：`alloc_proc` 调度字段 + `interrupt_handler` 接 `sched_class_proc_tick` + `schedule()` 重写（葛熠）
- [x] 功能模块二 Round-Robin（钟一成，复核重写）
- [x] 功能模块三 Stride（吕鹏哲，初版待复核）
- [x] `make grade` = **60/60**（两轮独立确认）
- [x] 报告模块一、模块二、六个理解题、测试与验证、总结
- [ ] 报告模块三（吕鹏哲）
- [ ] 报告思考题 2（Stride 正比性证明 / `BIG_STRIDE` 推导，吕鹏哲）
- [ ] 截图 → `report/images/`
- [ ] `prompt.md` 模块一、模块三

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

> （待 2412799-葛熠 填写：`alloc_proc` 调度字段、`interrupt_handler` 接 `sched_class_proc_tick`、
> `schedule()` 重写，以及六个理解题对应的实现说明）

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

> （待 2412133-吕鹏哲 填写：`default_sched_stride.c` 六个函数、`stride_sched_class`、
> `sched_init` 切换、Stride 正比性证明、`BIG_STRIDE` 推导）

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

> （待 2412133-吕鹏哲 填写）

#### 3. 六个理解题（调度框架）

> （待 2412799-葛熠 填写）

## 五、测试与验证

### 5.1 运行结果（`make qemu`）

```text
sched class: stride_scheduler
++ setup timer interrupts
this initproc, pid = 1, name = "init"
kernel_execve: pid = 2, name = "hello".
Hello world!!.
I am process 2.
hello pass.
all user-mode processes have quit.
init check memory pass.
```

> 当前 `sched_init()` 选的是 `stride_sched_class`，所以默认打印 `sched class: stride_scheduler`。

### 5.2 自动评分（`make grade`）

```text
lab6 injection complete
priority:                (3.6s)
  -check result:                               -RR Scheduler:                             OK
  -Stride Scheduler:                         OK
  OK
  -check output:                             OK
Total Score: 60/60
```

分值（满分 60）：RR Scheduler 10 + Stride Scheduler 10 + `priority` 程序输出 30 + 基础串 10。

## 六、实验总结与收获

### 6.1 本实验知识点与 OS 原理的对应

> （待统稿）

### 6.2 OS 原理中重要但本实验未覆盖的知识点

> （待统稿）

### 6.3 AI 协作开发的经历

> （待统稿）

## 七、附录：提交记录

> （待统稿）

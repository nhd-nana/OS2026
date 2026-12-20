# Lab6 提示词记录

> 每个模块记录：实际用于生成实现的四段式提示词（`[PROMPT]`/`[RELY]`/`[GUARANTEE]`/`[SPECIFICATION]`），
> 以及测试覆盖说明。未轮到的模块先留占位，由对应负责人补。

---

## 功能模块一：调度框架与代码更新（`proc.c` / `trap.c` / `sched.c`）

**负责**：2412799-葛熠

### 生成实现的提示词

[PROMPT]
在 ucore lab6 骨架上完成三处调度框架改动，不改动任何调度算法文件（`default_sched*.c`）：

1. `kern/process/proc.c` 的 `//lab6 function1-1 YOUR CODE update alloc_proc`：
   在 lab5 已有初始化之后追加 Lab6 的调度字段初始化；
2. `kern/trap/trap.c` 的 `//lab6 function1-2 YOUR CODE update interrupt_handler`：
   `IRQ_S_TIMER` 分支把时钟节拍交给调度框架；
3. `kern/schedule/sched.c` 的 `schedule()`：**材料里没有 `YOUR CODE` 标记，但必须重写**为委托调度类。

要求：

- `alloc_proc` 追加：`rq = NULL`、`list_init(&run_link)`、`time_slice = 0`、
  `skew_heap_init(&lab6_run_pool)`、`lab6_stride = 0`、**`lab6_priority = 1`**（不能是 0，否则除零）。
- `interrupt_handler` 的时钟分支：保留 `clock_set_next_event()` 与 `ticks++`，
  把原来的 `current->need_resched = 1` 换成 `if (current) sched_class_proc_tick(current);`。
  **不要再调用 `print_ticks()`**（它在 `DEBUG_GRADE` 下每 100 tick 就 panic，而 priority 要跑 2 秒）。
- `schedule()` 三步：`enqueue(current)`（若仍 `PROC_RUNNABLE`）→ `pick_next()` →
  `dequeue(next)`；`next == NULL` 时兜底 `idleproc`；`next != current` 才 `proc_run`；全程关中断。

禁止：不改 `default_sched.c` / `default_sched_stride.c`（那是模块二/三）、
不改 `sched.c` 里已有的 `sched_class_*` 包装函数与 `wakeup_proc`、
不把 `idleproc` 塞进就绪队列（框架已特判）。

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `struct run_queue`（`run_list`/`proc_num`/`max_time_slice`/`lab6_run_pool`） | `sched.h:40-47` | 就绪队列，由调度类管理 |
| `struct sched_class`（5 个函数指针） | `sched.h:17-38` | 可插拔接口 |
| `sched_class_enqueue/dequeue/pick_next` | `sched.c:17-33` | 包装：`enqueue`/`proc_tick` 对 `idleproc` 特判 |
| `sched_class_proc_tick(proc)` | `sched.c:35-44` | 时钟节拍入口 |
| `struct proc_struct` 调度字段 | `proc.h:61-67` | `rq`/`run_link`/`time_slice`/`lab6_*` |
| `list_init` / `skew_heap_init` | `libs/list.h` / `libs/skew_heap.h` | 链表与斜堆节点初始化 |
| `MAX_TIME_SLICE`(=5) | `sched.h:8` | 时间片上界 |
| `proc_run(proc)` | `proc.c` | 真正切换（改 current、切 satp、`switch_to`） |
| `local_intr_save/restore` | `sync/sync.h` | 关中断保护 |

[GUARANTEE]

```c
static struct proc_struct *alloc_proc(void);            /* 追加 6 个字段初始化 */
void interrupt_handler(struct trapframe *tf);           /* IRQ_S_TIMER 分支改调 sched_class_proc_tick */
void schedule(void);                                     /* 重写：委托 sched_class */
```

[SPECIFICATION]

- Pre（`alloc_proc`）：PCB 由 `kmalloc` 得到，内容未定义。
- Post：`rq == NULL`；`run_link` 自环（`list_empty` 为真）；`lab6_run_pool` 已 `skew_heap_init`；
  `lab6_priority >= 1`。**不得**把进程加入任何队列。
- Case（`interrupt_handler`）：`current == NULL` 时（内核早期）不得解引用，直接跳过节拍处理。
- Case（`interrupt_handler`）：`ticks++` 必须保留（`sys_gettime` 依赖 `ticks*10`），
  但**不调 `print_ticks()`**。
- Pre（`schedule`）：`current != NULL`；持有可中断的上下文。
- Post：`rq` 中不再包含"即将运行的那个进程"；`current` 指向新的运行进程；`need_resched` 已清零。
- Case 1（`current` 仍 `PROC_RUNNABLE`）→ `enqueue(current)`。
- Case 2（`current` 是 `ZOMBIE`/`SLEEPING`）→ 不入队。
- Case 3（`pick_next` 返回 `NULL`）→ `next = idleproc`。
- Case 4（`next == current`）→ 只 `runs++`，不 `proc_run`。

### 测试覆盖说明

本模块无独立测试，由两个调度器单测与 `priority` 程序间接覆盖：

| 判据 | 依赖本模块的哪一项 | 实测 |
|---|---|---|
| `[Test RR Scheduler] PASS` | `alloc_proc` 的 `run_link` 初始化 + `schedule` 的 enqueue/dequeue 正确 | PASS |
| `[Test Stride Scheduler] PASS` | 同上，且 `lab6_priority` 初值非 0 | PASS |
| `priority` 跑完并打出最后两行 | `interrupt_handler` 正确传节拍 + 未提前 panic | PASS |
| `memory management: default_pmm_manager` 等基础串 | lab2 回填 | PASS |

`make grade` = **60/60**。

---

## 功能模块二：Round-Robin 调度（`kern/schedule/default_sched.c`）

**负责**：2412679-钟一成

### 生成实现的提示词

```
[PROMPT]
在 ucore lab6 的可插拔调度框架上实现 Round-Robin 调度器（只修改 kern/schedule/default_sched.c）：
1) 实现 sched_class 的五个接口：init / enqueue / dequeue / pick_next / proc_tick；
2) 定义 struct sched_class default_sched_class，.name 必须为 "RR_scheduler"；
3) 就绪队列用 rq->run_list 双向链表：enqueue 插到队尾，pick_next 取队首，dequeue 摘链；
4) enqueue 时若 proc->time_slice == 0 或大于 rq->max_time_slice，重置为 rq->max_time_slice；
5) proc_tick 把 time_slice 减 1，减到 0 置 proc->need_resched = 1；
6) init 必须显式设 rq->max_time_slice = MAX_TIME_SLICE，并初始化 run_list 和 proc_num。

[RELY]
| 依赖 | 位置 | 提供什么 |
|---|---|---|
| struct sched_class / struct run_queue / MAX_TIME_SLICE | kern/schedule/sched.h | 调度类接口、就绪队列结构、时间片上限(5) |
| struct proc_struct 的 rq/run_link/time_slice/lab6_priority 等 | kern/process/proc.h | 调度字段（模块一在 alloc_proc 里初始化） |
| sched_class_enqueue/dequeue/pick_next/proc_tick、sched_init、schedule | kern/schedule/sched.c | 框架包装与调用约定 |
| list_init/list_empty/list_add_before/list_del_init/list_next | libs/list.h | 链表操作 |
| le2proc | kern/process/proc.h | 从链表节点取 proc_struct |
| assert | kern/debug/assert.h | 断言边界 |
| test_lab6.c | code/tools/test_lab6.c | 评分测试断言 |

[GUARANTEE]
- 只修改 default_sched.c，不改变 sched.c 的接口；
- default_sched_class.name 精确等于 "RR_scheduler"；
- 五个函数指针全部实现；
- enqueue/dequeue 前后 rq->proc_num 与链表长度一致；
- 空队列 pick_next 返回 NULL；
- 不修改模块一、模块三及其它文件。

[SPECIFICATION]
- enqueue：assert(list_empty(&proc->run_link))；用 list_add_before(&rq->run_list,
  &proc->run_link) 插到队尾（run_list 是链表头，插到它前面即队尾）；
  time_slice==0 或 >rq->max_time_slice 时重置为 rq->max_time_slice；
  proc->rq = rq；rq->proc_num++。
- dequeue：assert(!list_empty(&proc->run_link) && proc->rq == rq)；
  list_del_init(&proc->run_link)；proc->rq = NULL；rq->proc_num--。
- pick_next：le = list_next(&rq->run_list)；若 le == &rq->run_list 返回 NULL；否则 le2proc(le, run_link)。
- proc_tick：若 time_slice > 0 则 --；若 time_slice == 0 则 need_resched = 1。
- init：list_init(&rq->run_list)；rq->proc_num = 0；rq->max_time_slice = MAX_TIME_SLICE。
```

### 测试覆盖说明

`tools/test_lab6.c::test_lab6_rr_scheduler`（评分 `[Test RR Scheduler] PASS`，10 分）：

1. `default_sched_class.name` 用 `strcmp` 等于 `"RR_scheduler"`，五个函数指针非空；
2. `memset` 清零的 `run_queue` 调 `init` 后 `proc_num == 0` 且 `max_time_slice == MAX_TIME_SLICE`；
3. mock proc（`list_init(run_link)`、`time_slice=0`）入队后 `proc_num == 1`、`time_slice == MAX_TIME_SLICE`；
4. `pick_next` 返回该 proc；
5. `proc_tick` 把 `time_slice=1` 减到 0 且 `need_resched == 1`；
6. `dequeue` 后 `proc_num == 0`。

`make grade` 实测：`Total Score: 60/60`（`-RR Scheduler: OK`）。

---

## 功能模块三：Stride 调度（`kern/schedule/default_sched_stride.c`）

**负责**：2412133-吕鹏哲

### 生成实现的提示词

```
[PROMPT]
在 ucore lab6 的可插拔调度框架上实现 Stride 调度器（只修改 kern/schedule/default_sched_stride.c）：
1) 实现比较器 proc_stride_comp_f 与 sched_class 的五个接口 init/enqueue/dequeue/pick_next/proc_tick；
2) 定义 struct sched_class stride_sched_class，.name 必须为 "stride_scheduler"；
3) 核心规则：每个进程有 lab6_priority（>=1），pass = BIG_STRIDE / lab6_priority；
   每次 pick_next 选中 stride 最小的进程后，该进程 lab6_stride += pass；
4) 就绪集合用斜堆 rq->lab6_run_pool：enqueue 用 skew_heap_insert，dequeue 用 skew_heap_remove，
   pick_next 取堆顶（le2proc(rq->lab6_run_pool, lab6_run_pool)）；
5) BIG_STRIDE 取 ((uint32_t)0x7FFFFFFF)；比较器用 (int32_t)(p->lab6_stride - q->lab6_stride) 处理 uint32_t 环绕；
6) enqueue 不得触碰 proc->run_link（只用斜堆，评分测试的 mock proc 只 memset + skew_heap_init）；
   init 必须显式设 rq->max_time_slice = MAX_TIME_SLICE；
7) proc_tick 同 RR：time_slice 减到 0 置 need_resched = 1；pick_next 空堆返回 NULL。

[RELY]
| 依赖 | 位置 | 提供什么 |
|---|---|---|
| struct sched_class / struct run_queue（lab6_run_pool）/ MAX_TIME_SLICE | kern/schedule/sched.h | 调度类接口、斜堆头、时间片上限(5) |
| struct proc_struct 的 lab6_stride/lab6_priority/lab6_run_pool/time_slice/rq | kern/process/proc.h | Stride 专用字段（模块一在 alloc_proc 初始化） |
| skew_heap_init/merge/insert/remove | libs/skew_heap.h | 斜堆操作（以 lab6_run_pool 为节点） |
| le2proc | kern/process/proc.h | 从斜堆节点取 proc_struct |
| sched_class_enqueue/dequeue/pick_next/proc_tick、sched_init | kern/schedule/sched.c | 框架包装与调用约定 |
| assert | kern/debug/assert.h | 断言边界 |
| test_lab6.c | code/tools/test_lab6.c | 评分测试断言 |

[GUARANTEE]
- 只修改 default_sched_stride.c，不改变 sched.c 的接口；
- stride_sched_class.name 精确等于 "stride_scheduler"；
- 五个函数指针 + 比较器全部实现；
- enqueue/dequeue 前后 rq->proc_num 与斜堆元素数一致；
- 空堆 pick_next 返回 NULL；priority 恒非 0（enqueue 断言 + pick_next 防御），不除零；
- 不修改模块一、模块二及其它文件。

[SPECIFICATION]
- proc_stride_comp_f：int32_t c = (int32_t)(p->lab6_stride - q->lab6_stride)；c>0 返回 1，c==0 返回 0，否则 -1；
- stride_init：rq->lab6_run_pool=NULL；rq->proc_num=0；rq->max_time_slice=MAX_TIME_SLICE；
- stride_enqueue：assert(proc->lab6_priority != 0)；不 assert/不动 run_link；
  time_slice==0 或 >rq->max_time_slice 则重置为 rq->max_time_slice；proc->rq=rq；
  rq->lab6_run_pool = skew_heap_insert(...)；rq->proc_num++；
- stride_dequeue：assert(proc->rq == rq && rq->proc_num > 0)；
  rq->lab6_run_pool = skew_heap_remove(...)；rq->proc_num--；
- stride_pick_next：if (rq->lab6_run_pool == NULL) return NULL；p = le2proc(rq->lab6_run_pool, lab6_run_pool)；
  p->lab6_priority==0 ? p->lab6_stride += BIG_STRIDE : p->lab6_stride += BIG_STRIDE/p->lab6_priority；return p；
- stride_proc_tick：time_slice>0 则 --；==0 则 need_resched=1。
```

### 测试覆盖说明

`tools/test_lab6.c::test_lab6_stride_scheduler`（评分 `[Test Stride Scheduler] PASS`，10 分）：

1. `stride_sched_class.name` 用 `strcmp` 等于 `"stride_scheduler"`，五个函数指针非空；
2. `memset` 清零的 `run_queue` 调 `init` 后 `proc_num == 0` 且 `lab6_run_pool == NULL`；
3. 两个 mock proc（pid 101 stride=0 prio=1、pid 102 stride=100 prio=2）入队后 `proc_num == 2`；
4. `pick_next` 返回 stride 最小的 pid 101，且 pick 后 `lab6_stride > 0`（说明累加了 pass）；
5. `proc_tick` 把 `time_slice=1` 减到 0 且 `need_resched == 1`；
6. 两次 `dequeue` 后 `proc_num == 0` 且 `lab6_run_pool == NULL`。

`make grade` 实测：`Total Score: 60/60`（`-Stride Scheduler: OK`）。

---

## 思考题：拓展思考（优先级 RR / 多核）

**负责**：2412679-钟一成

### 提示词（如何让 AI 生成"支持优先级的 RR"）

```
[PROMPT]
在 ucore lab6 的 sched_class 框架上实现"支持优先级的 RR"调度器，保持五个接口签名不变：
- 用 proc->lab6_priority（>=1）表示优先级；
- 多级就绪队列：每种优先级一条队列；enqueue 按 priority 入对应队列；
  pick_next 从最高优先级非空队列取队首；同优先级内 FIFO；
- 时间片可与优先级成比例（高优先级更长）；
- 边界：priority==0 视为 1；空队列返回 NULL；重复入队断言；不修改 sched.c 接口。

[RELY]
sched.h 的 sched_class/run_queue/MAX_TIME_SLICE；proc.h 的 lab6_priority/time_slice/run_link；
list.h 的链表操作；sched.c 的 sched_class_* 包装；test_lab6.c 的断言风格。

[GUARANTEE]
只改调度器实现文件；五个函数指针都实现；proc_num 与队列一致；priority=0 不除零。

[SPECIFICATION]
多级队列方案：run_queue 容纳多个队列头，按 priority 索引；
pick_next 从高到低找第一个非空队列；dequeue 按 proc 所在队列摘除。
若只做"加权时间片 RR"：单队列，入队时 time_slice = priority * max_time_slice，
但只改变一次占用时长、不保证调度频率，需要说明其局限。
```

> 完整分析见 `report/report.md` 的「思考题 1：拓展思考」。

### 测试覆盖说明

- 现有 `test_lab6.c` 只测试 RR/Stride 两个 `sched_class`，未覆盖优先级 RR（属于拓展思考，不影响 60/60）；
- 若实现优先级 RR，应新增 mock 测试：不同 priority 入队后 `pick_next` 先选高优先级；同优先级 FIFO；priority=0 防御。

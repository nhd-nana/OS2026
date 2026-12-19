# Lab6 提示词记录

> 每个模块记录：实际用于生成实现的四段式提示词（`[PROMPT]`/`[RELY]`/`[GUARANTEE]`/`[SPECIFICATION]`），
> 以及测试覆盖说明。未轮到的模块先留占位，由对应负责人补。

---

## 功能模块一：调度框架与代码更新（`proc.c` / `trap.c` / `sched.c`）

**负责**：2412799-葛熠

### 生成实现的提示词

> （待 2412799-葛熠 填写）

### 测试覆盖说明

> （待 2412799-葛熠 填写）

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

> （待 2412133-吕鹏哲 填写）

### 测试覆盖说明

> （待 2412133-吕鹏哲 填写）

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

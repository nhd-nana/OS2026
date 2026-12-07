# 操作系统实验报告

## 实验基本信息

| 项目 | 内容 |
|---|---|
| 实验名称 | Lab 5：用户程序 |
| 小组成员 | 2412799-葛熠（队长）、2412133-吕鹏哲、2412679-钟一成 |
| 完成日期 | 2026-12-05 |

### 小组分工

| 成员 | 负责的模块 |
|---|---|
| 2412799-葛熠 | lab2/lab3/lab4 代码回填、环境与构建、**`RESTORE_ALL` 双栈改造**、**功能模块一**（`exception_handler` 的 `USER_ECALL` 分支 + `syscall` + 9 个 `sys_*` + `print_pgdir`）、报告统稿 |
| 2412679-钟一成 | **功能模块二**（`alloc_proc`/`kernel_thread`/`init_main`/`user_main`/`kernel_execve`/`do_execve`/`load_icode`/`do_wait`）、**功能模块四**（`do_exit`/`do_yield`/`do_kill`）、思考题「用户程序何时被预加载」 |
| 2412133-吕鹏哲 | **功能模块三**（`copy_mm` + `dup_mmap` + `copy_range` + `do_fork` 更新）、分支任务 GDB 调试 `ecall`/`sret` |

## 一、实验目的

来自指导书，三条：

1. 了解**第一个用户进程**创建过程；
2. 了解**系统调用框架**的实现机制；
3. 了解 ucore 如何用 `sys_fork` / `sys_exec` / `sys_exit` / `sys_wait` 实现进程管理。

落到代码上，就是让内核从 lab4 的「只能跑内核线程、全程 S 态」推进到「能跑真正的用户程序」：

```
lab4 结束：只有 idleproc / initproc 两个内核线程，从未进过 U 态
lab5 目标：init_main → user_main → kernel_execve → 伪造 trapframe → __trapret → sret
          → 第一次进入 U 态
          → 用户程序 ecall 请求服务 → exception_handler → syscall → do_*
          → sret 回 U 态
          → exit → do_exit → 僵尸态 → 父进程 do_wait 回收
```

## 二、实验环境

| 项 | 值 |
|---|---|
| 宿主机 | Windows 11 + WSL2（Ubuntu 22.04） |
| 交叉工具链 | `riscv64-unknown-elf-gcc 15.1.0`、GDB 16.3（`/opt/riscv-elf-toolchains/bin`） |
| 模拟器 | 本地编译的 **QEMU 4.1.1**（`~/opt/qemu-4.1.1/bin/qemu-system-riscv64`），OpenSBI v0.4 |
| 构建命令 | 在 `<仓库根>/code` 下 `make`、`make qemu`、`make grade` |

**为什么必须 4.1.1**：`Makefile` 的 `qemu`/`debug` 与 `tools/grade.sh` 都用
`-device loader,file=bin/ucore.img,addr=0x80200000`。若 PATH 里排在前面的 QEMU 7.0，
它不给 OpenSBI 传 `next_addr`，固件跳到 `0x0`，内核根本没装载——表现是 `make grade`
**不报错但 0 分**、串口日志只剩 banner。

**本章新增的四处材料/工具链兼容修复**：

| 报错 / 现象 | 原因 | 改法 |
|---|---|---|
| `best_fit_pmm.h: No such file` | 材料 `default_pmm.c:3` include 了它却没提供文件（lab4 同样缺） | 自建同名头，只声明 `default_pmm_manager` |
| `'PHYSICAL_MEMORY_END' undeclared` | `memlayout.h` 缺宏 | 补 `#define PHYSICAL_MEMORY_END 0x88000000` |
| `static declaration of 'free_area' follows non-static` | lab5 的 `default_pmm.h` 已 `extern free_area_t free_area` | `default_pmm.c` 里去掉 `static` |
| GCC 14 把 `-Wint-conversion` / `-Wincompatible-pointer-types` 当 error | 材料按老编译器写的 | `CFLAGS` 加 `-Wno-int-conversion -Wno-incompatible-pointer-types`（不改任何给定源文件） |

另有一处**评分口径**差异：`grade.sh:329` 硬性要求打印 `memory management: default_pmm_manager`，
而 lab4 我们把这个 manager 命名为 `best_fit_pmm_manager`。本章把 `.name` 改成
`"default_pmm_manager"`（算法仍是 Best-Fit），并改用框架给的 `default_check` 作为 `.check`。

## 三、实验整体逻辑分析

### 3.1 本章节的逻辑主线

指导书把这章概括为四条主线：**用户态如何获得内核服务**、**第一个用户进程如何被启动**、
**用户进程如何被复制**、**进程如何退出**。换成"要解决什么问题"的顺序，是这样四步：

1. **先让用户态能进门**（模块一）。用户程序运行在 U 态，不能直接调 `sbi_console_putchar`、
   不能改页表、不能遍历进程链表。它唯一能做的是把系统调用号和参数放进 `a0~a5`，然后 `ecall`。
   所以必须先有"异常入口识别 `CAUSE_USER_ECALL` → 分发到 `sys_*` → 结果写回 `a0` → `sret`"这条闭环。
   没有它，后面所有用户程序连一行 `cprintf` 都打不出来。
2. **再让第一个用户进程被造出来**（模块二）。这是全章最难的一步，因为它要解决一个"鸡生蛋"问题：
   正常路径是"U 态 `ecall` → S 态处理 → `sret` 回 U 态"，可内核此刻在 S 态，
   没有"用户态异常返回"可以借用。`kernel_execve` 的做法是**伪造一次中断返回**：
   在内核栈上手工造一个 trapframe，把 `sp` 指过去，再 `j __trapret`，
   于是 `RESTORE_ALL` + `sret` 把 CPU 送进 U 态。
3. **再让进程能被复制**（模块三）。`fork` 要复制的不只是 PCB，还有整个用户地址空间。
   `copy_mm` 决定共享还是复制，`dup_mmap` 按 VMA 粒度复制区间，`copy_range` 按页粒度复制内容。
4. **最后让进程能结束**（模块四）。退出不能"一次删光"——进程还在用自己的内核栈和 PCB，
   所以 `do_exit` 只释放用户地址空间、置僵尸态、唤醒父进程，真正回收留给 `do_wait`。

整章的技术难点集中在**两个"跨特权级"的地方**：进 U 态（模块二）和出 U 态（模块一/`RESTORE_ALL`）。
这两处都不是"写对一个函数"就行的，而是要求 trapframe 的字段、`sstatus` 的位、`satp`、
`sscratch` 四者同时正确——任何一处错，表现都是"fault 在某个看似无关的函数里"。

### 3.2 功能的逐步实现

我们按"能编译 → 能进 U 态 → 能系统调用 → 能 fork/exit"四级推进，每级都有明确判据：

1. **回填 lab2/3/4**（葛熠）。指导书写明"本实验依赖实验 2/3/4"。不搬 `page_init` 与 Best-Fit，
   `npage`/`pages[]`/空闲链表全空；不搬 `interrupt_handler`/`exception_handler`，
   `trap.c` 直接编译失败（实测 `implicit declaration of 'interrupt_handler'`）。
   判据：`make` 0 error、`make qemu` 能看到 `check_*` 全过。
2. **`RESTORE_ALL` 双栈改造**（葛熠）。lab4 那版只能用于纯内核。判据：改完不影响内核态运行。
3. **写模块一 + `print_pgdir`**（葛熠），并打通"第一次进 U 态"。
   判据：`make run-nox-hello` 打印 `Hello world!!.` / `I am process 2.` / `hello pass.`。
   **这一步踩了三个坑**（见 §四模块二的"三个坑"，都是进 U 态时暴露的）。
   此时 `make grade` = **88/130**（8/13 个程序通过）。
4. **修模块二/四的 fork/wait/exit 链路**（钟一成）。判据：`make grade` = **130/130**。
5. **统稿与取证**（葛熠）。三份文档、报告、截图。

一个值得记录的观察：**88/130 → 130/130 的 42 分全部集中在 `fork`/`wait`/`exit` 这一组交叉逻辑上**。
"进 U 态 + 系统调用 + 打印"这条主干在 88 分时就已经是通的（8 个程序证明），
剩下的失败全是三个模块的配合问题。这说明按"主干先通、再攻交叉"的顺序推进是对的。

## 四、实验内容与实现

> 本章要求实现的 10 处 `LAB5` 标记 + 2 处材料缺口（`print_pgdir`、`pmm_manager` 结构体）。

### 功能模块一：用户态系统调用

**负责人：** 2412799-葛熠

**一、模块功能描述**

把用户态通过 `ecall` 发起的请求接入内核，再把结果写回用户态寄存器。它有三层：

| 层 | 位置 | 职责 |
|---|---|---|
| 异常入口 | `exception_handler` | 识别 `CAUSE_USER_ECALL`(0x8)，推进 `epc`，转交 `syscall()` |
| 分发 | `syscall()` | 从 `current->tf` 取号与参数，查表调用，结果写回 `a0` |
| 语义 | 9 个 `sys_*` | 把统一编号翻译成内核动作（`do_exit`/`do_fork`/…） |

用户态与内核态的参数约定（由 `user/libs/syscall.c` 的内联汇编决定，不可改）：

```
a0 = 系统调用号   a1~a5 = 参数  →  ecall  →  返回值写回 a0
```

**二、实现**

```c
// kern/trap/trap.c
case CAUSE_USER_ECALL:          // 0x8
    tf->epc += 4;               // ecall 固定 4 字节，没有压缩形式
    syscall();
    break;

// kern/syscall/syscall.c
void syscall(void) {
    struct trapframe *tf = current->tf;
    uint64_t num = tf->gpr.a0;
    uint64_t arg[5] = { tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5 };

    if (num >= NUM_SYSCALLS || syscalls[num] == NULL) {
        tf->gpr.a0 = -E_INVAL;
        return;
    }
    tf->gpr.a0 = syscalls[num](arg);
}
```

9 个 `sys_*` 中值得单独说的是 `sys_wait` 与 `sys_exec`：它们的参数来自用户态，
**不能信任**，必须用 `user_mem_check()` 校验。

**三、四个关键决策**

1. **`epc += 4` 不能省，且这里可以写死 4。**
   `ecall` 没有压缩形式（不像 `ebreak` 会被压成 2 字节 `c.ebreak`），所以不需要 lab3 的
   `instruction_len()`。不推进的后果是 `sret` 回来再执行一次 `ecall`，死循环。
   `tools/test_lab5.c` 直接把这条写成了断言：`assert(tf.epc == 0x1004)`。

2. **分发表要查两条边界。**
   `syscalls[]` 用指定初始化器（`[SYS_exit] = sys_exit`）填充，`SYS_clone(5)`~`SYS_gettime(17)`
   之间、`SYS_mmap(20)`~`SYS_shmem(22)` 之间全是 `NULL`。
   只查 `num >= NUM_SYSCALLS` 会跳到空指针；必须同时查 `syscalls[num] == NULL`。
   测试里 `tf.gpr.a0 = 0`（号 0 未定义）后调一次，断言返回 `-E_INVAL`。

3. **用户指针必须过 `user_mem_check`。**
   `sys_wait` 的 `code_store` 是"内核往用户地址写"，要校验 `write=1`；
   `sys_exec` 的 `name` 是"内核从用户地址读"，要按 VMA 逐段校验可读。
   不校验的话，用户传一个内核地址进来，内核就会替它写内核内存。

4. **`sys_pgdir` 依赖的 `print_pgdir()` 材料里没有实现。**
   `pmm.h:52` 只给了声明。而 `user/pgdir.c` 的全部作用就是调它，
   `grade.sh` 里 `pgdir` 那档要拿分。所以这个函数也得自己写（见下）。

**四、`print_pgdir()` 与一个隐蔽的坑**

我第一版是"三级一路下钻"，直接 `load access fault`（cause 5）死循环。
根因是 **Sv39 允许大页**：一级表项若 R 或 X 置位就是叶子（1GiB gigapage），
直接指向物理内存，**不再指向下一级页表**。`entry.S` 给内核建的就是一个 1GiB 叶子，
把它当页表继续下钻，就把内核镜像当页表读，最后 `KADDR` 出一个未映射地址。

修法是每级下钻前先判叶子：

```c
if (boot_pgdir_va[l1] & (PTE_R | PTE_X)) {   /* 1GiB 叶子，到此为止 */
    ...打印并 continue...
}
/* 否则才是"页表的页表"，继续下钻 */
```

二级同理（2MiB megapage）。`get_pgtable_items()` 和 `perm2str()` 是框架给的两个 `static` 辅助函数，
`print_pgdir` 必须写在 `pmm.c` 里才能直接复用。

**五、测试覆盖说明**

| 覆盖点 | 测试手段 | 结果 |
|---|---|---|
| `ecall` 识别 + `epc` 推进 | `[Test Syscall]`：`tf.cause=CAUSE_USER_ECALL`、`epc=0x1000` → 断言 `0x1004` | PASS |
| `getpid` 分发正确 | 同上，断言 `a0 == current->pid` | PASS |
| 非法号返回 `-E_INVAL` | `a0=0` 再调一次 | PASS |
| `sys_putc` 链路 | `hello` 程序的 `Hello world!!.` / `I am process 2.` | PASS |
| `sys_yield` | `yield` 程序 5 轮往返 | PASS |
| `sys_pgdir` + `print_pgdir` | `pgdir` 程序（含内核 1GiB 大页） | PASS |

### 功能模块二：创建并加载第一个用户进程

**负责人：** 2412679-钟一成

**一、模块功能描述**

把系统从"只有内核线程在运行"推进到"第一个用户程序真正开始执行"。启动链：

```
init_main → kernel_thread(user_main) → user_main → kernel_execve
          → do_execve → load_icode（装 ELF、建用户栈、设 trapframe）
          → 伪造 trapframe + j __trapret → RESTORE_ALL → sret → 进 U 态
init_main → do_wait(0, NULL) 挂起，等用户进程退出
```

**二、实现要点（详细实现见 `实验步骤.md` §7）**

| 函数 | 一句话 |
|---|---|
| `alloc_proc` | 补 lab5 新字段：`exit_code`、`wait_state`、`cptr`/`yptr`/`optr` |
| `kernel_thread` | 造 trapframe 模板：`epc=kernel_thread_entry`、`s0=fn`、`s1=arg`、`SPP=1`、`SPIE=1`、`SIE=0` |

| `init_main` | 造 `user_main`，然后 `do_wait(0,NULL)` 循环等所有用户进程退出 |
| `user_main` | `KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE)`（由 `make build-<prog>` 传入） |
| `kernel_execve` | 做题眼：`do_execve` 之后伪造 trapframe，切 `satp`，`j __trapret` |
| `do_execve` | 回收旧 mm（先 `mm_count_dec`）→ 新 mm + pgdir → `load_icode` → `mm_count_inc` |
| `load_icode` | 解 ELF 逐段 `mm_map` + `pgdir_alloc_page` + `memcpy`；建用户栈**并分配栈页**；设 `tf` 三字段 |
| `do_wait` | `pid<0` 直接 `-E_BAD_PROC`；遍历子进程链，ZOMBIE 回收，否则 `WT_CHILD` + `schedule()` |

> **为什么模板里是 `SPIE=1`**：`sret` 会做 `SIE ← SPIE`，要让新线程一跑起来中断就是开的，
> 造现场时必须**主动置 `SPIE=1`**。这与"`sret` 之后 `SPIE ← 0`"并不矛盾——
> 前者是软件构造 trapframe，后者是硬件返回时按实现清零
> （QEMU 4.1.1 `target/riscv/op_helper.c` 的 `helper_sret`：`set_field(mstatus, MSTATUS_SPIE, 0)`）。

**三、`kernel_execve` 的三个坑（本章最值钱的调试经验）**

指导书说"伪造一个 trapframe 放到内核栈顶再跳 `__trapret`"，但没说清三个细节，
每一个都表现为"fault 在某个看似无关的函数里"：

| 坑 | 现象 | 根因 | 修法 |
|---|---|---|---|
| 1 | `cause 0xf`（store page fault），`tval=0x7ffffee0` | `load_icode` 只建了栈 VMA，没分配栈页；本实验没有缺页处理 | VMA 之后逐页 `pgdir_alloc_page` |
| 2 | fault 在 `memset`/`strchr` 附近，`sp` 仍是内核地址 | 拿 `current->tf->gpr.sp` 当栈指针——那个值已被 `load_icode` 改成 `USTACKTOP` | 用 `current->kstack + KSTACKSIZE` |
| 3 | `cause 0xc`（instruction page fault），`tval = epc = 0x800020` | **`sret` 不切页表**，`satp` 还是 `boot_pgdir_pa` | `sret` 前手写 `satp` + `flush_tlb()` |

坑 3 最能说明问题：`tval` 和 `epc` 都等于 ELF 入口地址 `0x800020`，
看上去像"程序没装进去"，实际是"装了但没切页表"。

**四、测试覆盖说明**

`[Test Process Create] PASS`：断言 `current==idleproc`、`idleproc->pid==0`、`mm==NULL`、`tf==NULL`、
`initproc->pid==1`、`initproc->parent==idleproc`、`context.ra/sp != 0`。

用户程序侧：`hello`（最简）、`badsegment`（坏段）、`faultread`/`faultreadkernel`（非法访问不应 panic 内核）、
`testbss`（bss 清零 + 越界写）、`pgdir`（打印页表）。

**实测**：本模块修复后，依赖它的 `exit`、`forktest`、`badarg` 三个用例由 FAIL 转 PASS
（总分 88/130 → 130/130）；其中 `exit`/`forktest` 原来崩在 `do_exit` 的 `mm_count` 断言上，
`badarg` 崩在 `do_wait(-1)` 的返回值语义上，都与本模块直接相关。

### 功能模块三：复制用户进程

**负责人：** 2412133-吕鹏哲

**一、模块功能描述**

把父进程的执行环境复制成一个新子进程：PCB、内核栈、trapframe、用户地址空间映像。四个函数串成
"总入口 → 地址空间决策 → VMA 复制 → 页复制"：

| 函数 | 位置 | 要点 |
|---|---|---|
| `do_fork` | `proc.c` | 总入口：`alloc_proc` → `setup_kstack` → `copy_mm` → `copy_thread` →（临界区 `get_pid`+`hash_proc`+`set_links`）→ `wakeup_proc` |
| `copy_mm` | `proc.c` | `CLONE_VM` → `mm_count_inc` 共享；否则 `mm_create` + `setup_pgdir` + `dup_mmap` |
| `dup_mmap` | `vmm.c` | `lock_mm` → 遍历 `from->mmap_list`，逐个 `mm_map` 建区间 + `copy_range` 复制页 → `unlock_mm` |
| `copy_range` | `pmm.c` | 按 `PGSIZE` 步进：`get_pte(from)` 取源页 →（share ? 共享 : `alloc_page`+`memcpy`）→ `page_insert(to,...)` |

**二、实现要点**

`do_fork` 与 lab4 的差别只有一处：接入进程链表时用 `set_links(proc)` 维护 `cptr/yptr/optr`
进程树，而不是裸 `list_add`。其余骨架（`alloc_proc`→`setup_kstack`→`copy_mm`→`copy_thread`→
临界区内 `get_pid`/`hash_proc`/`set_links`→`wakeup_proc`）与 lab4 一致。

`copy_mm` 是"共享 vs 复制"的分叉点：

```c
if (oldmm == NULL) { proc->mm = NULL; return 0; }                    // 内核线程没有用户空间
if (clone_flags & CLONE_VM) { mm_count_inc(oldmm); proc->mm = oldmm; return 0; }  // 线程共享
// 普通 fork：mm_create + setup_pgdir + dup_mmap，成功后 mm_count_inc(mm)
```

`copy_range` 是本模块的核心，两条路径：

```c
do {
    pte_t *ptep = get_pte(from, start, 0);
    if (ptep == NULL || (*ptep & PTE_V) == 0) { start += PGSIZE; continue; }  // 未触碰的栈页
    struct Page *page = pte2page(*ptep);
    if (share) {
        page_insert(to, page, start, (*ptep & PTE_USER) | PTE_V);   // 共享：引用计数由 page_insert +1
    } else {
        struct Page *newpage = alloc_page();
        memcpy(page2kva(newpage), page2kva(page), PGSIZE);          // 真复制
        if (page_insert(to, newpage, start, (*ptep & PTE_USER) | PTE_V) != 0) { free_page(newpage); return -E_NO_MEM; }
    }
    start += PGSIZE;
} while (start != 0 && start < end);
```

**三、两个关键决策**

1. **栈也必须整段复制**。ucore 原版 `dup_mmap` 对 `VM_STACK` 的 VMA 只建区间、页按需缺页分配。
   但本实验没有缺页处理（lab9 才做），所以栈页不复制，子进程一压栈就 fault。必须也复制。
2. **权限位跟着 VMA 走**：`VM_READ→PTE_R`、`VM_WRITE→PTE_W`、`VM_EXEC→PTE_X`，且所有用户页都要 `PTE_U`。

**四、最终提示词**

四段式原文见 `report/prompt.md` 的「功能模块三」。写进 `[PROMPT]`/`[SPECIFICATION]` 的
不可协商约束有四处：

1. `copy_mm` 必须区分 `CLONE_VM`（共享 + `mm_count_inc`）与普通 fork（新建 + `dup_mmap`）；
   内核线程（`current->mm == NULL`）两种路径都不得错误复制用户地址空间。
2. `dup_mmap` 访问父进程 VMA 必须 `lock_mm`/`unlock_mm` 包住，所有返回路径解锁。
3. `copy_range` 遇到未映射的源页（如未触碰的栈页）要跳过，不能报错。
4. 栈 VMA 也必须复制页——本实验没有缺页处理，否则子进程一压栈就 fault。

**五、实现迭代过程（复核记录）**

本模块代码是葛熠在 `431d631` 里的初版（`make grade` 已 130/130）。我接手后做的是**逐条对照
`[SPECIFICATION]` 复核**，而不是从零重写。复核发现一处与 spec 不符的隐患：

| 位置 | 问题 | 依据 | 修法 |
|---|---|---|---|
| `copy_range` 的 `share=true` 分支 | 先 `page_ref_inc(page)` 再 `page_insert`，而 `page_insert` 内部也会 `page_ref_inc`（`pmm.c:434`），共享页引用计数被**多算一次**（泄漏） | `[SPECIFICATION]` 4 明确"由 `page_insert` 正确增加页面引用计数" | 删掉手动 `page_ref_inc`/`page_ref_dec`，只留 `page_insert` |

该分支在 lab5 里是**死代码**（`dup_mmap` 恒传 `share=0`，`CLONE_VM` 路径根本不进 `copy_range`），
所以不影响 130/130，但为对齐 spec 仍修正了。

**六、测试覆盖说明**

| 覆盖点 | 测试手段 | 结果 |
|---|---|---|
| `do_fork` 建子进程、父返回子 PID | `badarg` 的 `fork ok.` | PASS |
| fork 后父子独立地址空间 + `waitpid` 回收 | `exit` 的 `waitpid.*ok.*` / `exit pass.` | PASS |
| fork 出的子进程可被 `kill`、父 `wait` 回收 | `spin` 的 `kill returns 0` / `wait returns 0` | PASS |
| 连续 fork 32 个子进程再逐个 wait | `forktest` 的 `I am child 31/19/13/0` / `forktest pass.` | PASS |

### 功能模块四：退出 / 让出 / 终止

**负责人：** 2412679-钟一成

**一、模块功能描述与实现**

| 函数 | 实现要点 |
|---|---|
| `do_exit` | ①`mm_count_dec` 归零才 `exit_mmap`+`put_pgdir`+`mm_destroy` ②`PF_EXITING` + `unhash_proc` ③子进程过继给 `initproc` ④`ZOMBIE`+`exit_code` ⑤唤醒 `WT_CHILD` 的父进程 ⑥`schedule()`（不返回） |
| `do_yield` | 只 `current->need_resched = 1; return 0;`（**不调 `schedule()`**） |
| `do_kill` | `pid<=0`→`-E_INVAL`；找不到→`-E_BAD_PROC`；`flags\|=PF_EXITING`，睡眠中就 `wakeup_proc` |

**二、三个关键决策**

1. **`do_exit` 不能释放自己的内核栈和 PCB**：进程还在用自己的内核栈跑，PCB 也还在被调度器引用。
   这两样交给父进程的 `do_wait` 回收——这就是"僵尸态"存在的意义。
2. **`mm` 引用计数必须先减**：`copy_mm` 里 `CLONE_VM` 和普通 fork 都做了 `mm_count_inc`，
   所以退出时不能无条件 `exit_mmap`，否则共享地址空间的线程会互相踩。
3. **`do_yield` 不能调 `schedule()`**：`test_lab5_process_control` 断言
   `do_yield() == 0 && current->need_resched`，`schedule()` 会把 `need_resched` 清 0，断言直接挂。

**三、进程树与僵尸态的完整时序**

进程之间的关系不是裸链表，而是 `cptr`/`yptr`/`optr` 三根指针构成的树。
**方向必须记准**（`proc.c` 顶部有官方注释）：

| 指针 | 含义 |
|---|---|
| `cptr` | 父进程的"孩子链"入口，指向**最小**的孩子（`set_links` 每次都把它改指向新孩子） |
| `yptr` | 指向**弟弟**（比我小） |
| `optr` | 指向**哥哥**（比我大） |

所以 `cptr` 指向的那个孩子 `yptr == NULL`，**遍历孩子必须沿 `optr` 走**：

```c
for (struct proc_struct *p = current->cptr; p != NULL; p = p->optr)   // ✅
for (struct proc_struct *p = current->cptr; p != NULL; p = p->yptr)   // ❌ 只看到一个
```

这一处我们最初写错了（`do_wait` 与 `do_exit` 的过继循环都用了 `yptr`），
表现是"哥哥是僵尸、弟弟还活着时漏收"以及"只过继一个孩子"。
钟一成用临时测试程序实测定位后修正（`dc77cea`）：修复前 `ZZ FAIL: cannot reap older zombie`，
修复后 `reap older zombie first, code=17`。标准 ucore 的 `do_wait` 同样沿 `optr` 遍历。

`do_fork` 里用框架给的 `set_links` 挂接，`do_exit`/`do_wait` 里用 `remove_links` 摘除。

一次"子进程退出 + 父进程回收"的完整时序：

```
子进程 exit(code) → sys_exit → do_exit(code)
   ├─ mm_count_dec 归零 → 释放自己的用户地址空间
   ├─ flags |= PF_EXITING，unhash_proc（从 pid 哈希摘除，find_proc 再也找不到它）
   ├─ 自己的子进程过继给 initproc（改 parent/yptr/optr，沿 optr 遍历，不能留孤儿）
   ├─ state = PROC_ZOMBIE，exit_code = code      ← 此时 PCB 还在，栈也还在
   ├─ 父进程若在 wait_state == WT_CHILD → wakeup_proc(父)
   └─ schedule()，永不返回
父进程（之前睡在 do_wait 里）被唤醒 → 重新扫描 cptr 链
   ├─ 发现该子进程是 ZOMBIE → 取 exit_code 写回用户指针
   ├─ put_kstack + remove_links + kfree            ← 内核栈和 PCB 在这里才真正释放
   └─ do_wait 返回 0
```

两个"为什么"：

1. **为什么退出时不自己释放栈和 PCB**：它还在用内核栈跑 `do_exit` 的代码，PCB 也还被调度器引用；
   只能等父进程在**另一个进程的上下文**里回收。这就是僵尸态存在的意义——"人已经死了，尸体还占着地方，
   等家属来收"。
2. **为什么要过继子进程**：父进程死了，它的子进程如果还挂着原来的 `parent`，退出时就没人 `wait`，
   PCB 永远不释放。过继给 `initproc` 后，由 `init_main` 的 `while (do_wait(0,NULL)==0)` 兜底回收。

**四、测试覆盖说明**

`[Test Process Control]`：`do_yield()` 返回 0 且 `need_resched` 为 1；`do_kill(-1) == -E_INVAL`；
`do_wait(-1,NULL) == -E_BAD_PROC`。用户程序侧：`exit`、`spin`、`faultread`（用户态 fault 只杀进程不 panic 内核）。

### 思考题

#### 1. 用户程序是何时被预先加载到内存的？与常用 OS 的加载有何区别，原因是什么？

**负责人：2412679 钟一成**

**结论**：本实验的用户程序在**内核链接期**就被并进内核镜像了；运行时并不"从文件加载"，
只是把镜像里的那段字节**拷贝**进新进程的页。

**证据链（四步，全在代码里）**

| 步 | 位置 | 做了什么 |
|---|---|---|
| ① | `Makefile:137` | 先用 `-T tools/user.ld` 把 `user/*.c` 链接成 `bin/__user_<prog>.out`，入口固定 `0x800020`（`ELF_BOOT_START`） |
| ② | `Makefile:179` | 内核链接时加 `--format=binary $(USER_BINS)`，把每个 `.out` 当作**二进制对象**并进内核 `.rodata`，生成 `_binary_obj___user_<prog>_out_start` / `_size` 两个符号 |
| ③ | `proc.c` 的 `KERNEL_EXECVE2` | 直接取这两个符号，把指针交给 `kernel_execve(name, binary, size)` |
| ④ | `load_icode` | 解析 ELF 头 → 每个 `PT_LOAD` 段 `mm_map` + `pgdir_alloc_page` + `memcpy`（bss 清零）→ 建用户栈**并分配页** → 设 `tf->epc/sp/status` |

第 ② 步是关键：**没有任何"读文件"的代码**，是链接器把程序内容原样变成内核里的一个字节数组。
所以运行时 `kernel_execve` 收到的 `binary` 指针，指向的就是内核镜像本身。

**与常用 OS 的区别**

| 维度 | 本实验（ucore lab5） | 常用 OS（Linux / Windows） |
|---|---|---|
| 程序从哪来 | **内核镜像里的只读段** | **文件系统里的可执行文件** |
| 何时进内存 | 链接期就在镜像里；`exec` 时整段拷进新页 | `execve` 时读文件头、按段**映射**；页**按需缺页**才读入 |
| 是否一次全载入 | **是**（每页都 `pgdir_alloc_page`） | 否（demand paging，先建映射） |
| 链接方式 | 静态，且与内核同一套工具链 | 动态链接器 + 共享库 |
| 能否跑任意程序 | **不能**，只能跑编进镜像的 13 个 | 能，文件系统里任意可执行文件 |
| 共享 / 换出 | 无 | 代码段可多进程共享，页可换出到 swap |

**为什么必须这样**

1. **本章的任务边界是"进程 + 系统调用"**。文件系统在 lab8、缺页异常在 lab9；
   真实 `execve` 的第一步是"打开文件、读 ELF 头"，本实验连 VFS 都没有，无从读起。
2. **本实验没有缺页处理**，所以"按需加载"不可能实现：所有页必须**事先映射并分配好**。
   这一点在模块二里用血换过——用户栈只建 VMA 不分配页时，`sret` 进 U 态第一条 `push` 就是
   `store page fault`（cause 0xf，`tval=0x7ffffee0`，见 §四功能模块二"坑 1"）。代码段同理。
3. **`ld --format=binary` 是最小代价的替代**：不需要写任何 IO 代码，链接器就把 ELF 变成内核里的
   一个字节数组，运行时 `memcpy` 即可。

**代价与局限**：内核体积变大（`bin/kernel` 约 585KB，其中相当一部分是 13 个用户程序）；
不能运行外部程序；无法实现共享库、按需换入、代码段共享。

> 完整推导与 Makefile 行号对照见 `实验步骤.md` §15.1。

#### 2. GDB 调试 `ecall` / `sret`（分支任务）

（2412133 吕鹏哲 · 完整流程与地址见 `实验步骤.md` §12 / §15.2）

**观测到的特权级往返**：GDB 单步把一次系统调用钉在四个断点上——`ecall`（`0x800170`，
`a0=30=SYS_putc`，`sp`=用户栈 `0x7ffffdd0`）→ 陷阱入口 `__alltraps`（`0xffffffffc0200d98`，
`sp` 切成内核栈 `0xffffffffc0495000`）→ `__trapret` 末尾的 `sret`（`0xffffffffc0200e5e`）→
回到用户态 `0x800174`（=ecall+4）。地址本身就能看穿特权级：用户态是低地址 `0x0000000000800xxx`，
内核态是高地址 `0xffffffffc020xxxx`。

**TCG 怎么翻译这两条指令**（读 QEMU 4.1.1 源码）：

- `ecall` → `trans_ecall` 只生成 `generate_exception(U_ECALL)`，即调用 `helper_raise_exception`
  把"待处理异常"标志挂起；真正切特权级的是主循环随后调的 `riscv_cpu_do_interrupt`：写
  `scause=8`、`sepc=pc`、`SPP=U`、`SIE=0`，`pc=stvec`，再 `set_mode(S)`。
- `sret` → `trans_sret` 生成 `helper_sret`：读 `sepc`、`SPP`，执行 `SIE ← SPIE`、
  **`SPIE ← 0`（清零）**、`SPP ← 0(U)`，`set_mode(旧SPP)` 切回 U，返回 `sepc`。

一句话：ecall/sret 在 QEMU 里不是黑盒，而是"指令 → TCG helper 调用 → 改几个 CSR 字段 + 改
`env->priv`"。这也正是 lab2"双重 GDB"能观测地址翻译的原因——QEMU 一切行为最终都落在可下断点的
C 函数上。

> 本思考题对应分支任务的**实际操作步骤**见 §5.4。

#### 3. `RESTORE_ALL` 双栈改造（技术说明）

（2412799 葛熠 · 详细答案见 `实验步骤.md` §15.3 与 §5）

lab3 的 `RESTORE_ALL` 只能在纯内核系统用。lab5 必须补 `SSTATUS_SPP` 判断：
`SPP=0`（返回用户态）时，把"本次内核栈顶"写回 `sscratch`：

```asm
andi s0, s1, SSTATUS_SPP
bnez s0, _restore_context
addi s0, sp, 36*REGBYTES      # 跨过整个 trapframe = 内核栈顶
csrw sscratch, s0
_restore_context:
```

**为什么**：`SAVE_ALL` 在 U 态 trap 时用 `csrrw sp, sscratch, sp` 交换栈指针，
`sscratch` 里存的必须是"下一次 trap 该用的内核栈顶"。不写回的话，
第二次 trap 换到的是过期地址，内核栈立刻错乱。`hello` 里有多次 `sys_putc`，
正好能在第二次系统调用时暴露。

## 五、测试与验证

### 5.1 运行结果（`make qemu`）

```text
  entry  0xc020004a (virtual)
  etext  0xc0205632 (virtual)
  edata  0xc028e128 (virtual)
  end    0xc02925e0 (virtual)
Kernel executable memory footprint: 585KB
memory management: default_pmm_manager
phys memory: [0x0000000080000000, 0x0000000088000000)
npage: 0x88000
free pages: 0x7b6d
check_alloc_page() succeeded!
check_pgdir() succeeded!
check_boot_pgdir() succeeded!
check_vma_struct() succeeded!
check_vmm() succeeded.
++ setup timer interrupts
kernel_execve: pid = 2, name = "hello".
Hello world!!.
I am process 2.
hello pass.
init check memory pass.
```

![lab5 make qemu：check 全过 → kernel_execve → 用户程序 hello → init check memory pass](images/lab5_make_qemu.png)

逐段看：

| 输出 | 说明 |
|---|---|
| `footprint: 585KB` | 比 lab4 的 54KB 大一个数量级，因为 13 个用户程序被**链接进内核镜像**（`--format=binary`） |
| `free pages: 0x7b6d` | 比 lab4 少一些，多出来的是用户程序镜像 + 每进程 2 页内核栈 + 1 页页表 + 用户页 |
| `check_*` 五行 | lab2 回填生效 |
| `kernel_execve: pid = 2, name = "hello".` | `__KERNEL_EXECVE` 宏打印（`pid=2` 因为 0=idleproc、1=initproc） |
| `Hello world!!.` / `I am process 2.` | **第一次真正进 U 态**，且 `sys_putc` 链路通 |
| `hello pass.` | 用户程序自己打印 |
| `init check memory pass.` | `init_main` 等到了所有用户进程退出，`do_wait` 回收完成 |

### 5.2 自动评分（`make grade`）

```text
  -check result:                             OK
  -check output:                             OK
  ...（13 个用户程序 × 2 项，共 26 项全 OK）
Total Score: 130/130
```

![lab5 make grade：13 个用户程序 × (result + output) 全 OK，Total Score 130/130](images/lab5_grade.png)

**满分是 130 不是 100**：`default_check` 每个程序给 7 分（业务字符串）+ 3 分（三条自检 + 基础串），
13 个程序 × 10 = 130。

| 类别 | 分值 | 覆盖 |
|---|---|---|
| 三个内置自检 | 每程序 3 分 | `[Test Process Create]` / `[Test Syscall]`（要求 `epc==0x1004`）/ `[Test Process Control]` |
| 13 个用户程序 | 每程序 7 分 | 见下 |

| 程序 | 验证的能力 |
|---|---|
| `badsegment` / `faultread` / `faultreadkernel` / `testbss` | 用户态非法内存访问只杀进程，**不能 panic 内核** |
| `divzero` | RISC-V 除零不产生异常（商为 -1） |
| `softint` | 软件中断分发 |
| `hello` / `yield` / `pgdir` | 最简系统调用、`sys_yield` 往返、`sys_pgdir` |
| `badarg` | 非法参数返回错误码而不是崩 |
| `exit` / `spin` / `forktest` | `fork`/`wait`/`exit`/`kill` 的完整生命周期 |

**过程时间线**：

| 阶段 | 得分 | 说明 |
|---|---|---|
| 回填 + 模块一 + 打通进 U 态 | **88/130** | 8/13 程序通过；`hello`/`yield`/`pgdir`/`faultread` 等单线程语义全通 |
| 修模块二/四 + 模块三完善 | **130/130** | fork/wait/exit 交叉逻辑修好，13/13 |

### 5.3 一次"分数为零"的排查（写进报告因为踩得很有代表性）

第一次跑 `make grade` 时**不报错但 0 分**、串口日志只有 OpenSBI banner。
根因不是代码，而是 PATH 里的 `qemu-system-riscv64` 指向系统 QEMU 7.0，
它不给 OpenSBI 传 `next_addr`，固件跳到 `0x0`。用 `which` + `--version` 确认 4.1.1 后正常。

### 5.4 GDB 单步观测 `ecall` / `sret`（分支任务，实测）

**负责人：** 2412133-吕鹏哲

分支任务要求用 GDB 把一次系统调用的特权级往返钉住。下面以 `exit` 程序实测：
`cprintf` 每打一个字符调一次 `sys_putc`，所以我们抓的其实是**打印输出里的某一次 `ecall`**，
它足以说明"用户态 → 内核态 → 用户态"的完整闭环。

**操作流程（两个终端，都在 `code/` 下）**

终端 A——先编出要对齐的程序，再起 QEMU（`-s -S`：开 gdbstub 端口 1234，暂停在第一条指令）：

```bash
export PATH=$HOME/opt/qemu-4.1.1/bin:$HOME/opt/riscv-elf-toolchains-gcc15/bin:$HOME/opt/riscv-elf-toolchains-gcc13/riscv/bin:$PATH
make build-exit     # 内核里装的是 exit，必须与下面 make gdb 的 UPROG 一致
make debug
```

终端 B——连接 gdb（`make gdb` 已自动 `add-symbol-file` 用户符号）：

```bash
make gdb UPROG=exit
```

**第一步：先抄准 `ecall` / `sret` 的地址**（每次改代码都要重抄，不要照搬数字）：

```bash
riscv64-unknown-elf-objdump -d obj/__user_exit.out | sed -n '/<syscall>:/,/^$/p' | grep ecall
riscv64-unknown-elf-objdump -d bin/kernel | sed -n '/<__trapret>:/,/^$/p' | tail -3
```

![objdump 定位 ecall / sret 的精确地址](images/lab5_gdb_addr.png)

本构建测得 **`ecall = 0x8001e0`**、**`sret = 0xffffffffc0200dd2`**。

**第二步：gdb 里一条一条敲**。关键顺序是——**先 `break trap` 停在内核、等用户页表建好，再按地址下用户断点**：

```gdb
break trap                 # ① 先停在内核，等用户页表建好（否则 0x8001e0 此刻不可读）
continue
delete 1
break *0x8001e0            # ② 按地址下用户断点（不按行号）
continue
info registers pc a0 sp    # → pc=0x8001e0  a0=0x1e(30=SYS_putc)  sp=0x7ffffdc0
x/3i $pc                   # → 确认就是 ecall
si                         # ③ 单步 ecall
info registers pc sp       # → pc=0xffffffffc0200d10  sp=0xffffffffc0499000（已换内核栈）

break *0xffffffffc0200dd2  # ④ sret
continue
info registers pc sp       # → sp 已恢复成 0x7ffffdc0（用户栈）
si
info registers pc sp       # → pc=0x8001e4（ecall+4，因为 tf->epc += 4）
```

**实测快照（`ecall` 半程：用户态 → 内核态）：**

![GDB 单步观测 ecall：用户态 → 内核态](images/lab5_gdb_ecall.png)

**实测快照（`sret` 半程：内核态 → 用户态）：**

![GDB 单步观测 sret：内核态 → 用户态](images/lab5_gdb_sret.png)

**四个关键快照**（地址会随代码变动，但"低→高→低 + 栈换"的形态不变）：

| 阶段 | pc | sp | 说明 |
|---|---|---|---|
| ① `ecall` 前 | `0x8001e0`（用户低地址） | `0x7ffffdc0`（用户栈） | `a0=0x1e=30=SYS_putc` |
| ② `ecall` 后（`si` 一次） | `0xffffffffc0200d10`（内核高地址） | `0xffffffffc0499000`（内核栈） | `SAVE_ALL` 的 `csrrw sp, sscratch, sp` 换栈 |
| ③ `sret` 前 | `0xffffffffc0200dd2` | `0x7ffffdc0`（已恢复） | `RESTORE_ALL` 已把 `sp` 恢复成用户栈 |
| ④ `sret` 后（`si` 一次） | `0x8001e4`（=`ecall`+4） | `0x7ffffdc0` | 回到用户态下一条指令 |

**怎么看懂这一屏（五条注释）：**

1. **地址本身就能看穿特权级**：用户态 `pc` 是低地址 `0x0000000000800xxx`，内核态是 Sv39 高地址
   `0xffffffffc020xxxx`。一次 `si` 从低跳到高——这就是"`ecall` 切特权级"最直观的证据。
2. **栈跟着换**：`sp` 从 `0x7ffffdc0`（贴着 `USTACKTOP 0x80000000`）变成 `0xffffffffc0499000`
   （内核栈），是 `__alltraps` 里 `csrrw sp, sscratch, sp` 干的。
3. **`sret` 回的是 `ecall+4` 而不是 `ecall`**：靠内核在 `exception_handler` 里 `tf->epc += 4` 推进，
   否则 `sret` 回来再执行一次 `ecall` 死循环。这是 RISC-V 与 x86"压入返回地址"习惯的差异。
4. **为什么不能按行号下断**：`break user/libs/syscall.c:18` 会落到 `0x8001e8`（`ecall` 后面两条的 `lw`），
   因为 `ecall` 藏在内联汇编字符串里、行号映射对不齐，必须按 objdump 出来的地址下断。
5. **为什么先 `break trap`**：QEMU `-S` 停住时用户页表还没建，`0x8001e0` 此刻读出来是非法指令，
   直接下断可能永不命中。先停在内核、`continue` 让内核建好页表，再下用户断点才稳。

> 注：本次实测的 `sp` 内核栈值为 `0xffffffffc0499000`（`实验步骤.md` §12 记录的是 `0xffffffffc0495000`），
> 差异来自不同构建下 `alloc_pages` 分给该进程内核栈的物理页不同；`pc` 的四个关键地址
> （`0x8001e0` / `0xffffffffc0200d10` / `0xffffffffc0200dd2` / `0x8001e4`）与本构建一致。
> 快照是用 `riscv64-unknown-elf-gdb -batch -x` 把上述逐条命令一次性回放得到的，命令与逐条手敲完全等价。

## 六、实验总结与收获

### 6.1 本实验知识点与 OS 原理的对应

| 实验里做的事 | OS 原理中的概念 | 关系说明 |
|---|---|---|
| `ecall` + `exception_handler` + `syscall` 分发 | 系统调用、特权级切换 | 用户态获取内核服务的唯一受控入口；真实内核也只在异常入口处做一次权限检查 |
| `RESTORE_ALL` 用 `SPP` 判返回特权级 + 写回 `sscratch` | 内核栈/用户栈双栈、TSS 的现代等价物 | x86 用 TSS 自动切栈，RISC-V 只有一个 `sscratch` CSR，所以必须软件维护"下一个内核栈顶" |
| `kernel_execve` 伪造 trapframe | 首次进入用户态 | "伪造一次中断返回"是把"内核线程"变成"用户进程"的通用技巧；Linux 的 `ret_from_fork` 思路相同 |
| `load_icode` 解析 ELF 建 VMA | 程序装载、地址空间布局 | 真实 OS 从文件系统读 ELF，本实验从内核镜像里的符号读——这是最大差异（见思考题 1） |
| `copy_mm` / `dup_mmap` / `copy_range` | `fork` 的地址空间复制 | 真内核用写时复制（COW）避免复制开销，本实验是真复制 |
| `mm_count` + `lock_mm` | 地址空间共享、互斥 | 线程共享 mm、进程独占 mm，靠引用计数区分 |
| `do_exit` 只释放用户空间、留僵尸态 | 进程终止与回收 | "谁能释放什么"取决于"谁还在用"；内核栈和 PCB 只能由父进程回收 |
| `do_wait` 的 `WT_CHILD` 睡眠 | 阻塞、条件等待 | 与信号量的等待机制同构，只是等待条件变成"子进程变僵尸" |
| 时钟中断里置 `need_resched` | 抢占式调度 | 这是"抢占"的来源：没有周期性时钟打断，U 态死循环永远交不出 CPU |
| 用户态 fault 只 `PF_EXITING` 不 panic | 故障隔离 | 用户程序的错误不该杀死内核，这是"保护"的第一条意义 |

### 6.2 OS 原理中重要但本实验未覆盖的知识点

1. **按需分页与缺页异常**：本实验 `load_icode` 必须**一次性把所有页都分配好**（包括 1MB 用户栈），
   因为没有缺页处理。真实 OS 只建 VMA，第一次访问才分配——这是内存效率上的数量级差异。lab9 才做。
2. **写时复制（COW）**：`copy_range` 的 `share` 参数留了接口，但本实验走真复制。COW 是指导书的
   big challenge，需要处理"只读共享 → 写时 fault → 复制 → 重试"的状态机。
3. **文件系统与 `exec`**：本实验的用户程序被链接进内核镜像（`--format=binary`），
   `exec` 只接受内存里的二进制。真实 `execve` 要从文件系统读、要支持 shebang、要传 argv/envp。
4. **进程组、信号、会话**：`do_kill` 只是置一个标志，没有信号队列、没有信号处理函数、
   没有 `SIGKILL` 与 `SIGTERM` 的区别。
5. **调度算法**：本实验是 FIFO/Round-Robin，`runs` 只计数不做决策。优先级、stride、CFS 是 lab6。
6. **多核与 IPI**：`current`/`proc_list` 只靠关中断保护，SMP 上不够；核间要靠 IPI 触发重调度。
7. **内核栈溢出检测**：`kstack` 只有 8KB，溢出会静默踩坏相邻数据（继承自 Linux 的已知弱点）。

### 6.3 AI 协作开发的经历

1. **"看起来对"的代码要靠运行才能证伪**。`kernel_execve` 那三个坑（栈页没分配、
   拿错栈指针、`sret` 不切页表）代码逻辑都读得通，只有真跑起来才暴露。
   排查时最有用的不是读代码，而是读 trapframe：`cause` 告诉我们异常类型，
   `epc`/`tval` 告诉我们出错地址——`tval == epc == 0x800020` 这个巧合直接指向了"没切页表"。
2. **提示词要把"不可协商的约束"前置**。比如 `epc += 4`（不给就会死循环）、
   `page_insert` 里 `page_ref_inc` 必须在处理旧映射之前、`do_yield` 不能调 `schedule()`
   这些，写进 `[SPECIFICATION]` 就一次对，事后 debug 更贵。
3. **先让 AI 读测试再写实现**。`tools/test_lab5.c` 和 `grade.sh` 里写死了评分口径
   （`epc == 0x1004`、`do_wait(-1) == -E_BAD_PROC`、`memory management: default_pmm_manager`）。
   先读这些，就避免了"实现对了但差一个字符串"的低级失分。
4. **验证必须是可复现的命令**。报告里每个结论都来自实际执行的 `make grade`；
   三个模块合入后由组长**清空重编、独立复跑**一次，确认不是"某人本机能过"。
5. **AI 生成的东西要能说清"为什么"**。比如 `-O0` 编译用户程序这件事——它是为了保住
   `divzero` 的语义（RISC-V 除零商为 -1，而 `-O2` 会把 `1/zero` 这种 UB 优化掉）。
   如果只是"加了就过了"而说不清原因，答辩一问就露馅。

## 七、附录：提交记录

| 提交 | 内容 |
|---|---|
| `278f555` | 建 `lab5` 分支与工作树，放入 Lab5 材料，梳理实验内容与分工 |
| `431d631` | 回填 lab2/3/4；`RESTORE_ALL` 双栈改造；功能模块一 + `print_pgdir`；打通首次进 U 态（88/130） |
| `567eb19` | 记录 88/130 验收与首次进 U 态的四个坑 |
| `53eff79` | 修复模块二/四（`mm_count` 引用计数、`do_wait` 参数校验、抢占、用户 fault 隔离、`-O0`），130/130 |
| `3e4bb39` | 新增 §15 思考题（用户程序预加载） |
| `41ac1c8` | 建 `report/` 框架（`report.md`/`prompt.md`），补 §15.3，`YOUR CODE` 换学号，记录 130/130 独立复验 |
| `cac2759` | 吕鹏哲补模块三复核（`copy_range` 共享分支引用计数）与 GDB 分支任务 |
| `f29a514` | 补全报告思考题 1（用户程序何时被预加载） |
| `9736be6` | 补深报告模块四（进程树与僵尸态时序）与模块二实测 |

**分工与实际交付**

- [x] 功能模块一 系统调用（葛熠）→ `[Test Syscall] PASS`
- [x] 功能模块二 用户进程启动链（钟一成）→ `[Test Process Create] PASS` + `hello` 等
- [x] 功能模块三 进程复制（吕鹏哲）→ `badarg`/`forktest` PASS
- [x] 功能模块四 退出/让出/终止（钟一成）→ `[Test Process Control] PASS` + `exit`/`spin`
- [x] `RESTORE_ALL` 双栈改造 + `print_pgdir`（葛熠）
- [x] lab2/3/4 回填 + 四处材料/工具链兼容修复（葛熠）
- [x] `make grade` = **130/130**
- [x] 截图：`report/images/lab5_make_qemu.png`、`report/images/lab5_grade.png`、`report/images/lab5_gdb_addr.png`、`report/images/lab5_gdb_ecall.png`、`report/images/lab5_gdb_sret.png`（已随报告提交）
- [x] 分支任务 GDB（吕鹏哲）→ GDB 观测 ecall/sret 特权级往返 + 读 QEMU 源码讲 TCG

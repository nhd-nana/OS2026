# Lab5 提示词记录

每个模块按四段式记录实际用过的提示词：

```
[PROMPT]        任务与操作要求
[RELY]          可依赖的宏 / 结构 / 函数
[GUARANTEE]     必须实现的接口
[SPECIFICATION] Pre/Post-Condition 与 Case
```

> 填写要求：每人只写自己那节，最后两节（§测试覆盖说明）要给出**实际跑出来的**判据，
> 不能写"应该通过"。

---

## 功能模块一：用户态系统调用（`trap.c` / `syscall.c`）

**负责**：2412799-葛熠

### 生成实现的提示词

[PROMPT]
在 lab5 骨架上补两块，其余一律不动：

1. `kern/trap/trap.c` 的 `exception_handler` 里新增 `CAUSE_USER_ECALL` 分支：
   推进 `tf->epc` 后调用 `syscall()`。保留 lab3 的非法指令/断点分支。
2. `kern/syscall/syscall.c` 实现 `void syscall(void)` 与 9 个 `static int sys_xxx(uint64_t arg[])`
   （`sys_exit` / `sys_fork` / `sys_wait` / `sys_exec` / `sys_yield` / `sys_kill` /
   `sys_getpid` / `sys_putc` / `sys_pgdir`），并补上它们的**前置声明**——
   因为 `syscalls[]` 数组在文件前部就引用了这些名字，没有声明会 `undeclared`。

要求：

- 参数约定必须是 `a0`=号、`a1~a5`=参数、返回值写回 `a0`（由 `user/libs/syscall.c` 的内联汇编决定）。
- 分发表必须查**两条边界**：`num >= NUM_SYSCALLS` **或** `syscalls[num] == NULL`，都返回 `-E_INVAL`。
- 涉及用户指针的参数（`sys_wait` 的 `code_store`、`sys_exec` 的 `name`）必须过 `user_mem_check`。
- `sys_pgdir` 调 `print_pgdir()`（该函数本章要自己实现，见下）。

禁止：不改 `syscalls[]` 的初始化器、不改 `user/` 下任何文件、不改 `libs/unistd.h` 的系统调用号。

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `struct trapframe` / `pushregs` | `trap.h` | `gpr.a0~a5` 就是用户传进来的号与参数 |
| `current->tf` | `proc.c` | 当前进程的 trapframe；`trap()` 进内核时已把 `tf` 存进去 |
| `syscalls[]` / `NUM_SYSCALLS` | `syscall.c` | 指定初始化器的函数指针表；空槽为 `NULL` |
| `do_exit/do_fork/do_wait/do_execve/do_yield/do_kill` | `proc.c` | 系统调用真正落地的内核语义层 |
| `user_mem_check(mm, addr, len, write)` | `vmm.c:331` | 校验用户地址在 VMA 内且权限够（要求 `USERBASE ≤ addr < USERTOP`） |
| `find_vma` / `VM_READ` / `VM_EXEC` | `vmm.c` / `vmm.h` | `sys_exec` 校验用户字符串用 |
| `cputchar` | `console.c` | `sys_putc` 的最终输出 |
| `print_pgdir` | `pmm.c` | `sys_pgdir` 调它（本章要自己实现） |
| `CAUSE_USER_ECALL`(=0x8) | `libs/riscv.h:1001` | 用户态 `ecall` 的 cause 值 |
| `SYS_*` 编号 | `libs/unistd.h` | 号表（`exit=1 fork=2 wait=3 exec=4 yield=10 kill=12 getpid=18 putc=30 pgdir=31`） |
| `-E_INVAL` / `-E_BAD_PROC` | `libs/error.h` | 错误码 |

[GUARANTEE]

```c
void exception_handler(struct trapframe *tf);   // 新增 CAUSE_USER_ECALL 分支
void syscall(void);                             // 入口，从 current->tf 取号分发
static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
```

`syscall()` 的签名与 `syscall.h` 完全一致；9 个 `sys_*` 的签名必须与 `syscalls[]` 的元素类型匹配。

[SPECIFICATION]

- Pre（`USER_ECALL`）：`tf->cause == 0x8`，`current->tf` 指向同一份 trapframe。
- Post：`tf->epc` 恰好前进 **4**（`ecall` 无压缩形式）；`tf->gpr.a0` 是系统调用返回值。
- Case 1（合法号）：`syscalls[num] != NULL` → `a0 = syscalls[num](arg)`。
- Case 2（越界）：`num >= NUM_SYSCALLS` → `a0 = -E_INVAL`。
- Case 3（空槽）：`syscalls[num] == NULL` → `a0 = -E_INVAL`。**这一条最容易漏**。
- Case 4（`sys_wait` 的 `code_store != NULL` 且不可写）→ `-E_INVAL`，不写用户内存。
- Case 5（`sys_exec` 的 `name` 落在非法 VMA）→ `-E_INVAL`，不解引用。

### `print_pgdir()` 的提示词（与上面同一节，单独列出因为它有独立坑）

[PROMPT]
`pmm.h:52` 声明了 `void print_pgdir(void);` 但材料里没有实现，`user/pgdir.c` 与 `sys_pgdir` 都要用。
请在 `kern/mm/pmm.c` 里实现，复用本文件已有的 `static` 辅助函数 `perm2str()` 与
`get_pgtable_items(left, right, start, table, &l, &r)`（后者返回一段连续有效且权限相同的区间，
`l`/`r` 是**表项索引**）。

要求：

- 遍历 Sv39 三级（`PDX1` / `PDX0` / `PTX`，即 `PDSIZE` / `PTSIZE` / `PGSIZE` 三个粒度）。
- **每级下钻前必须先判叶子**：Sv39 允许 1GiB gigapage 与 2MiB megapage，
  叶子表项的 R 或 X 位为 1，此时表项直接指向物理内存，**不再是下一级页表的地址**。
- 打印格式不必与参考实现逐字一致（`grade.sh` 只检查用户程序那几行输出）。

禁止：不改 `basic_check` / `default_check`，不改 `get_pgtable_items` 的语义。

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `get_pgtable_items` | `pmm.c:493` | 找一段连续有效区间；返回权限值 |
| `perm2str` | `pmm.c:470` | 权限 → `"u r w -"` 字符串 |
| `boot_pgdir_va` | `pmm.c` | 内核页表根（内核虚拟地址） |
| `PDE_ADDR` / `KADDR` | `mmu.h` / `pmm.h` | 表项 → 下一级表的物理地址 → 内核可访问地址 |
| `PTE_V` / `PTE_R` / `PTE_X` / `PTE_U` / `PTE_W` | `mmu.h` | 有效位、叶子判定位、权限位 |
| `NPDEENTRY`(=512) / `NPTEENTRY`(=512) | `mmu.h` | 每级表项数 |
| `PDSIZE`(1GiB) / `PTSIZE`(2MiB) / `PGSIZE`(4KiB) | `mmu.h` | 每级覆盖大小 |

[GUARANTEE]

```c
void print_pgdir(void);   // 与 pmm.h 的声明一致
```

[SPECIFICATION]

- Pre：`boot_pgdir_va` 已建立（`pmm_init()` 之后）。
- Post：把有效映射按区间打印出来；**不得访问未映射地址**（否则 `load access fault`，cause 5）。
- Case 1（一级是 1GiB 叶子，内核镜像就是这种）→ 直接打印，不再下钻。
- Case 2（一级是普通页表，用户进程的）→ 下钻到二级。
- Case 3（二级是 2MiB 叶子）→ 直接打印，不再下钻。
- Case 4（三级全有效）→ 打印实际虚拟地址区间 `[l1*PDSIZE + l0*PTSIZE + lt*PGSIZE, …)`。

### 测试覆盖说明

| 覆盖点 | 判据来源 | 实测 |
|---|---|---|
| `ecall` 识别 + `epc += 4` | `[Test Syscall]` 断言 `tf.epc == 0x1004` | PASS |
| `getpid` 分发 | 同测试断言 `a0 == current->pid` | PASS |
| 空槽返回 `-E_INVAL` | 同测试 `a0 = 0` 再调一次 | PASS |
| `sys_putc` | `hello` 的 `Hello world!!.` / `I am process 2.` | PASS |
| `sys_yield` | `yield` 的 `Back in process 2, iteration 0..4` | PASS |
| `print_pgdir` 大页分支 | `pgdir` 的 `I am 2, print pgdir.`（不出现 cause 5） | PASS |

---

## 功能模块二：创建并加载第一个用户进程（`proc.c`）

**负责**：2412679-钟一成

### 生成实现的提示词

[PROMPT]
（待填：列出你实际用的四段式提示词。重点写清
① `kernel_execve` 必须"`do_execve` 之后伪造 trapframe + `j __trapret`"而不是直接返回；
② `load_icode` 建完栈 VMA 还要**真的分配栈页**；
③ 伪造 trapframe 的栈指针必须用内核栈顶而不是 `tf->gpr.sp`；
④ `sret` 之前要手写 `satp`。）

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `kernel_thread_entry` | `process/entry.S` | `move a0, s1; jalr s0; jal do_exit` |
| `forkret` / `forkrets` | `proc.c` / `trapentry.S` | 新线程首跑的入口链 |
| `setup_kstack` / `put_kstack` / `setup_pgdir` / `put_pgdir` | `proc.c` | 内核栈与页表页的分配释放 |
| `set_links` / `remove_links` | `proc.c` | 维护 `cptr/yptr/optr` 进程树 |
| `mm_create` / `mm_map` / `exit_mmap` / `mm_destroy` | `vmm.c` | 地址空间与 VMA |
| `pgdir_alloc_page` | `pmm.c` | 分配页 + 建映射（`load_icode` 装段与栈用） |
| `KERNEL_EXECVE` / `KERNEL_EXECVE2` | `proc.c` | 把 `<prog>` 的镜像符号传给 `kernel_execve` |
| `elfhdr` / `proghdr` / `ELF_MAGIC` / `ELF_PT_LOAD` / `ELF_PF_*` | `libs/elf.h` | ELF 解析 |
| `USTACKTOP` / `USTACKSIZE` / `KSTACKSIZE` | `memlayout.h` | 用户栈与内核栈 |
| `SSTATUS_SPP` / `SSTATUS_SPIE` / `SATP_MODE_SV39` / `RISCV_PGSHIFT` | `libs/riscv.h` | `sret` 目标特权级、satp 构造 |
| `WT_CHILD` / `PROC_ZOMBIE` / `PROC_SLEEPING` | `proc.h` | `do_wait` 的等待条件 |

[GUARANTEE]

```c
static struct proc_struct *alloc_proc(void);
int  kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags);
static int init_main(void *arg);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
int  do_execve(const char *name, size_t len, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
int  do_wait(int pid, int *code_store);
```

[SPECIFICATION]

- Pre（`kernel_execve`）：`do_execve` 已成功（`current->mm` 非空、`current->tf` 已配好三字段）。
- Post（`kernel_execve`）：`sret` 后 CPU 在 U 态、`epc` = ELF `e_entry`、`sp` = `USTACKTOP`、`satp` = 本进程页表。
- Case 1（`load_icode` 的段）：`p_memsz` 可能大于 `p_filesz`，多出来的（bss）必须清零。
- Case 2（用户栈）：VMA 之外还要**逐页分配**，否则 `sret` 后第一条压栈就 `store page fault`。
- Case 3（`do_wait` 的 `pid < 0`）→ `-E_BAD_PROC`（`badarg` 与 `[Test Process Control]` 都断言）。
- Case 4（有子进程但都没退出）→ `current->state = PROC_SLEEPING`、`wait_state = WT_CHILD`、`schedule()`。

### 测试覆盖说明

（待填：`[Test Process Create]` / `hello` / `badsegment` / `faultread` / `testbss` / `pgdir` 的实测判据）

---

## 功能模块三：复制用户进程（`vmm.c` / `pmm.c` / `proc.c`）

**负责**：2412133-吕鹏哲

### 生成实现的提示词

[PROMPT]
（待填：重点写清 ① `copy_mm` 要区分 `CLONE_VM` 与普通 fork；
② `dup_mmap` 要 `lock_mm` 包住；
③ `copy_range` 遇到未映射的源页要跳过而不是报错；
④ 栈 VMA 也必须复制页，因为本实验没有缺页处理。）

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `lock_mm` / `unlock_mm` / `mm_count_inc` / `mm_count_dec` | `vmm.h` | mm 的互斥与引用计数 |
| `mm_create` / `setup_pgdir` / `mm_map` / `exit_mmap` | `vmm.c` / `proc.c` | 建地址空间与 VMA |
| `get_pte` / `page_insert` / `page2kva` / `pte2page` / `alloc_page` | `pmm.c` / `pmm.h` | 页表操作与页分配 |
| `list_next` / `le2vma` | `libs/list.h` / `vmm.h` | 遍历 VMA 链表 |
| `PTE_USER` / `PTE_V` | `mmu.h` | 复制时保留权限 |

[GUARANTEE]

```c
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
```

[SPECIFICATION]

- Pre（`copy_range`）：`start`、`end` 页对齐且满足 `USER_ACCESS(start, end)`。
- Post：目标页表的 `[start,end)` 与源内容一致、权限一致、引用计数正确。
- Case 1（源页未映射，如未触碰的栈页）→ 跳过，继续下一页，**不报错**。
- Case 2（`share=1`）→ `page_ref_inc` + 只建映射，不复制内容。
- Case 3（`share=0`）→ `alloc_page` + `memcpy` + `page_insert`。
- Case 4（`clone_flags & CLONE_VM`）→ `mm_count_inc(oldmm)` 共享，不复制。

### 测试覆盖说明

（待填：`badarg` / `exit` / `spin` / `forktest` 的实测判据）

---

## 功能模块四：退出 / 让出 / 终止（`proc.c`）

**负责**：2412679-钟一成

### 生成实现的提示词

[PROMPT]
（待填：重点写清 ① `do_exit` 只释放用户地址空间，不释放自己的内核栈与 PCB；
② `mm_count_dec` 归零才真正销毁 mm；
③ `do_yield` 只置 `need_resched`，**不要调 `schedule()`**；
④ `do_kill` 的两条错误码。）

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `exit_mmap` / `put_pgdir` / `mm_destroy` / `mm_count_dec` | `vmm.c` / `proc.c` / `vmm.h` | 地址空间回收 |
| `unhash_proc` / `remove_links` | `proc.c` | 从 hash 表与进程树摘除 |
| `wakeup_proc` / `schedule` | `sched.c` | 唤醒父进程 / 让出 CPU |
| `PF_EXITING` / `PROC_ZOMBIE` / `WT_CHILD` | `proc.h` | 状态位与等待条件 |
| `initproc` | `proc.c` | 孤儿进程的收养者 |

[GUARANTEE]

```c
int do_exit(int error_code);   // 不返回
int do_yield(void);
int do_kill(int pid);
```

[SPECIFICATION]

- Pre（`do_exit`）：`current` 不是 `idleproc`/`initproc`。
- Post：`current->state == PROC_ZOMBIE`、`exit_code` 已记、父进程若在 `WT_CHILD` 则被唤醒、已切到别的进程。
- Case 1（有自己的子进程）→ 全部过继给 `initproc`，不能留孤儿分支。
- Case 2（`do_kill` 的 `pid <= 0`）→ `-E_INVAL`。
- Case 3（`do_kill` 找不到进程）→ `-E_BAD_PROC`。
- Case 4（`do_yield`）→ 返回 0 且 `current->need_resched == 1`（**不能调 `schedule()`**）。

### 测试覆盖说明

（待填：`[Test Process Control]` / `exit` / `spin` / `faultread` 的实测判据）

---

## 分支任务：GDB 调试 `ecall` / `sret`

**负责**：2412133-吕鹏哲

（待填：写清 ① 用户程序符号为什么要单独 `add-symbol-file`；
② 怎么从 `syscall()` 的 C 代码单步到内联汇编里的 `ecall`；
③ QEMU 侧怎么打断 `Continuing` 再下断点；
④ TCG 如何把 `ecall`/`sret` 翻译成 CSR 读写。）

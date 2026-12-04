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
完成从父进程生成子进程的完整复制链路：
`do_fork` 负责创建并接入子进程；`copy_mm` 决定共享还是复制地址空间；
`dup_mmap` 按 VMA 复制虚拟内存区域；`copy_range` 按页复制页面内容并建立子进程页表映射。最终保证：

- 父进程从 fork 返回子进程 PID；
- 子进程从 fork 返回 0；
- 子进程拥有独立 PCB、内核栈、trapframe、必要时的独立用户地址空间；
- 子进程能被调度器立即看到；
- 内核线程路径可复用同一套 `do_fork` 框架，不复制用户地址空间。

只修改或完善以下函数，保持函数签名不变：

- `int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)`：`kern/process/proc.c`
- `static int copy_mm(uint32_t clone_flags, struct proc_struct *proc)`：`kern/process/proc.c`
- `int dup_mmap(struct mm_struct *to, struct mm_struct *from)`：`kern/mm/vmm.c`
- `int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share)`：`kern/mm/pmm.c`

必要时可增加文件内静态辅助函数，但不得改变上述对外接口。

按"总入口 → 地址空间决策 → VMA 复制 → 页复制"的顺序实现：

- `do_fork` 作为总入口，依次完成 `alloc_proc`、设置父进程、`setup_kstack`、`copy_mm`、
  `copy_thread`、在临界区内完成 `get_pid`、`hash_proc`、`set_links`，最后 `wakeup_proc` 并返回子进程 PID。
- `copy_mm` 判断 `clone_flags & CLONE_VM`：共享路径只增加 `mm_count`，不调用 `dup_mmap`；
  普通 fork 路径创建新 `mm_struct`、建立新页目录、调用 `dup_mmap` 复制 VMA 和页面。
- `dup_mmap` 按父进程 `mmap_list` 顺序复制 `vma_struct`，保持区间顺序和权限一致，插入子进程
  `mmap_list`，再对每个 VMA 调用 `copy_range(..., share=false)`。
- `copy_range` 逐页处理：源 PTE 无效则跳过；`share=true` 只建立映射并正确增加引用计数；
  `share=false` 分配新页、复制整页内容、建立新映射，并保持源页权限语义。

所有失败路径必须释放已分配资源，不得留下半初始化 PCB、内核栈、VMA 或页表项。
进程树、哈希表、状态位和共享 `mm_count` 的修改必须在合适临界区内完成。
`dup_mmap` 访问父进程 VMA 时使用 `lock_mm`/`unlock_mm` 保护，并保证所有返回路径解锁。

[RELY]

可以依赖并使用以下已有宏、结构体、函数和约定：

- **宏与常量**：`CLONE_VM`、`PGSIZE`、`PTE_V`、`PTE_W`、`PTE_U`、`PTE_USER` 等现有页表权限宏、`E_NO_MEM` 等现有错误码。
- **数据结构**：`struct proc_struct`、`struct mm_struct`、`struct vma_struct`、`struct trapframe`、
  `struct Page`、`pde_t`、`pte_t`、`proc_list`、`hash_list`、`mmap_list`、`mmap_cache`。
- **进程相关**：`alloc_proc`、`setup_kstack`、`put_kstack`、`copy_thread`、`get_pid`、`set_links`、
  `hash_proc`、`wakeup_proc`、`current`、`kfree`。
- **内存相关**：`mm_create`、`setup_pgdir`、`mm_destroy`、`lock_mm`、`unlock_mm`、`find_vma`、
  `get_pte`、`page_insert`、`page2kva`、`pte2page`、`alloc_page`、`free_page`、必要时 `tlb_invalidate`。
- **中断/并发**：`local_intr_save`、`local_intr_restore` 及现有锁约定。
- **引用计数约定**：共享地址空间时必须 `mm_count_inc`；新建地址空间的 `mm_count` 按本实验已有
  `mm_create`/`mm_destroy` 约定维护，不得重复计数或漏计数。

[GUARANTEE]

```c
int do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf);
static int copy_mm(uint32_t clone_flags, struct proc_struct *proc);
int dup_mmap(struct mm_struct *to, struct mm_struct *from);
int copy_range(pde_t *to, pde_t *from, uintptr_t start, uintptr_t end, bool share);
```

必须保证：

- fork 对外语义正确：父进程返回子 PID，子进程返回 0；
- 子进程 PCB、内核栈、trapframe、PID、父子关系、`proc_list`、`hash_list` 正确建立；
- 普通 fork 下子进程拥有独立用户地址空间映像；
- `CLONE_VM` 或内核线程路径不错误复制用户地址空间；
- VMA 区间顺序、权限和页表映射正确；
- 所有错误路径资源释放正确，所有共享/临界区操作正确。

[SPECIFICATION]

**1. `do_fork(clone_flags, stack, tf)`**

- 调用 `alloc_proc` 分配子进程 PCB；失败返回错误。
- 设置 `proc->parent = current`，并初始化必要字段。
- 调用 `setup_kstack(proc)` 建立内核栈；失败释放 PCB 并返回错误。
- 调用 `copy_mm(clone_flags, proc)` 建立子进程地址空间；失败释放内核栈和 PCB。
- 调用 `copy_thread(proc, stack, tf)` 复制父进程 trapframe 并准备子进程执行上下文；
  子进程用户态返回 0 由 `copy_thread` 设置 `trapframe->a0 = 0` 完成。
- 在 `local_intr_save`/`restore` 临界区内依次完成：`proc->pid = get_pid()`、`hash_proc(proc)`、
  `set_links(proc)`，确保子进程加入进程树和哈希表，调度器可见。
- 调用 `wakeup_proc(proc)` 将子进程置为可运行状态。
- 成功返回子进程 PID；失败按已有清理顺序回滚，不得泄漏资源。
- 不得在 `do_fork` 中直接手写页表复制逻辑，页表复制必须走 `copy_mm`/`dup_mmap`/`copy_range`。

**2. `copy_mm(clone_flags, proc)`**

- 若 `clone_flags & CLONE_VM`：共享地址空间路径。若 `current->mm != NULL`，设置
  `proc->mm = current->mm` 并 `mm_count_inc(current->mm)`；若 `current->mm == NULL`，设置
  `proc->mm = NULL`。不得调用 `dup_mmap`。
- 普通 fork 路径：若 `current->mm == NULL`，说明无用户地址空间可复制，设置 `proc->mm = NULL` 并成功返回。
- 普通 fork 且有父进程 mm：调用 `mm_create` 创建子进程 mm；失败返回 `-E_NO_MEM`。
- 调用 `setup_pgdir(proc->mm)` 建立新页目录；失败销毁新 mm 并返回错误。
- 调用 `dup_mmap(proc->mm, current->mm)` 复制 VMA 和页面；失败清理新页目录/mm 并返回错误。
- 成功后设置 `proc->mm`，并按实验约定维护新 mm 的引用计数。
- 所有失败路径不得留下半初始化 mm 或页目录。

**3. `dup_mmap(to, from)`**

- 使用 `lock_mm(from)` 保护父进程 VMA 遍历，所有返回路径必须 `unlock_mm(from)`。
- 按 `from->mmap_list` 顺序遍历每个 `vma_struct`。
- 为每个 VMA 分配新 `vma_struct`，复制 `vm_start`、`vm_end`、`vm_flags` 等字段，设置 `vm_mm = to`，初始化链表节点。
- 将新 VMA 按 `vm_start` 有序插入 `to->mmap_list`，保持区间顺序和权限一致；插入前检查不与已有 VMA 重叠。
  更新或失效 `to->mmap_cache` 的缓存语义。
- 对每个 VMA 调用 `copy_range(to->pgdir, from->pgdir, vma->vm_start, vma->vm_end, false)` 复制页面并建立映射。
- 任一 VMA 复制或 `copy_range` 失败时返回错误；不得留下非法、重叠或半初始化 VMA。
  由 `copy_mm`/`do_fork` 统一清理已建立资源。
- 成功返回 0。

**4. `copy_range(to, from, start, end, share)`**

- 断言 `start`、`end` 按页对齐，按 `PGSIZE` 从 `start` 遍历到 `end`。
- 对每页调用 `get_pte(from, start, 0)` 获取源 PTE；若源 PTE 为空或无效，跳过该页。
- 若 `share == true`：取源页 `pte2page(*src_pte)`，调用 `page_insert(to, page, start, perm)` 建立共享映射；
  **由 `page_insert` 正确增加页面引用计数**。`perm` 从源 PTE 中提取用户/写等有效权限位，不得无条件扩大权限。
- 若 `share == false`：调用 `alloc_page` 分配新页；失败返回 `-E_NO_MEM`。用 `page2kva` 获取源页和目标页
  内核虚拟地址，`memcpy` 复制整页 `PGSIZE` 内容；调用 `page_insert(to, new_page, start, perm)` 建立新映射。
  `perm` 保持源页权限语义；`page_insert` 失败时释放新页并返回错误。
- 不得复制无效 PTE；不得让子进程映射到错误物理页；不得破坏源页内容和源页表。
- 成功返回 0，失败返回负错误码。

### 测试覆盖说明

| 覆盖点 | 判据来源 | 实测 |
|---|---|---|
| `do_fork` 建子进程、父进程返回子 PID | `badarg` 的 `fork ok.` | PASS |
| fork 后父子独立地址空间 + `waitpid` 回收 | `exit` 的 `waitpid.*ok.*` / `exit pass.` | PASS |
| fork 出的子进程可被 `kill`、父进程 `wait` 回收 | `spin` 的 `kill returns 0` / `wait returns 0` | PASS |
| 连续 fork 32 个子进程再逐个 wait | `forktest` 的 `I am child 31/19/13/0` / `forktest pass.` | PASS |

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

### 生成调试过程的提示词

[PROMPT]
用 GDB 观测 RISC-V 用户程序一次系统调用的特权级往返：`ecall` 从 U 态 trap 进内核，`sret` 从内核回 U 态。
要求：

1. 找到 `ecall` 和 `sret` 两条指令的**精确地址**——用户程序被 `load_icode` 拷到 `0x800020` 起，不在内核
   符号表里，要 `add-symbol-file obj/__user_hello.out` 单独加载用户符号；`ecall` 在 `asm volatile` 里没有
   行号映射（`break syscall.c:26` 会落到 `return ret`），所以别按行号下断，用 `objdump -d` 抠地址。
2. 在 `ecall` 处断下，打印 `pc/a0/sp`，再 `si` 单步，确认跳到内核陷阱入口（`stvec`=`__alltraps`）且 `sp`
   切成内核栈。
3. 在 `__trapret` 末尾的 `sret` 处断下，`si` 单步，确认回到用户态 `ecall+4`。
4. 读 QEMU 4.1.1 源码，讲清 TCG 如何把 `ecall`/`sret` 翻译成对 CSR（`sepc`/`scause`/`mstatus`）和
   特权级的读写。

[RELY]

| 依赖 | 位置 | 提供什么 |
|---|---|---|
| `objdump -d` | `riscv64-unknown-elf-objdump` | 从反汇编抠 `ecall`/`sret`/`__trapret` 地址 |
| `-s -S` | QEMU 参数 | gdbstub 停在第一条指令等 gdb |
| `add-symbol-file` | gdb | 加载用户程序符号（默认 `file bin/kernel` 只有内核符号） |
| `trans_ecall`/`trans_sret` | `qemu-4.1.1/target/riscv/insn_trans/trans_privileged.inc.c` | ecall/sret 的 TCG 翻译 |
| `helper_sret` | `qemu-4.1.1/target/riscv/op_helper.c` | sret 的运行时 helper |
| `riscv_cpu_do_interrupt` | `qemu-4.1.1/target/riscv/cpu_helper.c` | 陷阱分发：写 scause/sepc/stvec、切特权级 |

[GUARANTEE]

给出四个断点的实测 `pc`/`sp`/`a0` 值，并说明每次 `si` 前后特权级与栈的变化；给出 TCG 翻译链路
（指令 → helper → CSR 读写）的文字结论。

[SPECIFICATION]

- Pre：`make` 已编译（默认跑 `hello`），QEMU `-s -S` 起好，gdb `file bin/kernel` + `add-symbol-file obj/__user_hello.out`。
- Post：能复现 `ecall`（用户低地址 → 内核高地址、用户栈 → 内核栈）与 `sret`（内核 → 用户 ecall+4）两条链路。
- Case 1：`ecall` 处 `a0==30`（`SYS_putc`），`sp==0x7ffffdd0`（用户栈）。
- Case 2：`ecall` 后 `pc==0xffffffffc0200d98`（`__alltraps`），`sp==0xffffffffc0495000`（内核栈）。
- Case 3：`sret` 后 `pc==0x800174`（=ecall+4）。

### 测试覆盖说明（实测判据）

| 覆盖点 | 判据 | 实测 |
|---|---|---|
| `ecall` 前用户态 | `pc=0x800170`、`a0=30`、`sp=0x7ffffdd0` | 命中 |
| `ecall` 后进内核 | `pc=0xffffffffc0200d98`、`sp=0xffffffffc0495000` | 命中 |
| `sret` 前内核态 | `pc=0xffffffffc0200e5e` | 命中 |
| `sret` 后回用户 | `pc=0x800174`（=ecall+4） | 命中 |

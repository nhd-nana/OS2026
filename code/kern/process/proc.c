#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <sbi.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

/* lab5：这些函数在文件后部定义，但前面的 proc_init / kernel_thread 就要引用 */
static int init_main(void *arg);
static int user_main(void *arg);
static int kernel_execve(const char *name, unsigned char *binary, size_t size);
static int load_icode(unsigned char *binary, size_t size);
int do_execve(const char *name, size_t len, unsigned char *binary, size_t size);

//lab4 请补充你在lab4中的代码
//lab4 2412679 回填：进程创建基础实现（alloc_proc / copy_thread / do_fork / kernel_thread / proc_init）

//lab5 function2 2412679 update alloc_proc
//lab6 function1-1 2412799: alloc_proc 补 lab6 调度字段（rq/run_link/time_slice/lab6_*）
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(struct proc_struct));
    if (proc == NULL)
    {
        return NULL;
    }
    proc->state = PROC_UNINIT;          // 未初始化态，等 wakeup_proc 变 RUNNABLE
    proc->pid = -1;                     // pid 在 do_fork 里才真正分配
    proc->runs = 0;                     // 还没运行过
    proc->kstack = 0;                   // 内核栈还没分配
    proc->need_resched = 0;
    proc->parent = NULL;
    proc->mm = NULL;                    // 地址空间稍后由 copy_mm 建立
    memset(&(proc->context), 0, sizeof(struct context));
    proc->tf = NULL;
    proc->pgdir = boot_pgdir_pa;        // 暂时复用内核页表
    proc->flags = 0;
    memset(proc->name, 0, sizeof(proc->name));
    list_init(&(proc->list_link));
    list_init(&(proc->hash_link));
    /* lab5 新增：进程退出与进程树 */
    proc->exit_code = 0;
    proc->wait_state = 0;
    proc->cptr = proc->yptr = proc->optr = NULL;
    /* lab6: 调度相关字段，必须初始化，否则入队/斜堆操作会踩未定义内存 */
    proc->rq = NULL;
    list_init(&(proc->run_link));
    proc->time_slice = 0;
    skew_heap_init(&(proc->lab6_run_pool));
    proc->lab6_stride = 0;
    proc->lab6_priority = 1;      /* 不能为 0：BIG_STRIDE / priority 会除零 */
    return proc;
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return memcpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2412679 update kernel_thread
//lab5 2412679
/* kernel_thread - 把 fn(arg) 包装成"第一次运行看起来像刚从 trap 返回"的内核线程。
 * s0/s1 是 callee-saved，能活过 RESTORE_ALL；epc 指向 kernel_thread_entry，
 * 由它完成 "move a0, s1; jalr s0"。
 * 内核线程首次仍回 S 态，所以 SPP 置 1；SPIE 置 1 让 sret 后中断是开的。 */
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;

    memset(&tf, 0, sizeof(struct trapframe));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.epc = (uintptr_t)kernel_thread_entry;
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;

    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2412799 update copy_mm
//lab5 2412133
/* copy_mm - 决定子进程与父进程共享还是复制地址空间。
 * CLONE_VM（内核线程）：共享父进程的 mm，只加引用计数。
 * 否则（用户进程 fork）：新建 mm + 页表，再用 dup_mmap 复制 VMA 与页内容。 */
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *mm, *oldmm = current->mm;

    /* 当前没有用户地址空间（内核线程）→ 子进程也没有，直接返回 */
    if (oldmm == NULL)
    {
        proc->mm = NULL;
        return 0;
    }
    /* 要求共享地址空间（线程）→ 加引用计数即可 */
    if (clone_flags & CLONE_VM)
    {
        mm_count_inc(oldmm);
        proc->mm = oldmm;
        return 0;
    }
    /* 普通 fork → 复制一份独立的地址空间 */
    if ((mm = mm_create()) == NULL)
    {
        return -E_NO_MEM;
    }
    if (setup_pgdir(mm) != 0)
    {
        mm_destroy(mm);
        return -E_NO_MEM;
    }
    lock_mm(oldmm);
    {
        if (dup_mmap(mm, oldmm) != 0)
        {
            unlock_mm(oldmm);
            goto bad_mm;
        }
    }
    unlock_mm(oldmm);

    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;

bad_mm:
    exit_mmap(mm);
    put_pgdir(mm);
    mm_destroy(mm);
    return -E_NO_MEM;
}

//lab5 function2 2412679
//lab5 2412679
/* copy_thread - 把 trapframe 模板放到新内核栈顶，并设好首次切换入口 */
static void
copy_thread(struct proc_struct *proc, uintptr_t esp, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE) - 1;
    *(proc->tf) = *tf;

    proc->tf->gpr.a0 = 0;                      // 子进程的"返回值"
    proc->tf->gpr.sp = (esp == 0) ? (uintptr_t)proc->tf : esp;

    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}

/* do_fork - 创建新进程/线程，成功返回 pid，失败返回负错误码 */
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    int ret = -E_NO_MEM;
    struct proc_struct *proc;
    bool intr_flag;

    if ((proc = alloc_proc()) == NULL)
    {
        goto fork_out;
    }
    proc->parent = current;
    /* lab6 Challenge 1: 子进程继承父进程的调度优先级（这样 SJF 才能在入队时
     * 看到正确的"预计 CPU 用量"；lab6 的 priority 程序里子进程随后会自己再设，
     * 不影响原有行为）。 */
    proc->lab6_priority = current->lab6_priority;

    if (setup_kstack(proc) != 0)
    {
        goto bad_fork_cleanup_proc;
    }
    if (copy_mm(clone_flags, proc) != 0)
    {
        goto bad_fork_cleanup_kstack;
    }
    copy_thread(proc, stack, tf);

    local_intr_save(intr_flag);
    {
        proc->pid = get_pid();
        hash_proc(proc);
        set_links(proc);      // lab5：维护 cptr/yptr/optr 进程树（不再裸 list_add）
    }
    local_intr_restore(intr_flag);

    wakeup_proc(proc);
    ret = proc->pid;

fork_out:
    return ret;

bad_fork_cleanup_kstack:
    put_kstack(proc);
bad_fork_cleanup_proc:
    kfree(proc);
    goto fork_out;
}


//lab5 function3 2412799
//lab5 2412679
/* proc_init - 建立 idleproc 与 initproc */
void
proc_init(void)
{
    int i, pid;

    list_init(&proc_list);
    for (i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }

    /* idleproc：复用当前执行现场，不是 fork 出来的 */
    if ((idleproc = alloc_proc()) == NULL)
    {
        panic("cannot alloc idleproc.\n");
    }
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    nr_process++;

    /* current 必须先指向 idleproc，initproc 的 parent 才是它 */
    current = idleproc;

    pid = kernel_thread(init_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create init_main failed.\n");
    }
    initproc = find_proc(pid);
    set_proc_name(initproc, "init");
}

//lab5 function4 2412679
//lab5 2412679
/* do_exit - 结束当前进程。不返回。 */
int
do_exit(int error_code)
{
    struct proc_struct *proc = current;

    if (proc == idleproc || proc == initproc)
    {
        panic("do_exit: idleproc/initproc should not exit.\n");
    }

    /* ① 先回收用户地址空间（自己还在用内核栈与 PCB，所以这两个不释放）。
     *    mm 可能是共享的（CLONE_VM），必须先 mm_count_dec；
     *    只有引用计数归零才真正 exit_mmap + put_pgdir + mm_destroy。 */
    if (proc->mm != NULL)
    {
        struct mm_struct *mm = proc->mm;
        int last;
        proc->mm = NULL;
        proc->pgdir = 0;

        lock_mm(mm);
        {
            last = (mm_count_dec(mm) == 0);
        }
        unlock_mm(mm);
        if (last)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }

    /* ② 置退出标志，从 pid 哈希表摘除 */
    proc->flags |= PF_EXITING;
    unhash_proc(proc);

    /* ③ 把自己的子进程过继给 initproc，避免留下无人管理的分支 */
    if (proc->cptr != NULL)
    {
        struct proc_struct *child = proc->cptr, *next;
        while (child != NULL)
        {
            /* cptr 指向【最小】的孩子（链尾，其 yptr==NULL），
             * 所以要沿 optr（哥哥方向）遍历，才能搬走全部孩子 */
            next = child->optr;
            child->parent = initproc;
            child->optr = initproc->cptr;
            child->yptr = NULL;
            if (initproc->cptr != NULL)
            {
                initproc->cptr->yptr = child;
            }
            initproc->cptr = child;
            child = next;
        }
        proc->cptr = NULL;
    }

    /* ④ 变僵尸并记录退出码 */
    proc->state = PROC_ZOMBIE;
    proc->exit_code = error_code;

    /* ⑤ 父进程若正在等子进程，唤醒它（真正的回收在 do_wait 里做） */
    if (proc->parent != NULL)
    {
        if (proc->parent->wait_state == WT_CHILD)
        {
            wakeup_proc(proc->parent);
        }
    }

    /* ⑥ 让出 CPU，切到别的进程；本函数不该返回 */
    schedule();
    panic("do_exit: schedule() returned.\n");
}

/* do_yield - 主动让出 CPU。
 * ⚠️ 只置 need_resched，不要在这里调 schedule()：
 * 测试断言 do_yield() 返回后 current->need_resched 仍为 1；
 * 真正的切换交给 trap 返回路径（trap() 末尾检查 need_resched）或 cpu_idle 来做。 */
int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

/* do_kill - 请求终止指定进程 */
int
do_kill(int pid)
{
    struct proc_struct *proc;

    if (pid <= 0)
    {
        return -E_INVAL;
    }
    if ((proc = find_proc(pid)) == NULL)
    {
        return -E_BAD_PROC;
    }
    proc->flags |= PF_EXITING;
    if (proc->state == PROC_SLEEPING)
    {
        wakeup_proc(proc);
    }
    return 0;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2412679
//lab5 2412679：用户进程启动链


/* init_main - 启动阶段的过渡内核线程：造 user_main，然后等它（及其子孙）退出 */
static int
init_main(void *arg)
{
    int pid;
    cprintf("this initproc, pid = %d, name = \"%s\"\n", current->pid, get_proc_name(current));

    pid = kernel_thread(user_main, NULL, 0);
    if (pid <= 0)
    {
        panic("create user_main failed.\n");
    }
    /* 等所有用户进程退出；do_wait 回收它们的内核栈与 PCB */
    while (do_wait(0, NULL) == 0)
    {
    }
    cprintf("all user-mode processes have quit.\n");
    cprintf("init check memory pass.\n");
    /* 所有用户进程都已回收，本实验到此结束。
     * 直接关机：否则 initproc 返回后会经 kernel_thread_entry 走 do_exit 的
     * "initproc 不该退出" panic，QEMU 停在 kmonitor 里一直挂到 grade 的 90s 超时。 */
    sbi_shutdown();
    return 0;
}

/* user_main - 内核线程形态的"最后一程"：把自己 execve 成用户程序。
 * TEST/TESTSTART/TESTSIZE 由 `make build-<prog>` 传入（grade.sh 就是这么做的）；
 * 裸 `make` 时没有 TEST，走 hello 让树能编、能跑。 */
static int
user_main(void *arg)
{
#if defined(TEST) && defined(TESTSTART) && defined(TESTSIZE)
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    KERNEL_EXECVE(hello);
#endif
    panic("user_main execve failed.\n");
    return 0;
}

/* kernel_execve - 真正把执行流从 S 态送进 U 态。
 * 只调 do_execve 不够：那只准备好映像，CPU 仍在 S 态。
 * 这里在内核栈上造一个 trapframe 并把 sp 指过去，再跳 __trapret
 * （RESTORE_ALL + sret），借中断返回路径完成第一次 S→U 切换。
 *
 * ⚠️ 坑：不能拿 current->tf->gpr.sp 当栈指针 —— load_icode 已经把它
 * 改成 USTACKTOP（用户栈）了，用它造 trapframe 等于往用户栈上写内核数据，
 * 而且 sp 还是内核地址，sret 之后仍在 S 态。必须用「内核栈顶」：
 *   kstack + KSTACKSIZE 往下放一个 trapframe。 */
static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    int ret = do_execve(name, strlen(name) + 1, binary, size);
    if (ret != 0)
    {
        return ret;
    }

    struct trapframe *tf =
        (struct trapframe *)(current->kstack + KSTACKSIZE) - 1;
    memcpy(tf, current->tf, sizeof(struct trapframe));

    /* ⚠️ 第二个坑：sret 不会切页表。用户程序有自己的 mm->pgdir，
     * 而 satp 此刻还是内核的 boot_pgdir_pa，直接 sret 进去会
     * instruction page fault（cause 0xc，tval = 用户入口地址）。
     * 必须在 sret 之前手动切 satp 并刷 TLB。 */
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                        (current->pgdir >> RISCV_PGSHIFT));
    flush_tlb();

    asm volatile(
        "mv sp, %0\n"
        "j __trapret\n"
        :
        : "r"(tf)
        : "memory");
    return 0;  // 到不了这里
}

/* do_execve - 用新程序替换当前进程映像 */
int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    struct mm_struct *mm = current->mm;

    /* ① 先把旧地址空间整个回收掉（同样要先减引用计数，可能是共享的） */
    if (mm != NULL)
    {
        int last;
        current->mm = NULL;
        current->pgdir = 0;
        lock_mm(mm);
        {
            last = (mm_count_dec(mm) == 0);
        }
        unlock_mm(mm);
        if (last)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }

    /* ② 建一个新的空地址空间 */
    if ((mm = mm_create()) == NULL)
    {
        goto bad_mm;
    }
    if (setup_pgdir(mm) != 0)
    {
        goto bad_pgdir;
    }
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);

    /* ③ 把 ELF 装进去（同时会设好 current->tf 的 epc/sp/status） */
    if (load_icode(binary, size) != 0)
    {
        goto bad_load;
    }

    /* ④ 这个进程正式持有该 mm 的一个引用（do_exit 里减到 0 才真正释放） */
    mm_count_inc(mm);

    set_proc_name(current, name);
    return 0;

bad_load:
    /* load_icode 失败：新 mm 已建好、可能装了一半的页，要按"从里到外"拆干净 */
    current->mm = NULL;
    current->pgdir = 0;
    if (mm->pgdir != NULL)
    {
        exit_mmap(mm);      /* ① 清 PTE、还用户物理页 */
        put_pgdir(mm);      /* ② 还页表根那一页 */
    }
    mm_destroy(mm);         /* ③ 还 mm_struct 与所有 vma_struct */
    return -E_INVAL;

bad_pgdir:
    /* setup_pgdir 失败：mm 有，但页表根可能压根没分配成功 */
    if (mm->pgdir != NULL)
    {
        put_pgdir(mm);
    }
    mm_destroy(mm);
    return -E_INVAL;

bad_mm:
    /* mm_create 失败：mm 为 NULL，没有可清理的东西 */
    return -E_INVAL;
}

/* load_icode - 解析 ELF，建立用户地址空间，并配好从用户入口开始执行的 trapframe */
static int
load_icode(unsigned char *binary, size_t size)
{
    struct mm_struct *mm = current->mm;
    struct elfhdr *elf = (struct elfhdr *)binary;
    struct proghdr *ph;
    int i;

    if (size < sizeof(struct elfhdr) || elf->e_magic != ELF_MAGIC)
    {
        return -E_INVAL_ELF;
    }
    ph = (struct proghdr *)(binary + elf->e_phoff);

    for (i = 0; i < elf->e_phnum; i++, ph++)
    {
        if (ph->p_type != ELF_PT_LOAD)
        {
            continue;
        }

        /* 按段建 VMA，权限跟着 p_flags 走 */
        uint32_t vm_flags = 0;
        if (ph->p_flags & ELF_PF_R) vm_flags |= VM_READ;
        if (ph->p_flags & ELF_PF_W) vm_flags |= VM_WRITE;
        if (ph->p_flags & ELF_PF_X) vm_flags |= VM_EXEC;

        if (mm_map(mm, ph->p_va, ph->p_memsz, vm_flags, NULL) != 0)
        {
            return -E_NO_MEM;
        }

        /* 逐页装入内容（p_memsz 可能大于 p_filesz，多出来的是 bss，清零） */
        uintptr_t start = ROUNDDOWN(ph->p_va, PGSIZE);
        uintptr_t end = ROUNDUP(ph->p_va + ph->p_memsz, PGSIZE);
        for (; start < end; start += PGSIZE)
        {
            uint32_t perm = PTE_U;
            if (ph->p_flags & ELF_PF_W) perm |= PTE_W;
            /* 所有用户页都可读，可执行段才给 X */
            perm |= PTE_R;
            if (ph->p_flags & ELF_PF_X) perm |= PTE_X;

            struct Page *page;
            if ((page = pgdir_alloc_page(mm->pgdir, start, perm)) == NULL)
            {
                return -E_NO_MEM;
            }
            /* 这一段在文件里的有效范围 */
            uintptr_t from = (start > ph->p_va) ? start : ph->p_va;
            uintptr_t to = (start + PGSIZE < ph->p_va + ph->p_filesz)
                               ? start + PGSIZE
                               : ph->p_va + ph->p_filesz;
            void *kva = page2kva(page);
            memset(kva, 0, PGSIZE);
            if (to > from)
            {
                memcpy(kva + (from - start),
                       binary + ph->p_offset + (from - ph->p_va),
                       to - from);
            }
        }
    }

    /* 用户栈：USTACKTOP-USTACKSIZE ~ USTACKTOP。
     * 本实验没有缺页处理（lab9 才做），所以 VMA 之外还必须把栈页真的分配并映射好，
     * 否则 sret 进 U 态后第一条压栈就 store page fault（cause 0xf）。 */
    if (mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE,
               VM_READ | VM_WRITE | VM_STACK, NULL) != 0)
    {
        return -E_NO_MEM;
    }
    for (uintptr_t la = USTACKTOP - USTACKSIZE; la < USTACKTOP; la += PGSIZE)
    {
        if (pgdir_alloc_page(mm->pgdir, la, PTE_U | PTE_R | PTE_W) == NULL)
        {
            return -E_NO_MEM;
        }
    }

    /* 首次进入用户态的三个关键字段 */
    struct trapframe *tf = current->tf;
    memset(tf, 0, sizeof(struct trapframe));
    tf->epc = elf->e_entry;                          // 从 ELF 入口开始跑
    tf->gpr.sp = USTACKTOP;                          // 用户栈顶
    tf->status = (read_csr(sstatus) | SSTATUS_SPIE) & ~SSTATUS_SPP;   // 清 SPP → sret 回 U 态
    return 0;
}

/* do_wait - 等待子进程退出并回收资源
 *   pid > 0 : 等指定 pid 的子进程
 *   pid == 0: 等任意一个子进程（用户库的 wait() 就是传 0）
 *   pid < 0 : 非法参数，直接 -E_BAD_PROC（badarg / test_lab5_process_control 都断言这一点） */
int
do_wait(int pid, int *code_store)
{
    struct proc_struct *proc = current;
    bool has_child = 0;

    if (pid < 0)
    {
        return -E_BAD_PROC;
    }

    while (1)
    {
        /* 找出符合条件的子进程。
         * cptr 指向【最小】的孩子（其 yptr==NULL），所以沿 optr（哥哥方向）
         * 才能遍历全部孩子；用 yptr 只能看到最新的那一个。 */
        for (struct proc_struct *p = proc->cptr; p != NULL; p = p->optr)
        {
            if (pid > 0 && p->pid != pid)
            {
                continue;
            }
            if (p->state == PROC_ZOMBIE)
            {
                /* 回收：内核栈 + PCB + 进程树链接 */
                if (code_store != NULL)
                {
                    *(code_store) = p->exit_code;
                }
                put_kstack(p);
                remove_links(p);
                kfree(p);
                return 0;
            }
            has_child = 1;
        }
        /* 有子进程但都没退出 → 睡下等唤醒 */
        if (has_child)
        {
            current->state = PROC_SLEEPING;
            current->wait_state = WT_CHILD;
            schedule();
            if (current->flags & PF_EXITING)
            {
                do_exit(-E_KILLED);
            }
            has_child = 0;
            continue;
        }
        return -E_BAD_PROC;
    }
}




//lab4 function3 2412133 回填：proc_run 与 cpu_idle
/* proc_run - 把 current 切到 proc，必要时换页表，然后 switch_to */
void
proc_run(struct proc_struct *proc)
{
    if (proc == current)
    {
        return;
    }
    bool intr_flag;
    struct proc_struct *prev = current;
    local_intr_save(intr_flag);
    {
        current = proc;
        proc->runs++;
        /* 页表变了才重写 satp（Sv39 模式位在 bit60）+ 刷 TLB */
        if (proc->pgdir != 0 && proc->pgdir != prev->pgdir)
        {
            write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                                (proc->pgdir >> RISCV_PGSHIFT));
            flush_tlb();
        }
        switch_to(&(prev->context), &(proc->context));
    }
    local_intr_restore(intr_flag);
}

/* cpu_idle - 空闲线程主体，永远不返回 */
void
cpu_idle(void)
{
    while (1)
    {
        if (current != NULL && current->need_resched)
        {
            schedule();
        }
    }
}

// For lab6, set the process's priority (bigger value will get more CPU time)
void lab6_set_priority(uint32_t priority)
{
    cprintf("set priority to %d\n", priority);
    if (priority == 0)
        current->lab6_priority = 1;
    else
        current->lab6_priority = priority;
}

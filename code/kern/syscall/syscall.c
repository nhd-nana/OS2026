#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <string.h>
#include <vmm.h>
#include <error.h>
#include <console.h>
#include <pmm.h>
#include <assert.h>
#include <clock.h>

static int sys_exit(uint64_t arg[]);
static int sys_fork(uint64_t arg[]);
static int sys_wait(uint64_t arg[]);
static int sys_exec(uint64_t arg[]);
static int sys_yield(uint64_t arg[]);
static int sys_kill(uint64_t arg[]);
static int sys_getpid(uint64_t arg[]);
static int sys_putc(uint64_t arg[]);
static int sys_pgdir(uint64_t arg[]);
static int sys_gettime(uint64_t arg[]);
static int sys_lab6_set_priority(uint64_t arg[]);

static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_lab6_set_priority] sys_lab6_set_priority,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

//lab5 function1 2412799
//lab5 function1 2412799：系统调用入口与 9 个调用实现

/* syscall - 从当前进程的 trapframe 取系统调用号和参数并分发。
 * 用户态约定（见 user/libs/syscall.c 的内联汇编）：
 *   a0 = 系统调用号，a1~a5 = 参数，返回值写回 a0 */
void
syscall(void) {
    struct trapframe *tf = current->tf;
    uint64_t num = tf->gpr.a0;
    uint64_t arg[5];

    arg[0] = tf->gpr.a1;
    arg[1] = tf->gpr.a2;
    arg[2] = tf->gpr.a3;
    arg[3] = tf->gpr.a4;
    arg[4] = tf->gpr.a5;

    /* 两条边界都要查：越界 或 该号是空槽（syscalls[] 用指定初始化器填充，
     * SYS_clone(5)~SYS_gettime(17) 之间、SYS_mmap(20)~SYS_shmem(22) 之间都是 NULL） */
    if (num >= NUM_SYSCALLS || syscalls[num] == NULL) {
        tf->gpr.a0 = -E_INVAL;
        return;
    }
    tf->gpr.a0 = syscalls[num](arg);
}

/* exit - 结束当前进程。do_exit 不返回。 */
static int
sys_exit(uint64_t arg[]) {
    return do_exit((int)arg[0]);
}

/* fork - 复制当前进程，父进程返回子进程 pid，子进程返回 0 */
static int
sys_fork(uint64_t arg[]) {
    struct trapframe *tf = current->tf;
    uintptr_t stack = tf->gpr.sp;
    return do_fork(0, stack, tf);
}

/* wait - 等待子进程退出，退出码可回写到 code_store */
static int
sys_wait(uint64_t arg[]) {
    int pid = (int)arg[0];
    int *code_store = (int *)arg[1];

    /* 用户指针不可信：code_store 非空时必须先校验可写 */
    if (code_store != NULL) {
        if (current->mm != NULL &&
            !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(int), 1)) {
            return -E_INVAL;
        }
    }
    return do_wait(pid, code_store);
}

/* exec - 用新程序替换当前进程映像 */
static int
sys_exec(uint64_t arg[]) {
    const char *name = (const char *)arg[0];
    size_t len = strlen(name) + 1;
    unsigned char *binary = (unsigned char *)arg[1];
    size_t size = (size_t)arg[2];

    /* name 来自用户态，必须逐段校验可读 */
    if (current->mm != NULL) {
        uintptr_t start = (uintptr_t)name, end = start + len;
        while (start < end) {
            struct vma_struct *vma = find_vma(current->mm, start);
            if (vma == NULL || start < vma->vm_start) {
                return -E_INVAL;
            }
            if (!(vma->vm_flags & VM_READ) && !(vma->vm_flags & VM_EXEC)) {
                return -E_INVAL;
            }
            start = vma->vm_end;
            if (start > end) {
                start = end;
            }
        }
    }
    return do_execve(name, len, binary, size);
}

/* yield - 主动让出 CPU */
static int
sys_yield(uint64_t arg[]) {
    return do_yield();
}

/* kill - 请求终止指定进程 */
static int
sys_kill(uint64_t arg[]) {
    return do_kill((int)arg[0]);
}

/* getpid - 返回当前进程号 */
static int
sys_getpid(uint64_t arg[]) {
    return current->pid;
}

/* putc - 用户态没有直接访问控制台的权限，只能进内核打一个字符 */
static int
sys_putc(uint64_t arg[]) {
    cputchar((int)arg[0]);
    return 0;
}

/* pgdir - 打印页表，调试用 */
static int
sys_pgdir(uint64_t arg[]) {
    print_pgdir();
    return 0;
}


static int sys_gettime(uint64_t arg[]){
    return (int)ticks*10;
}
static int sys_lab6_set_priority(uint64_t arg[]){
    uint64_t priority = (uint64_t)arg[0];
    lab6_set_priority(priority);
    return 0;
}
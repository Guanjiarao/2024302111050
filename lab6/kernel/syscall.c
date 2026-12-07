#include "types.h"
#include "memlayout.h"
#include "riscv.h"
#include "param.h"
#include "proc.h"
#include "syscall.h"
#include "defs.h"

static uint64 argraw(int n)
{
  struct trapframe *t = myproc()->trapframe;
  // RISC-V ABI 规定前 6 个函数/系统调用参数位于 a0-a5。
  uint64 args[] = { t->a0, t->a1, t->a2, t->a3, t->a4, t->a5 };
  return n >= 0 && n < 6 ? args[n] : 0;
}
int argint(int n) { return (int)argraw(n); }
uint64 argaddr(int n) { return argraw(n); }
int argstr(int n, char *buf, int max)
{
  return copyinstr(myproc()->pagetable, buf, argraw(n), max);
}
static uint64 sys_fork(void) { return proc_fork(); }
static uint64 sys_exit(void) { proc_exit((int)argraw(0)); }
static uint64 sys_wait(void) { return proc_wait(argraw(0)); }
extern uint64 sys_read(void);
extern uint64 sys_write(void);
extern uint64 sys_open(void);
extern uint64 sys_close(void);
extern uint64 sys_fstat(void);
extern uint64 sys_dup(void);
extern uint64 sys_link(void);
extern uint64 sys_unlink(void);
extern uint64 sys_mkdir(void);
extern uint64 sys_chdir(void);
extern uint64 sys_mknod(void);
static uint64 sys_exec(void) {
  char name[64];
  if (copyinstr(myproc()->pagetable, name, argraw(0), sizeof(name)) < 0)
    return -1;

  uchar *scratch = kalloc();
  if (!scratch)
    return -1;
  char **argv = (char **)scratch;
  uint64 cursor = (MAXARG + 1) * sizeof(char *);
  uint64 uargv = argraw(1);
  int argc = 0;
  for (;;) {
    uint64 uarg = 0;
    if (!uargv || copyin(myproc()->pagetable, &uarg,
                         uargv + argc * sizeof(uint64), sizeof(uarg)) < 0) {
      kfree(scratch);
      return -1;
    }
    if (!uarg)
      break;
    if (argc >= MAXARG) {
      kfree(scratch);
      return -1;
    }
    if (cursor >= PGSIZE ||
        copyinstr(myproc()->pagetable, (char *)scratch + cursor, uarg,
                  PGSIZE - cursor) < 0) {
      kfree(scratch);
      return -1;
    }
    argv[argc] = (char *)scratch + cursor;
    while (cursor < PGSIZE && scratch[cursor])
      cursor++;
    if (cursor >= PGSIZE) {
      kfree(scratch);
      return -1;
    }
    cursor++;
    argc++;
  }
  argv[argc] = 0;
  int result = proc_exec(name, argv);
  kfree(scratch);
  return result;
}
static uint64 sys_getpid(void) { return myproc()->pid; }
static uint64 sys_sbrk(void) { return proc_sbrk((int)argraw(0)); }
static uint64 sys_dumppt(void) { dump_pagetable(myproc()->pagetable); return 0; }
static uint64 sys_pause(void) { return proc_pause((int)argraw(0)); }
static uint64 sys_time_rdtime(void) { return r_time(); }
static uint64 sys_setickets(void) {
  int tickets = (int)argraw(0);
  if (tickets < 1)
    return -1;
  struct proc *p = myproc();
  acquire(&p->lock);
  p->tickets = tickets;
  release(&p->lock);
  return 0;
}
static uint64 sys_pmc(void) {
  int which = (int)argraw(0);
  if (which == 0)
    return kcow_copy_count();
  if (which == 1)
    return kshared_count();
  return -1;
}
static uint64 sys_schedstat(void) {
  int pid = (int)argraw(0);
  uint64 cpu_addr = argraw(1);
  uint64 slice_addr = argraw(2);
  int cpu_ticks = 0;
  int last_slice_ticks = 0;
  if (proc_schedstat(pid, &cpu_ticks, &last_slice_ticks) < 0)
    return -1;
  struct proc *caller = myproc();
  if (copyout(caller->pagetable, cpu_addr, &cpu_ticks, sizeof(cpu_ticks)) < 0 ||
      copyout(caller->pagetable, slice_addr, &last_slice_ticks,
              sizeof(last_slice_ticks)) < 0)
    return -1;
  return 0;
}

void syscall(void)
{
  struct proc *caller = myproc();
  // 用户系统调用桩把调用号放在 a7，参数放在 a0-a5。
  int n = caller->trapframe->a7;
  uint64 ret = -1;
  switch (n) {
  case SYS_fork: ret = sys_fork(); break;
  case SYS_exit: ret = sys_exit(); break;
  case SYS_wait: ret = sys_wait(); break;
  case SYS_read: ret = sys_read(); break;
  case SYS_write: ret = sys_write(); break;
  case SYS_exec: ret = sys_exec(); break;
  case SYS_getpid: ret = sys_getpid(); break;
  case SYS_sbrk: ret = sys_sbrk(); break;
  case SYS_dumppt: ret = sys_dumppt(); break;
  case SYS_pause: ret = sys_pause(); break;
  case SYS_schedstat: ret = sys_schedstat(); break;
  case SYS_time_rdtime: ret = sys_time_rdtime(); break;
  case SYS_setickets: ret = sys_setickets(); break;
  case SYS_pmc: ret = sys_pmc(); break;
  case SYS_open: ret = sys_open(); break;
  case SYS_close: ret = sys_close(); break;
  case SYS_fstat: ret = sys_fstat(); break;
  case SYS_dup: ret = sys_dup(); break;
  case SYS_link: ret = sys_link(); break;
  case SYS_unlink: ret = sys_unlink(); break;
  case SYS_mkdir: ret = sys_mkdir(); break;
  case SYS_chdir: ret = sys_chdir(); break;
  case SYS_mknod: ret = sys_mknod(); break;
  case SYS_crash_at: ret = sys_crash_at(); break;
  // 未实现或非法的调用号只返回 -1，不允许用户错误导致内核 panic。
  default: ret = -1; break;
  }
  // RISC-V ABI 使用 a0 传回返回值；userret 恢复寄存器后用户函数即可得到它。
  caller->trapframe->a0 = ret;
}

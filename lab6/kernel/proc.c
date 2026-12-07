#include "types.h"
#include "memlayout.h"
#include "riscv.h"
#include "course_sid.h"
#include "param.h"
#include "proc.h"
#include "defs.h"
#include "elf.h"
#include "fs.h"
#include "file.h"

struct spinlock wait_lock;
struct spinlock tickslock;
uint ticks;
int proc_ready;

static struct proc procs[NPROC];
static struct proc *initproc;
static int nextpid = 1;
static int rr_idx = -1;

extern char trampoline[];

static void
memzero(void *dst, uint64 n)
{
  uchar *p = dst;
  while (n--)
    *p++ = 0;
}

static uint64 *
proc_pagetable(struct trapframe *trapframe)
{
  uint64 *pagetable = kalloc();
  if (!pagetable)
    return 0;
  if (mappages(pagetable, TRAMPOLINE, PGSIZE, (uint64)trampoline,
               PTE_R | PTE_X) < 0 ||
      mappages(pagetable, TRAPFRAME, PGSIZE, (uint64)trapframe,
               PTE_R | PTE_W) < 0) {
    uvmfree(pagetable);
    return 0;
  }
  return pagetable;
}

static void
freeproc(struct proc *p)
{
  if (p->pagetable)
    uvmfree(p->pagetable);
  if (p->trapframe)
    kfree(p->trapframe);
  if (p->kstack)
    kfree((void *)p->kstack);
  p->state = UNUSED;
  p->pid = 0;
  p->xstate = 0;
  p->killed = 0;
  p->cpu_ticks = 0;
  p->last_slice_ticks = 0;
  p->tickets = 0;
  p->mlfq_level = MLFQ_HIGH;
  p->cow_copies = 0;
  p->cow_warned = 0;
  p->chan = 0;
  p->parent = 0;
  p->trapframe = 0;
  p->pagetable = 0;
  p->sz = 0;
  p->heap_base = 0;
  p->guard_va = 0;
  p->stack_base = 0;
  p->kstack = 0;
  for (int i = 0; i < NOFILE; i++)
    p->ofile[i] = 0;
  p->cwd = 0;
  memzero(&p->context, sizeof(p->context));
}

static struct proc *
allocproc(void)
{
  struct proc *p;
  for (p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state == UNUSED)
      break;
    release(&p->lock);
  }
  if (p == &procs[NPROC])
    return 0;

  p->state = USED;
  p->pid = nextpid++;
  p->xstate = 0;
  p->killed = 0;
  p->cpu_ticks = 0;
  p->last_slice_ticks = 0;
  p->tickets = 18;
  p->mlfq_level = MLFQ_HIGH;
  p->cow_copies = 0;
  p->cow_warned = 0;
  p->chan = 0;
  p->parent = 0;
  p->sz = 0;
  p->heap_base = 0;
  p->guard_va = 0;
  p->stack_base = 0;
  for (int i = 0; i < NOFILE; i++)
    p->ofile[i] = 0;
  p->cwd = 0;
  p->kstack = (uint64)kalloc();
  if (!p->kstack)
    goto bad;
  p->trapframe = kalloc();
  if (!p->trapframe)
    goto bad;
  p->pagetable = proc_pagetable(p->trapframe);
  if (!p->pagetable)
    goto bad;
  memzero(&p->context, sizeof(p->context));
  p->context.ra = (uint64)forkret;
  p->context.sp = p->kstack + PGSIZE;
  return p;

bad:
  freeproc(p);
  release(&p->lock);
  return 0;
}

int
proc_exec(const char *name, char *const argv[])
{
  struct proc *p = myproc();
  struct inode *ip = 0;
  struct elfhdr elf;
  struct proghdr ph;
  uint64 sz = 0;
  int in_tx = 0;
  struct trapframe *newtf = kalloc();
  if (!newtf)
    return -1;
  uint64 *newpt = proc_pagetable(newtf);
  if (!newpt) {
    kfree(newtf);
    return -1;
  }
  begin_op();
  in_tx = 1;
  if ((ip = namei((char *)name)) == 0)
    goto bad;
  ilock(ip);
  if (readi(ip, 0, (uint64)&elf, 0, sizeof(elf)) != sizeof(elf) ||
      elf.magic != ELF_MAGIC)
    goto bad;
  for (int i = 0; i < elf.phnum; i++) {
    uint64 off = elf.phoff + (uint64)i * sizeof(ph);
    if (off < elf.phoff || readi(ip, 0, (uint64)&ph, off, sizeof(ph)) != sizeof(ph))
      goto bad;
    if (ph.type != ELF_PROG_LOAD)
      continue;
    if (ph.memsz < ph.filesz || ph.vaddr + ph.memsz < ph.vaddr ||
        (ph.vaddr % PGSIZE) != 0 || ph.vaddr + ph.memsz >= TRAPFRAME)
      goto bad;
    int perm = PTE_U;
    if (ph.flags & ELF_PROG_FLAG_READ) perm |= PTE_R;
    if (ph.flags & ELF_PROG_FLAG_WRITE) perm |= PTE_W;
    if (ph.flags & ELF_PROG_FLAG_EXEC) perm |= PTE_X;
    uint64 end = ph.vaddr + ph.memsz;
    if (uvmalloc(newpt, sz, end, perm) < 0)
      goto bad;
    sz = end;
    for (uint64 pos = 0; pos < ph.filesz; pos += PGSIZE) {
      uint64 n = ph.filesz - pos;
      if (n > PGSIZE) n = PGSIZE;
      pte_t *pte = walk(newpt, ph.vaddr + pos, 0);
      if (!pte || !(*pte & PTE_V) ||
          readi(ip, 0, PTE2PA(*pte), ph.off + pos, n) != (int)n)
        goto bad;
    }
  }
  iunlockput(ip);
  ip = 0;
  end_op();
  in_tx = 0;

  uint64 image_end = PGROUNDUP(sz);
  uint64 guard_va = image_end;
  uint64 stack_base = guard_va + LAB3_GUARD_PAGES * PGSIZE;
  uint64 new_sz = stack_base + PGSIZE;
  if (new_sz >= TRAPFRAME ||
      uvmalloc(newpt, stack_base, new_sz,
               PTE_R | PTE_W | PTE_U) < 0) {
    goto bad;
  }

  uint64 sp = new_sz;
  uint64 ustack[MAXARG + 1];
  int argc = 0;
  if (argv) {
    while (argc < MAXARG && argv[argc]) {
      uint64 len = 0;
      while (argv[argc][len])
        len++;
      len++;
      if (len > PGSIZE || sp < len)
        goto bad;
      sp = (sp - len) & ~15L;
      if (sp < stack_base || copyout(newpt, sp, argv[argc], len) < 0)
        goto bad;
      ustack[argc] = sp;
      argc++;
    }
    if (argc == MAXARG && argv[argc])
      goto bad;
  }
  ustack[argc] = 0;
  uint64 argv_bytes = (argc + 1) * sizeof(uint64);
  if (sp < argv_bytes)
    goto bad;
  sp = (sp - argv_bytes) & ~15L;
  if (sp < stack_base || copyout(newpt, sp, ustack, argv_bytes) < 0)
    goto bad;

  uint64 *oldpt = p->pagetable;
  struct trapframe *oldtf = p->trapframe;
  p->pagetable = newpt;
  p->trapframe = newtf;
  p->sz = new_sz;
  p->heap_base = new_sz;
  p->guard_va = guard_va;
  p->stack_base = stack_base;
  memzero(p->trapframe, sizeof(*p->trapframe));
  p->trapframe->epc = elf.entry;
  p->trapframe->sp = sp;
  p->trapframe->a1 = sp;
  if (oldpt)
    uvmfree(oldpt);
  if (oldtf)
    kfree(oldtf);
  return argc;

bad:
  if (ip)
    iunlockput(ip);
  if (in_tx)
    end_op();
  uvmfree(newpt);
  kfree(newtf);
  return -1;
}

int
procinit(void)
{
  initlock(&wait_lock, "wait");
  initlock(&tickslock, "ticks");
  ticks = 0;
  proc_ready = 0;
  for (int i = 0; i < NPROC; i++) {
    initlock(&procs[i].lock, "proc");
    procs[i].state = UNUSED;
  }
  struct proc *p = allocproc();
  if (!p)
    return -1;
  initproc = p;
  p->state = RUNNABLE;
  proc_ready = 1;
  release(&p->lock);
  return 0;
}

void
scheduler(void)
{
  struct cpu *c = mycpu();
  for (;;) {
    intr_on();
    int best = -1;
    for (int level = MLFQ_HIGH; level <= MLFQ_LOW && best < 0; level++) {
      for (int step = 1; step <= NPROC; step++) {
        int i = (rr_idx + step) % NPROC;
        struct proc *candidate = &procs[i];
        acquire(&candidate->lock);
        int runnable = candidate->state == RUNNABLE &&
                       candidate->mlfq_level == level;
        release(&candidate->lock);
        if (runnable) {
          best = i;
          break;
        }
      }
    }
    if (best < 0) {
      intr_on();
      asm volatile("wfi");
      continue;
    }
    struct proc *p = &procs[best];
    acquire(&p->lock);
    if (p->state != RUNNABLE) {
      release(&p->lock);
      continue;
    }
    rr_idx = best;
    p->state = RUNNING;
    p->last_slice_ticks = 0;
    c->proc = p;
    swtch(&c->context, &p->context);
    c->proc = 0;
    release(&p->lock);
  }
}

void
sched(void)
{
  struct proc *p = myproc();
  struct cpu *c = mycpu();
  if (!holding(&p->lock))
    panic("sched p->lock");
  if (c->noff != 1)
    panic("sched locks");
  if (p->state == RUNNING)
    panic("sched running");
  if (intr_get())
    panic("sched interruptible");
  int intena = c->intena;
  swtch(&p->context, &c->context);
  c->intena = intena;
}

void
yield(void)
{
  struct proc *p = myproc();
  acquire(&p->lock);
  p->state = RUNNABLE;
  sched();
  release(&p->lock);
}

void
sleep(void *chan, struct spinlock *lk)
{
  struct proc *p = myproc();
  if (!p || !lk)
    panic("sleep");
  if (lk != &p->lock) {
    acquire(&p->lock);
    release(lk);
  }
  p->chan = chan;
  p->state = SLEEPING;
  p->mlfq_level = MLFQ_HIGH;
  sched();
  p->chan = 0;
  if (lk != &p->lock) {
    release(&p->lock);
    acquire(lk);
  }
}

void
wakeup(void *chan)
{
  struct proc *current = myproc();
  for (struct proc *p = procs; p < &procs[NPROC]; p++) {
    if (p == current)
      continue;
    acquire(&p->lock);
    if (p->state == SLEEPING && p->chan == chan) {
      p->state = RUNNABLE;
      p->mlfq_level = MLFQ_HIGH;
    }
    release(&p->lock);
  }
}

void
forkret(void)
{
  struct proc *p = myproc();
  release(&p->lock);
  static int first = 1;
  if (first) {
    first = 0;
    intr_on();
    fsinit(ROOTDEV);
    bio_selftest();
    log_selftest();
    p->cwd = namei("/");
    struct file *in = filealloc();
    struct file *out = filealloc();
    if (!p->cwd || !in || !out)
      panic("first files");
    in->type = FD_DEVICE;
    in->major = CONSOLE;
    in->readable = 1;
    p->ofile[0] = in;
    out->type = FD_DEVICE;
    out->major = CONSOLE;
    out->writable = 1;
    p->ofile[1] = out;
    p->ofile[2] = filedup(out);
    char *argv[] = { "sh", 0 };
    if (proc_exec("/sh", argv) < 0)
      panic("cannot load /sh");
    dump_pagetable(p->pagetable);
  }
  userenter();
}

int
proc_fork(void)
{
  struct proc *parent = myproc();
  acquire(&wait_lock);
  struct proc *child = allocproc();
  if (!child) {
    release(&wait_lock);
    return -1;
  }
  if (uvmcopy(parent->pagetable, child->pagetable, parent->sz) < 0) {
    freeproc(child);
    release(&child->lock);
    release(&wait_lock);
    return -1;
  }
  child->sz = parent->sz;
  child->heap_base = parent->heap_base;
  child->guard_va = parent->guard_va;
  child->stack_base = parent->stack_base;
  *child->trapframe = *parent->trapframe;
  child->trapframe->a0 = 0;
  child->parent = parent;
  for (int i = 0; i < NOFILE; i++)
    if (parent->ofile[i])
      child->ofile[i] = filedup(parent->ofile[i]);
  if (parent->cwd)
    child->cwd = idup(parent->cwd);
  child->mlfq_level = MLFQ_HIGH;
  child->state = RUNNABLE;
  int pid = child->pid;
  release(&child->lock);
  release(&wait_lock);
  return pid;
}

void
proc_exit(int status)
{
  struct proc *p = myproc();
  if (p == initproc)
    panic("init exited");

  for (int fd = 0; fd < NOFILE; fd++) {
    if (p->ofile[fd]) {
      struct file *f = p->ofile[fd];
      p->ofile[fd] = 0;
      fileclose(f);
    }
  }
  begin_op();
  if (p->cwd) {
    iput(p->cwd);
    p->cwd = 0;
  }
  end_op();

  acquire(&wait_lock);
  for (struct proc *child = procs; child < &procs[NPROC]; child++) {
    int reparented = 0;
    if (child == p)
      continue;
    acquire(&child->lock);
    if (child->parent == p) {
      child->parent = initproc;
      reparented = 1;
    }
    release(&child->lock);
    if (reparented)
      wakeup(initproc);
  }
  wakeup(p->parent);
  acquire(&p->lock);
  p->xstate = status;
  p->state = ZOMBIE;
  release(&wait_lock);
  sched();
  panic("zombie returned");
}

int
proc_wait(uint64 status)
{
  struct proc *parent = myproc();
  acquire(&wait_lock);
  for (;;) {
    int have_children = 0;
    for (struct proc *child = procs; child < &procs[NPROC]; child++) {
      if (child == parent)
        continue;
      acquire(&child->lock);
      if (child->parent != parent || child->state == UNUSED) {
        release(&child->lock);
        continue;
      }
      have_children = 1;
      if (child->state == ZOMBIE) {
        int pid = child->pid;
        int xstate = child->xstate;
        release(&child->lock);
        if (status && copyout(parent->pagetable, status, &xstate,
                              sizeof(xstate)) < 0) {
          release(&wait_lock);
          return -1;
        }
        acquire(&child->lock);
        if (child->parent == parent && child->state == ZOMBIE) {
          freeproc(child);
          release(&child->lock);
          release(&wait_lock);
          return pid;
        }
        release(&child->lock);
        break;
      }
      release(&child->lock);
    }
    if (!have_children) {
      release(&wait_lock);
      return -1;
    }
    sleep(parent, &wait_lock);
  }
}

int
proc_pause(int n)
{
  if (n < 0)
    return -1;
  acquire(&tickslock);
  uint start = ticks;
  while ((uint)(ticks - start) < (uint)n)
    sleep(&ticks, &tickslock);
  release(&tickslock);
  return 0;
}

int
proc_schedstat(int pid, int *cpu_count, int *slice_count)
{
  struct proc *self = myproc();
  if (pid == -1) {
    acquire(&self->lock);
    if (self->state == UNUSED || self->state == ZOMBIE) {
      release(&self->lock);
      return -1;
    }
    *cpu_count = self->cpu_ticks;
    *slice_count = self->last_slice_ticks;
    release(&self->lock);
    return 0;
  }
  for (struct proc *p = procs; p < &procs[NPROC]; p++) {
    acquire(&p->lock);
    if (p->pid == pid && p->state != UNUSED && p->state != ZOMBIE) {
      *cpu_count = p->cpu_ticks;
      *slice_count = p->last_slice_ticks;
      release(&p->lock);
      return 0;
    }
    release(&p->lock);
  }
  return -1;
}

uint64
proc_sbrk(int n)
{
  struct proc *p = myproc();
  uint64 oldsz = p->sz;
  uint64 newsz;
  if (n > 0) {
    newsz = oldsz + (uint64)n;
    if (newsz < oldsz || newsz >= TRAPFRAME ||
        uvmalloc(p->pagetable, oldsz, newsz,
                 PTE_R | PTE_W | PTE_U) < 0)
      return (uint64)-1;
  } else if (n < 0) {
    uint64 shrink = (uint64)(-(int)n);
    if (shrink > oldsz - p->heap_base)
      return (uint64)-1;
    newsz = oldsz - shrink;
    uvmdealloc(p->pagetable, oldsz, newsz);
  } else {
    return oldsz;
  }
  p->sz = newsz;
  return oldsz;
}

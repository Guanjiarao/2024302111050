struct proc;
struct cpu;
struct spinlock;
struct context;
struct buf;
struct file;
struct inode;
struct stat;
struct superblock;
struct spinlock;
void initlock(struct spinlock *, const char *);
void acquire(struct spinlock *);
void release(struct spinlock *);
int holding(struct spinlock *);
void push_off(void);
void pop_off(void);
extern uint64 *kernel_pagetable;
void consoleinit(void);
void consoleintr(int c);
int consoleread(uint64 dst, int n);
int consolewrite(uint64 src, int n);
void consputc(int c);
void uartinit(void);
void uartintr(void);
void uartputc_sync(int c);
void plicinit(void);
void plicinithart(void);
int plic_claim(void);
void plic_complete(int irq);
void trapinit(void);
void syscall(void);
int argint(int);
uint64 argaddr(int);
int argstr(int, char *, int);
uint64 usertrap(void);
void userenter(void) __attribute__((noreturn));
int devintr(void);
struct proc *myproc(void);
struct cpu *mycpu(void);
int cpuid(void);
void scheduler(void) __attribute__((noreturn));
void yield(void);
void sched(void);
void sleep(void *chan, struct spinlock *lk);
void wakeup(void *chan);
void forkret(void) __attribute__((noreturn));
void swtch(struct context *old, struct context *new);
int procinit(void);
int proc_fork(void);
void proc_exit(int status) __attribute__((noreturn));
int proc_wait(uint64 status);
int proc_exec(const char *name, char *const argv[]);
int proc_pause(int ticks);
int proc_schedstat(int pid, int *cpu_ticks, int *last_slice_ticks);
extern uint ticks;
extern struct spinlock tickslock;
extern int proc_ready;
int copyin(uint64 *pagetable, void *dst, uint64 srcva, uint64 len);
int copyout(uint64 *pagetable, uint64 dstva, const void *src, uint64 len);
int copyinstr(uint64 *pagetable, char *dst, uint64 srcva, uint64 max);
void kinit(void);
void *kalloc(void);
void kfree(void *pa);
uint64 kfree_count(void);
void kref_inc(uint64 pa);
uint64 kref_get(uint64 pa);
uint64 kshared_count(void);
uint64 kcow_copy_count(void);
void kcow_copy_inc(void);
void kref_selftest(void);
void kvminit(void);
void kvminithart(void);
void cowinit(void);
uint64 *kvmmake(void);
uint64 *walk(uint64 *pagetable, uint64 va, int alloc);
uint64 walkaddr(uint64 *pagetable, uint64 va, int perm);
int mappages(uint64 *pagetable, uint64 va, uint64 size, uint64 pa, int perm);
void uvmunmap(uint64 *pagetable, uint64 va, uint64 npages, int do_free);
void uvmfree(uint64 *pagetable);
int uvmcopy(uint64 *old, uint64 *newpt, uint64 sz);
int cow_alloc(uint64 *pagetable, uint64 va);
int uvmalloc(uint64 *pagetable, uint64 oldsz, uint64 newsz, int perm);
uint64 uvmdealloc(uint64 *pagetable, uint64 oldsz, uint64 newsz);
void dump_pagetable(uint64 *pagetable);
uint64 proc_sbrk(int n);
void printf(const char *fmt, ...);
void panic(const char *msg) __attribute__((noreturn));

// kernel string/memory helpers
void *memset(void *dst, int c, uint n);
void *memmove(void *dst, const void *src, uint n);
uint strlen(const char *s);

// sleep locks
struct sleeplock;
void initsleeplock(struct sleeplock *, char *);
void acquiresleep(struct sleeplock *);
void releasesleep(struct sleeplock *);
int holdingsleep(struct sleeplock *);

// block cache and VirtIO disk
void binit(void);
struct buf *bread(uint, uint);
void bwrite(struct buf *);
void brelse(struct buf *);
void bpin(struct buf *);
void bunpin(struct buf *);
void bio_selftest(void);
void virtio_disk_init(void);
void virtio_disk_rw(struct buf *, int);
void virtio_disk_intr(void);

// write-ahead log
void initlog(int, struct superblock *);
void begin_op(void);
void end_op(void);
void log_write(struct buf *);
void log_selftest(void);

// file system
void fsinit(int);
void iinit(void);
struct inode *ialloc(uint, short);
void iupdate(struct inode *);
struct inode *idup(struct inode *);
void ilock(struct inode *);
void iunlock(struct inode *);
void iput(struct inode *);
void iunlockput(struct inode *);
void itrunc(struct inode *);
void stati(struct inode *, struct stat *);
int readi(struct inode *, int, uint64, uint, uint);
int writei(struct inode *, int, uint64, uint, uint);
int namecmp(const char *, const char *);
struct inode *dirlookup(struct inode *, char *, uint *);
int dirlink(struct inode *, char *, uint);
struct inode *namei(char *);
struct inode *nameiparent(char *, char *);

// open files
void fileinit(void);
struct file *filealloc(void);
struct file *filedup(struct file *);
void fileclose(struct file *);
int filestat(struct file *, uint64);
int fileread(struct file *, uint64, int);
int filewrite(struct file *, uint64, int);

// crash injection
#define CRASH_BEFORE_OP     0
#define CRASH_LOG_WRITING   1
#define CRASH_LOG_WRITTEN   2
#define CRASH_HEADER_DONE   3
#define CRASH_INSTALL_HALF  4
#define CRASH_INSTALL_DONE  5
int crash_should_fire(int);
void crash_at(int) __attribute__((noreturn));
uint64 sys_crash_at(void);

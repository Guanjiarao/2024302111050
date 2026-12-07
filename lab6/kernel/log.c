#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "course_sid.h"

#define LOG_PIN_CAP   ((LAB6_BUF_SLOTS - 3 < LAB6_LOG_BLOCKS) ? (LAB6_BUF_SLOTS - 3) : LAB6_LOG_BLOCKS)
#define OP_MAX_BLOCKS ((LOG_PIN_CAP < MAXOPBLOCKS) ? LOG_PIN_CAP : MAXOPBLOCKS)

struct logheader {
  int n;
  int block[LAB6_LOG_BLOCKS];
};

static struct {
  struct spinlock lock;
  int start;
  int size;
  int dev;
  int outstanding;
  int committing;
  struct logheader lh;
} log;

static void recover_from_log(void);
static void commit(void);

void
initlog(int dev, struct superblock *sb)
{
  if (sizeof(struct logheader) >= BSIZE ||
      sb->nlog != LAB6_LOG_BLOCKS + 1)
    panic("initlog");
  initlock(&log.lock, "log");
  log.start = sb->logstart;
  log.size = sb->nlog;
  log.dev = dev;
  recover_from_log();
}

static void
read_head(void)
{
  struct buf *b = bread(log.dev, log.start);
  struct logheader *lh = (struct logheader *)b->data;
  if (lh->n < 0 || lh->n > LAB6_LOG_BLOCKS)
    panic("bad log header");
  log.lh.n = lh->n;
  for (int i = 0; i < log.lh.n; i++)
    log.lh.block[i] = lh->block[i];
  brelse(b);
}

static void
write_head(void)
{
  struct buf *b = bread(log.dev, log.start);
  struct logheader *hb = (struct logheader *)b->data;
  hb->n = log.lh.n;
  for (int i = 0; i < log.lh.n; i++)
    hb->block[i] = log.lh.block[i];
  bwrite(b);
  brelse(b);
}

static void
install_trans(int recovering)
{
  int half = (log.lh.n + 1) / 2;
  for (int tail = 0; tail < log.lh.n; tail++) {
    struct buf *lbuf = bread(log.dev, log.start + tail + 1);
    struct buf *dbuf = bread(log.dev, log.lh.block[tail]);
    memmove(dbuf->data, lbuf->data, BSIZE);
    bwrite(dbuf);
    if (!recovering)
      bunpin(dbuf);
    brelse(lbuf);
    brelse(dbuf);
    if (!recovering && tail + 1 == half &&
        crash_should_fire(CRASH_INSTALL_HALF))
      crash_at(CRASH_INSTALL_HALF);
  }
}

static void
recover_from_log(void)
{
  read_head();
  if (log.lh.n > 0)
    install_trans(1);
  log.lh.n = 0;
  write_head();
}

void
begin_op(void)
{
  acquire(&log.lock);
  for (;;) {
    if (log.committing)
      sleep(&log, &log.lock);
    else if (log.lh.n + (log.outstanding + 1) * OP_MAX_BLOCKS > LOG_PIN_CAP)
      sleep(&log, &log.lock);
    else {
      log.outstanding++;
      release(&log.lock);
      break;
    }
  }
}

void
end_op(void)
{
  int do_commit = 0;
  acquire(&log.lock);
  if (log.committing || log.outstanding < 1)
    panic("end_op");
  log.outstanding--;
  if (log.outstanding == 0) {
    do_commit = 1;
    log.committing = 1;
  } else {
    wakeup(&log);
  }
  release(&log.lock);

  if (do_commit) {
    commit();
    acquire(&log.lock);
    log.committing = 0;
    wakeup(&log);
    release(&log.lock);
  }
}

static void
write_log(void)
{
  int half = (log.lh.n + 1) / 2;
  for (int tail = 0; tail < log.lh.n; tail++) {
    struct buf *to = bread(log.dev, log.start + tail + 1);
    struct buf *from = bread(log.dev, log.lh.block[tail]);
    memmove(to->data, from->data, BSIZE);
    bwrite(to);
    brelse(from);
    brelse(to);
    if (tail + 1 == half && crash_should_fire(CRASH_LOG_WRITING))
      crash_at(CRASH_LOG_WRITING);
  }
}

static void
commit(void)
{
  if (log.lh.n == 0)
    return;
  write_log();
  if (crash_should_fire(CRASH_LOG_WRITTEN))
    crash_at(CRASH_LOG_WRITTEN);
  write_head();
  if (crash_should_fire(CRASH_HEADER_DONE))
    crash_at(CRASH_HEADER_DONE);
  install_trans(0);
  if (crash_should_fire(CRASH_INSTALL_DONE))
    crash_at(CRASH_INSTALL_DONE);
  log.lh.n = 0;
  write_head();
}

void
log_write(struct buf *b)
{
  acquire(&log.lock);
  if (log.outstanding < 1)
    panic("log_write outside trans");
  int i;
  for (i = 0; i < log.lh.n; i++)
    if (log.lh.block[i] == (int)b->blockno)
      break;
  if (i == log.lh.n) {
    if (log.lh.n >= LAB6_LOG_BLOCKS || log.lh.n >= LOG_PIN_CAP)
      panic("too big a transaction");
    log.lh.block[log.lh.n++] = b->blockno;
    bpin(b);
  }
  b->dirty = 1;
  release(&log.lock);
}

void
log_selftest(void)
{
  uchar *saved = kalloc();
  if (!saved)
    panic("log selftest memory");
  const uint testblock = FSSIZE - 2;
  struct buf *b = bread(ROOTDEV, testblock);
  memmove(saved, b->data, BSIZE);
  brelse(b);

  begin_op();
  b = bread(ROOTDEV, testblock);
  int before = log.lh.n;
  for (int i = 0; i < 5; i++) {
    b->data[0] = (uchar)(0x80 + i);
    log_write(b);
  }
  if (log.lh.n != before + 1)
    panic("log absorption");
  brelse(b);
  end_op();
  b = bread(ROOTDEV, testblock);
  if (b->data[0] != 0x84)
    panic("log commit");
  brelse(b);

  begin_op();
  b = bread(ROOTDEV, testblock);
  memmove(b->data, saved, BSIZE);
  log_write(b);
  brelse(b);
  end_op();
  kfree(saved);
  printf("log selftest: PASS (5 writes absorbed into 1 block)\n");
}

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "buf.h"
#include "course_sid.h"

#if LAB6_REPLACE_POLICY != 2
#error "This submission is personalized for the required CLOCK policy"
#endif

static struct {
  struct spinlock lock;
  struct buf buf[LAB6_BUF_SLOTS];
  uint hand;
} bcache;

void
binit(void)
{
  initlock(&bcache.lock, "bcache");
  bcache.hand = 0;
  for (int i = 0; i < LAB6_BUF_SLOTS; i++)
    initsleeplock(&bcache.buf[i].lock, "buffer");
}

static struct buf *
bget(uint dev, uint blockno)
{
retry:
  acquire(&bcache.lock);
  for (int i = 0; i < LAB6_BUF_SLOTS; i++) {
    struct buf *b = &bcache.buf[i];
    if (!b->evicting && b->dev == dev && b->blockno == blockno) {
      b->refcnt++;
      b->ref_bit = 1;
      release(&bcache.lock);
      acquiresleep(&b->lock);
      return b;
    }
  }

  struct buf *victim = 0;
  int idle = 0;
  for (int i = 0; i < LAB6_BUF_SLOTS; i++)
    if (bcache.buf[i].refcnt == 0)
      idle++;
  if (idle == 0) {
    release(&bcache.lock);
    panic("bget: no buffers");
  }

  for (;;) {
    struct buf *b = &bcache.buf[bcache.hand];
    bcache.hand = (bcache.hand + 1) % LAB6_BUF_SLOTS;
    if (b->refcnt != 0)
      continue;
    if (b->ref_bit) {
      b->ref_bit = 0;
      continue;
    }
    victim = b;
    break;
  }

  victim->refcnt = 1;
  if (victim->valid && victim->dirty) {
    victim->evicting = 1;
    release(&bcache.lock);
    acquiresleep(&victim->lock);
    virtio_disk_rw(victim, 1);
    victim->dirty = 0;
    acquire(&bcache.lock);
    for (int i = 0; i < LAB6_BUF_SLOTS; i++) {
      struct buf *b = &bcache.buf[i];
      if (b != victim && !b->evicting && b->dev == dev &&
          b->blockno == blockno) {
        victim->refcnt = 0;
        victim->evicting = 0;
        releasesleep(&victim->lock);
        release(&bcache.lock);
        goto retry;
      }
    }
    victim->dev = dev;
    victim->blockno = blockno;
    victim->valid = 0;
    victim->evicting = 0;
    victim->ref_bit = 1;
    release(&bcache.lock);
    return victim;
  }

  victim->dev = dev;
  victim->blockno = blockno;
  victim->valid = 0;
  victim->dirty = 0;
  victim->ref_bit = 1;
  release(&bcache.lock);
  acquiresleep(&victim->lock);
  return victim;
}

struct buf *
bread(uint dev, uint blockno)
{
  struct buf *b = bget(dev, blockno);
  if (!b->valid) {
    virtio_disk_rw(b, 0);
    b->valid = 1;
  }
  return b;
}

void
bwrite(struct buf *b)
{
  if (!holdingsleep(&b->lock))
    panic("bwrite");
  virtio_disk_rw(b, 1);
  b->dirty = 0;
}

void
brelse(struct buf *b)
{
  if (!holdingsleep(&b->lock))
    panic("brelse");
  releasesleep(&b->lock);
  acquire(&bcache.lock);
  if (b->refcnt == 0)
    panic("brelse ref");
  b->refcnt--;
  release(&bcache.lock);
}

void
bpin(struct buf *b)
{
  acquire(&bcache.lock);
  b->refcnt++;
  release(&bcache.lock);
}

void
bunpin(struct buf *b)
{
  acquire(&bcache.lock);
  if (b->refcnt == 0)
    panic("bunpin");
  b->refcnt--;
  release(&bcache.lock);
}

void
bio_selftest(void)
{
  uchar *saved = kalloc();
  if (!saved)
    panic("bio selftest memory");
  const uint testblock = FSSIZE - 1;
  struct buf *b = bread(ROOTDEV, testblock);
  memmove(saved, b->data, BSIZE);
  uint reads_before = b->valid;
  brelse(b);
  b = bread(ROOTDEV, testblock);
  if (!reads_before || !b->valid)
    panic("bio cache hit");
  b->data[0] = 0x6c;
  b->data[1] = 0xa6;
  b->dirty = 1;
  brelse(b);
  for (int i = 0; i < LAB6_BUF_SLOTS + 2; i++) {
    b = bread(ROOTDEV, FSSIZE - 20 - i);
    brelse(b);
  }
  b = bread(ROOTDEV, testblock);
  if (b->data[0] != 0x6c || b->data[1] != 0xa6)
    panic("bio dirty eviction");
  memmove(b->data, saved, BSIZE);
  bwrite(b);
  brelse(b);
  kfree(saved);
  printf("bio selftest: PASS (singleton, dirty writeback, CLOCK)\n");
}

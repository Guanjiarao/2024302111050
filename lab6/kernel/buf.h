#ifndef BUF_H
#define BUF_H

#include "types.h"
#include "sleeplock.h"
#include "fs.h"

struct buf {
  int valid;
  int disk;
  int dirty;
  int evicting;
  uint dev;
  uint blockno;
  uint refcnt;
  uint ref_bit;
  struct sleeplock lock;
  uchar data[BSIZE];
};

#endif

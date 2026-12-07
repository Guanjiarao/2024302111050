#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/fcntl.h"
#include "user/user.h"

static void
fail(const char *s)
{
  printf("FSTEST FAIL: %s\n", s);
  exit(1);
}

int
main(void)
{
  char block[512];
  for (int i = 0; i < (int)sizeof(block); i++)
    block[i] = (char)(i * 17 + 3);

  unlink("ft-basic");
  int fd = open("ft-basic", O_CREATE | O_RDWR | O_TRUNC);
  if (fd < 0 || write(fd, "hello-fs", 8) != 8)
    fail("create/write");
  struct stat st;
  if (fstat(fd, &st) < 0 || st.type != T_FILE || st.size != 8)
    fail("fstat");
  close(fd);
  fd = open("ft-basic", O_RDONLY);
  char small[8];
  if (fd < 0 || read(fd, small, sizeof(small)) != sizeof(small) ||
      memcmp(small, "hello-fs", sizeof(small)) != 0)
    fail("readback");
  close(fd);

  unlink("ft-link");
  if (link("ft-basic", "ft-link") < 0 || unlink("ft-basic") < 0)
    fail("link/unlink");
  fd = open("ft-link", O_RDWR);
  if (fd < 0 || unlink("ft-link") < 0 || write(fd, "!", 1) != 1)
    fail("open-unlink delayed release");
  close(fd);
  if (open("ft-link", O_RDONLY) >= 0)
    fail("unlinked name remains");

  unlink("ft-big");
  fd = open("ft-big", O_CREATE | O_RDWR | O_TRUNC);
  if (fd < 0)
    fail("big create");
  for (int off = 0; off < 16 * 1024; off += sizeof(block))
    if (write(fd, block, sizeof(block)) != sizeof(block))
      fail("big write");
  close(fd);
  fd = open("ft-big", O_RDONLY);
  char check[512];
  for (int off = 0; off < 16 * 1024; off += sizeof(check))
    if (read(fd, check, sizeof(check)) != sizeof(check) ||
        memcmp(check, block, sizeof(check)) != 0)
      fail("big readback");
  close(fd);
  if (unlink("ft-big") < 0)
    fail("big indirect reclaim");

  unlink("ft-dir/sub/file");
  unlink("ft-dir/sub");
  unlink("ft-dir");
  if (mkdir("ft-dir") < 0 || mkdir("ft-dir/sub") < 0)
    fail("mkdir nested");
  fd = open("ft-dir/sub/file", O_CREATE | O_WRONLY);
  if (fd < 0 || write(fd, "nested", 6) != 6)
    fail("nested path");
  close(fd);
  if (unlink("ft-dir/sub") >= 0)
    fail("unlink nonempty dir accepted");
  if (chdir("ft-dir/sub") < 0 || open("file", O_RDONLY) < 0)
    fail("chdir relative lookup");
  if (chdir("/") < 0 || unlink("ft-dir/sub/file") < 0 ||
      unlink("ft-dir/sub") < 0 || unlink("ft-dir") < 0)
    fail("directory cleanup");

  printf("FSTEST PASS: files, links, indirect blocks, paths\n");
  exit(0);
}

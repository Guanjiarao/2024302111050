# Lab 6 文件系统、WAL 与崩溃一致性

学号：2024302111050

个性化参数：CLOCK 块缓存替换策略、10 个缓存槽、34 个日志数据块；缓存与日志协同上限 `LOG_PIN_CAP=7`。

## 实现范围

- VirtIO 块设备 MMIO/PLIC 接线、睡眠锁和严格 10 槽 CLOCK 块缓存；
- 脏块写回、缓存单例保证、`bpin/bunpin` 事务固定；
- WAL 四步提交、重复写吸收、启动重放和 Stage 0–5 断电注入；
- inode、直接与一级间接块、目录、逐级路径解析和延迟回收；
- 文件描述符及 open/read/write/close/fstat/dup/link/unlink/mkdir/chdir/mknod；
- 从 `fs.img` 动态加载 ELF，保留 Lab 5 的 COW、argv 与调度功能；
- 内核缓存/日志自测、用户态 `fstest`、`fsstress` 和前序实验回归。

设计说明见 `doc/lab6/design-notes.md`，六阶段实测矩阵见 `doc/lab6/crashmap.md`。

## 构建与运行

在带 RISC-V GCC、QEMU 和 GNU Make 的 WSL 环境中：

```sh
make clean
make -j4 kernel/kernel fs.img
make qemu
```

进入 `sh>` 后可运行：

```text
fstest
fsstress
echo hi
crashtest 3
```

断电测试会热复位 QEMU；系统重新进入 `sh>` 后执行 `cat crashfile` 检查恢复内容。

## 自动化验证

```sh
python3 tools/inject_uart.py --tree . --script tests/lab6.script --expect-timeout 45
python3 tools/inject_uart.py --tree . --script tests/fstest.script --expect-timeout 45
python3 tools/inject_uart.py --tree . --script tests/lab5.script --expect-timeout 45
python3 tools/inject_uart.py --tree . --script tests/lab3-focused.script --expect-timeout 45
python3 tools/inject_uart.py --tree . --script tests/crash-stage.script --expect-timeout 30
```

最终标签：`lab6-submit`。归档命令：

```sh
git archive --format=zip -o 提交-lab6-2024302111050.zip lab6-submit
```

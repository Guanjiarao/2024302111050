# Lab 6 受控断电恢复矩阵

个性化配置：`LAB6_BUF_SLOTS=10`、`LAB6_LOG_BLOCKS=34`、`LOG_PIN_CAP=7`、CLOCK 替换策略。以下六个阶段均使用 QEMU SiFive test device 热复位实测，测试日志保存在 `crash-stage0.log` 至 `crash-stage5.log`（日志文件为本地验收产物，不纳入 Git）。

| 阶段 | 断电位置 | 重启时 `header.n` | 恢复动作 | 预测 | 实测 |
| --- | --- | --- | --- | --- | --- |
| 0 | 新事务开始前，`sys_crash_at(0)` 立即复位 | 0 | 无日志可重放 | `OLD-CONTENT` | `OLD-CONTENT`，通过 |
| 1 | `write_log()` 写完前半日志数据块 | 0 | 丢弃未提交日志数据 | `OLD-CONTENT` | `OLD-CONTENT`，通过 |
| 2 | `write_log()` 完成，`write_head()` 之前 | 0 | 丢弃未提交日志数据 | `OLD-CONTENT` | `OLD-CONTENT`，通过 |
| 3 | `write_head()` 已落盘，原位安装前 | 大于 0 | `install_trans(1)` 完整重放并清头 | `STAGE-3-COMMITTED` | `STAGE-3-COMMITTED`，通过 |
| 4 | `install_trans(0)` 原位安装一半 | 大于 0 | 从日志幂等重放全部块并清头 | `STAGE-4-COMMITTED` | `STAGE-4-COMMITTED`，通过 |
| 5 | 原位安装完成，清空日志头之前 | 大于 0 | 幂等重放全部块并清头 | `STAGE-5-COMMITTED` | `STAGE-5-COMMITTED`，通过 |

原子提交点是 `commit()` 中首次 `write_head()` 返回的瞬间。在此之前磁盘日志头仍为零，恢复代码不会安装不完整的新状态；在此之后，完整日志数据与目标块号已持久化，任何重复安装都是幂等的。

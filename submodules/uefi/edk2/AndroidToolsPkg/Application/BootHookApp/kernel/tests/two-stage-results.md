# 两阶段事件驱动验证：2026-12-23

下列 15 项记录对应移除 fsnotify 同步等待之前的模块（SHA256 见下），不能作为后续产物的完整复测记录。同一份模块通过 15 个 QEMU 测试。全局 SELinux enforcing；未部署手机或执行真实 OTA。

- 模块 SHA256：`e81e0a37c5a5d0d3c274dead7cdd1ef798b606b61061aa5391daddc1d0d1c10d`
- 完整结果与原始日志位置：[two-stage-results.json](two-stage-results.json)
- 构建：`./build.sh W=1` 通过。

| 场景 | 结果 |
| --- | --- |
| 正常重定向、原分区不变、OTA 测试域读写及卸载恢复 | PASS |
| remount 不触发第二阶段；后续新挂载触发 | PASS |
| 稀疏、错误容量、缺失镜像、DIO 不兼容 | PASS：第二阶段失败，原节点保持隐藏 |
| 备份冲突 | PASS：不覆盖外来备份，其他目标仍隐藏，失败不重跑 |
| 第二个前端原路径冲突 | PASS：撤下已安装前端，两个原节点仍隐藏 |
| fsnotify 漏事件，由 VH 在锁内补做第一阶段 | PASS |
| 从未挂载 shadow，第一阶段独立保护及卸载恢复 | PASS |
| 第一阶段未执行、两个监听器仍活动时卸载 | PASS |
| KMI 5 / 6.12.23 / 4K | PASS |
| KMI 5 / 6.12.38 / 16K | PASS |
| KMI 6 / 6.12.74 / 16K | PASS |
| KMI 7 / 6.12.97 / 4K | PASS |

前 11 个场景使用 DDK 6.12.76-4k。每份日志均核对真实阶段执行次数：通常各一次，no-mount 的第二阶段零次，unload-idle 的两阶段均零次。阶段完成后制造重复文件事件和再次挂载，确认节点 inode、设备号、状态不变；第二阶段会再次调用第一阶段入口，已执行入口直接返回缓存结果。

`fallback` 通过在监听安装后用另一 tmpfs 覆盖 by-name 目录来漏掉创建通知，断言挂载前第一阶段未执行，随后必须出现 `stage2 completing missed stage1`。监听和挂载回调不获取阶段锁，真正操作全程在 worker 的同一把锁内进行；没有 delayed_work、定时器或资源重试。

新增 fsnotify 同步清理依赖 `fsnotify_wait_marks_destroyed`，为导出 GPL API，但不在当前 DDK KMI 清单；其他新增 fsnotify API、`vfs_mknod`、`vfs_unlink` 在当前清单内。模块既有 SELinux 内部接口及扩展符号版本警告仍存在。此处验证的是自定义 init 加载器下的具体内核样本，不能推断所有 6.12 厂商内核均兼容。

## 删除同步等待后的回归

- 当前模块 SHA256：`cb7dd564079a081047d17ed78ecab2ffb94a27078916b7984469aa82e3839fab`。
- 删除 `fsnotify_wait_marks_destroyed` 调用及专用导入清单；实际非 KMI 导入恢复为原有 12 个 SELinux 符号。
- `W=1` 构建通过；6.12.76-4k enforcing QEMU 的 `pass`、`fallback` 通过，包含阶段执行次数、重定向读写及正常卸载恢复。
- 日志：`/tmp/ksuota-two-stage/no-wait-pass.log`、`/tmp/ksuota-two-stage/no-wait-fallback.log`。
- 当前版本直接拆除监听，不等待异步 mark 回收；本次未复测监听器仍活动时立即卸载场景及完整跨 KMI 矩阵。

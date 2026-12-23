# 随机域版本真机验证：2026-12-22

此报告对应下述 SHA256 的强制 direct-I/O 版本。后续新增可选参数，曾默认关闭，目前恢复为 `direct_io=1` 默认开启；本报告不代表后续产物已经再次完成真机测试。

## 范围

- 内核 `6.12.69-android16-6-g0a1dc0413ec7-ab16271006-4k`，全局 SELinux Enforcing。
- 产物 SHA256：`e37e83fb17639a611a1f515daefc6399fbef43bb2f5a803739877ce86ebac4dc`（`ksuota2.ko`）。
- 参数 `protect=abl_a,abl_b shadow_dir=/mnt/vendor/ksuota-qmcs-test`，只读 I/O，不写真实 ABL 或影子镜像。
- 原 `/mnt/vendor/qmcs` 不动；用相同 vfat 来源和挂载选项在临时目录新挂载，触发 VH。不是 `MS_REMOUNT`，也不是早启动验证。
- 测试辅助进程切换到 `u:r:init:s0` 后执行挂载；模块工作队列使用新建凭据，不继承 KSU 或挂载者域。
- 未替换手机 init，未刷写、重启、执行 OTA、卸载已有生产 `ksuota`，未关闭全局 SELinux。

## 结果

```text
created independent permissive domain u:r:_otahook_622b5373683e7e06e9bc21c5c250caf0:s0; global enforcing=1
abl_a: loop19 dev=7:152 direct-io=1 write-through=1
abl_b: loop20 dev=7:160 direct-io=1 write-through=1
ACTIVE state=2 hook_active=N
TEST ACTIVE PASS (read-only IO)
CLEANUP status=0
```

AVC 记录工作队列以新域打开影子文件，`permissive=1`；全局持续 Enforcing。激活后两个原路径仍为块设备，容量 8388608、逻辑/物理块大小均为 4096；by-name 字符串不变。两份前端内容 SHA256 等于影子文件，备份节点内容 SHA256 等于原分区。两个 loop 的 sysfs `dio` 均为 1。

卸载后 inode、设备号、0600、UID/GID 均恢复，临时挂载点删除，原 qmcs 挂载 ID 不变；两份原分区及影子文件哈希均不变，`.sde10.bak` / `.sde53.bak` 不再存在。`kptr_restrict` 恢复为原值 2，`sys.boot_completed=1`。

| 对象 | 卸载后 |
| --- | --- |
| `sde10` | inode 1553，8:74 |
| `sde53` | inode 1459，259:57 |
| 两份原分区 SHA256 | `85d7e2ead2ed9660a343f8bf94b250848cfe9ecfe77774757fbe217006f99dd1` |
| 两份影子 SHA256 | `aa10be1e31a96dddc7be5748d1ccdd609271263dd80799187fa1d460e1efcd4d` |

首次测试加载器未暂时调整 `kptr_restrict=2`，导致 kallsyms 地址为零及未解析符号，模块没有加载。已修正仅测试编译分支：复用现有 `/proc`，暂设 1 并在加载后恢复，不 mount/unmount `/proc`。生产 init 的早加载路径不变；正常构建另通过 QEMU 的 kmsg FD 继承回归。

## 限制和收尾

- 测试 `ksuota2` 已卸载，但新增域仍留在当前策略中，未尝试删除或重新加载整份策略。
- 已有生产 `ksuota` 仍为 `state=-13`，**手机当前不能视为 OTA 已受保护**。
- 新节点标签为 `block_device`，不是原厂 `vendor_custom_ab_block_device`；尚未以 update_engine 发起实际 OTA 读写。
- 本轮手机只读；无调用者 fsync 的同步写可见性由 enforcing QEMU 测试验证，并非手机写入或断电测试。
- 真机与 DDK 的 13 个 SELinux 相关结构 BTF 大小/偏移匹配，不等于所有 6.12 GKI 的 ABI 保证。
- 修改前后均能导出内核 policy；本机 SETools 均拒绝解析这两份 Android 策略，因此没有据此宣称完成全策略语义差异校验。

本机原始记录在 `/tmp/ksuota2-device-debug/`：`domain-device-test.txt`、`domain-device-dmesg.txt`、`policy-before-random.bin`、`policy-after-random.bin`、`domain-loader-fds.log`、`domain-qemu-*.log`。临时目录不是长期归档。

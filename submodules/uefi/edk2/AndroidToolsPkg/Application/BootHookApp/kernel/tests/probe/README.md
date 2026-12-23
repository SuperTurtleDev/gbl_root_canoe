# VFS permission probe

一次性诊断模块：在工作队列中分别使用加载者、当前 PID 1、PID 2 的现有凭据，
以 PID 1 的文件系统根目录进行路径查找、DAC 检查、getattr 和打开测试。
不修改 SELinux 策略，不执行数据读写、ioctl、节点替换或 loop 绑定。
真实块设备仅以只读方式打开；影子普通文件及 loop-control 另测试读写打开权限。
打开设备仍会执行驱动的 open/release，因此此测试不是零副作用的纯元数据查询。

## 构建与运行

在 Android 16 / 6.12 DDK 环境中执行：

```sh
make KMI_SYMBOLS=/path/to/early-kmi5-symbols W=1
```

`KMI_SYMBOLS` 指向包含符号表文件的目录。Makefile 检查导入是否属于指定 KMI，
不代表所有内核上的 ABI 或行为均已验证。

经设备所有者批准后，以 root 加载 `ksuota_probe.ko`，等待
`/sys/module/ksuota_probe/parameters/done` 为 `1`，保存 dmesg 中的
`ksuota_probe:` 记录及相关 AVC，最后执行 `rmmod ksuota_probe`。
不要为运行此测试卸载生产保护模块。

## 真机结果：2026-12-22

内核：`6.12.69-android16-6-g0a1dc0413ec7-ab16271006-4k`，SELinux Enforcing。
现有凭据域分别为 `ksu`、`init`、`kernel`。

| 检查 | caller / KSU | PID 1 / init | PID 2 / kernel |
| --- | --- | --- | --- |
| 查找 `/mnt/vendor/qmcs` | 0 | 0 | -13 |
| 只读打开 `abl_a` / `abl_b` 原始块设备 | 0 | 0 | -13 |
| 读写打开两份影子镜像（不写入） | 0 | 0 | 查找阶段 -13 |
| 读写打开 `/dev/loop-control`（无 ioctl） | 0 | 0 | -13 |

`kernel` 凭据对 `/mnt/vendor` 的 `generic_permission` 返回 0，但
getattr/open 失败，继续查找 qmcs 也失败。AVC 明确记录：

```text
avc: denied { search } name="vendor" scontext=u:r:kernel:s0 tcontext=u:object_r:mnt_vendor_file:s0 tclass=dir permissive=0
```

这证明 UID 0 / DAC 通过不等于 SELinux 允许，也证明 KSU 调用者权限没有问题。
生产模块在加载时保存 `get_current_cred()`，稍后工作队列仍然
`override_creds(loader_cred)`；该引用不会随 PID 1 后来的域转换而自动更新。
早期加载凭据滞留 kernel 域是与上述实测和 `state=-13` 一致的原因。
探针没有直接读取生产模块私有的 `loader_cred`，也没有给生产失败路径加阶段日志，
所以尚不能把生产实例的具体失败调用视为直接观测结果。

修复方向是明确延迟激活时的授权凭据来源及生命周期，而不是 chmod 777、
关闭 SELinux 或假定 KSU 超级域会自动覆盖独立模块的工作队列。
当前 init 凭据已通过本探针涉及的访问，但尚未测试 loop 配置、节点交换及卸载恢复。

另确认 `loop.max_part=7`，`loop0` 为 `7:0`，`loop1` 为 `7:8`。
生产 `bind_loop()` 把 `LOOP_CTL_GET_FREE` 返回的索引直接用作 minor，
不适用于此配置；应取得目标 loop 的实际 dev_t，并补充非零 max_part 回归。
这是后续独立问题，不是此次 SELinux EACCES 的来源。

## 测试收尾

- QEMU smoke：`TEST PASS probe smoke`；覆盖加载、执行、卸载及测试文件内容/长度不变。
- 真机 `done=1`；探针已卸载，生产 `ksuota` 保留。
- 生产保护仍未激活：`state=-13`、`hook_active=N`，不能视为 OTA 已受保护。
- 原始设备号仍为 `abl_a -> sde10 (8:74)`、`abl_b -> sde53 (259:57)`。
- 两个 `.sde*.bak` 均不存在；未重启、刷写、交换节点或配置 loop。
- 两份影子文件测试前后 SHA256 均为：
  `aa10be1e31a96dddc7be5748d1ccdd609271263dd80799187fa1d460e1efcd4d`。

本次本机原始记录：`/tmp/ksuota2-device-debug/probe-results.txt`、
`probe-before.txt`、`probe-after.txt`；QEMU 日志：
`/tmp/ksuota-permission-probe.ZIkGOjas/qemu.log`。临时目录不是长期归档。

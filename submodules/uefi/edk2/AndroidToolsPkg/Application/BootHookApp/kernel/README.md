# ksuota 2.0：fsnotify 隐藏原节点，挂载 VH 准备 shadow

独立的 `ksuota2.ko`，不依赖 KSU 用户模块、KSU 域或 KSU 策略 API。生产运行文件为 `../init/init` 和 `ksuota2.ko`，不新增策略加载器或共享库；此目录不执行 init_boot 打包/刷写。当前默认保护列表为 ABL 测试用的 `abl_a,abl_b`，不是 init_boot。

## 两阶段事件流程

模块只使用一把 `stage_lock` 串行执行两个阶段和卸载恢复。fsnotify/VH 回调只提交事件，不获取这把锁，不直接修改节点；worker 在持锁期间拆除触发器并执行整个阶段，避免注销等待回调时死锁。

1. 早加载注册 `android_vh_do_new_mount_fc`，并提交一次监听器初始化任务。fsnotify 依次监听当前存在的 `/`、`/dev`、`/dev/block`、`/dev/block/by-name` 的创建、移入及属性事件；后续目录出现时由事件推进监听器安装。`/dev` 新挂载通知用于更新被覆盖的目录监听。每次事件只检查一次现状，没有定时扫描或重试。
2. **第一阶段 `protect_once()`**：所有目标 by-name 都能解析为块节点后进入，先拆除 fsnotify，再按 GPT PARTNAME 核对原节点，记录实际名称、inode、设备号和几何，将原节点移到同目录 `.%s.bak`。不依赖 shadow 挂载、镜像有效性、loop 或前端节点。没有 shadow 时原路径缺失，by-name 保留原字符串并暂时悬空。
3. **第二阶段 `redirect_once()`**：匹配 `shadow_dir` 的 VH 捕获挂载根。worker 持锁进入第二阶段，先拆 VH；若第一阶段从未执行，则在同一把锁内调用第一阶段（包括拆 fsnotify）。第一阶段已经执行则直接取其结果，失败也不重跑。
4. 第一阶段成功后，第二阶段打开安装器预置的 `PARTNAME.img`，检查容量、分配和几何，配置 loop 及同步 BIO 前端；直接通过 `vfs_mknod()` 在保存的原路径创建前端节点，设为 0600，复制原 UID/GID 和 SELinux 标签，不做标签读回核验。无需等待 ueventd 创建 `ksuota2_N`；ueventd 可独立创建该别名。模块仍不创建或修补 raw 镜像文件。
5. 两阶段的真实逻辑均为一次性执行：首次进入标记 running，完成后保存成功/失败结果，后续调用直接返回。所有资源操作只尝试一次，触发时缺失资源即报错；无后台重试。阶段二失败仅撤下本次已安装的前端，**已隐藏的原分区仍留在备份路径**。
6. 正常卸载先停触发器、排空 worker，再移除前端并将原节点恢复。不将影子内容写回真实分区。fsnotify 拆除直接释放 mark/group 引用，不同步等待异步 mark 回收；部署按启动阶段完成触发器拆除、后续才卸载的时序使用。

```text
第一阶段完成：
/dev/block/.sde72.bak  -> 原节点
/dev/block/sde72       -> 不存在

第二阶段成功：
/dev/block/.sde72.bak  -> 原节点
/dev/block/sde72       -> shadow 块前端
```

隐藏原节点使用 `RENAME_NOREPLACE`，不覆盖已有备份。某项失败仍尝试隐藏其他目标，并记录失败；备份冲突、权限失败或触发前的访问不能声称已受保护。第二阶段不会因失败恢复已经隐藏的原节点；只有卸载恢复。若外来节点占据原路径，不覆盖它，记录恢复失败及备份位置。

## 参数与观察

```sh
protect=init_boot_a,init_boot_b shadow_dir=/mnt/vendor/qmcs
```

以上是 init_boot 部署参数，不是当前 ABL 测试默认值。自定义 init 可从可选 `/ksuota_config` 读取参数；如果要求 payload 严格只有 init 和 ko，修改 `block_redirect.c` 中编译默认值，不需要配置文件。`protect` 为最多 16 项逗号分隔 GPT 名称，每项最多 36 个 ASCII 字母、数字、下划线或连字符；不接受重复项。镜像路径由目录和分区名组成，例如 `/mnt/vendor/qmcs/init_boot_a.img`。当前版本需要自定义 init 解析内部符号，普通 `insmod` 不足以加载。

`direct_io` 默认开启（`1`），仅在加载时可配置；不兼容则激活失败，不静默降级。设置 `direct_io=0` 可关闭 loop direct I/O。该参数不改变前端块大小或同步写入要求。

```sh
cat /sys/module/ksuota2/parameters/state
cat /sys/module/ksuota2/parameters/hook_active
cat /sys/module/ksuota2/parameters/fsnotify_active
cat /sys/module/ksuota2/parameters/stage1_state
cat /sys/module/ksuota2/parameters/stage2_state
dmesg | grep ksuota2
```

| state | 含义 |
| --- | --- |
| 0 | 等待第一阶段触发，原路径尚未隐藏 |
| 1 | 第一阶段成功，原节点已隐藏，等待/执行第二阶段 |
| 2 | 第二阶段成功，所有原路径已挂接 shadow |
| 负数 | 阶段执行失败，不重试；已隐藏的原节点保持隐藏 |

`stage1_state` / `stage2_state`：0 未执行、1 执行中、2 成功、3 失败。`fsnotify_active` / `hook_active` 分别表示两个触发器是否仍在注册。

第一阶段成功意味着目标路径不再直通原分区；只有第二阶段成功（`state=2`）才具备可用的 OTA 重定向。失败状态需结合阶段状态和日志判断，不能把部分保护称为全部保护。修正缺失资源后需重新卸载/加载或重启，不会自动重新执行。

卸载前关闭所有虚拟块设备使用者，不强制卸载。块前端被打开时模块引用会阻止正常 rmmod。用户若要直接修改真实分区，应先卸载并确认恢复成功。

## 前提与边界

- 必须早于目标的新挂载加载；不保证全部挂载完成后才加载的场景。`MS_REMOUNT` 不触发此 hook，也不覆盖全部 bind/move 操作。挂载匹配使用调用者可见路径，未建立任意私有 mount namespace 的防误匹配保证；部署依赖可信的早期 init 挂载流程。
- 安装器事先准备与分区等大的完整 raw 镜像，而不是 Android sparse 格式；模块不创建、不补零、不截断、不修复镜像。拒绝文件系统洞，检查文件类型、单硬链接、精确容量、`st_blocks` 及 `SEEK_HOLE`；不解析镜像格式或校验启动内容是否有效。
- 原节点必须是 `/dev/block` 直接子节点、root 所有，by-name 最终指向它；`shadow_dir` 必须是独立挂载根。第二阶段触发时需要 `/dev/loop-control`、选中 loop 的设备节点及 loop 支持，镜像文件系统支持读写和上述检查。
- 前端节点由模块使用导出的 `vfs_mknod` 创建，当前 DDK 的 KMI 清单包含该 API。没有 syscall 参数改写、kprobe 或修改物理磁盘操作表。
- 复制容量、逻辑/物理块大小、minimum/optimal I/O size；拒绝非零底层 alignment offset、misaligned 队列、起点不满足物理/minimum 对齐及逻辑块大于编译时 PAGE_SIZE 的设备。并非所有硬件属性都伪装一致。
- 前后端禁用 discard/write-zeroes offload，`BLKZEROOUT` 可由块层以普通写入完成，不打洞。活动期间外部程序不得修改/截断/打洞镜像或重新配置后端 loop。
- **节点隐藏不修改已经打开的 FD，也不拦截整盘、其他设备号别名或原备份节点。** fsnotify 到 worker 改名之间有调度窗口，必须在 OTA 打开目标前完成第一阶段；这是路径保护，不是对所有访问渠道的强制写保护。
- hook 退出后不监视 ueventd 重建、存储热插拔或挂载替换；这些操作可能使保护失效，需要真机确认第一阶段后不会再次重建原节点。
- 第二阶段创建前端时复制原节点 SELinux 标签，使新节点沿用原类型的访问授权；原节点及备份保留其 inode 标签。专用域只解决模块自身操作，不能替代 update_engine 的访问授权。历史真机测试中的 `block_device` 标签问题已在代码中修复，更新后的真机 OTA 尚未验收。

## 专用域和同步语义

`otahook_policy.c` 在工作队列中创建 `u:r:_otahook_<32位随机十六进制>:s0`。在 SELinux policy mutex 下复制策略数据库，添加 type、role/attribute 关联及单域 permissive 标记，RCU 发布并刷新 AVC。保留原有域和全局 enforcing 状态，dmesg 记录完整域名及激活/恢复过程，不隐藏策略、审计或设备节点。随机名称不保证无法被应用识别。

镜像 `struct file` 的 `f_cred` 必须是该专用凭据；loop 持有同一文件对象，激活、回滚和卸载使用该凭据。卸载恢复设备节点，但不删除仍可能被 SELinux SID、审计或文件引用的域；本次添加的策略项通常保留至策略被替换或重启。尚未支持策略重载后自动重建域，因此不能承诺抵抗任意用户态策略变化。

默认 `direct_io=1`，要求影子文件系统支持 direct I/O 及相应对齐；512B 前端配 4K 后端的不兼容组合会在 `loop-direct-io` 阶段返回 `-EINVAL`。需要兼容此组合时显式设置 `direct_io=0`，允许 loop 后端使用文件页缓存。两种模式均要求 fsync：前端块 inode 设置 `S_SYNC`，写 BIO 加 `REQ_SYNC | REQ_FUA`，由块层/loop 执行同步写入和 flush。关闭后端 direct I/O 不禁止用户对前端使用 O_DIRECT，也不取消同步写入。这不是整个系统绝对无缓存或硬件断电持久性的证明。

## 构建

从项目根目录执行，需要 Podman 和 DDK 镜像：

```sh
make -C init
./kernel/build.sh W=1
KMI_SYMBOLS=/path/to/android16-6.12/gki/aarch64/symbols ./kernel/build.sh W=1
```

产物 `init/init`、`kernel/ksuota2.ko`。默认镜像 `docker.cnb.cool/ylarod/ddk/ddk:android16-6.12`，可通过 `DDK_IMAGE` 覆盖。构建将实际 undefined imports 及 `module_layout` 对照指定 KMI 清单与 `selinux-internal-symbols.txt` 的并集；未审查导入使构建失败。

**此版本不是纯 KMI 导入模块。** 当前 fsnotify、节点创建/删除及标签复制的导入均在所用 DDK 的 KMI 清单中，已删除 `fsnotify_wait_marks_destroyed` 依赖。自定义 init 仍通过 kallsyms 绑定原有 SELinux 内部符号；这不能保证内部结构和函数 ABI。真机与 DDK 的 13 个相关结构 BTF 大小/成员偏移已匹配，检查工具为 `tests/check-policy-layout.py`，但它不递归验证全部类型或函数语义。扩展版本表缺失警告仍存在。KMI 5/6 的已测内核结果不等于“所有 6.12 GKI 均可加载”，16K 页、其他厂商策略及内部 ABI 变化仍需验证。

## QEMU 测试

两阶段版本曾通过 11 个场景及 4 个跨 KMI/页大小样本；删除 fsnotify 同步等待后重新通过 `pass`、`fallback`，产物哈希和测试范围见 [两阶段验证记录](tests/two-stage-results.md)。下方 2026-12-22 记录属于旧的挂载后交换版本。

依赖 `qemu-system-aarch64`、静态交叉 libc 和 `aarch64-linux-gnu-gcc`、`sfdisk`、`mkfs.ext4`、`cpio`、`gzip`、`secilc`（可用 `SECILC` 指定路径）。测试先早加载模块，再加载 SELinux enforcing 策略，明确验证原 kernel 域无法 rename 块节点。脚本只生成临时文件并启动 QEMU，不访问手机。

```sh
bash kernel/tests/qemu.sh /path/to/arm64-Image pass
for scenario in remount sparse wrong-size missing collision rollback direct-io fallback no-mount unload-idle; do
    bash kernel/tests/qemu.sh /path/to/arm64-Image "$scenario" || break
done
LOOP_MAX_PART=7 QMCS_FS=vfat bash kernel/tests/qemu.sh /path/to/arm64-Image pass
DIRECT_IO=0 BLOCK_SIZE=512 bash kernel/tests/qemu.sh /path/to/arm64-Image pass
DIRECT_IO=0 bash kernel/tests/qemu.sh /path/to/arm64-Image pass
bash kernel/tests/loader-fds.sh /path/to/arm64-Image init/init
```

默认测试 4096 字节逻辑块及 ext4。`QMCS_FS=vfat` 另需 `mkfs.vfat` 和 `mcopy`，以 `fmask=0000,dmask=0000` 挂载；vfat 不支持稀疏文件夹具。脚本打印保留的 `/tmp/ksuota2-qemu.XXXXXXXX/`，内有 initramfs、磁盘镜像及 `qemu.log`。成功须有 `TEST PASS`，遇到 WARN/BUG/panic/超时会失败。

2026-12-22 标签复制修复通过 `W=1` 构建及 6.12.76-4k enforcing QEMU 的 `pass`、`rollback` 场景。两个原节点使用不同 SELinux 类型，测试确认替换节点分别继承标签、备份标签不变；受限 OTA 测试域无法打开通用块节点，但可读写两个替换节点。正常卸载和中途交换失败回滚均恢复原 inode、属性及标签。测试中的标签断言仅用于回归测试，模块运行时不做读回核验。日志在 `/tmp/ksuota-label-fix/pass.log`、`/tmp/ksuota-label-fix/rollback.log`；本次未部署手机或执行真实 OTA。

2026-12-22 恢复默认开启后，6.12.69 KMI 6 enforcing QEMU 已通过默认 4K DIO 读写/卸载、显式 `direct_io=0` 的 512B 读写/卸载及不兼容 DIO 拒绝回归。日志在 `/tmp/ksuota-dio-default.aP19yoJY/`；本轮未更新手机。

2026-12-22 曾默认关闭的版本完成以下 enforcing QEMU 回归（历史记录，当前默认已恢复为开启）：

| 内核 | 后端模式与场景 | 结果 |
| --- | --- | --- |
| 6.12.23 KMI 5 | 默认 buffered，512B 前端 / 4K vfat 后端，loop.max_part=7 | 通过 |
| 6.12.69 KMI 6 | 默认 buffered，512B / 4K 前端分别配 4K ext4 后端 | 均通过 |
| 6.12.69 KMI 6 | 显式 `direct_io=1`，4K 正常读写；512B 不兼容拒绝/卸载 | 均符合预期 |

512B 场景额外验证偏移 512 的单扇区 O_DIRECT 前端写入：立即通过影子文件读取可见，邻接扇区不变。上述成功场景均验证原分区未改变、同步写入及卸载恢复。日志在 `/tmp/ksuota-buffered-default.i5ogcpKT/`；此默认值修改后未再次部署或测试手机。

2026-12-22 强制 direct-I/O 随机域版本历史结果（不代表当前产物已重复完成全部测试）：

| 内核 | 场景 | 结果 |
| --- | --- | --- |
| 6.12.23-android16-5，2025-06_r1 | 4K、vfat、loop.max_part=7 正常读写/卸载 | 通过 |
| 6.12.69-android16-6，2026-03_r1 | 4K、vfat、loop.max_part=7 正常；ext4 remount/稀疏/错误容量/缺失/冲突/回滚 | 通过 |
| 同上 | 4K、ext4、loop.max_part=0 正常；生产 init 的 FD 继承回归 | 通过 |
| 同上 | 512B 前端 / 4K 后端要求成功激活 | 不支持；direct-I/O 配置被拒绝 |
| 同上 | `direct-io` 负例：拒绝不兼容几何后原节点不变、正常卸载 | 通过 |
| 真机 6.12.69-android16-6 | init 域新挂载触发；ABL 只读重定向、direct-I/O 标志、卸载恢复 | 通过，见 `tests/device-domain-results.md` |

当前回归包含 `/dev` 不存在时加载、目标 by-name 延迟创建、fsnotify 在挂载前隐藏节点、无 shadow 挂载时保持保护、漏掉 fsnotify 后由 VH 补做第一阶段、第二阶段失败保留隐藏节点、重复事件不重跑、监听器仍活动时卸载，以及 enforcing OTA 域读写、真实分区不变和卸载恢复。`rollback` 在第二个原路径放置外来文件，验证第一个已安装前端被撤下、外来文件保留、两个原节点仍隐藏。历史结果中的“等待重试/失败恢复原节点”描述只适用于旧版本。

QEMU PID 1 模拟 ueventd 创建节点；磁盘由 loop 承载，SELinux 使用测试策略，不模拟完整 Android 启动。真机已验证现有厂商策略下的晚加载和新挂载触发，但没有刷写 init_boot、重启或发起 OTA；early-boot 及真实 OTA 仍待用户验收。测试用 loader/mount helper 不属于生产 payload。

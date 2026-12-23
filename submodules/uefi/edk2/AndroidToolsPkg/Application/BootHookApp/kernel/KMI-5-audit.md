# 早加载块前端：VH / KMI 5 审计

## 当前实现状态

下文保留最初“先全零前端、随后切换后端”方案的研究记录，不代表当前实现。用户随后接受早期直通，因此 `block_redirect.c` 改为挂载通知触发、所有镜像/loop/块前端准备后交换实际节点，原节点保存为 `.%s.bak`。无需分区注册 hook，未实现全零前端或 syscall 改写。部署边界及最新结果见 `README.md`。

早期纯 KMI 版本的完整 undefined imports 加 `module_layout` 曾通过下列 12 份符号清单检查。当前随机域版本新增 `otahook_policy.c`，显式依赖 `selinux-internal-symbols.txt` 中的私有符号；Makefile 使用 KMI 清单与该列表的并集审查，不能再解释为全部导入属于 KMI。自定义 init 的符号绑定不能保证 SELinux 私有 ABI。`bdev_alignment_offset` 不在早期 KMI 清单，未导入；只接受队列无偏移、起始扇区符合物理/minimum I/O 对齐的分区。没有使用 `class_interface_register`、`vfs_mknod`、`vfs_truncate`、`inode_permission` 或 `lookup_one_len`。

上述旧版本曾在两份 6.12.38 KMI 5 和一份 6.12.58 KMI 6 完成 QEMU 验证。当前随机域版本另在 6.12.23 KMI 5、6.12.69 KMI 6 QEMU 及一台 6.12.69 Android 真机验证，范围见 `tests/device-domain-results.md`。扩展符号版本缺失警告仍存在，不能据此宣称所有 6.12 的 ABI/加载策略兼容。以下“未操作真机”等文字仅描述最初研究阶段。

## 范围与结论

前提：模块先于存储驱动加载；保护项按 GPT PARTNAME 匹配；影子镜像已存在，稍后才挂载其文件系统。节点保持块设备类型，固定虚拟前端，切换后端而不是节点设备号。

此阶段只核对源码和符号清单，当时尚未实现或加载 2.0 驱动，没有修改手机。

核心块前端与挂载通知接口在所查 KMI 5 清单中齐全；尚未找到分区注册时的通用 Android vendor hook。因而不能宣称已经找到完整、无竞态的 VH-only 实现。

检查的官方 android16-6.12 发布标签后缀：

- 2025-06_r1、r36、r37、r58
- 2025-07_r17、r18、r29
- 2025-08_r26
- 2025-09_r1、r2、r3、r40

清单来自对应源码的 `gki/aarch64/symbols/*` 并集，当前本地副本为 `/tmp/ksuota-kmi5.STB7JxIo/`。声明及调用位置核对了 DDK android16-6.12 源码；早期挂载 hook 声明另核对官方 2025-06_r1。

官方源码入口：https://android.googlesource.com/kernel/common/+/refs/tags/android16-6.12-2025-06_r1/

## 在上述 12 份清单中均存在

| 用途 | 实际导入符号 |
| --- | --- |
| BIO 型块前端分配 | `__blk_alloc_disk` |
| 注册、删除、释放磁盘 | `device_add_disk`、`del_gendisk`、`put_disk` |
| 全零读取及完成 | `zero_fill_bio_iter`、`bio_endio` |
| 克隆及释放 BIO | `bio_alloc_clone`、`bio_put` |
| 提交到后端 | `submit_bio` |
| 无需 /dev 路径打开块设备 | `bdev_file_open_by_dev`、`bdev_fput` |
| 挂载通知 | `__tracepoint_android_vh_do_new_mount_fc` |
| tracepoint 注册及注销 | `tracepoint_probe_register`、`tracepoint_probe_unregister` |
| 注销同步 | `tracepoint_srcu`、`synchronize_srcu`、`synchronize_rcu` |
| 枚举内核 tracepoints | `for_each_kernel_tracepoint` |
| 可选探测机制 | `register_kprobe`、`unregister_kprobe` |

`blk_alloc_disk` 是宏，实际调用 `__blk_alloc_disk`；`zero_fill_bio` 是 inline，实际调用 `zero_fill_bio_iter`。不能仅因宏名不在符号清单中就判定 API 不可用。

`submit_bio_noacct` 不在检查的清单中。`submit_bio` 是可评估的已导出入口，但额外记账、递归提交、BIO 生命周期及前后端队列限制仍需在实际实现中验证，不是机械换名。

这些结果只证明符号名在清单中，不证明完整驱动的实际导入集合、CRC、结构体布局或所有厂商内核加载策略兼容。

## 挂载 VH：可采用

`include/trace/hooks/blk.h`：

```c
DECLARE_HOOK(android_vh_do_new_mount_fc,
    TP_PROTO(struct path *mountpoint, struct vfsmount *mnt),
    TP_ARGS(mountpoint, mnt));
```

`fs/namespace.c` 的 `do_new_mount_fc()` 在 `do_add_mount()` 成功、`unlock_mount()` 后触发；它不是“准备挂载”通知。回调只记录事件并调度工作，不能在 tracepoint 回调内进行可能睡眠的文件打开、loop 绑定或等待。

工作线程必须从 PID 1 根目录重新验证目标路径、挂载及镜像，不能认为任意进程命名空间里的同名挂载都有效。该 hook 不是覆盖所有 bind/move/mount_setattr 等操作的通用通知；需验证目标设备实际使用普通新挂载路径。

后端切换必须处理前端已缓存的零页：仅切换指针、排空 BIO 不足以保证后续 buffered read/mmap 看到镜像。必须设计阻止新 I/O、等待旧 I/O、缓存失效及重新开放的完整协议。

## 分区出现：仍缺匹配的 VH

`block/partitions/core.c` 在分区注册、`bdev_add()` 后发出 `KOBJ_ADD`。`part_uevent()` 根据 `bd_meta_info->volname` 添加 `PARTNAME`；这是名字匹配的数据源，不依赖 sde72 等动态节点名。

以下 hook 不能替代分区注册通知：

- `android_vh_bd_link_disk_holder` 在创建 holder/slave 关系时触发，不是每个 GPT 分区出现时都会触发。
- `android_vh_ufs_update_sdev` 面向 SCSI device，非 GPT partition。
- `android_rvh_ufs_complete_init` 面向 UFS 控制器初始化，既不是分区枚举完成，也不覆盖非 UFS 存储；restricted hook 的生命周期还需另行约束。

早期 06_r1 清单没有 `class_interface_register` / `block_class`，不能直接依赖常见的 block class interface 注册方案。

可以进一步验证 `kobject_uevent_env` 的 kprobe 作为观察入口，但这不是 VH：注册 API 在 KMI 中不代表目标函数的探测行为属于稳定 KMI 合约。回调不能睡眠，不能在其中分配注册磁盘或打开分区；必须过滤非设备对象、处理递归及对象引用。

## 节点重定向：单独的未解决环节

观察到分区并启动 worker，不保证 worker 在 ueventd 创建或使用节点前完成。因此观察 hook + 异步替换节点不能满足“从第一次访问起保护”的要求。

候选是预先准备固定块前端，再用 syscall tracepoint 对 ueventd 的 `mknodat` 设备号参数进行重定向；此方案不需要改写用户字符串。但仍需证明 PARTNAME 到原设备号映射在 syscall 前已就绪、前端容量已初始化、首阶段 init/ueventd 创建路径均被覆盖，并处理 ueventd 对设备号的复核及后续重建。

不能直接改物理分区 `devt`，也不能修改 UFS/SCSI 全盘共享操作表来冒充已注册的独立块前端。

下一项验证应是无重定向的事件顺序原型，加独立零块前端的 QEMU 测试；通过后再组合节点改号与后端切换。当前 1.0 不受此审计文件影响。

## 原生分区注册链路与 QEMU 导入验证

后续检查确认的链路：

```text
bdev_disk_changed -> blk_add_partitions -> check_partition
  -> efi_partition
     -> put_partition: 保存起始扇区和长度
     -> parts[].info.volname: 保存 GPT 分区名
  -> blk_add_partition -> add_partition
     -> bdev_alloc: 分配子 block_device，共用父盘 gendisk/queue
     -> bd_start_sect、容量、devt、bd_meta_info 初始化
     -> suppress uevent
     -> device_add
        -> devtmpfs_create_node
        -> class_interface.add_dev
     -> holders 目录建立，解除 uevent suppress
     -> xa_insert(part_tbl)、bdev_add
     -> KOBJ_ADD -> part_uevent 输出 PARTNAME
```

原生 `class_interface` 的 `add_dev` 是可观察 GPT 子分区的同步入口。该路径的 uevent 被特意抑制，因此回调先于最后的分区 ADD 广播；但晚于 devtmpfs 节点创建，不是任何环境下都能在节点出现前拦截。Android /dev 为用户态 tmpfs 时需另看 ueventd 路径。

回调执行时持有父盘 `open_mutex` 和 block class 的内部 mutex。此时子分区尚未完成 `bdev_add`，不能同步打开它；也不能在回调中递归调用 `device_add_disk` 注册同 class 前端，否则存在重入 class 锁的问题。`add_dev` 返回值在 `device_add` 调用点被忽略，不能靠返回错误取消分区创建。它是观察接口，不是分区注册替换接口。

`bus_register_notifier` 不能替代该机制：子分区设置的是 `class`、`type`、`parent`，没有设置 `dev->bus`，不会自动继承父设备的 SCSI bus。SCSI bus 通知不覆盖这些 partition class devices。解析器函数表也是内核静态表，未发现可供外部模块注册的 GPT 解析完成 notifier。

`block_class` 自身不导出未必是最终障碍：`blk_alloc_disk` 初始化后的 `disk_to_dev(disk)->class` 已指向 block class，可以在正确持有磁盘生命周期时取得该指针。真正缺少的是受支持的 `class_interface_register` 导入。

用 DDK 编译两个只引用接口、不注册设备/回调的测试模块，在本地 QEMU 验证：

| 内核 | 块前端/BIO/挂载 VH 核心导入 | class_interface_register |
| --- | --- | --- |
| 6.12.38-android16-5，2025-09_r2 | 解析成功并进入 init | Unknown symbol，-2 |
| 6.12.38-android16-5，2025-09_r3 | 解析成功并进入 init | Unknown symbol，-2 |
| iceland 6.12.58-android16-6 | 解析成功并进入 init | Unknown symbol，-2 |

日志及测试源码位于 `/tmp/ksuota-native-audit/`。测试 init 有意返回 `-ECANCELED`，只验证符号解析，不表示功能验证成功；扩展版本表警告仍存在。未连接或修改手机。

结论：原生 class interface 在源码语义上提供合适的观察点，但已测试 GKI 导出裁剪阻止独立模块直接采用。若严格保留现有 GKI 和单模块部署，尚无已验证的原生注册式分区通知方案；kprobe 仍只是待验证的替代接入方式，而非 KMI 稳定性的等价保证。

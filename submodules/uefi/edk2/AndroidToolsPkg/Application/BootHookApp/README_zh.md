# BootHookApp

[English](README.md)

> A Bootkit but used to install KSU.

BootHookApp 是一个运行在 superfastboot BDS 下的 UEFI bootkit：它不修改 ABL 镜像本身，而是在原厂 ABL 准备启动 Linux、即将调用 `ExitBootServices` 时，把一段 payload 的 `/init` 和 `/kmod/*.ko` 插入 initrd，使内核先加载 `kernelsu.ko` 与 `ksuota.ko`，再把控制权交还原厂 `/init`。`ksuota.ko` 将 `abl_a` / `abl_b` 的块设备读写重定向到 qmcs 分区上的 `abl_a.img` / `abl_b.img` 影子镜像。

它用于抵抗 OTA、恢复出厂设置和 BL 回锁对部署的清除；**唯一用途是方便用户在自己的设备上加载 KernelSU**。

## 法律声明

- 本项目及 BootHookApp 仅供学习、研究以及在你**本人所有或已获明确授权**的设备上进行个人使用。不得用于未经授权的设备、绕过他人设备的安全机制、入侵、破坏、传播恶意代码或任何其他违法用途。
- 本工具会钩住设备启动链并修改内核加载流程，且依赖已解锁或存在 GBL 漏洞的引导环境。使用、刷写或部署它可能导致**设备变砖、数据丢失、保修失效、OTA/系统更新失败，以及 AVB、SELinux、SafetyNet、银行/DRM 等安全功能异常**。请先完整备份并自行承担全部风险。
- 代码按“原样”提供，不附带任何明示或暗示的担保。作者与贡献者不对任何直接或间接损失、法律责任或设备损坏负责。
- 请自行确认所在地区的法律法规、设备保修条款和服务协议；若不确定是否被允许，请勿使用。继续使用即表示你理解并同意上述声明。

## 用途声明

- 从实现上说，BootHookApp 是一个 UEFI bootkit：它接管原厂 ABL 的启动过程并改写 initrd，但不修改 ABL 分区或 ABL 镜像内容。
- 它的**唯一用途**是在用户自己的设备上方便地加载 KernelSU，不包含其他 payload、后门、数据窃取或远程控制功能。
- “抗 OTA、抗恢复出厂设置、抗 BL 回锁”只是为了让这套加载方式在系统更新、重置或回锁后仍然可用，不代表可用于规避他人设备的安全控制。
- 本工具不保证隐藏 ROOT 或绕过任何检测。如需隐藏 ROOT/解锁状态检测，需要按本项目的回锁流程锁定 BL（可能清除数据，见下文），并自行评估风险。

## 工作原理

1. BDS 从 qmcs 分区根目录的 `ENTRIES.CFG` 读取启动项并运行 `BootHookApp.efi`。
2. `BootHookApp.efi` 读取与自身同目录的 `abl_a.img` / `abl_b.img`（根据 GPT 槽位属性或 `ActiveSlot` 选择活动槽），提取并加载其中的原厂 `LinuxLoader.efi`，不修改 ABL 镜像。
3. 在 `ExitBootServices` 前，它把 payload 的 `init`、`kmod/*.ko`（以及同目录可选的 `ksu_config`）构建成 cpio，插入原 initrd 中 bootconfig 之前，并更新设备树里的 initrd 地址/范围。
4. 内核启动后先执行 payload 的 `init`：它用 `/proc/kallsyms` 解析模块未定义符号、替换 vermagic，再调用 `init_module` 加载 `/kmod` 下按文件名排序的全部 `.ko`；随后将 `/init` 链接回原子镜像保留的 `/init.real` 并执行，恢复正常启动流程。
5. `ksuota.ko` 在早期挂载阶段隐藏真实的 `abl_a` / `abl_b` 设备节点，并以 qmcs 上的 `abl_a.img` / `abl_b.img` 作为 loop 后端提供虚拟块设备。这样 OTA 对 abl 分区的修改只会落入影子镜像，真实 `abl_a` / `abl_b` 分区保持为 `ablrepo` 中的旧版 ABL。

更详细的模块行为、限制和参数见 [`kernel/README.md`](kernel/README.md)。

## 先决条件

1. **已安装 superfastboot BDS**：按仓库根目录的 `README_zh.md` 或 Wiki 完成安装，`BDS.efi` 已写入 `efisp` 分区并可正常启动 BDS。
2. **降级真实 ABL 分区**：将设备真实的 `abl_a` 和 `abl_b` 两个槽位都刷入本仓库 `ablrepo/<product>/abl.img`（`<product>` 为 `getprop ro.product.name` 的值），刷写前用同目录的 `abl.sha256` 校验。只降级当前槽位会导致切槽或 OTA 后缺少 GBL 漏洞而无法进入 BDS。
   - 注意 ABL anti-rollback 风险，刷写前确认设备与版本安全；
   - `qmcs` 中的 `abl_a.img` / `abl_b.img` 是**官方 OTA 包中的镜像**，用于 BootHookApp 加载和 `ksuota` 影子后端，**不是**刷入真实分区的 `ablrepo` 版本。
3. **qmcs 分区可用**：设备上的 `qmcs` 分区（vfat，挂载点 `/mnt/vendor/qmcs/`）在 Android 中可挂载、可写。注意分区名是 `qmcs`，不是 `qcms`。
4. **KernelSU 模块**：准备与目标内核兼容的 KernelSU LKM `kernelsu.ko`（由用户自行从 KernelSU 源码或发布产物获取，本仓库不包含）。

## 部署目录树

以下目录树必须部署到 qmcs 分区挂载点 `/mnt/vendor/qmcs/` 的根目录：

```text
/mnt/vendor/qmcs/
├── abl_a.img          # 官方 OTA 包中的镜像，对齐到真实 abl_a 分区大小
├── abl_b.img          # 官方 OTA 包中的镜像，对齐到真实 abl_b 分区大小
├── BootHookApp.efi    # 负责在 INITRD 附加 KSU 加载器
├── init               # initrd 的 init
├── ENTRIES.CFG        # 定义启动项
└── kmod
    ├── kernelsu.ko    # KSU
    └── ksuota.ko      # OTA hook，负责把 abl 分区定位到镜像
```

| 文件 | 说明 |
| --- | --- |
| `abl_a.img` / `abl_b.img` | 取自官方 OTA 包的 `abl.img`，文件大小必须与真实 `abl_a` / `abl_b` 分区容量完全一致，且为完整分配的 raw 镜像（不能是 sparse 镜像或有文件洞）。BootHookApp 读取活动槽对应的镜像；`ksuota.ko` 将它作为对应分区的影子后端。 |
| `BootHookApp.efi` | 负责加载原厂 ABL 并在 initrd 中附加 KSU 加载器的 UEFI 应用。 |
| `init` | payload 的 `/init`，负责加载 `/kmod/*.ko` 后交还原厂 init。 |
| `ENTRIES.CFG` | BDS 启动项定义，放在卷根目录，BDS 会扫描并加入启动项。 |
| `kmod/kernelsu.ko` | KernelSU LKM，由用户提供。 |
| `kmod/ksuota.ko` | OTA hook 内核模块，将 `abl_a` / `abl_b` 分区重定向到 `abl_a.img` / `abl_b.img`。由本目录 `kernel/` 构建得到（构建产物名为 `ksuota2.ko`，部署时可复制/改名为 `ksuota.ko`；payload init 同时识别这两个文件名）。 |

### 准备 `abl_a.img` / `abl_b.img`

`abl_a.img` 和 `abl_b.img` 必须是真实分区等大的完整 raw 文件。由于官方 OTA 包中的 `abl.img` 可能小于实际分区，需要补齐到分区大小；不能用只扩展文件长度而不写数据的稀疏方式（`ksuota.ko` 会检查容量、`st_blocks` 和 `SEEK_HOLE` 并拒绝不合格的镜像）。在设备上以 root 运行类似：

```sh
for slot in a b; do
  size=$(blockdev --getsize64 /dev/block/by-name/abl_$slot)
  dd if=/dev/zero of=abl_$slot.img bs=4096 count=$((size / 4096)) status=none
  dd if=/path/to/official/abl.img of=abl_$slot.img bs=4096 conv=notrunc,fsync status=none
done
```

（若分区大小不是 4096 的整数倍，请相应调整块大小或补齐长度；最终大小必须等于 `blockdev --getsize64` 的结果。）

### `ENTRIES.CFG`

BDS 的卷根目录 `ENTRIES.CFG` 每行一个启动项，行序即尝试顺序；文件放在 qmcs 根目录时，未写 `(d,p)` 的路径位于 qmcs 卷上。最小示例：

```text
# 在 BDS 中启动 qmcs 上的 BootHookApp
KSU:\BootHookApp.efi
```

路径后的参数会作为 LoadOptions 传给 BootHookApp，例如 `KSU:\BootHookApp.efi --noroot` 可跳过 initrd 注入，`--slot=a` / `--slot=b` 可强制指定槽位。若 BDS 中已有其它启动项（例如直接启动原 Android 的项），请在 BDS 菜单的 **Boot Entries Priority** 中将本项调整到前面，或删除/移走会绕过 BootHookApp 的旧启动项，否则 BDS 会先尝试旧启动项而不会进入 BootHookApp。

## 构建

在仓库根目录执行：

```sh
# 构建 BootHookApp.efi 和 payload init（独立 target，不参与 CI 的 tools 构建）
make -C submodules/uefi boothook
# 产物：
#   submodules/uefi/build/BootHookApp.efi
#   submodules/uefi/build/boothook-init
# 清理：make -C submodules/uefi boothook-clean

# 仅重新构建 payload init（产物在 init/init）
make -C submodules/uefi/edk2/AndroidToolsPkg/Application/BootHookApp/init

# 构建 ksuota 内核模块（需要 Podman 与 DDK 镜像）
cd submodules/uefi/edk2/AndroidToolsPkg/Application/BootHookApp
./kernel/build.sh W=1
# 产物：kernel/ksuota2.ko；部署时复制/改名为 kmod/ksuota.ko
```

`kernelsu.ko` 需另行准备并放入 `kmod/`。关于 DDK 镜像、KMI 检查、`direct_io` 等参数以及模块的限制，见 [`kernel/README.md`](kernel/README.md)。

## 使用步骤

1. 完成先决条件：安装 `BDS.efi`，并将真实 `abl_a`、`abl_b` 分区降级到 `ablrepo` 版本。
2. 在 Android 中挂载 qmcs 分区到 `/mnt/vendor/qmcs/`，按上面的目录树放入所有文件并执行 `sync` 落盘。
3. 配置好 `/mnt/vendor/qmcs/ENTRIES.CFG`，确保 BDS 的启动顺序会先执行 `BootHookApp.efi`。
4. 重启设备；在出现解锁提示时按常规流程进入 BDS（superfastboot）。BDS 会按启动项运行 `BootHookApp.efi`，由其加载原厂 ABL 镜像并引导 Android。
5. 进入 Android 后验证：

   ```sh
   cat /sys/module/ksuota2/parameters/state   # 2 表示重定向已生效，负数为失败
   cat /sys/module/ksuota2/parameters/stage1_state
   cat /sys/module/ksuota2/parameters/stage2_state
   dmesg | grep ksuota2
   ```

   正常情况下 KernelSU 管理器应显示已工作；`/dev/block/by-name/abl_a` 与 `abl_b` 会指向虚拟块设备，原节点备份在同目录 `.<节点名>.bak`（详见 `kernel/README.md`）。

## OTA、恢复出厂设置与 BL 回锁

- 模块激活后，OTA 或其它进程对 `abl_a` / `abl_b` 分区的读写会被 `ksuota.ko` 重定向到 qmcs 上的 `abl_a.img` / `abl_b.img`，真实分区仍保持 `ablrepo` 的旧版 ABL；qmcs 上的部署文件也不会被 OTA 或恢复出厂设置清除，因此重启后仍可从 BDS 进入 BootHookApp。
- 模块生效期间不要截断、打洞或替换 `abl_a.img` / `abl_b.img`，也不要强行卸载模块；需要修改或卸载时，请先按 `kernel/README.md` 停止使用并确认恢复成功。
- **隐藏 ROOT**：如果目标是隐藏 ROOT/解锁状态以通过某些检测，需要锁定 BL（可使用本项目的回锁流程）。注意锁定 BL 可能触发数据清除，或因 TEE 状态不一致导致数据无法访问；操作前务必备份并确认自己能承担风险。

## 测试

- `test/run.sh`：宿主机单元测试（需要 gcc/clang、python3 及 liblz4，可选 GNU cpio）。
- `test/qemu/run.sh`：BootHookApp 的 QEMU 端到端测试（需要 AAVMF、magiskboot、测试固件及内核/ramdisk，通过环境变量指定路径）。
- `kernel/tests/qemu.sh`、`kernel/tests/matrix.py`：`ksuota.ko` 的两阶段保护/重定向 QEMU 测试，详见 [`kernel/README.md`](kernel/README.md)。

## 参考

- 仓库根目录 [`README_zh.md`](../../../../../../README_zh.md) 与 Wiki：BDS 安装、`ablrepo` 降级和回锁说明。
- [`kernel/README.md`](kernel/README.md)：`ksuota.ko` 的参数、两阶段流程、限制与测试记录。

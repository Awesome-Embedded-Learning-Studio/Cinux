# 用 LightRoot 制作 Cinux 开发卷

Cinux 的开发卷由 [lightroot](../../../third_party/lightroot) 制作。lightroot 只带通用部分：Bootlin 工具链配方、BusyBox 1.38.0 及其补丁、ext2 的写入与校验。其余都在 `user/rootfs/` 下，由 Cinux 自己维护：

| 路径 | 内容 |
|---|---|
| [lightroot/](.) | 两种架构的配置模板、共用的骨架和布局表、钩子、构建入口 |
| [busybox.config](../busybox.config) | 两种架构共用的 BusyBox 配置 |
| [overlay/](../overlay/) | inittab、桌面脚本、profile 和 resolv.conf，合入开发卷 |
| [prepare.py](../prepare.py) | 开发层生成器：宿主工具链、源码树、桌面程序 |
| [ecotest.c](../ecotest.c) | guest 测试用的程序 |

开发卷使用空密码和 setuid BusyBox，只适合隔离测试。

## 构建

在 Cinux 根目录运行。lightroot 从子模块 `third_party/lightroot` 构建，版本由 gitlink 固定，先 `git submodule update --init --recursive`。

```sh
cmake -S . -B build -G Ninja
cmake --build build --target run
```

`run` 和 `run_gui` 发现缺卷时先构建 `lightroot_rootfs`。只出卷用 `cmake --build build --target lightroot_rootfs`。

ARM 内核沿用 Cinux 的交叉编译器。Vesper 桌面另需 GCC 14 或更新的 Arm GNU Linux 工具链。把 `arm-none-linux-gnueabihf-g++` 放进 PATH，或者将环境变量 `CINUX_ARM_TOOLCHAIN` 指向包含 `bin` 的工具链根目录。构建和运行测试的终端都要能找到它。

```sh
cmake -S . -B build-armv7 -G Ninja -DCINUX_ARCHITECTURE=armv7
cmake --build build-armv7 --target test_arm
ctest --test-dir build-armv7 -j1 --output-on-failure
```

`test_arm` 只准备内核、设备树和 SD 卡。CTest 检查启动、登录身份、桌面及键盘。交互启动时可以指定自己的盘：x86_64 用 `CINUX_QEMU_ROOTFS`，ARM 用 `CINUX_ARM_ROOTFS`，后者要给整张 SD 卡。

试用尚未进入子模块的 lightroot 版本时，用 `-DCINUX_LIGHTROOT=<检出目录>` 指过去，两个架构共用那一份，不要复制进子模块。

## 产物与配置

- `boot/native-build.ext2` 是开发卷。x86_64 是 1536 MiB 的裸卷，直接挂载。armv7 是整张 SD 卡，其中 2047 MiB 的卷从扇区 2048 开始，按 [SD 卡布局](../../../scripts/create/meta/cinux-sdcard-armv7.json) 组装，裸分区 `boot/armv7-partition.ext2` 只是中间产物。
- 构建目录中的 `lightroot/<架构>.toml` 使用绝对路径。两份模板共用 [layout.toml](layout.toml) 中的目录、链接、设备节点和权限。ARM 额外生成 `lightroot/busybox-armv7.config`，把 Cortex-A7 参数和 `-Wl,-Ttext-segment=0x40010000` 写进副本，不改公共工具链或原始 BusyBox 配置。
- `~/.cache/cinux/lightroot/<构建目录名>/<架构>/` 保留 `rootfs.tar`、`rootfs.ext2`、`verify.json` 和 `build.json`。可用 `CINUX_LIGHTROOT_OUT_DIR` 指定源码目录和构建目录以外的专用目录，lightroot 的暂存目录建在产物目录旁边，不能落在这两棵树里面。只替换已知产物，生成失败时保留原卷。
- 首次编译 lightroot 需要系统的 libarchive、libcurl、libelf 和 OpenSSL 开发包，头文件依赖由它自己下载。Bootlin 工具链归档缓存在 `.cache/rootfs/toolchains/bootlin`，BusyBox 归档在 `.cache/rootfs`，lightroot 的下载缓存在 `.cache/rootfs/lightroot`。

## 测试怎么用这张卷

guest 测试用内核专用的启动镜像加这张卷，卷挂在备用的硬盘座上，参数来自 `qemu-device-args.txt`。需要根 shell、fstab 或测试程序的测试由 [test/guest_volume.py](../../../test/guest_volume.py) 拷一份卷再注入，开发卷本身保持干净。

## 更换开发层生成器

`-DCINUX_OVERLAY_GENERATOR=/绝对路径/prepare.py` 指定可信脚本，默认是 `user/rootfs/prepare.py`。`-DCINUX_OVERLAY_OUTPUT=overlay` 指定脚本实际输出的相对目录。该参数告诉钩子到哪里读取结果，不会改变脚本自身的行为。

[钩子](hooks/overlay.py) 把 `CINUX_BUILD` 下声明的输出位置映射到独立临时目录，在那里调用 `python3 -IB <生成器> --overlay-only --arch <架构> --build-dir <临时目录>`。x86_64 复制编译工具和桌面，ARM 只复制交叉编译的桌面。源码、默认配置与种子文件仍由生成器准备。两种架构均不删除原构建目录中的开发层。

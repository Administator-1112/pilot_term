> ## ⚠️ 已废弃（Deprecated）
>
> 本模块已被 Pilot 官方的 **[Sony Debug Bridge (`pilot_sdb`)](https://github.com/Himpq/Pilot/tree/main/modules/sdb)** 取代，**不再维护**。
>
> `pilot_sdb` 通过 Wi-Fi 暴露 TCP 5555 端口，客户端 `tools/sdb.py` 提供 `ping` / `shell "<cmd>"` / `pull sd:/...` / `push <本地> sd:/...` 四个操作 —— 服务端实际实现的协议就是 `PING` / `SHELL <cmd>` / `GET <path>` / `PUT <path> <size>` 四条命令。它**不需要拔卡**、**不需要把命令写进文本文件**、也**不需要等 1 秒轮询**：连上就在那儿，用完就走。本模块设计的初衷（给相机一个可操作的终端）在这三点上都被更彻底地解决了。
>
> `pilot_sdb` 的已知副作用是**关机时会崩溃重启一次**（它会起 `wpa_supplicant`/`dhcpcd` 在原生关机流程之外），调试完请在 `modules.json` 里移除。另外 5555 是**无认证明文**端口，只能在内网用。
>
> 本仓库保留作为存档：它的 `cpmem` / `cpwatch` 两个命令仍然是最省事的 CP 内存探针（写入 `command.txt` → 插卡 → 读 `output.txt`），不方便开 Wi-Fi 的场合仍然可用。**但不建议新用户使用。**
>
> 顺带说明：当初写这个模块时我们没注意到 `modules/sdb` 已经在仓库里（`1893290` 加入，`d1ec2d2` 才补了 `module.json`；此后一直**没有发 Release、没有预编译 `.so`**，所以在 Release 页面里根本看不到它），于是从零造了一个只能用「拔卡写文本文件」交互的终端，绕了一大圈。教训是——**先把 `modules/` 目录从头到尾读一遍，包括那些没有 Release 的，再动手造轮子。**

# pilot_term — 相机端命令行控制台

[Pilot](https://github.com/Himpq/Pilot) 框架的一个模块，给 Sony ILCE-6700 提供"能用命令操作相机"的终端。

相机没有键盘，所以输入通道是 **SD 卡上的文本文件**：

```
<卡>:/pilot/modules/pilot_term/command.txt   ← 你在电脑上写命令
<卡>:/pilot/modules/pilot_term/output.txt    ← 相机会把结果写回这里
<卡>:/pilot/modules/pilot_term/history.log   ← 历史记录（带 UTC 时间戳）
<卡>:/pilot/modules/pilot_term/config.txt    ← 设置（key=value）
```

工作流程：拔卡插电脑 → 用记事本写 `command.txt` → 把卡插回相机 → 相机 1 秒内自动执行 → 再拔卡回电脑看 `output.txt`。

也可以在相机菜单里手动触发 `Pilot → pilot_term → Run command.txt`（不依赖轮询，立刻执行）。

在 Windows 上实测：`pilot_term 0.1.1`，相机固件 2.00，内核 `Linux 4.9.337-scel+`。

---

## 为什么需要它

Pilot 的模块跑在相机的应用处理器（AP）上，但相机没有 shell、没有 SSH、没有调试口。想看一眼 `/proc/meminfo`、想 dump 一段 CP 内存、想确认某个文件在不在，常规手段只有"改代码 → 重编 → 换卡 → 冷启动"。

`pilot_term` 把这些变成一个文本文件：**写一行命令，插卡，读结果**。它是我在逆向连拍缓冲、核对 CP 遥测布局时写出来的工具，现在它的 `cpmem` / `cpwatch` 也是其他人复现 CP 侧实验的最低成本入口。

> **更正（2026-12-07，写在已废弃之后）**
>
> 上面「为什么需要它」里说「相机没有 shell、没有 SSH、没有调试口」—— **这句话是错的**。
>
> 相机当然没有 SSH，但 Pilot 仓库里的 `modules/sdb` 早就提供了等价的远程调试通道：Wi-Fi 起来后 TCP 5555 上跑着 `SHELL` / `GET` / `PUT` / `PING`。当初写本模块时我们把「Pilot 框架没有调试接口」当成了前提，**没有先把 `modules/` 目录读一遍**，于是照着「没有 shell」这个错误前提造了个替代品。
>
> 具体错在哪：
>
> 1. **没看全仓库**。`modules/` 下有 8 个模块目录（`6k`、`desqueeze`、`menu_ui`、`pilot_canvas`、`pplut_still`、`sdb`、`shutter_angle`、`video_modes`），我们只读了 `pilot_canvas`、`menu_ui`、`video_modes`，跳过了 `sdb`、`pplut_still`、`shutter_angle` 这些没有预编译 `.so` 的。
> 2. **把「没发 Release」当成了「不存在」**。`sdb` 没有预编译 `.so`，Release 页面里看不见，我们就没有去看源码。
> 3. **假设代替验证**。写代码前没有花 5 分钟确认「Pilot 到底有没有现成的调试通道」，直接进了实现。
>
> 结果：一个 74 KB 的模块、七个 `.c` 文件、两轮交叉工具链折腾、无数次的「拔卡 → 电脑 → 写文件 → 插卡 → 冷启动（取电池 5 秒）→ 再拔卡 → 看输出」—— 而 `sdb` 只要开机连上 Wi-Fi 就能 `shell "cat /proc/meminfo"`。
>
> **这个模块的正面价值**只剩两个：`cpmem` / `cpwatch` 两个 CP 内存探针命令（`sdb` 的 `SHELL` 跑在 AP 侧，访问 CP 内存需要 Pilot API 的 `cp_mem`，`sdb` 没有暴露），以及一个反例。

---

## 菜单项

| 菜单 | 作用 |
|---|---|
| `Status` | 显示当前引擎、auto run、已执行次数 |
| `Run command.txt` | 立即执行一次 command.txt |
| `Show output.txt` | 把 output.txt 内容送到 Live View（限 158 字节） |
| `Clear output.txt` | 清空输出文件 |
| `Builtin help` | 显示内置命令列表到 Live View |
| `Auto run (1s poll)` | 是否每 1 秒检查 command.txt 变化（默认开） |
| `Engine` | `Builtin`（安全）/ `External`（fork + `/bin/sh`） |
| `Unsafe exec` | 外部引擎的安全锁（默认关） |
| `Echo to Live View` | 执行后把输出首行投到 Live View |

---

## 内置命令（Engine = Builtin）

全部在模块进程内执行，**不 fork**，只读 `/proc`、`/sys`、根文件系统。

| 命令 | 说明 |
|---|---|
| `help` | 命令列表 |
| `ver` | pilot_term 版本 + 构建时间 + `PILOT_VERSION_STRING` + `/proc/version` |
| `date` | UTC + 本地时间 |
| `uname` | osrelease / ostype / hostname |
| `uptime` | 开机时长 + loadavg |
| `ps` | 进程列表（pid / ppid / comm） |
| `free` | `/proc/meminfo` 摘要 |
| `df` | `statvfs` 各挂载点 |
| `mount` | `/proc/mounts` |
| `ls <path>` | 目录列表（`d`/`l`/`-`/`o` 类型前缀） |
| `cat <path>` | 显示文件（循环读到 EOF，最多 4096 字节） |
| `hex <path> [off] [len]` | 十六进制转储（≤512 字节，16 字节一行 + ASCII） |
| `stat <path>` | 文件模式 / 大小 / 链接数 / mtime |
| `echo <text>` | 原样回显 |
| `sleep <ms>` | 等待（≤10000 ms） |
| `mem <hex-addr> <len>` | 读 AP 内存（走 `PilotApi.memory_read`，≤256 字节） |
| **`cpmem <hex-cp-addr> <len>`** | **读 CP 内存**（走 `PilotApi.cp_mem->read`，≤512 字节） |
| **`cpwatch <hex-cp-addr> <len> <interval_ms> [count]`** | **按间隔采样 CP 内存并只输出变化字节**（diff 格式，≤256 字节） |
| **`watch <path> [interval_ms] [count]`** | 按间隔 `stat` 一个文件，输出 `size=` / `delta=` / `rate=`（POSIX 路径） |
| `log <text>` | 往 `history.log` 追加一行 |

示例（`command.txt` 内容）：

```
ps
```

```
ls /tmp/jiritsu
```

```
mem 0x4489500 64
```

```
hex /lib/appFw.so 0x1769dc0 32
```

```
cpmem 0x011C6964 64
```

```
cpwatch 0x011C6A4C 104 500 60
```

`cpwatch` 的输出是差分的，只打印变化的字节：

```
base 00:00:09 ...
s1 00:00:10 @5f=01 @62=00
s2 00:00:11 (same)
```

这比每次 dump 全量省卡、也更容易看出"到底哪个地址在动"。

---

## 外部命令（Engine = External + Unsafe = on）

内置命令不够用时，可切到外部引擎，此时命令交给 `fork()` 出来的 `/bin/sh -c` 执行，能拿到相机的 shell、`grep`、`cp` 等工具。

```
ls -la /tmp/jiritsu
```

```
grep -i pilot /proc/self/maps
```

限制：

- 5 秒超时，超时会被 `SIGKILL` 并标记 `[timeout after N ms, killed]`
- **只在菜单手动触发时可用**，auto run 轮询只跑内置命令（避免拖慢轮询节奏）
- 输出上限 64 KiB
- `Unsafe exec` 默认关闭，需要用户显式打开

---

## 安全边界

- 内置命令只读，唯一写操作是 `log` 追加 `history.log`
- `mem` / `cpmem` 只能读；写入需要的是 `PilotApi.memory_patch` / `cp_mem->patch`，本模块**不暴露**任何写接口
- 外部引擎默认关闭，且需要第二个开关才能打开
- 任何命令都限制在 5 秒内，不会永久卡住相机
- `history.log` 超过 512 KiB 自动清空

---

## 编译

### 前置

- AArch64 交叉工具链（`aarch64-linux-gnu-gcc`）
- 相机 sysroot（Pilot 仓库的 `modules/video_modes/build.sh` 里有相同的变量约定）

```bash
export PILOT_A6700_SYSROOT=/path/to/a6700-sysroot
export AARCH64_CC=aarch64-linux-gnu-gcc-11
./build.sh
```

产物 `pilot_term.so` 的导出符号必须只有 `pilot_module_init` —— 这一点由 `build.sh` 里的 `readelf` 检查强制保证（Pilot 用 `RTLD_GLOBAL` 加载多个模块，同名导出符号会互相绑定）。

宿主机语法检查（不需要交叉工具链）：

```bash
./sync_and_check.sh   # 把源码 + 上游头文件镜像到 /tmp/ptree，用 gcc -fsyntax-only 检查
./link_check.sh       # 链成 x86-64 .so，检查导出/未定义符号
```

### ⚠️ 两个必踩的坑（我踩过）

**坑 1：`__isoc23_*` 未定义符号。**

相机固件是 2025-05 用 gcc 6.4.0 / glibc 2.31 构建的。如果你的交叉工具链较新（gcc 13+）且编译时定义了 `_GNU_SOURCE`，那么 `sscanf` / `strtoul` / `strtol` / `execvpe` 会被编译成 `__isoc23_sscanf` / `__isoc23_strtoul` 等符号，而相机上**没有这些符号**，`dlopen` 直接失败：

```
name=pilot_term.so Pilot module dlopen failed
error=... undefined symbol: __isoc23_sscanf
```

`-D__GLIBC_USE_ISOC23=0` **不管用** —— `features.h:159` 有 `#undef __GLIBC_USE_ISOC23`，会把你命令行的定义抹掉。

本模块的解法是**完全不用这些函数**：`term_builtin.c` 里所有数字解析都换成了手写的 `parse_ulong()` / `parse_nums()`，`term_exec.c` 里用 `execve` 手工遍历 PATH 代替 `execvpe`。

**坑 2：工具链忽略 `--sysroot`。**

某些发行版打包的 `aarch64-linux-gnu-gcc` 把默认 sysroot（现代 glibc）的 include 路径**硬编码**进了搜索列表，`--sysroot` 只影响链接库不影响头文件。结果：你用了老 glibc 的 sysroot，链接也通过了，但头文件用的是新的，于是又撞回坑 1。

解法：显式把老 sysroot 的 include 目录前置：

```bash
-isystem /path/to/old-sysroot/usr/aarch64-linux-gnu/include
```

`build_aarch64_old.sh` 就是按这种方式写的（它用 Ubuntu focal 的 glibc 2.31 sysroot）。

**坑 3：`lstat` / `GLIBC_2.34`。**

现代 sysroot 下 `lstat` 是个带 `GLIBC_2.33/2.34` 版本标签的真实符号；相机 glibc 2.31 里 `lstat` 只是 `__lxstat64` 的宏。若遇到

```
version `GLIBC_2.34' not found (required by pilot_term.so)
```

本模块的做法是显式调用老符号：

```c
extern int __lxstat64(int ver, const char *path, struct stat64 *st);
#define PT_LSTAT(p, sb) __lxstat64(1, (p), (sb))
```

配合 `-D_FILE_OFFSET_BITS=64`，编出来的 `.so` **GLIBC 依赖只有 2.17**，在相机上正常加载。

---

## 下载预编译模块

不想自己配工具链的话，直接下 Release 里的 `pilot_term.so`：

<https://github.com/Administator-1112/pilot_term/releases/latest>

| 项目 | 值 |
|---|---|
| 文件 | `pilot_term.so` |
| 大小 | 74,056 字节 |
| SHA-256 | `ef66054ba1d7ac03646480e7e509a900a3f6fee3fca3aca04041d2299f020d9f` |
| 相机端依赖 | 仅 `GLIBC_2.17`（相机 kernel `4.9.337-scel+`） |
| 实测环境 | ILCE-6700 固件 2.00 + Pilot v0.2.1 |

## 安装

1. 把 `pilot_term.so` 拷贝到 `<卡>:/pilot/`
2. 编辑 `<卡>:/pilot/modules.json`

   **这个文件只接受裸字符串数组**（下面会踩坑说明）：

   ```json
   {"modules":["pilot_menu_ui.so","pilot_video_modes.so","pilot_canvas.so","pilot_term.so"]}
   ```

3. 相机关机 → 拔 USB → **取电池 ≥5 秒** → 装回 → 开机

   必须冷启动：Pilot 的钩子只在 `post_fsys_mount` 时触发，普通关机会走休眠快照，钩子不会重跑。

4. 菜单里出现 `pilot_term` 即加载成功；也可以看 `module.log`

---

## 已知问题 / 踩坑记录

### `modules.json` 只接受裸字符串数组

这是上游**文档与代码不一致**的地方：`modules/pilot_canvas/modules.example.json` 和 `modules/desqueeze/modules.example.json` 给的是对象写法

```json
{"modules":{"pilot_menu_ui.so":true,"pilot_canvas.so":true}}
```

但 `patch/pilot_modules.c` 里的 `parse_modules_json()` 是个手写状态机，**遇到 `{` 直接 return 0 拒绝整个文件**。写成对象会得到：

```
Pilot modules.json rejected; optional features disabled
```

然后**所有模块一起消失**（不只是新加的那个）。正确写法是裸字符串数组。

### FUSE 隔离会连锁

如果某个 `.so` 的 `dlopen` 失败，`fuse.log` 会留下 `PILOT_FUSE state=ARMED`；下一次启动时若 package hash 未变，模块加载器判定为 `TRIPPED` 并**隔离整个包**。清掉 `fuse.log`（或换一个新的 `.so` 让 hash 变化）即可恢复。

### 卡上路径不是 POSIX 路径

SD 卡由固件私有 FUSE 层管理，逻辑驱动器名是 `A:`。所以：

- `PilotFileApi` 用的是 `<盘符>:/pilot/...` 这种格式，不是 `/tmp_wbshd/...`
- `ls /tmp_wbshd/pilot/modules/pilot_term` 会返回 `No such file or directory`（`/tmp_wbshd` 只是 rootfs 上的普通目录）
- `stat /DCIM` 返回 `Invalid argument`

内置的 `ls` / `cat` / `hex` / `stat` 用的是 POSIX 接口，**对卡上文件无效**，只能看根文件系统。

### `/proc/self/mounts` 里没有 SD 卡

相机上 SD 卡**不注册为内核块设备**：`ls /dev` 里只有 `nflasha*`（eMMC 分区）和 `ram*` / `loop*`，没有 `mmcblk*` / `sd*`；`/proc/diskstats` 也只有全零的 `ram*` 条目。所以任何通过 `/proc/diskstats` 算卡读写的思路在 A6700 上都不成立。

### `/proc/slabinfo` 存在但内容不公开

相机上的 `/proc/slabinfo` 需要 `CONFIG_SLUB_DEBUG` 才能无特权读取。实测本模块读到的是权限错误，所以 slab 占用无法在 AP 侧观测。

### `/sys/class/thermal` 不存在

AP 侧没有温度节点。要读温度只能走 CP 遥测块（`0x011C6964`），这也是 `pilot_canvas` 的做法。

---

## 许可证

GPL-3.0-only（见 `LICENSE`）。

本模块通过 Pilot 的公共 ABI（`patch/pilot.h`）与框架交互，属于上游 `LICENSE` 中 **Module ABI Exception** 覆盖的范围，本可按任意条款分发；这里选择与上游一致的 GPL-3.0-only。

> **作者的立场**：虽然 GPL-3.0 本身允许商业使用，但本项目是个人在业余时间逆向相机固件的产物，作者不从中获利，也恳请商业用户使用前先联系作者。任何二次分发请保留 GPL-3.0 许可与全部源码。

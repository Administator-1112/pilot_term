# Contributing / Development notes

## 目录结构

```
pilot_term.c      模块入口：pilot_module_init()
term.h            公共宏、结构体、跨文件声明
term_export.h     PT_INTERNAL（-fvisibility=hidden 下的内部可见性）
term_core.c       命令分发、config.txt 读写、argv 拆分
term_files.c      PilotFileApi 封装（SD 卡读写，走 <drive>:/pilot/... 逻辑路径）
term_builtin.c    内置命令实现（只读 /proc、/sys、rootfs；+ cpmem/cpwatch/watch）
term_exec.c       外部引擎（fork + /bin/sh -c + 超时 + SIGKILL）
term_ui.c         MenuUI 选项注册 + Live View 提示
term_worker.c     auto-run 轮询线程（1 s 间隔，只在内容变化时执行）
module.json       模块元数据
```

## 依赖的上游头文件

- `patch/pilot.h`：`PilotApi`、`PilotFileApi`、`PilotCpMemApi`、`PilotStatus`、`PILOT_ABI_VERSION`
- `sdk/pilot_mod_util.h`：`pm_emit_log()`

两者从 [Himpq/Pilot](https://github.com/Himpq/Pilot) 的 `main` 分支取用。`build.sh` 里的 `-I` 指向本地克隆的 Pilot 仓库。

构建脚本假设源码位于 `<pilot-repo>/modules/pilot_term/`（与上游 `modules/video_modes/build.sh` 的布局一致）。如果你想在仓库外单独编译，需要手动改 `build.sh` 里的 `-I` 路径。

## 为什么所有字符串解析都是手写的

见 README 的「坑 1」。总结：相机的 glibc 2.31 上没有 `__isoc23_*` 符号，而 gcc 13+ 在 `_GNU_SOURCE` 下会把 `sscanf`/`strtoul`/`strtol` 编译成对这些符号的引用。

代码里因此：

- 不用 `sscanf` → `term_builtin.c` 里的 `parse_nums()` / `parse_ulong()` / `cmd_ps` 的 stat 解析都是手写
- 不用 `strtoul` → 同上
- 不用 `execvpe` → `term_exec.c` 的 `exec_with_path()`

**新增命令时请遵守这条约束。** 宿主机上编译通过不代表相机上能加载；`./verify_symbols.sh` 会检查 `.so` 的未定义符号里有没有 `__isoc23_*`。

## 验证流程

```bash
# 1. 宿主机语法检查（快，几秒）
./sync_and_check.sh

# 2. 宿主机链接检查（导出符号是否只有 pilot_module_init）
./link_check.sh

# 3. 交叉编译（需要工具链 + sysroot）
./build.sh

# 4. 检查 .so 的 GLIBC 版本上限、TEXTREL、导出符号
./verify_symbols.sh pilot_term.so
```

第 4 步的期望输出：GLIBC 最高版本 ≤ 2.17、无 `TEXTREL`、动态符号表里只有 `pilot_module_init` 一个 GLOBAL DEFINED。

## 实机调试

1. 部署 `.so` + `modules.json`，冷启动（取电池 ≥5 秒）
2. 看 `<卡>:/pilot/log.txt` 里的加载记录：

```
Pilot modules.json loaded count=N
name=pilot_term.so Pilot module loading index=N/N
PILOT_UI_OPT_REG mod=pilot_term count=9
pilot_term 0.1.1 started (auto_run=1 engine=0 unsafe=0)
name=pilot_term.so Pilot module initialized index=N/N status=0
```

3. 如果 `status` 不是 0 或出现 `dlopen failed`，看 `error=` 后面的内容：
   - `version 'GLIBC_2.xx' not found` → 见 README 的坑 3
   - `undefined symbol: __isoc23_*` → 见 README 的坑 1
4. 如果整个包被隔离（`PILOT_FUSE state=TRIPPED`），清掉 `<卡>:/pilot/fuse.log`
5. 起来之后：写 `command.txt` → 等 1 秒 → 读 `output.txt`

## 提交前检查

- [ ] `./sync_and_check.sh` 通过（`-Wall -Wextra -Werror`）
- [ ] `./verify_symbols.sh` 报 GLIBC ≤ 2.17、无 TEXTREL
- [ ] 新增命令已加进 `term_builtin.c` 的命令表与 `cmd_help` 的列表
- [ ] 新增命令的缓冲长度没有超过 `PT_OUTPUT_MAX`（64 KiB）
- [ ] `module.log` 里没有出现新的警告

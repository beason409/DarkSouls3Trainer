# 开发工具 / Development tools

本项目用 **C++20、x64 汇编和 Win32** 开发。在 Windows 10/11 x64 上，构建只需要 PowerShell 和 Zig 0.15.2。只想运行修改器的玩家可以直接[下载正式版](https://github.com/beason409/DarkSouls3Trainer/releases)。

## 从源码开始

在项目根目录打开 PowerShell。如果已有 Zig 0.15.2，可以跳过第一行。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build.ps1 -DebugBuild -RunChecks
```

第一行从 Zig 官网下载 Windows x64 压缩包，按 [Zig.psd1](Zig.psd1) 中的 SHA-256 核对文件，再解压到 `artifacts/toolchain/`。重复运行会复用已安装的版本。脚本不改系统 PATH，构建时也不会自动下载工具。校验值可在 [Zig 官方版本索引](https://ziglang.org/download/index.json) 的 `0.15.2 → x86_64-windows` 中核对。

离线安装时，将[官方 ZIP](https://ziglang.org/download/0.15.2/zig-x86_64-windows-0.15.2.zip) 放在项目外的目录，再把路径传给 `-ArchivePath`。例如压缩包在项目的上一级目录时，可以运行以下命令。

```powershell
./dev-tools/Install-Zig.ps1 -ArchivePath ../zig-x86_64-windows-0.15.2.zip
```

[编译器查找脚本](Resolve-Zig.ps1) 依次使用 `-ZigPath`、环境变量 `DS3_TRAINER_ZIG`、本项目安装的 Zig 和 PATH。指定的版本不匹配时，脚本会提示修正。使用其他目录时，给环境检查和构建命令传入同一个 `-ZigPath`，指向 `zig.exe`。

## 工具和用途

| 工具 | 用途 | 何时需要 |
| --- | --- | --- |
| [Zig 0.15.2](https://ziglang.org/download/) | `zig c++` 编译 C++20 和汇编，链接 Windows x64 程序。 `zig rc` 编译图标、清单和版本资源 | 构建必需，版本固定 |
| Windows PowerShell 5.1 或 [PowerShell 7](https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-windows) | 运行安装、构建、测试和统计脚本 | 构建必需，任选其一 |
| [VS Code](https://code.visualstudio.com/download) 和 [Microsoft C/C++](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools) | 使用 `cppvsdbg`、断点和 PDB 调试符号 | F5 调试 |
| [Git for Windows](https://git-scm.com/install/windows) | 版本管理、暂存检查和推送前检查 | 参与开发和上传 |
| [Inkscape](https://inkscape.org/release/1.4.4/windows/) | 编辑 SVG，导出多尺寸 ICO | 更新图标 |
| [Python 3](https://www.python.org/downloads/windows/) 和 [Capstone](https://www.capstone-engine.org/) | 开发时用 Python 整理目录和诊断数据，用 Capstone 辅助核对 x64 指令 | 本地分析，构建和运行均不依赖 |

程序直接使用 Windows 的 Win32 窗口、公共控件和 GDI 绘图。拼音检索调用 Windows 10 1903 及更新版本提供的 ICU。编译使用 Zig 自带的头文件和库。

## 调试与验证

| 目标 | 在项目根目录执行 |
| --- | --- |
| 检查工具、项目文件和可选物品目录 | [`./dev-tools/Test-Environment.ps1`](Test-Environment.ps1) |
| 编译调试版并运行六组检查 | `./tools/Build.ps1 -DebugBuild -RunChecks` |
| 检查通过后正常关闭旧调试窗口，启动新窗口 | `./tools/Build.ps1 -DebugBuild -RunChecks -LaunchDebug` |
| 生成优化构建及第三方许可文件 | `./tools/Build.ps1 -RunChecks` |
| 检查待上传文件 | [上传检查流程](../PUBLISHING.md) |

[构建脚本](../tools/Build.ps1) 的六组检查覆盖开关恢复、无敌模式、动作速度、目录搜索、肢体动作和背包出售，使用模拟数据，无需启动游戏。调试版 EXE 和 PDB 位于 `artifacts/debug/win-x64/`。

在 VS Code 中打开仓库根目录，安装 Microsoft C/C++ 扩展，按 **F5**。[编译任务](../.vscode/tasks.json) 调用 Windows PowerShell 编译调试版，[启动配置](../.vscode/launch.json) 随后打开调试器。若调试版正在运行，先正常关闭旧窗口，或使用上表的 `-LaunchDebug` 命令自动换窗。

普通物品名称来自本机的 [`assets/items.tsv`](../assets/items-source.md)。公开源码不带这份游戏数据。缺少它时仍可编译、测试和打开窗口，物品添加页提供内置的肢体动作。

## 图标和性能统计

[导出图标](Export-Icon.ps1) 用 Inkscape 将 [App.svg](../assets/App.svg) 渲染成 16、24、32、48、64、128、256 像素的七张图片，合并到 `artifacts/icon/App.ico`。预览不会覆盖 [应用图标](../assets/App.ico)。如果 `inkscape.com` 不在 PATH 中，用 `-InkscapePath` 指定该文件。

```powershell
./dev-tools/Export-Icon.ps1
```

要测量物品页性能，在启动调试版前指定记录文件。正常关闭窗口后再运行[统计脚本](../tools/SummarizeItemTiming.ps1)，查看各阶段样本数、中位数和 P95。

```powershell
$env:DS3_ITEM_TIMING_FILE = Join-Path $PWD 'artifacts/item-timing.tsv'
./tools/Build.ps1 -DebugBuild -LaunchDebug
# Close the debug window normally before continuing.
./tools/SummarizeItemTiming.ps1 -Path $env:DS3_ITEM_TIMING_FILE
Remove-Item Env:DS3_ITEM_TIMING_FILE
```

## English quick start

On Windows x64, run the three commands at the top from the repository root in Windows PowerShell 5.1 or PowerShell 7. The installer verifies the official Zig 0.15.2 ZIP and stores the compiler under `artifacts/toolchain/`. Add `-LaunchDebug` to the debug build command to open the trainer after the six checks pass. For F5 debugging, open the repository in VS Code and install Microsoft C/C++. The public source builds without the optional local item catalog. In that case, Add Items lists the built-in gestures.

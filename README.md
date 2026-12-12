# 黑暗之魂 III 修改器 - Beason | Dark Souls III Trainer

Steam《黑暗之魂 III》的离线单人修改器。可调整战斗、角色属性和动作速度，添加物品并查看收集成就的进度。支持 Steam 1.15.2（Build 10167187）、Windows 10/11 x64、简体中文和英文。

> [!WARNING]
> 请不要在联机模式下使用，可能导致游戏崩溃。
>
> Do not use in online mode. Online use may crash the game.

[下载正式版 1.1 / Download v1.1](https://github.com/beason409/DarkSouls3Trainer/releases/latest) · [从源码构建 / Build from source](#开发工具与构建--development-tools--build)

## 1.1 界面预览 / v1.1 screenshots

<table>
  <tr><th>简体中文</th><th>English</th></tr>
  <tr>
    <td><a href="docs/images/combat-zh-CN.jpg"><img src="docs/images/combat-zh-CN.jpg" width="400" alt="简体中文生存与战斗页面"></a></td>
    <td><a href="docs/images/combat-en.jpg"><img src="docs/images/combat-en.jpg" width="400" alt="Survival &amp; Combat in English"></a></td>
  </tr>
</table>

<details>
<summary>更多界面 / More screens</summary>

<table>
  <tr><th>简体中文</th><th>English</th></tr>
  <tr><th colspan="2">资源与传送 / Resources &amp; Travel</th></tr>
  <tr>
    <td><a href="docs/images/resources-zh-CN.jpg"><img src="docs/images/resources-zh-CN.jpg" width="400" alt="简体中文资源与传送页面"></a></td>
    <td><a href="docs/images/resources-en.jpg"><img src="docs/images/resources-en.jpg" width="400" alt="Resources &amp; Travel in English"></a></td>
  </tr>
  <tr><th colspan="2">角色属性 / Attributes</th></tr>
  <tr>
    <td><a href="docs/images/attributes-zh-CN.jpg"><img src="docs/images/attributes-zh-CN.jpg" width="400" alt="简体中文角色属性页面"></a></td>
    <td><a href="docs/images/attributes-en.jpg"><img src="docs/images/attributes-en.jpg" width="400" alt="Character attributes in English"></a></td>
  </tr>
  <tr><th colspan="2">物品添加 / Add Items</th></tr>
  <tr>
    <td><a href="docs/images/items-zh-CN.jpg"><img src="docs/images/items-zh-CN.jpg" width="400" alt="简体中文物品添加页面"></a></td>
    <td><a href="docs/images/items-en.jpg"><img src="docs/images/items-en.jpg" width="400" alt="Item addition in English"></a></td>
  </tr>
</table>

</details>

## 快速开始

1. 在游戏中选择「系统 → 网络设置 → 启动设置 → 离线启动」，重启游戏并载入角色。
2. 解压 Windows x64 压缩包，双击 `DarkSouls3Trainer-Beason.exe`。连接后点击「启用离线修改」。

点击功能旁的按键可以重新绑定快捷键，点击右上角的语言按钮可以切换中英文。

## 功能

| 页面 | 正式版 1.1 |
| --- | --- |
| 生存与战斗 | 无限生命、专注和体力，负重清零，无限装备耐久，一击必杀，免疫异常状态与地形影响，敌人保持待机 |
| 资源与传送 | 物品不减，普通掉落必出，无限魂与加魂，死亡不掉魂，保存位置、传送与撤销，角色动作速度 |
| 角色属性 | 直接编辑九项基础属性，同步角色等级，属性加点与起始等级重置 |
| 物品添加 | 按中英文名称或编号搜索，按类别筛选，根据随身背包和库存箱的变化报告添加数量 |
| 收集成就 | 查看戒指、魔法、咒术、奇迹、肢体动作与质变的进度和缺项，可切换查看完整清单 |

「收集成就」在载入角色后自动刷新。戒指和三类法术按随身背包和库存箱统计，动作和质变按游戏记录统计。 [Steam 成就](https://steamcommunity.com/stats/374320/achievements/?l=schinese) · [本体收集清单](https://zkjellberg.github.io/dark-souls-3-cheat-sheet/)

### GitHub 源码版

- **无敌模式**拦截打向当前角色的外来命中，并启用生命、体力、异常状态和地形保护。
- **物品搜索**支持中英文名称、类别名和编号。Windows 10 1903 及更新版本还支持全拼、拼音片段和拼音首字母。
- **批量补齐收集缺项**支持一次提交多个条目。动作逐条解锁并显示游戏内获得提示，集齐 33 个动作后可同步动作成就记录。质变仍需用相应宝石在铁匠处完成。
- **背包管理**可按商店单价批量出售随身背包里的重复装备，按质变和强化等级分别统计。至少保留一件同款和所有已装备的物品，可选择纳入稀有武器。消耗品可查看。

<details>
<summary>开发中的更新 / In development</summary>

- 打开修改器时默认启用，离线角色就绪后应用预选功能。玩家手动关闭后，本次运行期间重新读档或重启游戏会继续保持关闭。重新打开修改器时，总开关默认开启。
- 背包管理增加按类别批量选择，可出售符合条件的重复道具（含消耗品）。仍会保留至少一件同款，并在出售后核对实际数量与魂数。

- Enable offline mods on startup and apply selected features when the character is ready. Disabling mods keeps them off throughout that trainer session, including after a reload or game restart.
- Select sellable duplicates by category, including eligible consumables. Keep at least one of each item and verify the inventory and soul balance after selling.

</details>

## English

Dark Souls III Trainer supports Steam 1.15.2 (Build 10167187) on Windows 10/11 x64. Start the game in offline mode and load a character. Extract and run `DarkSouls3Trainer-Beason.exe`, then click **Enable Offline Mods**. Use the language button to switch between English and Simplified Chinese. Click a hotkey label to change the binding.

**Release 1.1** includes combat and resource options, attribute editing, item grants, and a checklist for the game's collection achievements. The **GitHub source build** adds God Mode, bilingual and pinyin search, batch collection grants, gesture unlock and achievement sync, and reviewable sales of surplus equipment at merchant prices. [Download v1.1](https://github.com/beason409/DarkSouls3Trainer/releases/latest)

## 开发工具与构建 / Development tools & build

修改器使用 **C++20、x64 汇编和 Win32** 开发。命令行构建需要 **Zig 0.15.2** 和 **Windows PowerShell 5.1 或 PowerShell 7**。VS Code 配合 Microsoft C/C++ 扩展可按 F5 调试，Inkscape 用于导出图标，Git 用于版本管理和上传检查。

[开发工具文件夹](dev-tools/) · [安装与调试指南 / Setup and debugging](dev-tools/README.md) · [上传检查](PUBLISHING.md)

在 Windows x64 的项目根目录运行以下命令。已有 Zig 0.15.2 时可跳过安装。安装脚本会校验官方压缩包的 SHA-256，工具只装在当前项目里。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build.ps1 -DebugBuild -RunChecks
```

调试 EXE 和 PDB 位于 `artifacts/debug/win-x64/`。加上 `-LaunchDebug`，即可在六组检查通过后打开调试窗口。优化构建用 `./tools/Build.ps1 -RunChecks`，输出到 `artifacts/1.1/win-x64/`。物品添加页可加载本机的 `assets/items.tsv`。缺少该文件时仍可构建，列表会显示内置肢体动作。 [物品目录来源](assets/items-source.md)

Build with PowerShell and Zig 0.15.2 on Windows x64. The commands above install a project-local compiler, check the environment, and build and test the debug executable. Use `-LaunchDebug` to open the trainer after the checks pass. [Offline setup and VS Code debugging](dev-tools/README.md)

游戏结构和版本经本机 Steam 文件核对，并参考了公开练习工具和社区表。 [SilkySouls3](https://github.com/borgCode/SilkySouls3/tree/137f63c) · [The Grand Archives](https://github.com/The-Grand-Archives/Dark-Souls-III-CT-TGA)

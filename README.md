# 黑暗之魂 III 修改器 - Beason | Dark Souls III Trainer

Steam《黑暗之魂 III》的离线单人修改器。支持 Windows 10/11 x64、简体中文和英文，适配 Steam 1.15.2（Build 10167187）。当前正式下载为 **1.1**。下方功能表对应 `main` 分支的源码构建。

> [!WARNING]
> 请不要在联机模式下使用，可能导致游戏崩溃。
>
> Do not use in online mode. Online use may crash the game.

[下载正式版 / Releases](https://github.com/beason409/DarkSouls3Trainer/releases)

## 界面预览 / Screenshots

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
2. 双击 `DarkSouls3Trainer-Beason.exe`，自动连接后点击「启用离线修改」。也可以在游戏启动前打开修改器、预选功能。

点击功能旁的按键可以重新绑定快捷键，点击右上角的语言按钮可以切换中英文。

## 功能

| 页面 | 功能 |
| --- | --- |
| 生存与战斗 | 无敌模式（源码版）、无限生命、专注和体力，负重清零，无限装备耐久，一击必杀，免疫异常状态与地形影响，敌人保持待机 |
| 资源与传送 | 物品不减，普通掉落必出，无限魂与加魂，死亡不掉魂，保存位置、传送与撤销，角色动作速度 |
| 角色属性 | 直接编辑九项基础属性，同步角色等级，属性加点与起始等级重置 |
| 物品添加 | 中英文界面均可用中英文、拼音、分类名或 ID 搜索。可添加物品或解锁肢体动作，操作结果从游戏读回 |
| 收集成就 | 查看戒指、魔法、咒术、奇迹、肢体动作与质变的进度。批量提交后，动作逐条解锁，原版获得提示随之滚动显示。已集齐的存档可同步动作成就记录 |
| 背包管理 | 查看随身物品，一键全选或逐件挑选重复装备，可纳入稀有武器并按商店售价批量出售（源码版） |

「收集成就」在载入角色后自动刷新。戒指和三类法术按随身背包和库存箱统计，动作和质变按游戏记录统计。添加宝石后要到铁匠处完成对应质变。清单按本体成就要求整理。 [Steam 成就](https://steamcommunity.com/stats/374320/achievements/?l=schinese) · [本体收集清单](https://zkjellberg.github.io/dark-souls-3-cheat-sheet/)

拼音搜索使用 Windows 10 1903 及更新版本自带的 ICU。可以输入全拼、连续片段或拼音首字母，并和分类下拉筛选一起使用。

「无敌模式」拦截打向当前角色的外来命中，并启用生命、体力、异常状态和地形保护。关闭无敌后，单独启用的保护仍会生效。

「背包管理」会分开显示不同强化等级和质变。点击「全选可售重复」后可以移出个别物品，再确认预计获得的总魂数。批量选择默认略过使用光辉楔形石或楔形石鳞片强化的装备，开启「包括稀有武器」即可纳入它们。远程出售按商店单价结算，至少保留一件同款和所有已装备的物品。可消耗道具仅供查看。

## English

An offline single-player trainer for Steam Dark Souls III (Build 10167187) on Windows x64. The current download is **1.1**. Features here describe the source build from `main`. Start the game offline, load a character, open `DarkSouls3Trainer-Beason.exe`, then enable offline mods. The language button and editable hotkeys are available in both languages.

Add Items searches both Chinese and English names and categories regardless of display language. Windows 10 1903 and later also support full and partial pinyin and initials. The Collections page shows missing rings, sorceries, pyromancies, miracles, gestures and infusions. Select multiple entries or use Select All Missing in the current category to add items, unlock gestures, or add the gems needed at the blacksmith in one batch. Selected gestures unlock in quick succession with a game acquisition notice for each one. Characters with all 33 gestures can sync their original achievement records from Collections.

God Mode is available in the source build. It blocks incoming hits and applies health, stamina, status and terrain protection to the current character.

The Inventory page in the source build groups identical carried items. Select All Extras lets you review and adjust a batch before selling at the game's merchant prices. Include Rare Weapons opts in equipment reinforced with Twinkling Titanite or Titanite Scales. Equipped copies and at least one of each item are kept. Consumables are view-only.

## 开发工具与构建 / Development tools & build

修改器使用 **C++20、x64 汇编和 Win32** 开发。命令行构建需要 **Zig 0.15.2** 和 **PowerShell**。VS Code 配合 Microsoft C/C++ 扩展可按 F5 调试，Inkscape 用于导出图标，Git 用于版本管理和上传检查。

[开发工具文件夹](dev-tools/) · [安装与调试指南 / Setup and debugging](dev-tools/README.md) · [上传检查](PUBLISHING.md)

在 Windows x64 的项目根目录运行以下命令。已有 Zig 0.15.2 时可跳过安装。安装脚本会校验官方压缩包的 SHA-256，工具只装在当前项目里。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build.ps1 -DebugBuild -RunChecks -LaunchDebug
```

以上命令运行六组检查并打开调试版。优化构建使用 `./tools/Build.ps1 -RunChecks`，输出到 `artifacts/1.1/win-x64/`。公开源码不含本机的 `assets/items.tsv`，缺少时仍能构建，物品添加页会列出内置的肢体动作。[物品目录来源](assets/items-source.md)

Build with PowerShell and Zig 0.15.2 on Windows x64. The commands above install a project-local compiler, check the environment, run the tests and open the debug build. See the [developer guide](dev-tools/README.md) for offline setup and VS Code debugging.

游戏结构和版本经本机 Steam 文件核对，并参考了公开练习工具和社区表。 [SilkySouls3](https://github.com/borgCode/SilkySouls3/tree/137f63c) · [The Grand Archives](https://github.com/The-Grand-Archives/Dark-Souls-III-CT-TGA)

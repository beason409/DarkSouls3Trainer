# 黑暗之魂 III 修改器 - Beason | Dark Souls III Trainer

Steam《黑暗之魂 III》的离线单人修改器。支持 Windows 10/11 x64、简体中文和英文。正式版为 **1.1**，适配 Steam 1.15.2（Build 10167187）。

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
| 物品添加 | 按中英文名、类别和编号检索，选择数量后添加，按随身背包和库存箱的变化显示结果 |
| 收集成就 | 查看戒指、魔法、咒术、奇迹、肢体动作与质变的进度和缺项，可切换显示完整清单 |

「收集成就」在载入角色后自动刷新。戒指和三类法术按随身背包和库存箱统计，动作和质变按游戏记录统计。清单按本体成就要求整理。 [Steam 成就](https://steamcommunity.com/stats/374320/achievements/?l=schinese) · [本体收集清单](https://zkjellberg.github.io/dark-souls-3-cheat-sheet/)

「无敌模式」拦截打向当前角色的外来命中，并启用生命、体力、异常状态和地形保护。关闭无敌后，单独启用的保护仍会生效。

## English

An offline single-player trainer for Steam Dark Souls III (Build 10167187) on Windows x64. Start the game offline, load a character, open `DarkSouls3Trainer-Beason.exe`, then enable offline mods. The language button and editable hotkeys are available in both languages.

The Collections page tracks rings, sorceries, pyromancies, miracles, gestures and infusions. It shows the missing entries for each base-game achievement and updates as you play.

God Mode is available in the source build. It blocks incoming hits and applies health, stamina, status and terrain protection to the current character.
## 构建 / Build

在 Windows x64 安装 Zig 0.15.2，并在项目根目录运行下列命令。正式版 EXE 位于 `artifacts/1.1/win-x64/`。

```powershell
pwsh -File ./tools/Build.ps1 -RunChecks
```

物品添加使用本机的 `assets/items.tsv`。目录缺失时，程序仍可构建，物品页为空。 [物品目录来源](assets/items-source.md) · [上传检查](PUBLISHING.md)

游戏结构和版本经本机 Steam 文件核对，并参考了公开练习工具和社区表。 [SilkySouls3](https://github.com/borgCode/SilkySouls3/tree/137f63c) · [The Grand Archives](https://github.com/The-Grand-Archives/Dark-Souls-III-CT-TGA)

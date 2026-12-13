# 黑暗之魂 III 修改器 · Beason

**Dark Souls III Trainer** 为 Steam 版《黑暗之魂 III》离线单人游玩设计。可以调整角色属性和动作速度、查找收集缺项、补齐物品，也可以整理背包并出售多余物品。

[**下载 v1.2 · Windows x64**](https://github.com/beason409/DarkSouls3Trainer/releases/download/v1.2/DarkSouls3Trainer-Beason-v1.2-win-x64.zip) · [更新说明与校验值](https://github.com/beason409/DarkSouls3Trainer/releases/tag/v1.2) · [English](#english) · [开发工具](dev-tools/)

支持 Windows 10 / 11 x64，原版 Steam 1.15.2（Build 10167187）。界面可切换简体中文和英文。

> [!WARNING]
> 请不要在联机模式下使用，可能导致游戏崩溃。编辑角色、添加物品或出售前，请先备份存档。
>
> Use offline only. Online play may crash the game. Back up your save before changing your character or inventory.

## 快速开始

1. 在游戏的「系统 → 网络设置 → 启动设置」选择「离线启动」，然后重启游戏。
2. 解压下载的 ZIP，双击 `DarkSouls3Trainer-Beason.exe`。也可以先打开修改器，预选需要的功能。
3. 载入离线角色后，修改器会自动连接并应用预选项。点击功能旁的按键可重新绑定快捷键。输入数值、搜索物品时会暂停快捷键。

点击「关闭离线修改」后，即使读档或重启游戏，本次运行也会保持关闭。重新打开修改器时，总开关默认开启。

## v1.2 功能与界面

**背包管理**支持按武器、防具、戒指、道具、箭矢、法术或盾牌选取可售重复项，也可一次全选。出售前可核对数量和预计获得的魂。不同质变与强化等级分别保留，已装备物品受保护，每种至少留一件。批量选择默认跳过稀有武器和盾牌，可手动纳入。

<table>
  <tr><th>背包管理</th><th>Inventory</th></tr>
  <tr>
    <td><a href="docs/images/inventory-zh-CN.jpg"><img src="docs/images/inventory-zh-CN.jpg" width="440" alt="背包管理页面"></a></td>
    <td><a href="docs/images/inventory-en.jpg"><img src="docs/images/inventory-en.jpg" width="440" alt="Inventory screen"></a></td>
  </tr>
</table>

**收集成就**可查看戒指、魔法、咒术、奇迹、肢体动作和质变进度。可以多选缺项或全选补齐。肢体动作逐个解锁，集齐 33 个后可同步角色的动作记录。质变清单提供对应宝石，仍需在铁匠处完成质变。

<table>
  <tr><th>收集成就</th><th>Collections</th></tr>
  <tr>
    <td><a href="docs/images/collections-zh-CN.jpg"><img src="docs/images/collections-zh-CN.jpg" width="440" alt="收集成就页面"></a></td>
    <td><a href="docs/images/collections-en.jpg"><img src="docs/images/collections-en.jpg" width="440" alt="Collections screen"></a></td>
  </tr>
</table>

| 页面 | 可用功能 |
| --- | --- |
| 生存与战斗 | 无敌模式，无限生命、专注和体力，负重清零，装备无限耐久，一击必杀，免疫异常和地形影响，敌人保持待机 |
| 资源与传送 | 普通掉落必出，物品不减，无限魂、加魂和死亡不掉魂。保存位置、传送及撤销。动作速度支持 0.1 至 10 倍，点击 ＋／− 每次调节 0.1 倍 |
| 角色属性 | 直接输入九项基础属性，同步角色等级，也可单项加点或恢复起始属性 |
| 物品添加 | 正式版内置 3,250 项物品和 33 个肢体动作。按中英文名称、类别、拼音或 ID 搜索。物品添加结果按背包和库存箱的实际变化显示 |

搜索与界面语言无关。例如输入 `Ember`、`余烬` 或 `yujin` 都能找到余火。拼音依赖 Windows 自带的 ICU，支持全拼、片段和首字母。读档后会优先恢复角色动作速度，普通掉落表未变化时会复用已核对的数据。

<details>
<summary>展开战斗、资源、属性和物品页面 / More screenshots</summary>

<table>
  <tr><th>生存与战斗</th><th>Survival and Combat</th></tr>
  <tr>
    <td><a href="docs/images/combat-zh-CN.jpg"><img src="docs/images/combat-zh-CN.jpg" width="440" alt="生存与战斗页面"></a></td>
    <td><a href="docs/images/combat-en.jpg"><img src="docs/images/combat-en.jpg" width="440" alt="Survival and Combat screen"></a></td>
  </tr>
  <tr><th>资源与传送</th><th>Resources and Travel</th></tr>
  <tr>
    <td><a href="docs/images/resources-zh-CN.jpg"><img src="docs/images/resources-zh-CN.jpg" width="440" alt="资源与传送页面"></a></td>
    <td><a href="docs/images/resources-en.jpg"><img src="docs/images/resources-en.jpg" width="440" alt="Resources and Travel screen"></a></td>
  </tr>
  <tr><th>角色属性</th><th>Attributes</th></tr>
  <tr>
    <td><a href="docs/images/attributes-zh-CN.jpg"><img src="docs/images/attributes-zh-CN.jpg" width="440" alt="角色属性页面"></a></td>
    <td><a href="docs/images/attributes-en.jpg"><img src="docs/images/attributes-en.jpg" width="440" alt="Attributes screen"></a></td>
  </tr>
  <tr><th>物品添加</th><th>Add Items</th></tr>
  <tr>
    <td><a href="docs/images/items-zh-CN.jpg"><img src="docs/images/items-zh-CN.jpg" width="440" alt="物品添加页面"></a></td>
    <td><a href="docs/images/items-en.jpg"><img src="docs/images/items-en.jpg" width="440" alt="Add Items screen"></a></td>
  </tr>
</table>

</details>

点击图片可查看大图。截图使用示例角色、进度和背包数据，售价与数量以游戏内为准。

Click an image to enlarge it. Character stats, progress, quantities and prices are examples.

## English

[**Download v1.2 for Windows x64**](https://github.com/beason409/DarkSouls3Trainer/releases/download/v1.2/DarkSouls3Trainer-Beason-v1.2-win-x64.zip) · [Release notes and checksums](https://github.com/beason409/DarkSouls3Trainer/releases/tag/v1.2)

Supports the original Steam release 1.15.2 (Build 10167187) on Windows 10 and 11 x64. Set **Launch Setting** to **Play Offline** in the game’s network settings and restart the game. Extract the ZIP and run `DarkSouls3Trainer-Beason.exe`. You can select options before loading your character. The trainer connects automatically. **Disable Mods** stays in effect across reloads and game restarts until you enable mods again or reopen the trainer.

- **Survival & Combat** includes God Mode, unlimited resources, status and terrain protection, and enemy freeze.
- **Resources & Travel** lets you manage souls and drops, save a position, teleport, undo a teleport and adjust action speed in 0.1× steps. Selected speed and drop settings resume faster after a reload.
- **Attributes** lets you edit nine stats, update your level and restore starting values.
- **Add Items** searches 3,250 items and 33 gestures by name, category, ID or pinyin in either language. Item receipts show changes in your inventory and storage box.
- **Collections** tracks six checklists. Select several missing entries or all of them. For infusions, use the supplied gems at the blacksmith.
- **Inventory** lets you review and sell surplus items by category, including eligible consumables. Each variant keeps at least one copy. Equipped items are protected. Rare weapons and shields are opt-in for bulk selection.

Click a hotkey label to rebind it. Shortcuts pause while you type. Switch languages with the button at the top right.

## 开发工具与构建 / Build from source

使用 **C++20、x64 汇编和 Win32** 开发。构建需要 Windows PowerShell 5.1 或 PowerShell 7，以及 Zig 0.15.2。VS Code 配合 Microsoft C/C++ 扩展可按 F5 调试，Inkscape 用于导出图标。

[开发工具与安装指南](dev-tools/README.md) · [物品目录来源](assets/items-source.md) · [上传检查](PUBLISHING.md)

在项目根目录运行以下命令。已安装 Zig 0.15.2 时可跳过第一行。安装工具会校验官方压缩包的 SHA-256，编译器仅安装在项目目录中。

```powershell
./dev-tools/Install-Zig.ps1
./dev-tools/Test-Environment.ps1
./tools/Build.ps1 -DebugBuild -RunChecks
```

调试版输出到 `artifacts/debug/win-x64/`，加上 `-LaunchDebug` 可在检查通过后启动。运行 `./tools/Build.ps1 -RunChecks` 可构建优化版，输出到 `artifacts/1.2/win-x64/`。

公开源码不含本地物品表 `assets/items.tsv`。缺少该文件时仍能构建，物品列表只显示内置肢体动作。需要完整目录时请下载上方正式版。

The commands install Zig locally and build the debug version with six regression checks. Add `-LaunchDebug` to launch after testing. The public source tree omits the local item table. Without it, the item list contains only the built-in gestures. The Windows release includes the full catalog.

游戏版本经本机 Steam 文件核对。开发参考了 [SilkySouls3](https://github.com/borgCode/SilkySouls3/tree/137f63c) 和 [The Grand Archives](https://github.com/The-Grand-Archives/Dark-Souls-III-CT-TGA)。收集进度可对照 [Steam 成就](https://steamcommunity.com/stats/374320/achievements/?l=schinese) 和 [本体收集清单](https://zkjellberg.github.io/dark-souls-3-cheat-sheet/)。

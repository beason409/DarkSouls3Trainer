# 物品目录

`items.tsv` 记录 Steam 版 build 10167187 的 3,250 个物品条目，供修改器逐项选取。UTF-8 表格含 8 位十六进制物品 ID、分类、英文名称和简体中文名称。名称来自本机安装的游戏，少量同名任务物品加了来源限定。

| 分类键 | 内容 | 条目数 |
| --- | --- | ---: |
| Ammunition | 箭与弩箭 | 19 |
| Armor | 防具 | 361 |
| Goods | 消耗品、材料、魂、钥匙及其他道具 | 238 |
| Miracle | 奇迹 | 38 |
| Pyromancy | 咒术 | 30 |
| Ring | 戒指、誓约徽记 | 125 |
| Shield | 盾牌及有效质变 | 694 |
| Sorcery | 魔法 | 38 |
| Weapon | 武器、触媒及有效质变 | 1,707 |

目录使用本机 `Data1` 内 `engus` 和 `zhocn` 的 `item_dlc2.msgbnd.dcx` 名称表，并与 `Data0.bdt` 的 EquipParamWeapon、EquipParamProtector、EquipParamAccessory、EquipParamGoods 逐项核对。资源覆盖原版、艾雷德尔之烬和环印城。程序按游戏物品类型编码；武器与盾牌按实际武器类型字段区分。武器强化等级由游戏单独处理，目录提供原始物品及实际存在的质变条目。戒指等级和元素瓶等级各保留其主要物品 ID。

`items.tsv` 不包含肢体动作、空装备位、徒手占位、已识别的废案以及同一元素瓶等级的内部重复状态。修改器从内置的收集清单单独载入 33 个肢体动作，完整版的「物品添加」页共显示 3,283 项。取得道具后的持有量、任务进度和 DLC 可用性由游戏处理。

发布包内嵌物品与动作的编号、分类和名称，不包含原始游戏档案。游戏名称和本地化文本的权利归 FromSoftware 与 Bandai Namco 所有。

- Steam 应用与 DLC 信息。[DARK SOULS III](https://store.steampowered.com/app/374320/DARK_SOULS_III/)
- 存档外的游戏档案格式、物品参数结构和版本校验资料。[游戏档案格式](https://github.com/Atvaark/DarkSoulsIII.FileFormats) · [Paramdex](https://github.com/soulsmods/Paramdex/tree/master/DS3) · [The Grand Archives](https://github.com/The-Grand-Archives/Dark-Souls-III-CT-TGA)

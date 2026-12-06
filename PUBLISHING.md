# GitHub 上传检查

目标仓库由 `beason409` 所有。修改器的「GitHub ★ 求赞」会打开仓库页面。仓库设为私有时，只有具备访问权限的人能访问。 [GitHub 项目](https://github.com/beason409/DarkSouls3Trainer)

## 上传范围

- `tools/publish-files.txt` 列出经过检查的源码、构建工具、原始图标和说明截图。新增文件先确认用途、出处及内容，再更新名单。截图检查会拦截附加相机或编辑软件元数据的 JPEG。
- `assets/items.tsv` 来自本机 Steam 游戏，含游戏提供的物品名称。目录、游戏档案、存档与备份、调试 EXE/PDB、编译缓存、实机日志、`VALIDATION.md` 和记录本机路径的快捷方式留在本地。
- 公开前核对源码许可及第三方资料出处。源码可在没有本机目录的环境里编译。未来分发的 EXE 若嵌入了目录，也需要核对其中游戏文本的再分发权限。 [物品目录来源](assets/items-source.md)

## 本地检查与推送拦截

在项目根目录运行以下命令。暂存检查读取 Git 索引中的版本。

```powershell
pwsh -NoProfile -File ./tools/Check-Publish.ps1
git add --pathspec-from-file=tools/publish-files.txt
pwsh -NoProfile -File ./tools/Check-Publish.ps1 -Staged
git diff --cached --check
git diff --cached --stat
```

本地 Git 用 `git config --local core.hooksPath .githooks` 启用上传拦截。每次 `git push`，脚本会核对将发送的提交、文件和注解标签。首次推送会检查全部将发送的提交，即使敏感内容已在后续提交中移除，也会在较早提交中拦截。检查包括文件名单、对象类型、常见凭据、邮箱及绝对路径。Git 的作者和提交者应使用 GitHub 提供的 `users.noreply.github.com` 地址。换机器或重新克隆后，在本地启用同一钩子。 [Git 钩子](https://git-scm.com/docs/githooks#_pre_push) · [GitHub 邮箱隐私](https://docs.github.com/en/account-and-profile/reference/email-addresses-reference)

GitHub 网页上传文件和 Release 附件前单独检查待发文件。仅选择这次要发的内容，核对来源、版本、作者属性和 SHA-256，并检查可执行文件或归档有无本机路径、存档、调试符号和未经确认的游戏资源。

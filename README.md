# leap 思维导图

一款使用 Qt 6 / C++17 编写的桌面思维导图软件，界面简洁，支持数学公式与 PPT 导出。

![leap 界面](docs/mockup-light.png)

## 功能

- 思维导图编辑：节点增删改、拖拽、折叠、多选
- 数学公式渲染：基于 JKQTMathText
- 导出：可将导图导出为 PPT
- 主题：亮色 / 暗色
- 彩虹分支：按 1 级子节点的先后顺序循环取色（六色一周期），每个分支的后续节点沿用同色系；内置 14 套预设色卡（经典彩虹 / 暖橙青紫 / 粉橙深红 / 单色蓝渐变 / 马卡龙淡彩 / 大地色 / 宝石深色 / 粉蓝撞色 / 莫兰迪等），也可以逐分支微调填充 / 边框 / 字体颜色，改完能命名保存成自己的色卡
- Mermaid 互操作：可把导图导出为 `.mmd`，也能把 `.mmd` / `.mermaid` 导入成节点树，导出的文件可直接贴到 mermaid.live 预览；形状、图标、`:::` 类名、逐节点配色与图片是 Mermaid 表达不了的，导入时会忽略并给出提示
- Markdown 大纲互操作：可把导图导出成 Obsidian 兼容的 `.md` 无序列表大纲，也能把 `.md` 大纲导入成节点树。导出时若导图里有图片会询问「保留图片 / 仅文字」：保留则在导出位置建同名文件夹，把 `<名称>.md` 与 `image_001.png`…`image_00N.png` 一起放进去，正文用 `![](image_001.png)` 引用（图片与 .md 在同一个 Obsidian vault 内才会显示）；仅文字则写成单文件并把图片降级成 `[图片: 名称]` 占位。公式用 `$$...$$` 围栏，任务列表 `- [x]` / `- [ ]` 导入时降级成 ☑ / ☐ 前缀（不可逆），空节点导出成占位文字「（空节点）」、导入时再还原。这个选择可以在 `设置 → 操作 → 导入 / 导出` 里记住，也可以随时「恢复为每次询问」
- 插件：把插件文件夹拷进 `plugins/` 目录、重启即可生效；插件能在左侧侧边栏加按钮、在「文件」菜单加菜单项、在「设置」里加整页、在「文件 → 导出」里加导出格式，还能读写文档（含整份文档批量改写）、控制缩放与小地图、接收文档变化通知，并能读写自己的配置。管理和开关在「设置 → 插件」里。内置的[查找/替换插件](plugins/find_replace/README.md)支持 `Ctrl+F` 查找整份导图的节点文本、保留格式替换，并可用一次撤销回退
- 小地图导航、图片节点、自动备份
- 窗口标题栏：默认保留系统标题栏；可在「设置 → 主题 → 窗口」中开启自绘标题栏，重启 leap 后生效

## 下载

前往 [Releases](../../releases) 页面下载最新版本：

由于Windows的更新，建议还是用免安装版

- **安装版**：`leap-<版本>-setup.exe`（约 18 MB）—— 双击安装，无需管理员权限，安装路径可改，可选创建桌面快捷方式，可在「应用和功能」中正常卸载；
- **免安装版**：`leap-v<版本>-win64.zip`（约 23 MB）—— 解压后直接运行 `leap.exe`

系统要求：Windows 10 / 11 64 位。

## 从源码构建

```bash
git clone https://github.com/xi2mu2/leap.git
cd leap
```

依赖：

- CMake 3.19+
- Qt 6.5.3（Core、Widgets、Svg）
- MinGW 11.2.0（或 MSVC）
- QWindowKit 1.5.0（已随源码放在 `libs/qwindowkit`，构建时无需联网）

```bash
cmake -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64"
cmake --build build --config Release
```

### 打包发布

根目录的 `build_release.bat` 会完成整套发布流程：编译 → 部署 Qt 运行时 → 预渲染公式对照表 → 生成免安装 zip → 调用 [Inno Setup](https://jrsoftware.org/isinfo.php) 生成安装包 → 生成并签名更新清单。需要先安装 Inno Setup 6（`winget install JRSoftware.InnoSetup`），安装脚本位于 `installer/leap.iss`。

```bat
build_release.bat
```

产物在 `release/` 目录下：`leap-v<版本>-win64/`（免安装目录）、`.zip` 压缩包、`leap-<版本>-setup.exe` 安装包，以及 `latest.json` 与 `latest.json.sig`（联网更新用的清单和它的签名）。

> **版本号只写在根目录的 `VERSION.txt` 文件里**（单行，形如 `2.16.2`）。
> `LeapVersion.h`、`leap.rc`、免安装包名、安装包名全部由 CMake / `build_release.bat`
> 从它自动生成，请勿手动改动其它位置的版本号。

> 注意：`MindMapIO::CURRENT_VERSION` 是 **`.mindmap` 文件格式版本**，
> 与产品版本号无关，不要跟着 `VERSION.txt` 一起改。

### 联网更新的发布要求

程序通过 `https://github.com/xi2mu2/leap/releases/latest/download/latest.json` 读取更新清单，
客户端**只接受签名有效的清单**才会自动下载。因此每个 GitHub Release 必须上传四个附件：

| 附件 | 说明 |
| --- | --- |
| `leap-<版本>-setup.exe` | 安装版 |
| `leap-v<版本>-win64.zip` | 免安装版 |
| `latest.json` | 更新清单（由 `build_release.bat` 生成，含各包的 SHA-256） |
| `latest.json.sig` | 清单签名（少这个客户端只会提示有更新，不会自动下载） |

清单用 RSA-3072 私钥签名，公钥编译进程序（[update/UpdatePublicKey.h](update/UpdatePublicKey.h)）。
私钥放在 `.release-key/`（已被 `.gitignore` 排除，**绝不可入库**），
首次发布前用 `tools/gen_signing_key.ps1` 生成一次即可，之后 `build_release.bat` 自动签名。
换密钥会让所有已安装的旧版本无法自动更新，因此务必离线备份该目录。

### 发布新版本：完整步骤

1. 改 [VERSION.txt](VERSION.txt) 为新版本号（唯一版本来源，其余地方自动生成）。
2. 写 `release/notes-v<版本>.md` 作为更新说明（同时是 GitHub Release 正文）。
3. 跑 `build_release.bat`。它会构建、打包、生成并签名 `release/latest.json`。
4. （可选）要提供网盘手动下载入口：上一步的 `release/leap-<版本>-setup.exe` 已经出来了，
   先把它传到网盘拿到分享链接，写 `release/netdisk-v<版本>.json`，格式见
   [docs/netdisk.example.json](docs/netdisk.example.json)，然后只重跑清单：

   ```
   tools\make_manifest.bat
   ```

   它**不重新构建**任何二进制，只重新生成并签名 `release/latest.json`，把网盘字段补进去。
5. 上传到 GitHub：`$env:GH_TOKEN="<token>"; .\release_upload.ps1`
   （脚本会一并上传 zip、setup.exe、latest.json、latest.json.sig 四个附件；
   如果该 Release 已存在且要覆盖，加 `-Force`）。

> **为什么网盘信息在第 4 步而不是第 3 步之前**：真正的约束是「网盘链接必须写进**签名之前**的清单」，
> 不是「必须写进**构建之前**的清单」。签名只覆盖 `latest.json` 的字节，不碰 exe/zip，
> 所以产物不变时可以随时重跑 `tools\make_manifest.bat` 补写并重签，结果与构建时一次生成完全等价
> （同版本重跑会沿用原 `releasedAt`，清单字节可复现）。
> 而网盘分享链接必须先有安装包、上传后才能拿到，因此它天然晚于构建。
> **不要用文本编辑器直接改 `latest.json`** —— 改完签名就失效，所有客户端都会拒绝更新。

### 网盘下载入口

国内网络或公司代理访问不了 GitHub 时，可以给用户一个网盘兜底入口：

- 写 `release/netdisk-v<版本>.json`：`{"url": "分享链接", "pwd": "提取码"}`；
- 跑 `tools\make_manifest.bat`：把它读进清单的 `netdisk` 字段，**然后才签名**（不需要重新构建）；
- 客户端检查到新版本时，更新页会多出一张「网盘下载」卡片，显示链接与提取码，
  「打开网盘链接」用浏览器打开分享页，提取码需用户手动输入。

两点必须清楚：网盘链接**不进** `assets.mirrors`（分享页返回 HTML，下载器当镜像会校验失败），
以及**签名之后再手工改 `latest.json` 会让所有客户端验签失败** —— 要改就重跑
`tools\make_manifest.bat` 重新生成并重签，不要用文本编辑器改。
清单里没有 `netdisk` 字段时，客户端不显示这张卡片，行为与以前完全一致。

### 联网更新的日志

检查与下载的每一步都会写到 `%APPDATA%\刘羽林\leap\logs\update.log`（设置 → 更新 → 「打开日志」可直接打开）。
界面上出现「检查失败」时，先看这个文件：里面有每个源的请求、HTTP 状态码、验签结论与失败原因。
日志超过 512 KB 会滚动一代（`update.log.1`），不记录任何账号或文件内容。


## 插件开发

插件是普通的 Qt 动态库（`.dll`），用 `QPluginLoader` 在启动时加载。宿主只通过一个纯虚
接口 [LeapPluginApi.h](LeapPluginApi.h) 交互，插件不需要、也无法链接 leap 的其它代码。

- 完整指南（接口、生命周期约定、编译要求）：[docs/PLUGINS.md](docs/PLUGINS.md)
- 可编译的示例：
  - [examples/hello-plugin](examples/hello-plugin)——最小插件，演示侧边栏按钮、文件菜单项、一整页设置，以及读写自己的配置
  - [examples/minimap_scale](examples/minimap_scale)——演示视图控制接口：用百分比调整小地图大小
  - [examples/markdown_import](examples/markdown_import)——演示批量改写接口：把 Markdown 一次性转成整份导图

```bash
cmake -S examples/hello-plugin -B build-plugin -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64"
cmake --build build-plugin --config Release
```

把产出的 dll 连同文件夹拷到 leap 的 `plugins/` 目录下，重启 leap 后生效。

> 插件 dll 必须以 **相同的编译器与 Qt 版本**（MinGW 11.2.0 / Qt 6.5.3）编译，
> 否则加载会失败——C++ 没有跨编译器 ABI。

## 许可证

本项目以 **GNU General Public License v3.0** 发布，完整条款见 [LICENSE](LICENSE)。

- 你可以自由使用、修改、分发本软件；
- 分发修改后的版本时，必须同样以 GPL-3.0 开放源代码；
- **闭源商业使用需要单独授权**，请联系 1022645285@qq.com。

第三方组件（Qt、JKQTMathText、Fira Math 等）适用各自的许可证，详见 [THIRD-PARTY-LICENSES.md](THIRD-PARTY-LICENSES.md)。

## 作者

刘羽林 · 1022645285@qq.com

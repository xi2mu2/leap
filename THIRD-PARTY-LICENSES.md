# 第三方组件与许可证

本项目包含或依赖以下第三方组件。它们适用各自的许可证，**不受本项目 GPL-3.0 覆盖**。

## Qt 6.5.3

- 组件：Core、Widgets、Svg
- 许可证：GNU Lesser General Public License v3.0（LGPL-3.0）
- 主页：https://www.qt.io/
- 本项目以动态链接方式使用 Qt，用户可以自行替换 Qt 运行库。

## JKQTMathText / JKQTCommon

- 位置：`libs/jkqtmathtext`、`libs/jkqtcommon`
- 许可证：GNU Lesser General Public License v2.1 or later（LGPL-2.1-or-later）
- 作者：Jan W. Krieger
- 主页：https://github.com/jkriege2/JKQtPlotter
- 这两个目录中的源文件保留其原始许可证声明，不适用本项目的 GPL-3.0。

> 说明：本仓库将上述两个库的源文件直接编译进可执行文件（静态链接）。
> 由于本项目以完整源代码（含构建脚本）的形式发布，接收者可以修改或替换这两个库后重新编译链接，
> 以此满足 LGPL-2.1 第 6 条关于"可重新链接"的要求。各源文件头部保留了原始的 LGPL 声明。

## Fira Math

- 位置：`libs/jkqtmathtext/resources/firaMath`
- 许可证：SIL Open Font License 1.1
- 许可证全文见该目录下的 `LICENSE` 文件。

## XITS 字体

- 位置：`libs/jkqtmathtext/resources/xits`
- 许可证：SIL Open Font License 1.1
- 许可证全文见该目录下的 `OFL.txt` 文件。

## 江城圆体（JiangChengYuanTi）

- 位置：`font/JiangChengYuanTi-400.ttf`、`font/JiangChengYuanTi-700.ttf`（通过 `fonts.qrc` 内嵌进程序，作为新建导图根节点 / 1 级、2 级及以下和概要节点的默认字体）
- 版本：3.6（2021/10/22）
- 作者：刘鹏（LiuPeng，@设裂星辰）
- 许可证：SIL Open Font License 1.1
- 来源：[猫啃网](https://www.maoken.com/freefonts/4916.html)、[字体作者发布](https://weibo.com/1960937691/Kd7G9hTs9)
- 许可证全文见 `font/OFL.txt`（程序内亦嵌入为 `:/fonts/OFL.txt`；分发包同目录另附 `OFL-JiangChengYuanTi.txt`）。
- 说明：这两个 TTF 的 name 表没有 Copyright（name ID 0）记录，作者字段为 `LiuPeng`，许可字段为 SIL OFL 1.1，且未声明 Reserved Font Name。作者与来源信息见 `font/README.md`；字体文件本身未修改，只改成了 ASCII 文件名以便编入资源。

## QWindowKit

- 位置：`libs/qwindowkit`
- 版本：1.5.0
- 许可证：Apache License 2.0
- 版权：Stdware Collections、Yuhang Zhao（wangwenx190）及贡献者
- 主页：https://github.com/stdware/qwindowkit
- 用途：主窗口无边框、原生拖动/缩放与 Windows 11 Snap Layout 命中。
- 许可证全文见 `libs/qwindowkit/LICENSE`。

## qmsetup / syscmdline（QWindowKit 的构建依赖）

- 位置：`libs/qwindowkit/qmsetup`、`libs/qwindowkit/qmsetup/src/syscmdline`
- 许可证：MIT License
- 版权：Stdware Collections、SineStriker
- 主页：https://github.com/stdware/qmsetup 、 https://github.com/SineStriker/syscmdline
- 许可证全文见各自目录下的 `LICENSE` 文件。

## open-color（彩虹分支预设色值来源）

- 位置：`MindMapStyle.h` 中 `MindMapRainbowStyle::presets()` 的色值
- 许可证：MIT
- 作者：heeyeun
- 主页：https://github.com/yeun/open-color
- 本项目只取用了其中的具体色值；预设方案的分组与命名（宝石 / 深靛 / 赤陶 / 秋林 / 晨光）由本项目自行选择编排。

# 查找替换插件

在整份导图的节点文本中查找，并在保留原有文字格式的前提下替换匹配内容。

## 使用

- 入口：左侧插件侧边栏的「查找」按钮，或快捷键 `Ctrl+F`。
- 搜索范围：根节点、普通节点和概要节点中的文本块；匹配不跨文本块，也不搜索图片名称、公式 LaTeX 或关系连线的标签。
- 选项：区分大小写、全字匹配、正则表达式。正则表达式只用于查找，替换文本按字面量写入，不解释 `$1` 或反斜杠。
- 结果：按节点分组显示，组标题是节点路径和匹配数，组内每行是带上下文的片段，匹配词用主题强调色加粗显示；分组可折叠，点击片段或「上一处 / 下一处」会选中并滚动到对应节点，不会在节点内高亮匹配文字。
- 替换：支持替换当前匹配和全部替换。替换在富文本层面进行，未命中的文字及其加粗、下划线、高亮、颜色和段落格式保持不变；图片块和公式块不变。
- 撤销：一次替换或全部替换都作为一条撤销记录，按一次 `Ctrl+Z` 可回退。批量写入会清空重做栈，这是宿主 `LeapDocumentWriter::replaceDocument()` 的行为。
- 文档有新内容或重新打开时，结果列表会自动刷新；搜索选项和窗口大小会记住，查询文本和替换文本不保存。

## 要求与限制

- 需要 leap 插件 API 5 宿主（提供 `LeapDocumentWriter`、`LeapNavigator` 和 `LeapEventSink`）。
- 只处理 `type` 为 `text` 的文本块；图片块、公式块和连线标签不参与查找替换。
- 节点 id 是位置式的，由插件在每次刷新时重新读取文档结构得到。

## 构建与安装

在仓库根目录构建：

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64"
cmake --build build --target leap_find_replace_plugin -j 8
```

产物是 `build/plugins/find_replace/leap_find_replace_plugin.dll`。随 leap 发布时放在 `plugins/find_replace/` 下；手动安装也是把该目录复制到 leap 的 `plugins/` 中，重启 leap 后生效。

也可以独立构建本目录：

```powershell
cmake -S plugins/find_replace -B build-find-replace -G "MinGW Makefiles" -DCMAKE_PREFIX_PATH="C:/Qt/6.5.3/mingw_64"
cmake --build build-find-replace
```

插件使用与宿主相同的工具链编译：MinGW-w64 GCC 11.2.0 + Qt 6.5.3。

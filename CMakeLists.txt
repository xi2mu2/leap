# 强制指定此项目使用 GCC 11.2.0（与 Qt 6.5.3 兼容）
set(CMAKE_C_COMPILER "C:/Qt/Tools/mingw1120_64/bin/gcc.exe" CACHE FILEPATH "" FORCE)
set(CMAKE_CXX_COMPILER "C:/Qt/Tools/mingw1120_64/bin/g++.exe" CACHE FILEPATH "" FORCE)

cmake_minimum_required(VERSION 3.19)
project(MindMapQt)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 如果本地 Qt 不在 PATH 中，请取消注释并修改为你的 Qt 安装路径
# set(CMAKE_PREFIX_PATH "C:/Qt/6.5.3/mingw_64")

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Svg Network)

# 无边框主窗口依赖。源码随仓库提供，构建时不需要联网。
set(QWINDOWKIT_BUILD_QUICK OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_DOCUMENTATIONS OFF CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_WIDGETS ON CACHE BOOL "" FORCE)
set(QWINDOWKIT_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(QWINDOWKIT_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_SOURCE_DIR}/libs/qwindowkit"
                 "${CMAKE_BINARY_DIR}/qwindowkit" EXCLUDE_FROM_ALL)

# ========== 版本号单一真源 ==========
# 版本号只写在根目录的 VERSION 文件里（单行，形如 2.16.2）。
# LeapVersion.h 与 leap.rc 都由它生成，代码里不要再硬编码版本号。
file(READ "${CMAKE_SOURCE_DIR}/VERSION.txt" LEAP_VERSION_RAW)
string(STRIP "${LEAP_VERSION_RAW}" LEAP_VERSION)
if(NOT LEAP_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION.txt 格式无效（应为 主.次.修订，例如 2.16.2）：'${LEAP_VERSION}'")
endif()
string(REPLACE "." ";" LEAP_VERSION_PARTS "${LEAP_VERSION}")
list(GET LEAP_VERSION_PARTS 0 LEAP_VERSION_MAJOR)
list(GET LEAP_VERSION_PARTS 1 LEAP_VERSION_MINOR)
list(GET LEAP_VERSION_PARTS 2 LEAP_VERSION_PATCH)
# Windows 资源文件的四段式版本号：2.16.2 -> 2,16,2,0
set(LEAP_VERSION_CSV "${LEAP_VERSION_MAJOR},${LEAP_VERSION_MINOR},${LEAP_VERSION_PATCH},0")

set(LEAP_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${LEAP_GENERATED_DIR}")

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/LeapVersion.h.in"
    "${LEAP_GENERATED_DIR}/LeapVersion.h"
    @ONLY
)

message(STATUS "leap version: ${LEAP_VERSION} (${LEAP_VERSION_CSV})")

# ========== 联网更新模块（update/）==========
# 版本比较、清单解析、检查器与设置页。这些源文件同时被主程序、
# 设置预览工具和两个新测试使用，所以集中收集一次。
file(GLOB LEAP_UPDATE_SOURCES
    "${CMAKE_SOURCE_DIR}/update/*.cpp"
)
file(GLOB LEAP_UPDATE_HEADERS
    "${CMAKE_SOURCE_DIR}/update/*.h"
)

# 收集 jkqtmathtext 库的所有源文件
file(GLOB_RECURSE JKQTMATHTEXT_SOURCES
    "${CMAKE_SOURCE_DIR}/libs/jkqtmathtext/*.cpp"
)

# 收集 jkqtcommon 库的所有源文件（jkqtmathtext 依赖它）
file(GLOB_RECURSE JKQTCOMMON_SOURCES
    "${CMAKE_SOURCE_DIR}/libs/jkqtcommon/*.cpp"
)

# ========== Release 优化：去除符号表，增加反编译难度 ==========
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} -O2 -s")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "MSVC")
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /O2")
endif()

# ========== Windows 图标资源文件（可选）==========
# leap.rc 也是模板，由 CMake 生成到 <build>/generated/leap.rc，
# 这样 exe 的版本信息与 VERSION 永远一致，不需要手动同步。
set(LEAP_RC_FILE "")
if(WIN32 AND EXISTS "${CMAKE_SOURCE_DIR}/leap.ico")
    file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}/leap.ico" LEAP_ICON_PATH)
    configure_file(
        "${CMAKE_SOURCE_DIR}/cmake/leap.rc.in"
        "${LEAP_GENERATED_DIR}/leap.rc"
        @ONLY
    )
    set(LEAP_RC_FILE "${LEAP_GENERATED_DIR}/leap.rc")
    message(STATUS "leap.ico found, will embed into exe")
else()
    message(STATUS "leap.ico not found, skipping icon embedding")
endif()

# ========== 主程序 ==========
# 【修复】添加 WIN32，避免启动时弹出 cmd 黑框
add_executable(leap WIN32
    main.cpp
    AppFonts.cpp
    AppFonts.h
    CrashLog.cpp
    CrashLog.h
    MainWindow.cpp
    MainWindow.h
    NewUserGuide.cpp
    NewUserGuide.h
    StartupDialog.cpp
    StartupDialog.h
    FloatingEditToolbar.cpp
    FloatingEditToolbar.h
    WindowCaptionButton.cpp
    WindowCaptionButton.h
    IconTextButton.cpp
    IconTextButton.h
    UiIcon.cpp
    UiIcon.h
    MindMapView.cpp
    MindMapView.h
    MindMapInteractionSettings.h
    MindMapHoverGeometry.h
    MindMapHoverTracker.cpp
    MindMapHoverTracker.h
    PerformanceMetrics.cpp
    PerformanceMetrics.h
    MindMapMiniMap.cpp
    MindMapMiniMap.h
    MindMapPptExporter.cpp
    MindMapPptExporter.h
    MindMapMermaid.cpp
    MindMapMermaid.h
    MindMapMarkdown.cpp
    MindMapMarkdown.h
    MindMapIO.cpp
    MindMapIO.h
    MindMapDocument.cpp
    MindMapDocument.h
    CanvasBackground.h
    CanvasBackground.cpp
    CanvasBackgroundImage.cpp
    CanvasBackgroundImage.h
    CanvasBackgroundCropDialog.cpp
    CanvasBackgroundCropDialog.h
    CanvasBackgroundController.cpp
    CanvasBackgroundController.h
    CanvasWorkspace.cpp
    CanvasWorkspace.h
    CanvasBar.cpp
    CanvasBar.h
    FocusExitButton.cpp
    FocusExitButton.h
    LoadingOverlay.cpp
    LoadingOverlay.h
    MindMapNode.cpp
    MindMapNode.h
    MindMapSummaryItem.cpp
    MindMapSummaryItem.h
    MindMapRelationshipItem.cpp
    MindMapRelationshipItem.h
    MindMapNodeGeometry.h
    MindMapSceneRect.h
    MindMapNodeSizeCache.h
    MindMapStyle.h
    RainbowPaletteLibrary.h
    MindMapSettingsDialog.cpp
    MindMapSettingsDialog.h
    SettingsWidgets.cpp
    SettingsWidgets.h
    UiTheme.h
    MindMapBlock.cpp
    MindMapBlock.h
    MindMapImageItem.cpp
    MindMapImageItem.h
    MindMapCommands.cpp
    MindMapCommands.h
    MindMapFormulaDialog.cpp
    MindMapFormulaDialog.h
    FormulaCheatSheet.cpp
    FormulaCheatSheet.h
    LeapPluginApi.h
    PluginManager.cpp
    PluginManager.h
    LeapHostBridge.cpp
    LeapHostBridge.h
    ${LEAP_UPDATE_SOURCES}
    ${LEAP_UPDATE_HEADERS}
    leap.qrc
    fonts.qrc
    ${JKQTMATHTEXT_SOURCES}
    ${JKQTCOMMON_SOURCES}
    ${LEAP_RC_FILE}
)

target_link_libraries(leap Qt6::Core Qt6::Widgets Qt6::Svg Qt6::Network QWindowKit::Widgets)

# LeapVersion.h 由 VERSION 生成在 build/generated 下，主程序需要这个 include 路径。
# update/ 下的头文件用 "update/xxx.h" 这种带目录前缀的形式包含，
# 因此把源码根目录加入包含路径；漏掉的话编译器会找不到 update/UpdateChecker.h。
target_include_directories(leap PRIVATE "${CMAKE_SOURCE_DIR}" "${LEAP_GENERATED_DIR}")

include(CTest)
if(BUILD_TESTING)
    # 复用主程序源列表（LEAP_CACHE_TEST_SOURCES）的测试目标，必须和 leap 链接
    # 同样的 Qt 模块：update/UpdateChecker.cpp 属于主程序源，用到了
    # QNetworkAccessManager，漏掉 Qt6::Network 会直接链接失败。
    # ManifestSignature.cpp 用 CNG 验签，因此还要 bcrypt。
    set(LEAP_MAIN_TEST_LINK_LIBS Qt6::Core Qt6::Widgets Qt6::Svg Qt6::Network QWindowKit::Widgets)
    if(WIN32)
        # 复用 leap SOURCES 的测试目标也会链接 CrashLog.cpp 的 DbgHelp 调用。
        list(APPEND LEAP_MAIN_TEST_LINK_LIBS dbghelp)
    endif()

    # Exercise real node/document/image mutations and file round trips.
    get_target_property(LEAP_CACHE_TEST_SOURCES leap SOURCES)
    list(REMOVE_ITEM LEAP_CACHE_TEST_SOURCES main.cpp leap.qrc fonts.qrc ${LEAP_RC_FILE})
    add_executable(mindmap_serialization_cache_test
        tests/MindMapSerializationCacheTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_serialization_cache_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_serialization_cache_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_serialization_cache_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_serialization_cache_test COMMAND mindmap_serialization_cache_test)
    set_tests_properties(mindmap_serialization_cache_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Mermaid 导入/导出：解析与生成只依赖 Qt，但要造节点树验证往返，
    # 因此复用 leap 的源列表（同 mindmap_serialization_cache_test）。
    add_executable(mindmap_mermaid_test
        tests/MindMapMermaidTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_mermaid_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_mermaid_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_mermaid_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_mermaid_test COMMAND mindmap_mermaid_test)
    set_tests_properties(mindmap_mermaid_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Markdown 大纲导入/导出：验证层级解析、公式围栏、任务列表降级与图片往返。
    add_executable(mindmap_markdown_test
        tests/MindMapMarkdownTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_markdown_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_markdown_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_markdown_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_markdown_test COMMAND mindmap_markdown_test)
    set_tests_properties(mindmap_markdown_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 布局稳定性：layoutTree()/adjustLayout() 必须幂等，且规范原点与树之前
    # 的位置无关。设置刷新、撤销/重做、收尾编辑都依赖这条，否则画面会在两套
    # 绝对坐标之间跳变。
    add_executable(mindmap_layout_stability_test
        tests/MindMapLayoutStabilityTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_layout_stability_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_layout_stability_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_layout_stability_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_layout_stability_test COMMAND mindmap_layout_stability_test)
    set_tests_properties(mindmap_layout_stability_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 视野稳定性：结构性重排（设置刷新、收尾编辑、撤销/重做）不能改变
    # 内容在屏幕上的位置，否则用户会看到画面跳变。
    add_executable(mindmap_viewport_stability_test
        tests/MindMapViewportStabilityTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_viewport_stability_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_viewport_stability_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_viewport_stability_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_viewport_stability_test COMMAND mindmap_viewport_stability_test)
    set_tests_properties(mindmap_viewport_stability_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 概要节点：作用框几何、嵌套括号错位、区间收缩与自动清理、序列化往返、
    # canCreateSummary 判据。需要真实的 QGraphicsScene/QGraphicsView，因此复用
    # leap 的源列表（同 mindmap_viewport_stability_test）。
    add_executable(mindmap_summary_test
        tests/MindMapSummaryTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_summary_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_summary_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_summary_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_summary_test COMMAND mindmap_summary_test)
    set_tests_properties(mindmap_summary_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 关系连线：锚点几何、序列化往返、删除端点自动清理与撤销恢复、
    # 折叠隐藏、标签命令撤销重做、重复拦截。复用 leap 的源列表。
    add_executable(mindmap_relationship_test
        tests/MindMapRelationshipTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_relationship_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_relationship_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_relationship_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_relationship_test COMMAND mindmap_relationship_test)
    set_tests_properties(mindmap_relationship_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(mindmap_style_test tests/MindMapStyleTest.cpp)
    target_link_libraries(mindmap_style_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_style_test COMMAND mindmap_style_test)

    # AppFonts：内置字体从 qrc 注册，不依赖系统安装；两个字重和许可文本都要在。
    add_executable(mindmap_app_fonts_test tests/AppFontsTest.cpp AppFonts.cpp AppFonts.h fonts.qrc)
    target_link_libraries(mindmap_app_fonts_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_app_fonts_test COMMAND mindmap_app_fonts_test)
    set_tests_properties(mindmap_app_fonts_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(mindmap_rainbow_style_test tests/MindMapRainbowStyleTest.cpp)
    target_link_libraries(mindmap_rainbow_style_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_rainbow_style_test COMMAND mindmap_rainbow_style_test)

    add_executable(mindmap_rainbow_palette_test tests/MindMapRainbowPaletteTest.cpp)
    target_link_libraries(mindmap_rainbow_palette_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_rainbow_palette_test COMMAND mindmap_rainbow_palette_test)

    add_executable(mindmap_hover_geometry_test tests/MindMapHoverGeometryTest.cpp)
    target_link_libraries(mindmap_hover_geometry_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_hover_geometry_test COMMAND mindmap_hover_geometry_test)

    add_executable(mindmap_node_size_cache_test tests/MindMapNodeSizeCacheTest.cpp)
    target_link_libraries(mindmap_node_size_cache_test PRIVATE Qt6::Core)
    add_test(NAME mindmap_node_size_cache_test COMMAND mindmap_node_size_cache_test)

    add_executable(mindmap_node_geometry_test tests/MindMapNodeGeometryTest.cpp)
    target_link_libraries(mindmap_node_geometry_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_node_geometry_test COMMAND mindmap_node_geometry_test)

    add_executable(mindmap_scene_rect_test tests/MindMapSceneRectTest.cpp)
    target_link_libraries(mindmap_scene_rect_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_scene_rect_test COMMAND mindmap_scene_rect_test)

    # 小地图投影：正/反变换与信箱带钳制，纯几何，不需要 QPA。
    add_executable(mindmap_minimap_geometry_test tests/MindMapMiniMapGeometryTest.cpp)
    target_link_libraries(mindmap_minimap_geometry_test PRIVATE Qt6::Core Qt6::Gui)
    add_test(NAME mindmap_minimap_geometry_test COMMAND mindmap_minimap_geometry_test)

    # 版本号单一真源：校验 Version.h 由 VERSION 正确生成，并防止程序版本
    # 与文件格式版本（MindMapIO::CURRENT_VERSION）被后人混用。
    add_executable(mindmap_version_test tests/MindMapVersionTest.cpp)
    target_include_directories(mindmap_version_test PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${LEAP_GENERATED_DIR}"
    )
    # 需要 Widgets：测试里 include 了 MindMapIO.h 以读取文件格式版本常量。
    target_link_libraries(mindmap_version_test PRIVATE Qt6::Core Qt6::Widgets Qt6::Svg)
    add_test(NAME mindmap_version_test COMMAND mindmap_version_test)

    # 版本号比较：解析与比较的纯函数，是"是否有更新"判定的唯一依据，
    # 必须覆盖 v 前缀、缺段、构建元数据与数字段逐位比较等边界。
    add_executable(mindmap_version_compare_test
        tests/VersionCompareTest.cpp
        update/VersionCompare.cpp
        update/VersionCompare.h
    )
    target_include_directories(mindmap_version_compare_test PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${LEAP_GENERATED_DIR}"
    )
    target_link_libraries(mindmap_version_compare_test PRIVATE Qt6::Core)
    add_test(NAME mindmap_version_compare_test COMMAND mindmap_version_compare_test)

    # 更新清单解析：官方 latest.json 与 GitHub Releases API 两种格式都要能认，
    # 解析失败必须给出可读原因，否则界面只会显示「检查失败」无法排查。
    add_executable(mindmap_update_manifest_test
        tests/UpdateManifestTest.cpp
        update/UpdateManifest.cpp
        update/UpdateManifest.h
        update/VersionCompare.cpp
        update/VersionCompare.h
    )
    target_include_directories(mindmap_update_manifest_test PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${LEAP_GENERATED_DIR}"
    )
    target_link_libraries(mindmap_update_manifest_test PRIVATE Qt6::Core)
    add_test(NAME mindmap_update_manifest_test COMMAND mindmap_update_manifest_test)

    # 清单签名验签：整条更新链路上唯一的安全边界。正向向量保证正确签名
    # 能过，负向向量保证改一个字节就过不了。CNG 验签因此要 bcrypt。
    add_executable(mindmap_manifest_signature_test
        tests/ManifestSignatureTest.cpp
        update/ManifestSignature.cpp
        update/ManifestSignature.h
    )
    target_include_directories(mindmap_manifest_signature_test PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${LEAP_GENERATED_DIR}"
    )
    target_link_libraries(mindmap_manifest_signature_test PRIVATE Qt6::Core)
    if(WIN32)
        target_link_libraries(mindmap_manifest_signature_test PRIVATE bcrypt)
    endif()
    add_test(NAME mindmap_manifest_signature_test COMMAND mindmap_manifest_signature_test)

    # 多画布文档模型：画布列表/命名/复制/删除、旧单根文件迁移与 v12 格式往返。
    # 文档模型不依赖 scene/view，但版本检查与 root 校验辅助在 MindMapIO 里，
    # 因此复用 leap 的源列表（同 mindmap_serialization_cache_test）。
    add_executable(mindmap_document_test
        tests/MindMapDocumentTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_document_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_document_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_document_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_document_test COMMAND mindmap_document_test)
    set_tests_properties(mindmap_document_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 多画布运行时：每画布独立 scene/view/undoStack，验证内容隔离、独立撤销历史、
    # 缩放/滚动位置保留、懒加载、sync 只回写已加载画布与释放清理。
    add_executable(mindmap_canvas_workspace_test
        tests/MindMapCanvasWorkspaceTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_canvas_workspace_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_canvas_workspace_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_canvas_workspace_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_canvas_workspace_test COMMAND mindmap_canvas_workspace_test)
    set_tests_properties(mindmap_canvas_workspace_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 底部画布栏：按钮列表/当前高亮、+、点击切换、内联重命名、右键菜单、横向滚动。
    add_executable(mindmap_canvas_bar_test
        tests/CanvasBarTest.cpp CanvasBar.cpp CanvasBar.h)
    target_include_directories(mindmap_canvas_bar_test PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(mindmap_canvas_bar_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_canvas_bar_test COMMAND mindmap_canvas_bar_test)
    set_tests_properties(mindmap_canvas_bar_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 工具栏焦点回收：鼠标点击工具栏按钮后焦点回到画布，Space 等按键操作节点；
    # 节点编辑中则保留文本焦点；Tab 仍可到达按钮。复用主程序源列表。
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(mindmap_toolbar_focus_test
        tests/ToolbarFocusTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_toolbar_focus_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_toolbar_focus_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS} Qt6::Test)
    if(WIN32)
        target_link_libraries(mindmap_toolbar_focus_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_toolbar_focus_test COMMAND mindmap_toolbar_focus_test)
    set_tests_properties(mindmap_toolbar_focus_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 专注模式：入口/退出按钮、全屏、工具栏隐藏、ESC 优先级与节点编辑 ESC 行为。
    add_executable(mindmap_focus_mode_test
        tests/FocusModeTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_focus_mode_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_focus_mode_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_focus_mode_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_focus_mode_test COMMAND mindmap_focus_mode_test)
    set_tests_properties(mindmap_focus_mode_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 画布背景：固定在视口上、不随视野移动、裁剪适配规则、导出不含背景。
    add_executable(mindmap_canvas_background_test
        tests/CanvasBackgroundViewTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_canvas_background_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_canvas_background_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_canvas_background_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_canvas_background_test COMMAND mindmap_canvas_background_test)
    set_tests_properties(mindmap_canvas_background_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 画布背景图片：规范化/压缩、裁剪换算纯函数与裁剪窗口行为。
    add_executable(mindmap_canvas_background_crop_test
        tests/CanvasBackgroundCropTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_canvas_background_crop_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_canvas_background_crop_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_canvas_background_crop_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_canvas_background_crop_test COMMAND mindmap_canvas_background_crop_test)
    set_tests_properties(mindmap_canvas_background_crop_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(WIN32)
        # 测试也覆盖 JPG 读取：单独构建该测试时同样部署 JPEG 图片插件。
        get_filename_component(LEAP_TEST_QT_ROOT "${Qt6_DIR}/../../.." ABSOLUTE)
        add_custom_command(TARGET mindmap_canvas_background_crop_test POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:mindmap_canvas_background_crop_test>/imageformats"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_TEST_QT_ROOT}/plugins/imageformats/qjpeg.dll" "$<TARGET_FILE_DIR:mindmap_canvas_background_crop_test>/imageformats/qjpeg.dll"
        )
    endif()

    # 画布背景设置页卡片：默认缩略图/选择/移除/统一开关存在并同步文档。
    add_executable(mindmap_canvas_background_settings_test
        tests/CanvasBackgroundSettingsTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_canvas_background_settings_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_canvas_background_settings_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_canvas_background_settings_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_canvas_background_settings_test COMMAND mindmap_canvas_background_settings_test)
    set_tests_properties(mindmap_canvas_background_settings_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 画布背景 MainWindow 接线：文档背景同步到视图、统一继承、取消回滚、打开文档显示背景。
    add_executable(mindmap_canvas_background_window_test
        tests/CanvasBackgroundMainWindowTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_canvas_background_window_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_canvas_background_window_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_canvas_background_window_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_canvas_background_window_test COMMAND mindmap_canvas_background_window_test)
    set_tests_properties(mindmap_canvas_background_window_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 专注模式退出按钮：50% 静态、靠近 100%、离开慢速淡回。
    add_executable(mindmap_focus_exit_button_test
        tests/FocusExitButtonTest.cpp FocusExitButton.cpp FocusExitButton.h)
    target_include_directories(mindmap_focus_exit_button_test PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(mindmap_focus_exit_button_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_focus_exit_button_test COMMAND mindmap_focus_exit_button_test)
    set_tests_properties(mindmap_focus_exit_button_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 加载浮层：延迟出现、阶段文案/进度形态、无取消按钮、画布区几何与主题。
    add_executable(mindmap_loading_overlay_test
        tests/LoadingOverlayTest.cpp LoadingOverlay.cpp LoadingOverlay.h
        UiIcon.cpp UiIcon.h UiTheme.h)
    target_include_directories(mindmap_loading_overlay_test PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(mindmap_loading_overlay_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg)
    add_test(NAME mindmap_loading_overlay_test COMMAND mindmap_loading_overlay_test)
    set_tests_properties(mindmap_loading_overlay_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 节点剪贴板：系统剪贴板自定义 MIME 优先于图片，单选/多选复制剪切与图片回退。
    add_executable(mindmap_clipboard_test
        tests/MindMapClipboardTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_clipboard_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_clipboard_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_clipboard_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_clipboard_test COMMAND mindmap_clipboard_test)
    set_tests_properties(mindmap_clipboard_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # ReplaceDocumentCommand 往返：插件批量改写文档（LeapDocumentWriter）的底座。
    add_executable(mindmap_document_replace_test
        tests/MindMapDocumentReplaceTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_document_replace_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_document_replace_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_document_replace_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_document_replace_test COMMAND mindmap_document_replace_test)
    set_tests_properties(mindmap_document_replace_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # API 5：按节点 id 定位/读写（LeapNavigator / LeapIndexedEditor）与命令派发（LeapCommandHost）。
    add_executable(mindmap_plugin_api_test
        tests/MindMapPluginApiTest.cpp ${LEAP_CACHE_TEST_SOURCES})
    target_include_directories(mindmap_plugin_api_test PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/libs" "${LEAP_GENERATED_DIR}")
    target_link_libraries(mindmap_plugin_api_test PRIVATE ${LEAP_MAIN_TEST_LINK_LIBS})
    if(WIN32)
        target_link_libraries(mindmap_plugin_api_test PRIVATE dwmapi bcrypt)
    endif()
    add_test(NAME mindmap_plugin_api_test COMMAND mindmap_plugin_api_test)
    set_tests_properties(mindmap_plugin_api_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(mindmap_find_replace_engine_test
        tests/FindReplaceEngineTest.cpp
        plugins/find_replace/FindReplaceEngine.cpp
        plugins/find_replace/FindReplaceEngine.h)
    target_include_directories(mindmap_find_replace_engine_test PRIVATE "${CMAKE_SOURCE_DIR}")
    target_link_libraries(mindmap_find_replace_engine_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_find_replace_engine_test COMMAND mindmap_find_replace_engine_test)
    set_tests_properties(mindmap_find_replace_engine_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

    add_executable(mindmap_find_replace_panel_test
        tests/FindReplacePanelTest.cpp
        plugins/find_replace/FindReplacePanel.cpp
        plugins/find_replace/FindReplacePanel.h)
    target_include_directories(mindmap_find_replace_panel_test PRIVATE
        "${CMAKE_SOURCE_DIR}"
        "${CMAKE_SOURCE_DIR}/plugins/find_replace")
    target_link_libraries(mindmap_find_replace_panel_test PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
    add_test(NAME mindmap_find_replace_panel_test COMMAND mindmap_find_replace_panel_test)
    set_tests_properties(mindmap_find_replace_panel_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 30)

endif()

# 【新增】Windows 下链接 dwmapi 库（用于深色模式标题栏）
if(WIN32)
    target_link_libraries(leap dwmapi dbghelp)
    # update/ManifestSignature.cpp 用 Windows CNG（BCrypt）做 RSA-3072 验签，
    # 不为这一个功能引第三方加密库。
    target_link_libraries(leap bcrypt)
endif()

# include 路径指向 libs/
target_include_directories(leap PRIVATE
    "${CMAKE_SOURCE_DIR}/libs"
)

# ========== 公式批量渲染器（开发者工具）==========
# 注意：命令行工具保持原样，不添加 WIN32
add_executable(leap_formula_renderer
    FormulaBatchRenderer.cpp
    FormulaCheatSheet.cpp
    FormulaCheatSheet.h
    MindMapFormulaDialog.cpp
    MindMapFormulaDialog.h
    ${JKQTMATHTEXT_SOURCES}
    ${JKQTCOMMON_SOURCES}
)

target_link_libraries(leap_formula_renderer Qt6::Core Qt6::Widgets Qt6::Svg)

target_include_directories(leap_formula_renderer PRIVATE
    "${CMAKE_SOURCE_DIR}/libs"
)

# Qt Creator 的普通 Build 只生成可执行文件。构建 leap 后复制其直接运行时依赖，
# 使 Qt Creator 的“运行”以及直接双击构建目录中的 leap.exe 都能正常工作。
if(WIN32)
    get_filename_component(LEAP_MINGW_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(LEAP_QT_ROOT "${Qt6_DIR}/../../.." ABSOLUTE)

    add_custom_command(TARGET leap POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/bin/Qt6Core.dll" "$<TARGET_FILE_DIR:leap>/Qt6Core.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/bin/Qt6Gui.dll" "$<TARGET_FILE_DIR:leap>/Qt6Gui.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/bin/Qt6Widgets.dll" "$<TARGET_FILE_DIR:leap>/Qt6Widgets.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/bin/Qt6Svg.dll" "$<TARGET_FILE_DIR:leap>/Qt6Svg.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/bin/Qt6Network.dll" "$<TARGET_FILE_DIR:leap>/Qt6Network.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_MINGW_BIN}/libgcc_s_seh-1.dll" "$<TARGET_FILE_DIR:leap>/libgcc_s_seh-1.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_MINGW_BIN}/libstdc++-6.dll" "$<TARGET_FILE_DIR:leap>/libstdc++-6.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_MINGW_BIN}/libwinpthread-1.dll" "$<TARGET_FILE_DIR:leap>/libwinpthread-1.dll"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:leap>/platforms"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/platforms/qwindows.dll" "$<TARGET_FILE_DIR:leap>/platforms/qwindows.dll"
        # 联网更新用 QNetworkAccessManager：除 Qt6Network.dll 外，还必须带上
        # TLS 后端与网络信息插件，否则 HTTPS 请求会因找不到后端而失败。
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:leap>/tls"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/tls/qcertonlybackend.dll" "$<TARGET_FILE_DIR:leap>/tls/qcertonlybackend.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/tls/qopensslbackend.dll" "$<TARGET_FILE_DIR:leap>/tls/qopensslbackend.dll"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/tls/qschannelbackend.dll" "$<TARGET_FILE_DIR:leap>/tls/qschannelbackend.dll"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:leap>/networkinformation"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/networkinformation/qnetworklistmanager.dll" "$<TARGET_FILE_DIR:leap>/networkinformation/qnetworklistmanager.dll"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:leap>/styles"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/styles/qwindowsvistastyle.dll" "$<TARGET_FILE_DIR:leap>/styles/qwindowsvistastyle.dll"
        # 背景图片支持 JPG：QImageReader 依赖 JPEG 图片插件，不部署就只认识 PNG。
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:leap>/imageformats"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${LEAP_QT_ROOT}/plugins/imageformats/qjpeg.dll" "$<TARGET_FILE_DIR:leap>/imageformats/qjpeg.dll"
        VERBATIM
    )
endif()

# ========== 设置窗口离屏预览（开发者工具）==========
# 只编译设置窗口中与 MindMapNode 无关的部分，用于把配色/控件渲染成 PNG 做视觉回归。
# MindMapNodeStub.cpp 提供设置对话框引用到的三个节点方法，避免把整棵节点依赖拉进来。
add_executable(settings_preview EXCLUDE_FROM_ALL
    tools/SettingsPreviewMain.cpp
    tools/MindMapNodeStub.cpp
    MindMapSettingsDialog.cpp
    MindMapSettingsDialog.h
    SettingsWidgets.cpp
    SettingsWidgets.h
    CanvasBackground.cpp
    CanvasBackground.h
    CanvasBackgroundImage.cpp
    CanvasBackgroundImage.h
    CanvasBackgroundCropDialog.cpp
    CanvasBackgroundCropDialog.h
    UiTheme.h
    ${LEAP_UPDATE_SOURCES}
    ${LEAP_UPDATE_HEADERS}
    leap.qrc
)

target_link_libraries(settings_preview Qt6::Core Qt6::Widgets Qt6::Svg Qt6::Network)

if(WIN32)
    # 设置窗口同样需要 DwmSetWindowAttribute 点亮深色标题栏。
    # 设置页里嵌了 UpdatePage，会间接用到 ManifestSignature 的 CNG 验签。
    target_link_libraries(settings_preview dwmapi bcrypt)
endif()

target_include_directories(settings_preview PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${LEAP_GENERATED_DIR}"
)

# ========== 示例插件（开发者工具）==========
# 一个最小的 leap 插件，用来验证插件机制本身。
# 不参与默认构建：需要时执行
#     cmake --build . --target leap_hello_plugin
# 产物会落在 <build>/plugins/hello/leap_hello_plugin.dll，
# 正好是 leap.exe 启动时扫描的位置，构建完直接运行 leap 就能看到按钮。
add_library(leap_hello_plugin MODULE EXCLUDE_FROM_ALL
    examples/hello-plugin/HelloPlugin.cpp
    examples/hello-plugin/plugin.json
    LeapPluginApi.h
)

target_include_directories(leap_hello_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
)

target_link_libraries(leap_hello_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

set_target_properties(leap_hello_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/hello"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/hello"
)

# minimap_scale：演示 API 3 的视图控制接口（LeapViewControl）。
# 侧边栏里加一个「小地图缩放」按钮，按百分比调小地图大小。
#     cmake --build . --target leap_minimap_scale_plugin
add_library(leap_minimap_scale_plugin MODULE EXCLUDE_FROM_ALL
    examples/minimap_scale/MinimapScalePlugin.cpp
    examples/minimap_scale/plugin.json
    LeapPluginApi.h
)

target_include_directories(leap_minimap_scale_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
)

target_link_libraries(leap_minimap_scale_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

set_target_properties(leap_minimap_scale_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/minimap_scale"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/minimap_scale"
)

# markdown_import：演示 API 4 的批量改写接口（LeapDocumentWriter）。
# 侧边栏里加一个「Markdown」按钮，把粘贴的 Markdown 一次性转成整份导图。
#     cmake --build . --target leap_markdown_import_plugin
add_library(leap_markdown_import_plugin MODULE EXCLUDE_FROM_ALL
    examples/markdown_import/MarkdownImportPlugin.cpp
    examples/markdown_import/plugin.json
    LeapPluginApi.h
)
target_include_directories(leap_markdown_import_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(leap_markdown_import_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

set_target_properties(leap_markdown_import_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/markdown_import"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/markdown_import"
)


# find_replace：内置查找/替换插件（API 5）。
#     cmake --build . --target leap_find_replace_plugin
add_library(leap_find_replace_plugin MODULE EXCLUDE_FROM_ALL
    plugins/find_replace/FindReplacePlugin.cpp
    plugins/find_replace/FindReplacePanel.cpp
    plugins/find_replace/FindReplacePanel.h
    plugins/find_replace/FindReplaceEngine.cpp
    plugins/find_replace/FindReplaceEngine.h
    plugins/find_replace/plugin.json
    LeapPluginApi.h
)
target_include_directories(leap_find_replace_plugin PRIVATE
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_SOURCE_DIR}/plugins/find_replace"
)
target_link_libraries(leap_find_replace_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)
set_target_properties(leap_find_replace_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/find_replace"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/find_replace"
)



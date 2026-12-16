cmake_minimum_required(VERSION 3.16)

project(leap_find_replace_plugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

if(LEAP_PLUGIN_API_DIR)
    # 用户显式指定
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LeapPluginApi.h")
    set(LEAP_PLUGIN_API_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../LeapPluginApi.h")
    set(LEAP_PLUGIN_API_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
else()
    message(FATAL_ERROR
        "找不到 LeapPluginApi.h。请用 -DLEAP_PLUGIN_API_DIR=<目录> 指定它的位置，"
        "或者把它复制到 ${CMAKE_CURRENT_SOURCE_DIR} 下。")
endif()

add_library(leap_find_replace_plugin MODULE
    FindReplacePlugin.cpp
    FindReplacePanel.cpp
    FindReplacePanel.h
    FindReplaceEngine.cpp
    FindReplaceEngine.h
    plugin.json
)

target_include_directories(leap_find_replace_plugin PRIVATE "${LEAP_PLUGIN_API_DIR}")
target_link_libraries(leap_find_replace_plugin PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets)

set_target_properties(leap_find_replace_plugin PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

add_custom_command(TARGET leap_find_replace_plugin POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/plugin.json"
        "$<TARGET_FILE_DIR:leap_find_replace_plugin>/plugin.json"
    COMMENT "复制 plugin.json 到输出目录"
    VERBATIM
)

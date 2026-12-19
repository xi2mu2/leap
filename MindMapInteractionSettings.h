#pragma once

#include <QKeyEvent>
#include <QSettings>
#include <QString>

// 交互相关的全局偏好与纯判定逻辑。
// 放在独立头文件里，设置页和画布使用同一个键名，避免两处各写一份字符串。
namespace MindMapInteraction {

inline QString autoEditOnSelectKey() {
    return QStringLiteral("autoEditOnSelect");
}

// “选中节点时自动进入编辑”当前是否开启。默认关闭。
inline bool autoEditOnSelectEnabled() {
    return QSettings().value(autoEditOnSelectKey(), false).toBool();
}

// 选中态下这个按键是否属于无修饰的单 Enter/Tab。
// 选中态按它新建节点后，开关开启时让新节点直接进入编辑；按住产生的
// 自动重复由视图单独吞掉，避免长按连续建节点。
inline bool isPlainEnterOrTab(int key, Qt::KeyboardModifiers modifiers) {
    const bool isEnter = key == Qt::Key_Return || key == Qt::Key_Enter;
    const bool isTab = key == Qt::Key_Tab;
    if (!isEnter && !isTab) return false;
    const Qt::KeyboardModifiers disallowed =
        Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    return (modifiers & disallowed) == 0;
}

} // namespace MindMapInteraction

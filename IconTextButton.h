#pragma once

#include <QToolButton>

// ============================================================
// 工具栏按钮：横向图标 + 文字。
// iconOnly 模式保留文字作为可访问名称与 tooltip，只隐藏文字。
// ============================================================

class IconTextButton : public QToolButton {
    Q_OBJECT
public:
    explicit IconTextButton(const QString& iconName, const QString& text,
                            QWidget* parent = nullptr);

    void applyStyleSheet();
    void setIconOnly(bool iconOnly);
    // 插件侧栏使用的图标：支持 png / svg，svg 的 currentColor 会按主题替换。
    void setIconFromFile(const QString& iconFilePath);

protected:
    void changeEvent(QEvent* event) override;

private:
    void updateIcon();

    QString m_iconName;
    QString m_iconPath;
    QString m_text;
    bool m_iconOnly = false;
};

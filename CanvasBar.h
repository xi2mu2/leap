#pragma once

#include <QVector>
#include <QWidget>

class QHBoxLayout;
class QLineEdit;
class QScrollArea;
class QToolButton;

// 底部画布栏：左侧“+”，其后是每张画布一个按钮。
// 只负责显示与发出用户意图，不直接修改文档；画布操作由 MainWindow 转给 MindMapDocument。
class CanvasBar : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QString id;
        QString name;
    };

    explicit CanvasBar(QWidget* parent = nullptr);

    void setCanvasItems(const QVector<Item>& items, const QString& currentId);
    // 进入指定画布名称的内联重命名；按钮不存在时忽略。
    void beginRename(const QString& id);
    // 亮/暗主题配色。
    void applyTheme(bool dark);

    QSize sizeHint() const override;

signals:
    void addRequested();
    void canvasActivated(const QString& id);
    void renameRequested(const QString& id, const QString& name);
    void duplicateRequested(const QString& id);
    void deleteRequested(const QString& id);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    QToolButton* canvasButton(const QString& id) const;
    void finishRename(bool commit);
    void showCanvasMenu(const QString& id, const QPoint& globalPos);
    void updateTabsGeometry();

    QVector<Item> m_items;
    QString m_currentId;

    QToolButton* m_addButton = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_tabs = nullptr;
    QHBoxLayout* m_tabsLayout = nullptr;
    QVector<QToolButton*> m_buttons;

    QLineEdit* m_editor = nullptr;
    QToolButton* m_renamingButton = nullptr;
    QString m_renamingId;
};

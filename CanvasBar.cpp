#include "CanvasBar.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>

namespace {
// 按钮最多显示这么多像素宽的名字，超出由 Qt 以省略号截断；存储名不变。
constexpr int kMaxTabWidth = 150;
// 名字用满宽度时按钮的最小/最大宽。实际宽度由 sizeHint 与布局决定。
constexpr int kMinTabWidth = 56;
} // namespace

CanvasBar::CanvasBar(QWidget* parent)
    : QWidget(parent) {
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);

    m_addButton = new QToolButton(this);
    m_addButton->setObjectName(QStringLiteral("canvasAdd"));
    m_addButton->setText(QStringLiteral("+"));
    m_addButton->setToolTip(QStringLiteral("新建画布"));
    m_addButton->setAccessibleName(QStringLiteral("新建画布"));
    m_addButton->setFixedSize(24, 24);
    m_addButton->setCursor(Qt::PointingHandCursor);
    connect(m_addButton, &QToolButton::clicked, this, &CanvasBar::addRequested);
    layout->addWidget(m_addButton);

    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("canvasScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    // 内容宽度可超过视口：关闭 widgetResizable，由 updateTabsGeometry() 显式调整内部
    // 容器宽度，这样横向滚动条才会出现。
    m_scroll->setWidgetResizable(false);
    m_scroll->setFixedHeight(28);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_scroll->viewport()->setAutoFillBackground(false);

    m_tabs = new QWidget(m_scroll);
    m_tabs->setObjectName(QStringLiteral("canvasTabs"));
    m_tabsLayout = new QHBoxLayout(m_tabs);
    m_tabsLayout->setContentsMargins(0, 0, 0, 0);
    m_tabsLayout->setSpacing(4);
    m_tabsLayout->addStretch(1);
    m_scroll->setWidget(m_tabs);
    m_tabs->installEventFilter(this);
    layout->addWidget(m_scroll, 1);
}

QSize CanvasBar::sizeHint() const {
    return QSize(160, 28);
}

void CanvasBar::setCanvasItems(const QVector<Item>& items, const QString& currentId) {
    // 列表变化（删除/重排/提交重命名后刷新）时一律结束正在进行的重命名/拖动，
    // 避免编辑框或拖动状态绑到即将被重建的旧按钮上。
    if (m_editor) finishRename(false);
    finishDrag(false);
    m_items = items;
    m_currentId = currentId;

    // 重新生成按钮。按钮数量通常很少，整组重建最简单，也避免删除/重排后
    // 陈旧按钮和 id 对应错位。
    for (QToolButton* button : m_buttons) {
        m_tabsLayout->removeWidget(button);
        button->deleteLater();
    }
    m_buttons.clear();

    int insertIndex = m_tabsLayout->count() - 1; // stretch 之前
    for (const Item& item : items) {
        auto* button = new QToolButton(m_tabs);
        button->setObjectName(QStringLiteral("canvasTab"));
        button->setProperty("canvasId", item.id);
        button->setProperty("canvasName", item.name);
        const int padding = 20;
        const int desired = qMin(kMaxTabWidth,
                                 qMax(kMinTabWidth, button->fontMetrics().horizontalAdvance(item.name) + padding));
        button->setText(button->fontMetrics().elidedText(item.name, Qt::ElideRight, desired - 8));
        button->setToolTip(item.name);
        button->setCheckable(true);
        button->setChecked(item.id == currentId);
        button->setAutoRaise(false);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedWidth(desired);
        button->setFixedHeight(24);
        button->installEventFilter(this);
        connect(button, &QToolButton::clicked, this, [this, id = item.id]() {
            if (id != m_currentId) emit canvasActivated(id);
        });
        m_tabsLayout->insertWidget(insertIndex++, button);
        m_buttons.append(button);
    }

    updateTabsGeometry();
}

void CanvasBar::updateTabsGeometry() {
    if (!m_tabs || !m_scroll) return;
    // 布局尚未显示时 sizeHint 可能返回 0，这里按按钮实际宽度直接累加，
    // 保证画布多时内容宽度大于视口、能出现横向滚动条。
    int buttonsWidth = 0;
    for (QToolButton* button : m_buttons) buttonsWidth += button->width();
    if (!m_buttons.isEmpty()) buttonsWidth += m_tabsLayout->spacing() * (m_buttons.size() - 1);
    const QMargins margins = m_tabsLayout->contentsMargins();
    buttonsWidth += margins.left() + margins.right();
    const int contentWidth = qMax(buttonsWidth, m_scroll->viewport()->width());
    m_tabs->setMinimumWidth(contentWidth);
    m_tabs->resize(contentWidth, qMax(24, m_scroll->viewport()->height()));
    m_scroll->horizontalScrollBar()->setRange(0, qMax(0, m_tabs->width() - m_scroll->viewport()->width()));
}

void CanvasBar::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // 视口变化后重新计算内容宽度（按钮多时保持横向滚动，不压扁按钮）。
    QMetaObject::invokeMethod(this, [this]() { updateTabsGeometry(); }, Qt::QueuedConnection);
}

QToolButton* CanvasBar::canvasButton(const QString& id) const {
    for (QToolButton* button : m_buttons) {
        if (button->property("canvasId").toString() == id) return button;
    }
    return nullptr;
}

void CanvasBar::beginRename(const QString& id) {
    QToolButton* button = canvasButton(id);
    if (!button) return;
    // 双击进入重命名时可能还留着按下状态，清掉避免重命名后被误判为拖动。
    finishDrag(false);
    if (m_editor) finishRename(false);

    const QString original = button->property("canvasName").toString();
    auto* editor = new QLineEdit(m_tabs);
    editor->setObjectName(QStringLiteral("canvasRename"));
    editor->setText(original);
    editor->selectAll();
    editor->setFixedHeight(22);
    editor->setMinimumWidth(qMax(kMinTabWidth, editor->sizeHint().width()));
    editor->setMaximumWidth(kMaxTabWidth + 40);
    editor->installEventFilter(this);

    // 用输入框替换按钮位置；取消/提交后按钮重新显示。
    const int index = m_tabsLayout->indexOf(button);
    m_tabsLayout->removeWidget(button);
    button->hide();
    m_tabsLayout->insertWidget(index, editor);

    m_editor = editor;
    m_renamingButton = button;
    m_renamingId = id;
    editor->show();
    editor->setFocus();
    connect(editor, &QLineEdit::returnPressed, this, [this]() { finishRename(true); });
    connect(editor, &QLineEdit::editingFinished, this, [this]() { finishRename(true); });
}

void CanvasBar::finishRename(bool commit) {
    if (!m_editor) return;
    QLineEdit* editor = m_editor;
    QToolButton* button = m_renamingButton;
    const QString id = m_renamingId;
    const QString original = button ? button->property("canvasName").toString() : QString();
    const QString text = editor->text().trimmed();
    m_editor = nullptr;
    m_renamingButton = nullptr;
    m_renamingId.clear();

    editor->removeEventFilter(this);
    const int index = m_tabsLayout->indexOf(editor);
    m_tabsLayout->removeWidget(editor);
    editor->deleteLater();
    if (button && canvasButton(id) == button) {
        // 重命名开始时按钮被摘出布局，结束时要放回原位置，否则它不会再参与排版。
        m_tabsLayout->insertWidget(index >= 0 ? index : 0, button);
        button->show();
        if (commit && !text.isEmpty() && text != original) {
            emit renameRequested(id, text);
        } else if (!commit || text.isEmpty()) {
            // 取消或空值：保持原名显示。提交成功后名称由 setCanvasItems 刷新。
            button->setText(button->fontMetrics().elidedText(original, Qt::ElideRight,
                                                             button->width() - 8));
        }
    }
}

int CanvasBar::dragTargetIndex(const QPoint& globalPos) const {
    if (!m_tabs || !m_dragButton) return -1;
    const QPoint pos = m_tabs->mapFromGlobal(globalPos);
    // 目标序号 = 拖动后该按钮前面应有几张画布：指针越过了中心点的其他按钮。
    int target = 0;
    for (QToolButton* button : m_buttons) {
        if (button == m_dragButton) continue;
        const QPoint center = button->geometry().center();
        if (center.x() < pos.x()) ++target;
    }
    return qBound(0, target, m_buttons.size() - 1);
}

void CanvasBar::applyDragTarget(int targetIndex) {
    if (!m_dragButton || targetIndex < 0) return;
    const int oldIndex = m_buttons.indexOf(m_dragButton);
    if (oldIndex < 0 || oldIndex == targetIndex) return;

    m_buttons.move(oldIndex, targetIndex);
    m_tabsLayout->removeWidget(m_dragButton);
    m_tabsLayout->insertWidget(targetIndex, m_dragButton);
    m_tabsLayout->activate();
    updateTabsGeometry();
}

void CanvasBar::beginDrag(QToolButton* button, const QPoint& globalPos) {
    if (!button || !m_buttons.contains(button)) return;
    m_dragButton = button;
    m_dragStartIndex = m_buttons.indexOf(button);
    m_dragging = true;
    m_dragPressGlobalPos = globalPos;
    button->setDown(false);
    button->setCursor(Qt::ClosedHandCursor);
    updateTabsGeometry();
}

void CanvasBar::updateDrag(const QPoint& globalPos) {
    if (!m_dragging || !m_dragButton) return;
    const int target = dragTargetIndex(globalPos);
    if (target >= 0 && target != m_buttons.indexOf(m_dragButton)) {
        applyDragTarget(target);
    }
}

void CanvasBar::finishDrag(bool commit) {
    if (!m_dragging && !m_dragButton && !m_pressedButton) return;
    QToolButton* button = m_dragButton;
    const bool wasDragging = m_dragging;
    const int startIndex = m_dragStartIndex;
    m_dragging = false;
    m_dragButton = nullptr;
    m_dragStartIndex = -1;
    m_pressedButton = nullptr;
    if (button) {
        button->setCursor(Qt::PointingHandCursor);
    }
    if (wasDragging && button && commit) {
        const int target = m_buttons.indexOf(button);
        if (target >= 0 && target != startIndex) {
            emit canvasMoveRequested(button->property("canvasId").toString(), target);
        }
    }
}

void CanvasBar::showCanvasMenu(const QString& id, const QPoint& globalPos) {
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* rename = menu->addAction(QStringLiteral("重命名"));
    QAction* duplicate = menu->addAction(QStringLiteral("复制画布"));
    QAction* remove = menu->addAction(QStringLiteral("删除画布"));
    remove->setEnabled(m_items.size() > 1);
    connect(rename, &QAction::triggered, this, [this, id]() { beginRename(id); });
    connect(duplicate, &QAction::triggered, this, [this, id]() { emit duplicateRequested(id); });
    connect(remove, &QAction::triggered, this, [this, id]() { emit deleteRequested(id); });
    menu->popup(globalPos);
}

bool CanvasBar::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_tabs && event->type() == QEvent::ContextMenu) {
        // 空白处右键不弹出画布菜单。
        return true;
    }
    if (auto* button = qobject_cast<QToolButton*>(watched)) {
        if (button->objectName() == QLatin1String("canvasTab")) {
            const QString id = button->property("canvasId").toString();
            if (event->type() == QEvent::MouseButtonPress) {
                auto* mouse = static_cast<QMouseEvent*>(event);
                if (mouse->button() == Qt::LeftButton && !m_dragging) {
                    m_pressedButton = button;
                    m_dragPressGlobalPos = mouse->globalPosition().toPoint();
                }
            } else if (event->type() == QEvent::MouseMove) {
                auto* mouse = static_cast<QMouseEvent*>(event);
                if (m_pressedButton == button && (mouse->buttons() & Qt::LeftButton)) {
                    if (!m_dragging) {
                        const QPoint delta = mouse->globalPosition().toPoint() - m_dragPressGlobalPos;
                        if (delta.manhattanLength() >= QApplication::startDragDistance()) {
                            beginDrag(button, mouse->globalPosition().toPoint());
                        }
                    }
                    if (m_dragging) {
                        updateDrag(mouse->globalPosition().toPoint());
                        return true;
                    }
                }
            } else if (event->type() == QEvent::MouseButtonRelease && m_dragging
                       && button == m_dragButton) {
                updateDrag(static_cast<QMouseEvent*>(event)->globalPosition().toPoint());
                finishDrag(true);
                // 拖完松手不能同时触发切换；按钮的 clicked 由这里吞掉。
                return true;
            } else if (event->type() == QEvent::MouseButtonRelease && m_pressedButton == button) {
                m_pressedButton = nullptr;
            } else if (event->type() == QEvent::MouseButtonDblClick) {
                if (static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
                    beginRename(id);
                    return true;
                }
            } else if (event->type() == QEvent::ContextMenu) {
                // 只让画布按钮触发右键菜单；右键空白已在上面吞掉。
                showCanvasMenu(id, static_cast<QContextMenuEvent*>(event)->globalPos());
                return true;
            }
        }
    }
    if (auto* editor = qobject_cast<QLineEdit*>(watched)) {
        if (event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Escape) {
                finishRename(false);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void CanvasBar::applyTheme(bool dark) {
    const QString style = dark
        ? QStringLiteral(
              "QToolButton#canvasAdd { background: transparent; border: 0; border-radius: 5px; color: #b8bec8; font-size: 17px; padding: 0; }"
              "QToolButton#canvasAdd:hover { background-color: #343a43; color: #f1f3f4; }"
              "QToolButton#canvasTab { background: transparent; border: 1px solid transparent; border-radius: 5px; color: #9aa0a6; font-size: 12px; padding: 0 8px; text-align: center; }"
              "QToolButton#canvasTab:hover { background-color: #2d333b; color: #e8eaed; }"
              "QToolButton#canvasTab:checked { background-color: #343a43; border-color: #4a525d; color: #ffffff; font-weight: 600; }"
              "QLineEdit#canvasRename { background: #2d333b; border: 1px solid #5f6b7a; border-radius: 4px; color: #ffffff; font-size: 12px; padding: 0 6px; selection-background-color: #4b5563; }"
              "QScrollArea#canvasScroll { background: transparent; border: 0; }"
              "QScrollArea#canvasScroll > QWidget > QWidget { background: transparent; }"
              "QScrollBar:horizontal { height: 4px; background: transparent; }"
              "QScrollBar::handle:horizontal { background: #5a6270; border-radius: 2px; min-width: 20px; }"
              "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }")
        : QStringLiteral(
              "QToolButton#canvasAdd { background: transparent; border: 0; border-radius: 5px; color: #5f6368; font-size: 17px; padding: 0; }"
              "QToolButton#canvasAdd:hover { background-color: #e8f0fe; color: #1a73e8; }"
              "QToolButton#canvasTab { background: transparent; border: 1px solid transparent; border-radius: 5px; color: #5f6368; font-size: 12px; padding: 0 8px; text-align: center; }"
              "QToolButton#canvasTab:hover { background-color: #f1f3f4; color: #202124; }"
              "QToolButton#canvasTab:checked { background-color: #e8f0fe; border-color: #d2e3fc; color: #1a73e8; font-weight: 600; }"
              "QLineEdit#canvasRename { background: #ffffff; border: 1px solid #93c5fd; border-radius: 4px; color: #1f2937; font-size: 12px; padding: 0 6px; }"
              "QScrollArea#canvasScroll { background: transparent; border: 0; }"
              "QScrollArea#canvasScroll > QWidget > QWidget { background: transparent; }"
              "QScrollBar:horizontal { height: 4px; background: transparent; }"
              "QScrollBar::handle:horizontal { background: #c0c4cc; border-radius: 2px; min-width: 20px; }"
              "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }");
    setStyleSheet(style);
}

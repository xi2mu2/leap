#pragma once

#include <QWidget>

class QFrame;
class QLabel;
class QGraphicsOpacityEffect;
class QGraphicsDropShadowEffect;
class QPropertyAnimation;
class QTimer;

// 加载浮层底部的细进度条：确定进度显示蓝色填充，不确定进度显示一段滑动的蓝色块。
class LoadingProgressBar : public QWidget {
public:
    explicit LoadingProgressBar(QWidget* parent = nullptr);

    void setDeterminate(int current, int total);
    void setIndeterminate();
    void applyTheme(bool dark);

    bool isDeterminate() const { return m_determinate; }
    int current() const { return m_current; }
    int total() const { return m_total; }
    qreal fraction() const;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void syncTimer();

    bool m_determinate = false;
    int m_current = 0;
    int m_total = 0;
    qreal m_phase = 0.0;
    bool m_dark = false;
    QTimer* m_timer = nullptr;
};

// 主界面画布区顶部的加载浮层。不阻挡整个窗口，只在画布区上显示：
// 读取文件、解析、创建节点、计算布局都共用这一个控件。短任务延迟出现，
// 完成/取消后淡出。
class LoadingOverlay : public QWidget {
    Q_OBJECT
public:
    explicit LoadingOverlay(QWidget* parent = nullptr);

    // 开始一次加载。加载期间不接收用户输入（画布区与主界面交互由主窗口锁定）。
    void begin(const QString& title, const QString& detail);
    // 更新标题/说明与进度形态。determinate 为 true 时显示 current/total。
    void setState(const QString& title, const QString& detail, bool determinate,
                  int current = 0, int total = 0);
    void setProgress(bool determinate, int current = 0, int total = 0);
    // 结束当前加载；如果浮层已经出现则淡出。
    void finish();
    // 跳过延迟直接显示（大文件读取/解析前调用，避免界面先空白卡住）。
    void showNow();

    bool isActive() const { return m_active; }
    void applyTheme(bool dark);

    // 供测试与上层查询状态。
    QString titleText() const;
    QString detailText() const;
    bool isDeterminate() const;
    LoadingProgressBar* progressBar() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    void layoutCard();
    void updateLabels();
    void onFadeFinished();

    QFrame* m_card = nullptr;
    QLabel* m_iconLabel = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_detailLabel = nullptr;
    LoadingProgressBar* m_progress = nullptr;

    QGraphicsOpacityEffect* m_opacity = nullptr;
    QGraphicsDropShadowEffect* m_shadow = nullptr;
    QPropertyAnimation* m_fadeAnimation = nullptr;
    QTimer* m_showDelayTimer = nullptr;

    bool m_active = false;
    bool m_dark = false;
    QString m_title;
    QString m_detail;
};

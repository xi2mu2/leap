#include "FindReplacePanel.h"
#include "FindReplaceEngine.h"
#include "LeapPluginApi.h"

#include <QAction>
#include <QApplication>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVector>

class FindReplacePlugin : public QObject, public LeapPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LEAP_PLUGIN_IID FILE "plugin.json")
    Q_INTERFACES(LeapPlugin)

public:
    bool activate(LeapHost* host, QString* errorMessage) override;
    void deactivate() override;

private:
    void showPanel();
    void refreshMatches(int preferredIndex = 0);
    void selectMatch(int index);
    void nextMatch();
    void previousMatch();

    LeapHost* m_host = nullptr;
    LeapDocumentWriter* m_writer = nullptr;
    LeapNavigator* m_navigator = nullptr;
    QPointer<FindReplacePanel> m_panel;
    QVector<FindMatch> m_matches;
    int m_currentIndex = -1;
};

bool FindReplacePlugin::activate(LeapHost* host, QString* errorMessage) {
    if (!host) {
        if (errorMessage) *errorMessage = QStringLiteral("宿主接口为空");
        return false;
    }
    m_writer = dynamic_cast<LeapDocumentWriter*>(host);
    if (!m_writer) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("宿主没有提供 LeapDocumentWriter（API 4+）");
        }
        return false;
    }
    m_navigator = dynamic_cast<LeapNavigator*>(host);
    if (!m_navigator) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("宿主没有提供 LeapNavigator（API 5）");
        }
        return false;
    }
    m_host = host;

    LeapToolbarButtonSpec spec;
    spec.text = QStringLiteral("查找");
    spec.tooltip = QStringLiteral("在整份导图中查找和替换文本");
    spec.shortcut = QStringLiteral("Ctrl+F");
    QAction* action = host->addToolbarButton(spec);
    if (!action) {
        if (errorMessage) *errorMessage = QStringLiteral("无法在插件侧边栏注册入口");
        return false;
    }
    connect(action, &QAction::triggered, this, &FindReplacePlugin::showPanel);
    return true;
}

void FindReplacePlugin::deactivate() {
    if (m_panel) m_panel->close();
    m_host = nullptr;
    m_writer = nullptr;
    m_navigator = nullptr;
    m_matches.clear();
    m_currentIndex = -1;
}

void FindReplacePlugin::showPanel() {
    if (!m_host) return;
    if (m_panel) {
        m_panel->raise();
        m_panel->activateWindow();
        m_panel->focusQuery();
        return;
    }

    auto* panel = new FindReplacePanel(QApplication::activeWindow());
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->applyHostColors(m_host);
    connect(panel, &FindReplacePanel::searchChanged, this, [this]() {
        refreshMatches(0);
    });
    connect(panel, &FindReplacePanel::previousRequested, this,
            &FindReplacePlugin::previousMatch);
    connect(panel, &FindReplacePanel::nextRequested, this,
            &FindReplacePlugin::nextMatch);
    connect(panel, &FindReplacePanel::matchActivated, this,
            &FindReplacePlugin::selectMatch);
    m_panel = panel;
    panel->show();
    panel->focusQuery();
    refreshMatches(0);
}

void FindReplacePlugin::refreshMatches(int preferredIndex) {
    if (!m_host || !m_panel) return;
    const QString query = m_panel->query();
    if (query.isEmpty()) {
        m_matches.clear();
        m_currentIndex = -1;
        m_panel->setMatches(m_matches, m_currentIndex);
        m_panel->setStatus(QString());
        return;
    }

    const FindOptions options = m_panel->options();
    QString error;
    if (!FindReplaceEngine::validatePattern(query, options, &error)) {
        m_matches.clear();
        m_currentIndex = -1;
        m_panel->setMatches(m_matches, m_currentIndex);
        m_panel->setStatus(QStringLiteral("正则表达式无效：%1").arg(error), true);
        return;
    }

    m_matches = FindReplaceEngine::findMatches(m_host->documentToJson(), query, options);
    if (m_matches.isEmpty()) {
        m_currentIndex = -1;
    } else if (preferredIndex < 0) {
        m_currentIndex = 0;
    } else if (preferredIndex >= m_matches.size()) {
        m_currentIndex = m_matches.size() - 1;
    } else {
        m_currentIndex = preferredIndex;
    }
    m_panel->setMatches(m_matches, m_currentIndex);
    m_panel->setStatus(m_matches.isEmpty() ? QStringLiteral("没有匹配") : QString());
}

void FindReplacePlugin::selectMatch(int index) {
    if (!m_panel || index < 0 || index >= m_matches.size()) return;
    m_currentIndex = index;
    m_panel->setMatches(m_matches, m_currentIndex);
    if (!m_navigator->selectNodeById(m_matches.at(index).nodeId)) {
        m_panel->setStatus(QStringLiteral("无法定位到节点"), true);
    }
}

void FindReplacePlugin::nextMatch() {
    if (!m_panel || m_matches.isEmpty()) return;
    const int next = (m_currentIndex < 0 || m_currentIndex + 1 >= m_matches.size())
        ? 0 : m_currentIndex + 1;
    selectMatch(next);
}

void FindReplacePlugin::previousMatch() {
    if (!m_panel || m_matches.isEmpty()) return;
    const int prev = (m_currentIndex <= 0) ? m_matches.size() - 1 : m_currentIndex - 1;
    selectMatch(prev);
}

#include "FindReplacePlugin.moc"

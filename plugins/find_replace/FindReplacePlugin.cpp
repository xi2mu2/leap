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

class FindReplacePlugin : public QObject, public LeapPlugin, public LeapEventSink {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID LEAP_PLUGIN_IID FILE "plugin.json")
    Q_INTERFACES(LeapPlugin LeapEventSink)

public:
    bool activate(LeapHost* host, QString* errorMessage) override;
    void deactivate() override;

    void onDocumentChanged() override;
    void onSelectionChanged(bool hasSelection) override;
    void onThemeChanged(bool dark) override;
    void onDocumentLoaded(const QString& filePath) override;

private:
    void showPanel();
    void refreshMatches(int preferredIndex = 0);
    void selectMatch(int index);
    void nextMatch();
    void previousMatch();
    void replaceCurrent();
    void replaceAll();

    LeapHost* m_host = nullptr;
    LeapDocumentWriter* m_writer = nullptr;
    LeapNavigator* m_navigator = nullptr;
    QPointer<FindReplacePanel> m_panel;
    QVector<FindMatch> m_matches;
    QTimer m_refreshTimer;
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

    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(150);
    connect(&m_refreshTimer, &QTimer::timeout, this, [this]() {
        if (m_panel) refreshMatches(m_currentIndex);
    });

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
    m_refreshTimer.stop();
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

    FindOptions options;
    options.caseSensitive = m_host->pluginSetting(QStringLiteral("caseSensitive"), false).toBool();
    options.wholeWord = m_host->pluginSetting(QStringLiteral("wholeWord"), false).toBool();
    options.useRegex = m_host->pluginSetting(QStringLiteral("useRegex"), false).toBool();
    panel->setOptions(options);

    const int width = m_host->pluginSetting(QStringLiteral("windowWidth"), 520).toInt();
    const int height = m_host->pluginSetting(QStringLiteral("windowHeight"), 460).toInt();
    if (width > 0 && height > 0) panel->resize(width, height);

    connect(panel, &FindReplacePanel::searchChanged, this, [this, panel]() {
        if (m_host) {
            const FindOptions current = panel->options();
            m_host->setPluginSetting(QStringLiteral("caseSensitive"), current.caseSensitive);
            m_host->setPluginSetting(QStringLiteral("wholeWord"), current.wholeWord);
            m_host->setPluginSetting(QStringLiteral("useRegex"), current.useRegex);
        }
        refreshMatches(0);
    });
    connect(panel, &FindReplacePanel::closed, this, [this](const QSize& size) {
        if (!m_host || size.width() <= 0 || size.height() <= 0) return;
        m_host->setPluginSetting(QStringLiteral("windowWidth"), size.width());
        m_host->setPluginSetting(QStringLiteral("windowHeight"), size.height());
    });
    connect(panel, &FindReplacePanel::previousRequested, this,
            &FindReplacePlugin::previousMatch);
    connect(panel, &FindReplacePanel::nextRequested, this,
            &FindReplacePlugin::nextMatch);
    connect(panel, &FindReplacePanel::matchActivated, this,
            &FindReplacePlugin::selectMatch);
    connect(panel, &FindReplacePanel::replaceRequested, this,
            &FindReplacePlugin::replaceCurrent);
    connect(panel, &FindReplacePanel::replaceAllRequested, this,
            &FindReplacePlugin::replaceAll);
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

void FindReplacePlugin::replaceCurrent() {
    if (!m_panel || !m_host || !m_writer) return;
    if (m_matches.isEmpty() || m_currentIndex < 0 || m_currentIndex >= m_matches.size()) {
        m_panel->setStatus(QStringLiteral("没有可替换的匹配"), true);
        return;
    }
    const FindMatch match = m_matches.at(m_currentIndex);
    QJsonObject doc = m_host->documentToJson();
    QString error;
    if (!FindReplaceEngine::replaceOne(doc, match, m_panel->replacement(), &error)) {
        m_panel->setStatus(error.isEmpty() ? QStringLiteral("替换失败") : error, true);
        return;
    }
    if (!m_writer->replaceDocument(doc)) {
        m_panel->setStatus(QStringLiteral("替换文档失败"), true);
        return;
    }
    const int oldIndex = m_currentIndex;
    m_panel->setStatus(QStringLiteral("已替换 1 处"));
    QTimer::singleShot(0, this, [this, oldIndex]() {
        if (!m_panel) return;
        refreshMatches(oldIndex);
        if (m_currentIndex >= 0) selectMatch(m_currentIndex);
    });
}

void FindReplacePlugin::replaceAll() {
    if (!m_panel || !m_host || !m_writer) return;
    QJsonObject doc = m_host->documentToJson();
    QString error;
    const int replaced = FindReplaceEngine::replaceAll(
        doc, m_panel->query(), m_panel->replacement(), m_panel->options(), &error);
    if (!error.isEmpty()) {
        m_panel->setStatus(error, true);
        return;
    }
    if (replaced == 0) {
        m_panel->setStatus(QStringLiteral("没有可替换的匹配"), true);
        return;
    }
    if (!m_writer->replaceDocument(doc)) {
        m_panel->setStatus(QStringLiteral("替换文档失败"), true);
        return;
    }
    m_panel->setStatus(QStringLiteral("已替换 %1 处").arg(replaced));
    QTimer::singleShot(0, this, [this]() {
        if (!m_panel) return;
        refreshMatches(0);
        if (m_currentIndex >= 0) selectMatch(0);
    });
}

void FindReplacePlugin::onDocumentChanged() {
    if (m_panel) m_refreshTimer.start();
}

void FindReplacePlugin::onSelectionChanged(bool) {}

void FindReplacePlugin::onThemeChanged(bool) {
    if (m_panel && m_host) m_panel->applyHostColors(m_host);
}

void FindReplacePlugin::onDocumentLoaded(const QString&) {
    if (!m_panel) return;
    m_matches.clear();
    m_currentIndex = -1;
    m_panel->setMatches(m_matches, m_currentIndex);
    m_refreshTimer.start();
}

#include "FindReplacePlugin.moc"

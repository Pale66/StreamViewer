#pragma once

#include "app/config.h"
#include "app/log_reader.h"
#include "services/components.h"

#include <QDateTime>
#include <QWidget>

#include <array>
#include <functional>

class ComponentService;
class QCheckBox;
class QComboBox;
class QHideEvent;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QSpinBox;
class QTabWidget;
class QTimer;
class SettingsStore;

// Settings tabs: General (stored settings), Components (on-demand runtime
// component downloads), and Logs (read-only log viewer).
class SettingsPage final : public QWidget
{
    Q_OBJECT

public:
    SettingsPage(SettingsStore& settingsStore, const Config& initialConfig,
                 ComponentService& componentService, std::function<int()> chatTileCountProvider,
                 std::function<void()> releaseChatResources, QWidget* parent = nullptr);

    void reload();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

signals:
    void refreshAvatarsRequested();

private:
    void populate(const Config& config);
    Config collect() const;
    void save();
    void showNotice(const QString& message, bool error);

    struct ComponentWidgets
    {
        QLabel* summary = nullptr;
        QLabel* message = nullptr;
        QProgressBar* progress = nullptr;
        QPushButton* install = nullptr;
        QPushButton* check = nullptr;
        QPushButton* cancel = nullptr;
        QPushButton* remove = nullptr;
    };
    void updateComponent(ComponentKind kind);
    void refreshComponents();
    void removeComponent(ComponentKind kind);
    void showComponentNotice(const QString& message, bool error);

    void rebuildLogFileList();
    void refreshLog();
    void updateLogTimer();
    void updateLogPathLabel(const LogReader::Tail& tail);
    void scrollLogToBottom();
    bool atLogBottom() const;

    SettingsStore& m_store;
    ComponentService& m_componentService;
    Config m_config;
    std::function<int()> m_chatTileCount;
    std::function<void()> m_releaseChatResources;

    QSpinBox* m_columns = nullptr;
    QSpinBox* m_sidebarWidth = nullptr;
    QSpinBox* m_previewEveryN = nullptr;
    QSpinBox* m_previewConcurrency = nullptr;
    QSpinBox* m_previewResolveTtl = nullptr;
    QCheckBox* m_previewTwitch = nullptr;
    QCheckBox* m_previewKick = nullptr;
    QCheckBox* m_previewYouTube = nullptr;
    QSpinBox* m_statusInterval = nullptr;
    QLineEdit* m_ytdlpPath = nullptr;
    QLineEdit* m_ffmpegPath = nullptr;
    QLineEdit* m_webviewRuntimePath = nullptr;
    QLineEdit* m_defaultQuality = nullptr;
    QSpinBox* m_staleUrlMinutes = nullptr;
    QComboBox* m_dvrMode = nullptr;
    QLineEdit* m_dvrDirectory = nullptr;
    QSpinBox* m_dvrWindowMinutes = nullptr;
    QSpinBox* m_dvrDiskLimitMb = nullptr;
    QLineEdit* m_cookiesFile = nullptr;
    QSpinBox* m_avatarRefreshHours = nullptr;
    QComboBox* m_loggingLevel = nullptr;
    QLabel* m_notice = nullptr;

    QTabWidget* m_tabs = nullptr;
    QLabel* m_componentsNotice = nullptr;
    std::array<ComponentWidgets, 3> m_componentWidgets;
    QWidget* m_logsTab = nullptr;
    QComboBox* m_logFile = nullptr;
    QCheckBox* m_followLog = nullptr;
    QPlainTextEdit* m_logView = nullptr;
    QLabel* m_logPath = nullptr;
    QTimer* m_logTimer = nullptr;
    QString m_logPathValue;
    qint64 m_logLastSize = -1;
    QDateTime m_logLastModified;
};

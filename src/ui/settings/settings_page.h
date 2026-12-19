#pragma once

#include "app/config.h"
#include "app/log_reader.h"

#include <QDateTime>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QHideEvent;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QShowEvent;
class QSpinBox;
class QTabWidget;
class QTimer;
class SettingsStore;

// Simple form over the stored settings, grouped by the section/key layout
// they use in the SQLite settings table, plus a read-only log viewer.
class SettingsPage final : public QWidget
{
    Q_OBJECT

public:
    SettingsPage(SettingsStore& settingsStore, const Config& initialConfig, QWidget* parent = nullptr);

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

    void rebuildLogFileList();
    void refreshLog();
    void updateLogTimer();
    void updateLogPathLabel(const LogReader::Tail& tail);
    void scrollLogToBottom();
    bool atLogBottom() const;

    SettingsStore& m_store;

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

#pragma once

#include "app/config.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class SettingsStore;

// Simple form over the stored settings, grouped by the section/key layout
// they use in the SQLite settings table.
class SettingsPage final : public QWidget
{
    Q_OBJECT

public:
    SettingsPage(SettingsStore& settingsStore, const Config& initialConfig, QWidget* parent = nullptr);

    void reload();

private:
    void populate(const Config& config);
    Config collect() const;
    void save();
    void showNotice(const QString& message, bool error);

    SettingsStore& m_store;

    QSpinBox* m_columns = nullptr;
    QSpinBox* m_sidebarWidth = nullptr;
    QSpinBox* m_previewInterval = nullptr;
    QSpinBox* m_previewConcurrency = nullptr;
    QSpinBox* m_previewResolveTtl = nullptr;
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
};

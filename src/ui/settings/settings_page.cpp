#include "ui/settings/settings_page.h"

#include "app/build_info.h"
#include "app/logging.h"
#include "database/settings_store.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int kLogTailLines = 5000;
constexpr qint64 kLogTailBytes = 512 * 1024;
constexpr int kLogRefreshMs = 1000;

void addField(QFormLayout* form, const QString& key, QWidget* editor, const QString& tooltip,
              const QString& range = QString())
{
    auto* label = new QLabel(range.isEmpty() ? key : QStringLiteral("%1 (%2)").arg(key, range));
    label->setBuddy(editor);
    label->setStyleSheet(QStringLiteral("color: #c6cad2;"));
    QString fullTooltip = tooltip;
    if (!range.isEmpty()) {
        fullTooltip += QStringLiteral(" Range: %1.").arg(range);
        editor->setAccessibleDescription(QStringLiteral("Range: %1").arg(range));
    }
    editor->setToolTip(fullTooltip);
    editor->setAccessibleName(key);
    form->addRow(label, editor);
}

QFormLayout* addSection(QVBoxLayout* layout, const QString& title)
{
    auto* group = new QGroupBox(title);
    auto* form = new QFormLayout(group);
    form->setContentsMargins(12, 14, 12, 12);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(group);
    return form;
}

QString formatFileSize(qint64 bytes)
{
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(QString::number(bytes / 1024.0, 'f', 1));
    }
    return QStringLiteral("%1 MB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
}

} // namespace

SettingsPage::SettingsPage(SettingsStore& settingsStore, const Config& initialConfig, QWidget* parent)
    : QWidget(parent)
    , m_store(settingsStore)
{
    setObjectName(QStringLiteral("settingsPage"));
    setStyleSheet(QStringLiteral(
        "QGroupBox { border: 1px solid #333842; border-radius: 6px; margin-top: 12px; padding-top: 4px;"
        " color: #c6cad2; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #8f96a3;"
        " font-weight: bold; }"
        "QLineEdit, QSpinBox, QComboBox { background: #22252b; color: #e6e8ec; border: 1px solid #333842;"
        " border-radius: 4px; padding: 4px 6px; }"
        "QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #3d7eff; }"
        "QCheckBox { color: #c6cad2; }"
        "QTabWidget::pane { border: 1px solid #333842; border-radius: 6px; top: -1px; }"
        "QTabBar::tab { background: #22252b; color: #8f96a3; border: 1px solid #333842;"
        " border-top-left-radius: 6px; border-top-right-radius: 6px; padding: 6px 16px; margin-right: 4px; }"
        "QTabBar::tab:selected { background: #2e3440; color: #e6e8ec; }"
        "QTabBar::tab:hover { color: #e6e8ec; }"
        "QPlainTextEdit#logView { background: #1b1d22; color: #d7dae0; border: 1px solid #333842;"
        " border-radius: 4px; padding: 6px; }"
        "QPushButton#logToolbarButton { background: #2e3440; color: #e6e8ec; border: 1px solid #4b5160;"
        " border-radius: 4px; padding: 5px 12px; }"
        "QPushButton#logToolbarButton:hover { border-color: #3d7eff; }"
        "QPushButton#logToolbarButton:pressed { background: #3d7eff; border-color: #3d7eff; }"
        "QPushButton#settingsActionButton { background: #2e3440; color: #e6e8ec; border: 1px solid #4b5160;"
        " border-radius: 4px; padding: 5px 12px; }"
        "QPushButton#settingsActionButton:hover { border-color: #3d7eff; }"
        "QPushButton#settingsActionButton:pressed { background: #3d7eff; border-color: #3d7eff; }"
        "QPushButton#saveSettingsButton { background: #2e3440; color: #e6e8ec; border: 1px solid #4b5160;"
        " border-radius: 4px; padding: 6px 18px; }"
        "QPushButton#saveSettingsButton:hover { border-color: #3d7eff; }"
        "QPushButton#saveSettingsButton:pressed { background: #3d7eff; border-color: #3d7eff; }"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 18, 24, 18);
    root->setSpacing(10);

    auto* title = new QLabel(QStringLiteral("Settings"));
    title->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 600; color: #e6e8ec;"));
    root->addWidget(title);

    auto* hint = new QLabel(QStringLiteral(
        "Settings are stored in the local database. Changes take effect after restarting Stream Viewer."));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: #8f96a3;"));
    root->addWidget(hint);

    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName(QStringLiteral("settingsTabs"));
    m_tabs->setAccessibleName(QStringLiteral("Settings sections"));
    root->addWidget(m_tabs, 1);

    // ---------------------------------------------------------------------
    // General tab: the mirrored settings sections.
    // ---------------------------------------------------------------------
    auto* generalTab = new QWidget(m_tabs);
    auto* generalLayout = new QVBoxLayout(generalTab);
    generalLayout->setContentsMargins(10, 10, 10, 10);
    generalLayout->setSpacing(0);

    auto* scroll = new QScrollArea(generalTab);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; }"
        "QScrollArea > QWidget > QWidget { background: transparent; }"));

    auto* content = new QWidget(scroll);
    auto* sections = new QVBoxLayout(content);
    sections->setContentsMargins(0, 0, 8, 8);
    sections->setSpacing(4);

    // [ui]
    QFormLayout* uiForm = addSection(sections, QStringLiteral("[ui]"));
    m_columns = new QSpinBox();
    m_columns->setRange(1, 10);
    addField(uiForm, QStringLiteral("columns"), m_columns,
             QStringLiteral("Channel browser column count."), QStringLiteral("1-10"));
    m_sidebarWidth = new QSpinBox();
    m_sidebarWidth->setRange(Config::kSidebarMinWidth, Config::kSidebarMaxWidth);
    addField(uiForm, QStringLiteral("sidebar_width"), m_sidebarWidth,
             QStringLiteral("Remembered sidebar width in pixels; updated when the application closes."),
             QStringLiteral("%1-%2").arg(Config::kSidebarMinWidth).arg(Config::kSidebarMaxWidth));

    // [preview]
    QFormLayout* previewForm = addSection(sections, QStringLiteral("[preview]"));
    m_previewEveryN = new QSpinBox();
    m_previewEveryN->setRange(1, 3600);
    addField(previewForm, QStringLiteral("every_n_status_checks"), m_previewEveryN,
             QStringLiteral("Retrieve a preview on every Nth successful online status check."),
             QStringLiteral("1-3600"));
    m_previewConcurrency = new QSpinBox();
    m_previewConcurrency->setRange(1, 8);
    addField(previewForm, QStringLiteral("concurrency"), m_previewConcurrency,
             QStringLiteral("Maximum concurrent capture jobs."), QStringLiteral("1-8"));
    m_previewResolveTtl = new QSpinBox();
    m_previewResolveTtl->setRange(1, 60);
    addField(previewForm, QStringLiteral("resolve_ttl_minutes"), m_previewResolveTtl,
             QStringLiteral("How long a resolved preview source is cached, in minutes."),
             QStringLiteral("1-60 min"));
    m_previewTwitch = new QCheckBox(QStringLiteral("Fetch and update previews"));
    addField(previewForm, QStringLiteral("twitch_enabled"), m_previewTwitch,
             QStringLiteral("Disable to stop resolving and capturing Twitch previews. "
                            "Online tiles keep the avatar or placeholder instead."));
    m_previewKick = new QCheckBox(QStringLiteral("Fetch and update previews"));
    addField(previewForm, QStringLiteral("kick_enabled"), m_previewKick,
             QStringLiteral("Disable to stop resolving and capturing Kick previews. "
                            "Online tiles keep the avatar or placeholder instead."));
    m_previewYouTube = new QCheckBox(QStringLiteral("Fetch and update previews"));
    addField(previewForm, QStringLiteral("youtube_enabled"), m_previewYouTube,
             QStringLiteral("Disable to stop resolving and capturing YouTube previews. "
                            "Online tiles keep the avatar or placeholder instead."));

    // [status]
    QFormLayout* statusForm = addSection(sections, QStringLiteral("[status]"));
    m_statusInterval = new QSpinBox();
    m_statusInterval->setRange(5, 3600);
    addField(statusForm, QStringLiteral("interval_seconds"), m_statusInterval,
             QStringLiteral("Online-status probe interval per channel, in seconds."),
             QStringLiteral("5-3600 s"));

    // [media]
    QFormLayout* mediaForm = addSection(sections, QStringLiteral("[media]"));
    m_ytdlpPath = new QLineEdit();
    m_ytdlpPath->setPlaceholderText(QStringLiteral("Next to the executable when empty"));
    addField(mediaForm, QStringLiteral("ytdlp_path"), m_ytdlpPath,
             QStringLiteral("Override for yt-dlp.exe. Empty means next to the executable."));
    m_ffmpegPath = new QLineEdit();
    m_ffmpegPath->setPlaceholderText(QStringLiteral("Next to the executable when empty"));
    addField(mediaForm, QStringLiteral("ffmpeg_path"), m_ffmpegPath,
             QStringLiteral("Override for ffmpeg.exe. Empty means next to the executable."));

    // [playback]
    QFormLayout* playbackForm = addSection(sections, QStringLiteral("[playback]"));
    m_defaultQuality = new QLineEdit();
    m_defaultQuality->setPlaceholderText(QStringLiteral("best"));
    addField(playbackForm, QStringLiteral("default_quality"), m_defaultQuality,
             QStringLiteral("Initial quality selection: best, or a quality id such as 1080p."));
    m_staleUrlMinutes = new QSpinBox();
    m_staleUrlMinutes->setRange(1, 1440);
    addField(playbackForm, QStringLiteral("stale_url_minutes"), m_staleUrlMinutes,
             QStringLiteral("Age after which a resolved stream URL must be re-extracted, in minutes."),
             QStringLiteral("1-1440 min"));

    // [dvr]
    QFormLayout* dvrForm = addSection(sections, QStringLiteral("[dvr]"));
    m_dvrMode = new QComboBox();
    m_dvrMode->addItem(QStringLiteral("Off — direct playback"), QStringLiteral("off"));
    m_dvrMode->addItem(QStringLiteral("Play from recording — short delay, one network fetch"),
                       QStringLiteral("buffer"));
    m_dvrMode->addItem(QStringLiteral("Direct playback + recording — no added delay, twice the traffic"),
                       QStringLiteral("separate"));
    addField(dvrForm, QStringLiteral("mode"), m_dvrMode,
             QStringLiteral("DVR mode for new playback sessions. Off keeps the existing direct playback."));
    m_dvrDirectory = new QLineEdit();
    m_dvrDirectory->setPlaceholderText(QStringLiteral("Dedicated folder under the system temporary directory"));
    addField(dvrForm, QStringLiteral("directory"), m_dvrDirectory,
             QStringLiteral("Folder for session-only DVR buffers. Empty uses the system temporary directory."));
    m_dvrWindowMinutes = new QSpinBox();
    m_dvrWindowMinutes->setRange(0, 525600);
    m_dvrWindowMinutes->setSpecialValueText(QStringLiteral("Unlimited"));
    m_dvrWindowMinutes->setSuffix(QStringLiteral(" min"));
    addField(dvrForm, QStringLiteral("window_minutes"), m_dvrWindowMinutes,
             QStringLiteral("Rolling time retained per pane in minutes. Zero keeps the whole session."),
             QStringLiteral("0-525600 min"));
    m_dvrDiskLimitMb = new QSpinBox();
    m_dvrDiskLimitMb->setRange(0, 1048576);
    m_dvrDiskLimitMb->setSingleStep(256);
    m_dvrDiskLimitMb->setSpecialValueText(QStringLiteral("Unlimited"));
    m_dvrDiskLimitMb->setSuffix(QStringLiteral(" MB"));
    addField(dvrForm, QStringLiteral("disk_limit_mb"), m_dvrDiskLimitMb,
             QStringLiteral("Total DVR buffer limit across panes in MB. Zero means unlimited."),
             QStringLiteral("0-1048576 MB"));

    // [network]
    QFormLayout* networkForm = addSection(sections, QStringLiteral("[network]"));
    m_cookiesFile = new QLineEdit();
    m_cookiesFile->setPlaceholderText(QStringLiteral("No cookies file when empty"));
    addField(networkForm, QStringLiteral("cookies_file"), m_cookiesFile,
             QStringLiteral("Optional cookies file passed to extractors. Empty disables cookies."));

    // [avatars]
    QFormLayout* avatarsForm = addSection(sections, QStringLiteral("[avatars]"));
    m_avatarRefreshHours = new QSpinBox();
    m_avatarRefreshHours->setRange(1, 720);
    addField(avatarsForm, QStringLiteral("refresh_hours"), m_avatarRefreshHours,
             QStringLiteral("Age after which a stored channel avatar is refreshed, in hours."),
             QStringLiteral("1-720 h"));
    auto* refreshAvatarsLabel = new QLabel(QStringLiteral("Cached avatars"));
    refreshAvatarsLabel->setStyleSheet(QStringLiteral("color: #c6cad2;"));
    auto* refreshAvatarsButton = new QPushButton(QStringLiteral("Refresh now"));
    refreshAvatarsButton->setObjectName(QStringLiteral("settingsActionButton"));
    refreshAvatarsButton->setCursor(Qt::PointingHandCursor);
    refreshAvatarsButton->setToolTip(
        QStringLiteral("Look up and download fresh copies of all saved channel avatars now. "
                       "Current images stay visible until the new ones arrive."));
    refreshAvatarsButton->setAccessibleName(QStringLiteral("Refresh cached avatars"));
    refreshAvatarsLabel->setBuddy(refreshAvatarsButton);
    avatarsForm->addRow(refreshAvatarsLabel, refreshAvatarsButton);
    sections->addStretch(1);

    scroll->setWidget(content);
    generalLayout->addWidget(scroll);
    m_tabs->addTab(generalTab, QStringLiteral("General"));

    // ---------------------------------------------------------------------
    // Logs tab: logging level plus a read-only view of the rotating logs.
    // ---------------------------------------------------------------------
    m_logsTab = new QWidget(m_tabs);
    auto* logsLayout = new QVBoxLayout(m_logsTab);
    logsLayout->setContentsMargins(12, 12, 12, 12);
    logsLayout->setSpacing(8);

    auto* logToolbar = new QHBoxLayout();
    logToolbar->setSpacing(8);

    auto* levelLabel = new QLabel(QStringLiteral("Level"), m_logsTab);
    levelLabel->setStyleSheet(QStringLiteral("color: #c6cad2;"));
    m_loggingLevel = new QComboBox(m_logsTab);
    m_loggingLevel->addItems({QStringLiteral("error"), QStringLiteral("warn"), QStringLiteral("info"),
                              QStringLiteral("debug")});
    m_loggingLevel->setAccessibleName(QStringLiteral("Logging level"));
    m_loggingLevel->setToolTip(QStringLiteral("error, warn, info, or debug. Takes effect after restart."));
    levelLabel->setBuddy(m_loggingLevel);
    logToolbar->addWidget(levelLabel);
    logToolbar->addWidget(m_loggingLevel);
    logToolbar->addSpacing(12);

    auto* fileLabel = new QLabel(QStringLiteral("File"), m_logsTab);
    fileLabel->setStyleSheet(QStringLiteral("color: #c6cad2;"));
    m_logFile = new QComboBox(m_logsTab);
    m_logFile->setAccessibleName(QStringLiteral("Log file"));
    m_logFile->setToolTip(QStringLiteral("Current log or a rotated older log."));
    m_logFile->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    fileLabel->setBuddy(m_logFile);
    logToolbar->addWidget(fileLabel);
    logToolbar->addWidget(m_logFile, 1);

    m_followLog = new QCheckBox(QStringLiteral("Follow"), m_logsTab);
    m_followLog->setChecked(true);
    m_followLog->setToolTip(
        QStringLiteral("Refresh about once per second while this tab is visible. The view stays at the "
                       "bottom only when it is already there."));
    m_followLog->setAccessibleName(QStringLiteral("Follow log"));
    logToolbar->addWidget(m_followLog);

    auto* refreshLogButton = new QPushButton(QStringLiteral("Refresh"), m_logsTab);
    refreshLogButton->setObjectName(QStringLiteral("logToolbarButton"));
    refreshLogButton->setCursor(Qt::PointingHandCursor);
    refreshLogButton->setAccessibleName(QStringLiteral("Refresh log"));
    logToolbar->addWidget(refreshLogButton);

    auto* openFolderButton = new QPushButton(QStringLiteral("Open folder"), m_logsTab);
    openFolderButton->setObjectName(QStringLiteral("logToolbarButton"));
    openFolderButton->setCursor(Qt::PointingHandCursor);
    openFolderButton->setAccessibleName(QStringLiteral("Open log folder"));
    logToolbar->addWidget(openFolderButton);

    logsLayout->addLayout(logToolbar);

    m_logPath = new QLabel(m_logsTab);
    m_logPath->setWordWrap(true);
    m_logPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_logPath->setStyleSheet(QStringLiteral("color: #8f96a3; font-size: 11px;"));
    logsLayout->addWidget(m_logPath);

    m_logView = new QPlainTextEdit(m_logsTab);
    m_logView->setObjectName(QStringLiteral("logView"));
    m_logView->setReadOnly(true);
    m_logView->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_logView->setAccessibleName(QStringLiteral("Log contents"));
    m_logView->setPlaceholderText(QStringLiteral("No log file yet."));
    QFont logFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    logFont.setStyleHint(QFont::Monospace);
    m_logView->setFont(logFont);
    logsLayout->addWidget(m_logView, 1);

    m_tabs->addTab(m_logsTab, QStringLiteral("Logs"));

    m_logTimer = new QTimer(this);
    m_logTimer->setInterval(kLogRefreshMs);
    connect(m_logTimer, &QTimer::timeout, this, &SettingsPage::refreshLog);

    // ---------------------------------------------------------------------
    // Footer: shared save button and build information.
    // ---------------------------------------------------------------------
    auto* footer = new QHBoxLayout();
    m_notice = new QLabel(this);
    m_notice->setWordWrap(true);
    m_notice->setVisible(false);
    footer->addWidget(m_notice, 1);

    auto* saveButton = new QPushButton(QStringLiteral("Save"), this);
    saveButton->setObjectName(QStringLiteral("saveSettingsButton"));
    saveButton->setCursor(Qt::PointingHandCursor);
    saveButton->setAccessibleName(QStringLiteral("Save settings"));
    footer->addWidget(saveButton);
    root->addLayout(footer);

    auto* buildInfo = new QLabel(this);
    buildInfo->setObjectName(QStringLiteral("buildInfoLabel"));
    buildInfo->setAccessibleName(QStringLiteral("Build information"));
    buildInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
    buildInfo->setStyleSheet(QStringLiteral("color: #6b7280; font-size: 11px;"));
    buildInfo->setText(QStringLiteral("Commit %1 · Built %2")
                           .arg(BuildInfo::commitId(), BuildInfo::buildTimestamp()));
    root->addWidget(buildInfo);

    connect(saveButton, &QPushButton::clicked, this, &SettingsPage::save);
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
        if (m_tabs->currentWidget() == m_logsTab) {
            rebuildLogFileList();
            refreshLog();
            updateLogTimer();
        } else {
            m_logTimer->stop();
        }
    });
    connect(m_logFile, &QComboBox::currentIndexChanged, this, [this](int) {
        m_logLastSize = -1;
        m_logLastModified = QDateTime();
        refreshLog();
        if (m_followLog->isChecked()) {
            scrollLogToBottom();
        }
    });
    connect(m_followLog, &QCheckBox::toggled, this, [this](bool checked) {
        updateLogTimer();
        if (checked) {
            refreshLog();
            scrollLogToBottom();
        }
    });
    connect(refreshAvatarsButton, &QPushButton::clicked, this, [this]() {
        emit refreshAvatarsRequested();
        showNotice(QStringLiteral("Refreshing cached avatars in the background."), false);
    });
    connect(refreshLogButton, &QPushButton::clicked, this, &SettingsPage::refreshLog);
    connect(openFolderButton, &QPushButton::clicked, this, []() {
        QDesktopServices::openUrl(QUrl::fromLocalFile(Logger::logDirectory()));
    });

    populate(initialConfig);
    rebuildLogFileList();
    refreshLog();
}

void SettingsPage::reload()
{
    QString error;
    const Config config = m_store.load(&error);
    if (!error.isEmpty()) {
        showNotice(QStringLiteral("Could not load settings: %1").arg(error), true);
        return;
    }
    populate(config);
    rebuildLogFileList();
    refreshLog();
}

void SettingsPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    rebuildLogFileList();
    refreshLog();
    updateLogTimer();
}

void SettingsPage::hideEvent(QHideEvent* event)
{
    m_logTimer->stop();
    QWidget::hideEvent(event);
}

void SettingsPage::populate(const Config& config)
{
    m_columns->setValue(config.ui.columns);
    m_sidebarWidth->setValue(config.ui.sidebarWidth);
    m_previewEveryN->setValue(config.preview.everyNStatusChecks);
    m_previewConcurrency->setValue(config.preview.concurrency);
    m_previewResolveTtl->setValue(config.preview.resolveTtlMinutes);
    m_previewTwitch->setChecked(config.preview.twitchEnabled);
    m_previewKick->setChecked(config.preview.kickEnabled);
    m_previewYouTube->setChecked(config.preview.youtubeEnabled);
    m_statusInterval->setValue(config.status.intervalSeconds);
    m_ytdlpPath->setText(config.media.ytdlpPath);
    m_ffmpegPath->setText(config.media.ffmpegPath);
    m_defaultQuality->setText(config.playback.defaultQuality);
    m_staleUrlMinutes->setValue(config.playback.staleUrlMinutes);
    const int dvrIndex = m_dvrMode->findData(dvrModeToValue(config.dvr.mode));
    m_dvrMode->setCurrentIndex(dvrIndex >= 0 ? dvrIndex : 0);
    m_dvrDirectory->setText(config.dvr.directory);
    m_dvrWindowMinutes->setValue(config.dvr.windowMinutes);
    m_dvrDiskLimitMb->setValue(config.dvr.diskLimitMb);
    m_cookiesFile->setText(config.network.cookiesFile);
    m_avatarRefreshHours->setValue(config.avatars.refreshHours);

    m_loggingLevel->clear();
    m_loggingLevel->addItems({QStringLiteral("error"), QStringLiteral("warn"), QStringLiteral("info"),
                              QStringLiteral("debug")});
    QString level = config.logging.level.trimmed().toLower();
    if (level.isEmpty()) {
        level = QStringLiteral("info");
    }
    int index = m_loggingLevel->findText(level);
    if (index < 0) {
        m_loggingLevel->addItem(level);
        index = m_loggingLevel->count() - 1;
    }
    m_loggingLevel->setCurrentIndex(index);

    m_notice->clear();
    m_notice->setVisible(false);
}

Config SettingsPage::collect() const
{
    Config config;
    config.ui.columns = m_columns->value();
    config.ui.sidebarWidth = m_sidebarWidth->value();
    config.preview.everyNStatusChecks = m_previewEveryN->value();
    config.preview.concurrency = m_previewConcurrency->value();
    config.preview.resolveTtlMinutes = m_previewResolveTtl->value();
    config.preview.twitchEnabled = m_previewTwitch->isChecked();
    config.preview.kickEnabled = m_previewKick->isChecked();
    config.preview.youtubeEnabled = m_previewYouTube->isChecked();
    config.status.intervalSeconds = m_statusInterval->value();
    config.media.ytdlpPath = m_ytdlpPath->text();
    config.media.ffmpegPath = m_ffmpegPath->text();
    config.playback.defaultQuality = m_defaultQuality->text();
    config.playback.staleUrlMinutes = m_staleUrlMinutes->value();
    config.dvr.mode = dvrModeFromValue(m_dvrMode->currentData().toString());
    config.dvr.directory = m_dvrDirectory->text();
    config.dvr.windowMinutes = m_dvrWindowMinutes->value();
    config.dvr.diskLimitMb = m_dvrDiskLimitMb->value();
    config.network.cookiesFile = m_cookiesFile->text();
    config.avatars.refreshHours = m_avatarRefreshHours->value();
    config.logging.level = m_loggingLevel->currentText();
    return config;
}

void SettingsPage::save()
{
    QString error;
    if (!m_store.save(collect(), &error)) {
        showNotice(QStringLiteral("Could not save settings: %1").arg(error), true);
        return;
    }
    showNotice(QStringLiteral("Settings saved. Restart Stream Viewer to apply changes."), false);
}

void SettingsPage::showNotice(const QString& message, bool error)
{
    m_notice->setText(message);
    m_notice->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;") : QStringLiteral("color: #37d67a;"));
    m_notice->setVisible(!message.isEmpty());
}

void SettingsPage::rebuildLogFileList()
{
    if (!m_logFile) {
        return;
    }

    const QStringList files = LogReader::files();
    bool unchanged = files.size() == m_logFile->count();
    if (unchanged) {
        for (int index = 0; index < files.size(); ++index) {
            if (m_logFile->itemData(index).toString() != files.at(index)) {
                unchanged = false;
                break;
            }
        }
    }
    if (unchanged) {
        return;
    }

    const QString selected = m_logFile->currentData().toString();
    const QSignalBlocker blocker(m_logFile);
    m_logFile->clear();
    for (const QString& path : files) {
        m_logFile->addItem(LogReader::displayName(path), path);
    }
    const int index = m_logFile->findData(selected);
    m_logFile->setCurrentIndex(index >= 0 ? index : 0);
}

void SettingsPage::refreshLog()
{
    if (!m_logView || !m_logFile) {
        return;
    }

    // Rotation adds and removes entries; keep the picker in sync without
    // resetting the current selection.
    rebuildLogFileList();

    const QString path = m_logFile->currentData().toString();
    const LogReader::Tail tail = LogReader::readTail(path, kLogTailLines, kLogTailBytes);
    updateLogPathLabel(tail);

    if (!tail.exists) {
        m_logPathValue = path;
        m_logLastSize = -1;
        m_logLastModified = QDateTime();
        m_logView->clear();
        return;
    }

    if (path == m_logPathValue && tail.fileSize == m_logLastSize
        && tail.modifiedAt == m_logLastModified) {
        return;
    }

    const bool pathChanged = path != m_logPathValue;
    const bool wasAtBottom = atLogBottom();
    const int scrollValue = m_logView->verticalScrollBar()->value();

    m_logPathValue = path;
    m_logLastSize = tail.fileSize;
    m_logLastModified = tail.modifiedAt;

    m_logView->setPlainText(tail.text);
    if (pathChanged || (m_followLog->isChecked() && wasAtBottom)) {
        scrollLogToBottom();
    } else {
        m_logView->verticalScrollBar()->setValue(scrollValue);
    }
}

void SettingsPage::updateLogTimer()
{
    const bool active = isVisible() && m_tabs->currentWidget() == m_logsTab
                        && m_followLog->isChecked();
    if (active) {
        if (!m_logTimer->isActive()) {
            m_logTimer->start();
        }
    } else {
        m_logTimer->stop();
    }
}

void SettingsPage::updateLogPathLabel(const LogReader::Tail& tail)
{
    const QString path = m_logFile->currentData().toString();
    QString text = path.isEmpty() ? QStringLiteral("No log file") : path;

    if (!tail.exists) {
        text += QStringLiteral(" · no log file yet");
    } else {
        text += QStringLiteral(" · %1 · modified %2")
                    .arg(formatFileSize(tail.fileSize),
                         tail.modifiedAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        if (tail.truncated) {
            text += QStringLiteral(" · showing the last %1 lines").arg(kLogTailLines);
        }
    }
    m_logPath->setText(text);
}

void SettingsPage::scrollLogToBottom()
{
    QScrollBar* bar = m_logView->verticalScrollBar();
    bar->setValue(bar->maximum());
}

bool SettingsPage::atLogBottom() const
{
    const QScrollBar* bar = m_logView->verticalScrollBar();
    return bar->value() >= bar->maximum() - 4;
}

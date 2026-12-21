#include "ui/settings/settings_page.h"

#include "app/build_info.h"
#include "app/logging.h"
#include "database/settings_store.h"
#include "services/component_service.h"
#include "webview/webview2_runtime.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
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

#include <utility>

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

QString componentOverridePath(const Config& config, ComponentKind kind)
{
    switch (kind) {
    case ComponentKind::YtDlp:
        return config.media.ytdlpPath.trimmed();
    case ComponentKind::Ffmpeg:
        return config.media.ffmpegPath.trimmed();
    case ComponentKind::WebView2:
        return config.webview.runtimePath.trimmed();
    }
    return {};
}

size_t componentIndex(ComponentKind kind)
{
    return static_cast<size_t>(kind);
}

bool overrideAvailable(const QString& overridePath, ComponentKind kind)
{
    if (kind == ComponentKind::WebView2) {
        return QFileInfo(QDir(overridePath).filePath(componentExpectedExecutable(kind))).isFile();
    }
    return QFileInfo(overridePath).isFile();
}

} // namespace

SettingsPage::SettingsPage(SettingsStore& settingsStore, const Config& initialConfig,
                           ComponentService& componentService,
                           std::function<int()> chatTileCountProvider,
                           std::function<void()> releaseChatResources, QWidget* parent)
    : QWidget(parent)
    , m_store(settingsStore)
    , m_componentService(componentService)
    , m_config(initialConfig)
    , m_chatTileCount(std::move(chatTileCountProvider))
    , m_releaseChatResources(std::move(releaseChatResources))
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
        "QPushButton#settingsActionButton:disabled { background: #1c1f25; color: #6b7280;"
        " border-color: #2a2e36; }"
        "QProgressBar { background: #1b1d22; color: #e6e8ec; border: 1px solid #333842;"
        " border-radius: 4px; text-align: center; font-size: 11px; }"
        "QProgressBar::chunk { background: #3d7eff; border-radius: 3px; }"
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
        "Settings are stored in the local database. Changes take effect after restarting StreamTile."));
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
    m_ytdlpPath->setPlaceholderText(QStringLiteral("Use the app-managed component or PATH when empty"));
    addField(mediaForm, QStringLiteral("ytdlp_path"), m_ytdlpPath,
             QStringLiteral("Override for yt-dlp.exe. Empty uses the app-managed component "
                            "installed from the Components tab, or a yt-dlp executable found "
                            "in PATH."));
    m_ffmpegPath = new QLineEdit();
    m_ffmpegPath->setPlaceholderText(QStringLiteral("Use the app-managed component or PATH when empty"));
    addField(mediaForm, QStringLiteral("ffmpeg_path"), m_ffmpegPath,
             QStringLiteral("Override for ffmpeg.exe. Empty uses the app-managed component "
                            "installed from the Components tab, or an ffmpeg executable found "
                            "in PATH."));

    // [webview]
    QFormLayout* webviewForm = addSection(sections, QStringLiteral("[webview]"));
    m_webviewRuntimePath = new QLineEdit();
    m_webviewRuntimePath->setPlaceholderText(QStringLiteral("Use the system or app-managed runtime when empty"));
    addField(webviewForm, QStringLiteral("runtime_path"), m_webviewRuntimePath,
             QStringLiteral("Override folder containing msedgewebview2.exe. Empty uses the system "
                            "WebView2 runtime when available, otherwise the app-managed WebView2 "
                            "runtime installed from the Components tab. A configured override is "
                            "used exclusively."));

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
    // Components tab: on-demand downloads of the official upstream tools.
    // ---------------------------------------------------------------------
    auto* componentsTab = new QWidget(m_tabs);
    auto* componentsLayout = new QVBoxLayout(componentsTab);
    componentsLayout->setContentsMargins(12, 12, 12, 12);
    componentsLayout->setSpacing(8);

    auto* componentsHint = new QLabel(QStringLiteral(
        "Missing yt-dlp and FFmpeg are installed automatically at startup unless an override is "
        "set or they already exist in PATH or the app-managed folder. Updates and the optional "
        "app-managed WebView2 runtime are installed only when you ask; a system WebView2 runtime "
        "already satisfies chat tiles without a download. Downloads come from the official "
        "upstream releases into the Third party folder next to StreamTile.exe, and progress is "
        "shown below."),
        componentsTab);
    componentsHint->setWordWrap(true);
    componentsHint->setStyleSheet(QStringLiteral("color: #8f96a3;"));
    componentsLayout->addWidget(componentsHint);

    m_componentsNotice = new QLabel(componentsTab);
    m_componentsNotice->setWordWrap(true);
    m_componentsNotice->setVisible(false);
    componentsLayout->addWidget(m_componentsNotice);

    auto* componentScroll = new QScrollArea(componentsTab);
    componentScroll->setWidgetResizable(true);
    componentScroll->setFrameShape(QFrame::NoFrame);
    componentScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    componentScroll->setStyleSheet(QStringLiteral(
        "QScrollArea { background: transparent; }"
        "QScrollArea > QWidget > QWidget { background: transparent; }"));

    auto* componentsContent = new QWidget(componentScroll);
    auto* componentsContentLayout = new QVBoxLayout(componentsContent);
    componentsContentLayout->setContentsMargins(0, 0, 8, 8);
    componentsContentLayout->setSpacing(10);
    componentScroll->setWidget(componentsContent);
    componentsLayout->addWidget(componentScroll, 1);

    const auto makeActionButton = [](const QString& text, const QString& accessibleName,
                                     const QString& tooltip, QWidget* parent) {
        auto* button = new QPushButton(text, parent);
        button->setObjectName(QStringLiteral("settingsActionButton"));
        button->setCursor(Qt::PointingHandCursor);
        button->setAccessibleName(accessibleName);
        button->setToolTip(tooltip);
        return button;
    };

    const auto buildComponentPanel = [&](ComponentKind kind, const QString& title,
                                         const QString& description) {
        ComponentWidgets& widgets = m_componentWidgets[componentIndex(kind)];
        const QString name = componentDisplayName(kind);
        auto* group = new QGroupBox(title, componentsContent);
        auto* groupLayout = new QVBoxLayout(group);
        groupLayout->setContentsMargins(12, 14, 12, 12);
        groupLayout->setSpacing(6);

        auto* descriptionLabel = new QLabel(description, group);
        descriptionLabel->setWordWrap(true);
        descriptionLabel->setStyleSheet(QStringLiteral("color: #8f96a3;"));
        groupLayout->addWidget(descriptionLabel);

        widgets.summary = new QLabel(group);
        widgets.summary->setWordWrap(true);
        widgets.summary->setStyleSheet(QStringLiteral("color: #e6e8ec; font-weight: 600;"));
        widgets.summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
        groupLayout->addWidget(widgets.summary);

        widgets.message = new QLabel(group);
        widgets.message->setWordWrap(true);
        widgets.message->setTextInteractionFlags(Qt::TextSelectableByMouse);
        groupLayout->addWidget(widgets.message);

        widgets.progress = new QProgressBar(group);
        widgets.progress->setFixedHeight(16);
        widgets.progress->setTextVisible(true);
        widgets.progress->hide();
        groupLayout->addWidget(widgets.progress);

        auto* buttonRow = new QHBoxLayout();
        buttonRow->setSpacing(8);
        widgets.install = makeActionButton(
            QStringLiteral("Install"), QStringLiteral("Install %1").arg(name),
            QStringLiteral("Download and install the latest %1 from its official upstream release.")
                .arg(name),
            group);
        widgets.check = makeActionButton(
            QStringLiteral("Check for updates"), QStringLiteral("Check for %1 updates").arg(name),
            QStringLiteral("Check the official %1 release for a newer version. Updates are only "
                           "checked when you ask.")
                .arg(name),
            group);
        widgets.cancel = makeActionButton(
            QStringLiteral("Cancel"), QStringLiteral("Cancel %1 installation").arg(name),
            QStringLiteral("Cancel the current %1 download or installation.").arg(name), group);
        widgets.remove = makeActionButton(
            QStringLiteral("Remove"), QStringLiteral("Remove %1").arg(name),
            kind == ComponentKind::WebView2
                ? QStringLiteral("Remove the app-managed WebView2 runtime. Close all chat tiles first.")
                : QStringLiteral("Remove the app-managed %1 from the component store.").arg(name),
            group);
        buttonRow->addWidget(widgets.install);
        buttonRow->addWidget(widgets.check);
        buttonRow->addWidget(widgets.cancel);
        buttonRow->addStretch(1);
        buttonRow->addWidget(widgets.remove);
        groupLayout->addLayout(buttonRow);

        componentsContentLayout->addWidget(group);

        connect(widgets.install, &QPushButton::clicked, this,
                [this, kind]() { m_componentService.install(kind); });
        connect(widgets.check, &QPushButton::clicked, this,
                [this, kind]() { m_componentService.checkForUpdates(kind); });
        connect(widgets.cancel, &QPushButton::clicked, this, [this, kind]() {
            m_componentService.cancel(kind);
            updateComponent(kind);
        });
        connect(widgets.remove, &QPushButton::clicked, this,
                [this, kind]() { removeComponent(kind); });
    };

    buildComponentPanel(
        ComponentKind::YtDlp, QStringLiteral("yt-dlp"),
        QStringLiteral("Used for stream extraction, status fallback probes, and preview resolution."));
    buildComponentPanel(
        ComponentKind::Ffmpeg, QStringLiteral("FFmpeg"),
        QStringLiteral("Used for preview frame capture and DVR recording."));
    buildComponentPanel(
        ComponentKind::WebView2, QStringLiteral("WebView2 runtime (optional)"),
        QStringLiteral("Optional app-managed Fixed Version runtime for chat tiles. Chat uses the "
                       "system WebView2 runtime when available; install this copy to pin a "
                       "version or when no system runtime is installed."));
    componentsContentLayout->addStretch(1);

    m_tabs->addTab(componentsTab, QStringLiteral("Components"));

    connect(&m_componentService, &ComponentService::stateChanged, this,
            [this](ComponentKind kind) { updateComponent(kind); });
    connect(&m_componentService, &ComponentService::completed, this,
            [this](ComponentKind kind, bool success, const QString& message) {
                updateComponent(kind);
                if (!message.isEmpty()) {
                    showComponentNotice(message, !success);
                }
            });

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
    m_webviewRuntimePath->setText(config.webview.runtimePath);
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
    if (m_componentsNotice) {
        m_componentsNotice->clear();
        m_componentsNotice->setVisible(false);
    }
    m_config = config;
    refreshComponents();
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
    config.webview.runtimePath = m_webviewRuntimePath->text();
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
    const Config config = collect();
    QString error;
    if (!m_store.save(config, &error)) {
        showNotice(QStringLiteral("Could not save settings: %1").arg(error), true);
        return;
    }
    m_config = config;
    refreshComponents();
    showNotice(QStringLiteral("Settings saved. Restart StreamTile to apply changes."), false);
}

void SettingsPage::showNotice(const QString& message, bool error)
{
    m_notice->setText(message);
    m_notice->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;") : QStringLiteral("color: #37d67a;"));
    m_notice->setVisible(!message.isEmpty());
}

void SettingsPage::showComponentNotice(const QString& message, bool error)
{
    if (!m_componentsNotice) {
        return;
    }
    m_componentsNotice->setText(message);
    m_componentsNotice->setStyleSheet(error ? QStringLiteral("color: #ff6b6b;")
                                            : QStringLiteral("color: #37d67a;"));
    m_componentsNotice->setVisible(!message.isEmpty());
}

void SettingsPage::refreshComponents()
{
    for (ComponentKind kind : {ComponentKind::YtDlp, ComponentKind::Ffmpeg, ComponentKind::WebView2}) {
        updateComponent(kind);
    }
}

void SettingsPage::updateComponent(ComponentKind kind)
{
    ComponentWidgets& widgets = m_componentWidgets[componentIndex(kind)];
    if (!widgets.summary || !widgets.message || !widgets.progress) {
        return;
    }

    const ComponentState state = m_componentService.state(kind);
    const QString name = componentDisplayName(kind);
    const QString overridePath = componentOverridePath(m_config, kind);
    const bool hasOverride = !overridePath.isEmpty();
    const bool busy = state.busy();
    const QString systemWebViewVersion
        = kind == ComponentKind::WebView2 ? installedSystemWebView2Version() : QString();
    const QString pathExecutable
        = !hasOverride && !state.installed() && kind != ComponentKind::WebView2
              ? (kind == ComponentKind::YtDlp ? m_config.ytdlpPath() : m_config.ffmpegPath())
              : QString();

    bool satisfied = false;
    QString summary;
    if (hasOverride) {
        if (overrideAvailable(overridePath, kind)) {
            satisfied = true;
            summary = QStringLiteral("Dependency satisfied: custom path %1.").arg(overridePath);
        } else {
            summary = QStringLiteral("Not satisfied: custom path %1 was not found.").arg(overridePath);
        }
        if (state.installed()) {
            summary += QStringLiteral("  ·  app-managed %1 installed (ignored while the override is set)")
                           .arg(state.installedVersion);
        } else {
            summary += QStringLiteral("  ·  overrides the app-managed %1").arg(name);
        }
        if (kind == ComponentKind::WebView2 && !systemWebViewVersion.isEmpty()) {
            summary += QStringLiteral("  ·  system runtime %1 detected (ignored while the override "
                                      "is set)")
                           .arg(systemWebViewVersion);
        }
    } else if (kind == ComponentKind::WebView2 && !systemWebViewVersion.isEmpty()) {
        satisfied = true;
        summary = QStringLiteral("Dependency satisfied: using the system WebView2 runtime %1 - no "
                                 "download needed.")
                      .arg(systemWebViewVersion);
        if (state.installed()) {
            summary += QStringLiteral(" App-managed Fixed Version runtime %1 is also installed and "
                                      "ignored while the system runtime is available.")
                           .arg(state.installedVersion);
        }
    } else if (state.installed()) {
        satisfied = true;
        summary = QStringLiteral("Dependency satisfied: app-managed %1 version %2 installed.")
                      .arg(name, state.installedVersion);
    } else if (!pathExecutable.isEmpty()) {
        satisfied = true;
        summary = QStringLiteral("Dependency satisfied: using %1 found in PATH: %2 - no download "
                                 "needed.")
                      .arg(name, QDir::toNativeSeparators(pathExecutable));
    } else if (kind == ComponentKind::WebView2) {
        summary = QStringLiteral("Not satisfied: no WebView2 runtime installed - chat tiles are "
                                 "disabled.");
    } else {
        summary = QStringLiteral("Not satisfied: not installed and no %1 executable found in PATH.")
                      .arg(name);
    }
    widgets.summary->setText(summary);
    widgets.summary->setStyleSheet(
        QStringLiteral("color: %1; font-weight: 600;")
            .arg(satisfied ? QStringLiteral("#37d67a") : QStringLiteral("#ff6b6b")));

    QString message = state.message;
    if (state.phase == ComponentInstallPhase::Downloading) {
        const QString received = formatFileSize(state.received);
        if (state.total > 0) {
            message = QStringLiteral("Downloading %1 — %2 of %3")
                          .arg(name, received, formatFileSize(state.total));
        } else {
            message = QStringLiteral("Downloading %1 — %2").arg(name, received);
        }
    }
    widgets.message->setText(message);
    const char* color = "#8f96a3";
    if (state.phase == ComponentInstallPhase::Failed) {
        color = "#ff6b6b";
    } else if (state.phase == ComponentInstallPhase::Ready) {
        color = "#37d67a";
    }
    widgets.message->setStyleSheet(QStringLiteral("color: %1;").arg(QString::fromLatin1(color)));

    widgets.progress->setVisible(busy);
    if (busy) {
        if (state.phase == ComponentInstallPhase::Downloading && state.total > 0) {
            widgets.progress->setRange(0, 1000);
            const qint64 clamped = qBound<qint64>(0, state.received, state.total);
            widgets.progress->setValue(static_cast<int>(clamped * 1000 / state.total));
            widgets.progress->setFormat(QStringLiteral("%p%"));
        } else {
            widgets.progress->setRange(0, 0);
            widgets.progress->setFormat(QString());
        }
    }

    widgets.install->setEnabled(!busy && !hasOverride && !state.installed());
    widgets.check->setEnabled(!busy && !hasOverride);
    widgets.cancel->setEnabled(busy);
    widgets.remove->setEnabled(!busy && state.installed());

    const QString overrideTip = QStringLiteral(
        "A custom path override is configured in General. Clear it and restart StreamTile "
        "to manage the app-managed %1 copy.").arg(name);
    QString installTip;
    if (hasOverride) {
        installTip = overrideTip;
    } else if (state.installed()) {
        installTip = QStringLiteral("%1 is already installed. Use Check for updates for a newer release.")
                         .arg(name);
    } else if (kind == ComponentKind::WebView2 && !systemWebViewVersion.isEmpty()) {
        installTip = QStringLiteral("The system WebView2 runtime %1 already satisfies chat tiles. "
                                    "Installing the app-managed Fixed Version copy is optional and "
                                    "pins a version.")
                         .arg(systemWebViewVersion);
    } else if (!pathExecutable.isEmpty()) {
        installTip = QStringLiteral("%1 was found in PATH (%2) and already satisfies the dependency. "
                                    "Installing the app-managed copy is optional and pins a version.")
                         .arg(name, QDir::toNativeSeparators(pathExecutable));
    } else {
        installTip = QStringLiteral("Download and install the latest %1 from its official upstream "
                                    "release.")
                         .arg(name);
    }
    widgets.install->setToolTip(installTip);
    widgets.check->setToolTip(
        hasOverride
            ? overrideTip
            : QStringLiteral("Check the official %1 release for a newer version. Updates are only "
                             "checked when you ask.")
                  .arg(name));
}

void SettingsPage::removeComponent(ComponentKind kind)
{
    const QString name = componentDisplayName(kind);
    if (kind == ComponentKind::WebView2) {
        const int chatTiles = m_chatTileCount ? m_chatTileCount() : 0;
        if (chatTiles > 0) {
            showComponentNotice(
                QStringLiteral("Close all open chat tiles (%1) before removing the WebView2 runtime.")
                    .arg(chatTiles),
                true);
            return;
        }
        if (m_releaseChatResources) {
            m_releaseChatResources();
        }
    }

    QString error;
    if (!m_componentService.remove(kind, &error)) {
        showComponentNotice(QStringLiteral("Could not remove %1: %2").arg(name, error), true);
    }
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

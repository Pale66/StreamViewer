#include "ui/settings/settings_page.h"

#include "app/build_info.h"
#include "database/settings_store.h"

#include <QComboBox>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace {

void addField(QFormLayout* form, const QString& key, QWidget* editor, const QString& tooltip)
{
    auto* label = new QLabel(key);
    label->setBuddy(editor);
    label->setStyleSheet(QStringLiteral("color: #c6cad2;"));
    editor->setToolTip(tooltip);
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

    auto* scroll = new QScrollArea(this);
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
             QStringLiteral("Channel browser column count."));
    m_sidebarWidth = new QSpinBox();
    m_sidebarWidth->setRange(Config::kSidebarMinWidth, Config::kSidebarMaxWidth);
    addField(uiForm, QStringLiteral("sidebar_width"), m_sidebarWidth,
             QStringLiteral("Remembered sidebar width in pixels; updated when the application closes."));

    // [preview]
    QFormLayout* previewForm = addSection(sections, QStringLiteral("[preview]"));
    m_previewInterval = new QSpinBox();
    m_previewInterval->setRange(500, 3600000);
    addField(previewForm, QStringLiteral("interval_ms"), m_previewInterval,
             QStringLiteral("Preview refresh interval in milliseconds."));
    m_previewConcurrency = new QSpinBox();
    m_previewConcurrency->setRange(1, 8);
    addField(previewForm, QStringLiteral("concurrency"), m_previewConcurrency,
             QStringLiteral("Maximum concurrent capture jobs."));
    m_previewResolveTtl = new QSpinBox();
    m_previewResolveTtl->setRange(1, 60);
    addField(previewForm, QStringLiteral("resolve_ttl_minutes"), m_previewResolveTtl,
             QStringLiteral("How long a resolved preview source is cached, in minutes."));

    // [status]
    QFormLayout* statusForm = addSection(sections, QStringLiteral("[status]"));
    m_statusInterval = new QSpinBox();
    m_statusInterval->setRange(10, 3600);
    addField(statusForm, QStringLiteral("interval_seconds"), m_statusInterval,
             QStringLiteral("Online-status probe interval per channel, in seconds."));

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
             QStringLiteral("Age after which a resolved stream URL must be re-extracted, in minutes."));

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
             QStringLiteral("Rolling time retained per pane in minutes. Zero keeps the whole session."));
    m_dvrDiskLimitMb = new QSpinBox();
    m_dvrDiskLimitMb->setRange(0, 1048576);
    m_dvrDiskLimitMb->setSingleStep(256);
    m_dvrDiskLimitMb->setSpecialValueText(QStringLiteral("Unlimited"));
    m_dvrDiskLimitMb->setSuffix(QStringLiteral(" MB"));
    addField(dvrForm, QStringLiteral("disk_limit_mb"), m_dvrDiskLimitMb,
             QStringLiteral("Total DVR buffer limit across panes in MB. Zero means unlimited."));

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
             QStringLiteral("Age after which a stored channel avatar is refreshed, in hours."));

    // [logging]
    QFormLayout* loggingForm = addSection(sections, QStringLiteral("[logging]"));
    m_loggingLevel = new QComboBox();
    m_loggingLevel->addItems({QStringLiteral("error"), QStringLiteral("warn"), QStringLiteral("info"),
                              QStringLiteral("debug")});
    addField(loggingForm, QStringLiteral("level"), m_loggingLevel,
             QStringLiteral("error, warn, info, or debug."));
    sections->addStretch(1);

    scroll->setWidget(content);
    root->addWidget(scroll, 1);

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

    populate(initialConfig);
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
}

void SettingsPage::populate(const Config& config)
{
    m_columns->setValue(config.ui.columns);
    m_sidebarWidth->setValue(config.ui.sidebarWidth);
    m_previewInterval->setValue(config.preview.intervalMs);
    m_previewConcurrency->setValue(config.preview.concurrency);
    m_previewResolveTtl->setValue(config.preview.resolveTtlMinutes);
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
    config.preview.intervalMs = m_previewInterval->value();
    config.preview.concurrency = m_previewConcurrency->value();
    config.preview.resolveTtlMinutes = m_previewResolveTtl->value();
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

#pragma once

#include "core/dvr/i_dvr_recorder.h"

#include <QSet>

#include <functional>

class ProcessRunner;
class QTimer;

// FFmpeg-backed recorder. FFmpeg copies the selected media into HLS segments
// in a private staging playlist; this class watches that playlist, reports
// completed segments, and enforces startup and stall watchdogs. It has no
// total-duration timeout because a session may record for hours.
class DvrRecorder final : public IDvrRecorder
{
    Q_OBJECT

public:
    DvrRecorder(ProcessRunner& runner, QString ffmpegPath, QString cookiesFile = QString(),
                QObject* parent = nullptr);
    DvrRecorder(ProcessRunner& runner, std::function<QString()> ffmpegPathProvider,
                QString cookiesFile = QString(), QObject* parent = nullptr);
    ~DvrRecorder() override;

    void start(const QString& directory, const QList<MediaInput>& inputs) override;
    void stop() override;

private:
    void pollSourcePlaylist();
    void onProcessFinished(const QString& jobId, int exitCode, bool succeeded, bool cancelled,
                           const QString& detail);
    void onWatchdog();
    void fail(const QString& message);
    void armWatchdog(int milliseconds);

    ProcessRunner& m_runner;
    std::function<QString()> m_ffmpegPath;
    QString m_cookiesFile;
    QString m_directory;
    QString m_sourcePlaylist;
    QString m_jobId;
    QTimer* m_pollTimer = nullptr;
    QTimer* m_watchdog = nullptr;
    QSet<qint64> m_seenSequences;
    qint64 m_lastEmittedSequence = -1;
    bool m_started = false;
    bool m_stopping = false;
    bool m_finished = false;
};

class DvrRecorderFactory final : public IDvrRecorderFactory
{
public:
    DvrRecorderFactory(ProcessRunner& runner, QString ffmpegPath, QString cookiesFile = QString());
    DvrRecorderFactory(ProcessRunner& runner, std::function<QString()> ffmpegPathProvider,
                       QString cookiesFile = QString());

    IDvrRecorder* create(QObject* parent) override;

private:
    ProcessRunner& m_runner;
    std::function<QString()> m_ffmpegPath;
    QString m_cookiesFile;
};

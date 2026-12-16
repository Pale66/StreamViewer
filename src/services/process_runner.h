#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

struct ProcessResult
{
    int exitCode = -1;
    QByteArray standardOutput;
    QByteArray standardError;
    bool timedOut = false;
    bool cancelled = false;
    bool started = true;
    QString error;

    bool succeeded() const { return started && !timedOut && !cancelled && exitCode == 0; }
};

// Runs child processes without console windows, captures their output, applies
// timeouts, and kills the whole process tree on timeout, cancellation and
// application exit.
class ProcessRunner : public QObject
{
    Q_OBJECT

public:
    explicit ProcessRunner(QObject* parent = nullptr);
    ~ProcessRunner() override;

    // Returns a job id. Exactly one finished() signal is emitted for it unless
    // the runner is destroyed first. A timeoutMs of zero or less means no
    // overall timeout; long-running services apply their own watchdogs.
    QString run(const QString& program, const QStringList& arguments, int timeoutMs);

    void cancel(const QString& jobId);
    void cancelAll();

signals:
    void finished(const QString& jobId, const ProcessResult& result);

private:
    struct Job;
    void startJob(Job* job);
    void finalize(Job* job);
    void killTree(Job* job);

    QHash<QString, Job*> m_jobs;
    int m_nextJobNumber = 1;
    bool m_shuttingDown = false;
};

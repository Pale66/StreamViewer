#include "services/process_runner.h"

#include <QProcess>
#include <QTimer>
#include <QLoggingCategory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

struct ProcessRunner::Job
{
    QString id;
    QString program;
    QStringList arguments;
    QProcess* process = nullptr;
    QTimer* timeout = nullptr;
    int timeoutMs = 0;
    bool timedOut = false;
    bool cancelled = false;
    bool finalized = false;
    void* jobObject = nullptr;
};

namespace {

#ifdef Q_OS_WIN
void* createJobObject()
{
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) {
        return nullptr;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION information {};
    information.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &information, sizeof(information));
    return job;
}

void assignProcessToJob(void* jobObject, qint64 processId)
{
    if (!jobObject || processId <= 0) {
        return;
    }
    HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(processId));
    if (process) {
        AssignProcessToJobObject(static_cast<HANDLE>(jobObject), process);
        CloseHandle(process);
    }
}

void terminateJob(void* jobObject)
{
    if (jobObject) {
        TerminateJobObject(static_cast<HANDLE>(jobObject), 1);
    }
}

void closeJob(void* jobObject)
{
    if (jobObject) {
        CloseHandle(static_cast<HANDLE>(jobObject));
    }
}
#else
void* createJobObject() { return nullptr; }
void assignProcessToJob(void*, qint64) { }
void terminateJob(void*) { }
void closeJob(void*) { }
#endif

} // namespace

ProcessRunner::ProcessRunner(QObject* parent)
    : QObject(parent)
{
}

ProcessRunner::~ProcessRunner()
{
    m_shuttingDown = true;
    const auto jobs = m_jobs;
    for (Job* job : jobs) {
        if (job->process) {
            QObject::disconnect(job->process, nullptr, this, nullptr);
            if (job->process->state() != QProcess::NotRunning) {
                terminateJob(job->jobObject);
                job->process->kill();
                job->process->waitForFinished(1000);
            }
            job->process->deleteLater();
        }
        if (job->timeout) {
            job->timeout->stop();
            job->timeout->deleteLater();
        }
        closeJob(job->jobObject);
        delete job;
    }
    m_jobs.clear();
}

QString ProcessRunner::run(const QString& program, const QStringList& arguments, int timeoutMs)
{
    auto* job = new Job();
    job->id = QStringLiteral("job_%1").arg(m_nextJobNumber++);
    job->program = program;
    job->arguments = arguments;
    job->timeoutMs = timeoutMs > 0 ? timeoutMs : 0;

    m_jobs.insert(job->id, job);
    // Start on the next event-loop turn so callers can record the returned job
    // id before a synchronous start failure emits finished().
    QTimer::singleShot(0, this, [this, job]() {
        if (job->finalized) {
            return;
        }
        if (job->cancelled) {
            finalize(job);
            return;
        }
        startJob(job);
    });
    return job->id;
}

void ProcessRunner::cancel(const QString& jobId)
{
    Job* job = m_jobs.value(jobId);
    if (!job || job->finalized) {
        return;
    }
    job->cancelled = true;
    killTree(job);
}

void ProcessRunner::cancelAll()
{
    const auto jobs = m_jobs.keys();
    for (const QString& jobId : jobs) {
        cancel(jobId);
    }
}

void ProcessRunner::startJob(Job* job)
{
    auto* process = new QProcess(this);
    job->process = process;
    process->setProgram(job->program);
    process->setArguments(job->arguments);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
#ifdef Q_OS_WIN
        arguments->flags |= CREATE_NO_WINDOW;
#else
        Q_UNUSED(arguments);
#endif
    });

    connect(process, &QProcess::started, this, [job]() {
        job->jobObject = createJobObject();
        assignProcessToJob(job->jobObject, job->process->processId());
    });

    connect(process, &QProcess::errorOccurred, this, [this, job](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && !job->finalized) {
            job->timedOut = false;
            job->cancelled = false;
            finalize(job);
        }
    });

    connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, job](int exitCode, QProcess::ExitStatus status) {
                Q_UNUSED(exitCode);
                Q_UNUSED(status);
                if (job->finalized) {
                    return;
                }
                finalize(job);
            });

    if (job->timeoutMs > 0) {
        auto* timeout = new QTimer(this);
        job->timeout = timeout;
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, this, [this, job]() {
            if (job->finalized) {
                return;
            }
            job->timedOut = true;
            killTree(job);
        });
        timeout->start(job->timeoutMs);
    }

    process->start();
}

void ProcessRunner::killTree(Job* job)
{
    if (!job || !job->process || job->finalized) {
        return;
    }
    terminateJob(job->jobObject);
    if (job->process->state() != QProcess::NotRunning) {
        job->process->kill();
    }
}

void ProcessRunner::finalize(Job* job)
{
    if (!job || job->finalized) {
        return;
    }
    job->finalized = true;

    if (job->timeout) {
        job->timeout->stop();
    }

    ProcessResult result;
    if (job->process) {
        if (job->process->error() == QProcess::FailedToStart) {
            result.started = false;
            result.error = job->process->errorString();
        }
        result.exitCode = job->process->exitCode();
        result.standardOutput = job->process->readAllStandardOutput();
        result.standardError = job->process->readAllStandardError();
    }
    result.timedOut = job->timedOut;
    result.cancelled = job->cancelled;

    if (job->process) {
        QObject::disconnect(job->process, nullptr, this, nullptr);
        job->process->deleteLater();
        job->process = nullptr;
    }
    if (job->timeout) {
        job->timeout->deleteLater();
        job->timeout = nullptr;
    }
    closeJob(job->jobObject);
    job->jobObject = nullptr;

    m_jobs.remove(job->id);

    qDebug("Process %s finished: exit=%d timedOut=%d cancelled=%d",
           qPrintable(job->program),
           result.exitCode,
           result.timedOut ? 1 : 0,
           result.cancelled ? 1 : 0);

    if (!result.succeeded()) {
        QString detail = QString::fromUtf8(result.standardError).trimmed();
        if (detail.isEmpty()) {
            detail = QString::fromUtf8(result.standardOutput).trimmed();
        }
        if (detail.size() > 1500) {
            detail = detail.right(1500);
        }
        if (result.cancelled) {
            qDebug("Process cancelled: %s %s", qPrintable(job->program),
                   qPrintable(job->arguments.join(QLatin1Char(' '))));
        } else {
            qWarning("Process failed: %s %s (exit=%d timedOut=%d): %s",
                     qPrintable(job->program),
                     qPrintable(job->arguments.join(QLatin1Char(' '))),
                     result.exitCode,
                     result.timedOut ? 1 : 0,
                     qPrintable(detail));
        }
    }

    if (!m_shuttingDown) {
        emit finished(job->id, result);
    }

    delete job;
}

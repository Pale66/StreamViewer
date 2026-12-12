#include "app/logging.h"

#include "app/config.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>

namespace {

QMutex g_mutex;
QFile g_file;
QtMessageHandler g_previousHandler = nullptr;
QString g_logDir;
bool g_installed = false;
int g_threshold = 3;

constexpr qint64 kMaxLogSize = 2 * 1024 * 1024;
constexpr int kMaxRotatedFiles = 3;

int severityForLevel(const QString& level)
{
    if (level == QStringLiteral("error")) {
        return 1;
    }
    if (level == QStringLiteral("warn")) {
        return 2;
    }
    if (level == QStringLiteral("debug")) {
        return 4;
    }
    return 3;
}

bool rotationNeeded()
{
    return g_file.isOpen() && g_file.size() >= kMaxLogSize;
}

void rotate()
{
    if (!g_file.isOpen()) {
        return;
    }
    g_file.close();

    const QString base = g_file.fileName();
    for (int index = kMaxRotatedFiles - 1; index >= 1; --index) {
        const QString from = QStringLiteral("%1.%2").arg(base).arg(index);
        const QString to = QStringLiteral("%1.%2").arg(base).arg(index + 1);
        if (QFile::exists(to)) {
            QFile::remove(to);
        }
        if (QFile::exists(from)) {
            QFile::rename(from, to);
        }
    }

    const QString first = base + QStringLiteral(".1");
    if (QFile::exists(first)) {
        QFile::remove(first);
    }
    QFile::rename(base, first);

    g_file.setFileName(base);
    const bool opened = g_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    Q_UNUSED(opened);
}

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    QMutexLocker locker(&g_mutex);

    const int severity = [type]() {
        switch (type) {
        case QtDebugMsg:
            return 4;
        case QtInfoMsg:
            return 3;
        case QtWarningMsg:
            return 2;
        case QtCriticalMsg:
        case QtFatalMsg:
            return 1;
        }
        return 3;
    }();

    // Messages below the configured level are dropped entirely.
    if (severity > g_threshold) {
        if (g_previousHandler && type == QtFatalMsg) {
            g_previousHandler(type, context, message);
        }
        return;
    }

    const QString timestamp = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
    const char* levelName = "info";
    switch (type) {
    case QtDebugMsg:
        levelName = "debug";
        break;
    case QtInfoMsg:
        levelName = "info";
        break;
    case QtWarningMsg:
        levelName = "warn";
        break;
    case QtCriticalMsg:
        levelName = "error";
        break;
    case QtFatalMsg:
        levelName = "fatal";
        break;
    }

    QString line = QStringLiteral("%1 [%2] %3").arg(timestamp, QString::fromLatin1(levelName), message);
    if (context.file) {
        line += QStringLiteral(" (%1:%2)").arg(QString::fromUtf8(context.file)).arg(context.line);
    }
    line += QLatin1Char('\n');

    if (rotationNeeded()) {
        rotate();
    }
    if (g_file.isOpen()) {
        g_file.write(line.toUtf8());
        g_file.flush();
    }

    if (type == QtFatalMsg && g_previousHandler) {
        g_previousHandler(type, context, message);
    }
}

} // namespace

QString Logger::logDirectory()
{
    return Config::logsDir();
}

QString Logger::currentLogFile()
{
    return QDir(logDirectory()).filePath(QStringLiteral("streamviewer.log"));
}

void Logger::install(const Config& config)
{
    QMutexLocker locker(&g_mutex);
    if (g_installed) {
        return;
    }

    g_logDir = logDirectory();
    if (g_logDir.isEmpty()) {
        g_logDir = QDir::tempPath();
    }
    QDir().mkpath(g_logDir);

    g_file.setFileName(QDir(g_logDir).filePath(QStringLiteral("streamviewer.log")));
    const bool opened = g_file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text);
    Q_UNUSED(opened);

    g_threshold = severityForLevel(config.logging.level);
    g_previousHandler = qInstallMessageHandler(messageHandler);
    g_installed = true;
}

void Logger::shutdown()
{
    QMutexLocker locker(&g_mutex);
    if (!g_installed) {
        return;
    }
    qInstallMessageHandler(g_previousHandler);
    g_previousHandler = nullptr;
    g_file.close();
    g_installed = false;
}

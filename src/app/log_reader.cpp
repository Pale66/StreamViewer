#include "app/log_reader.h"

#include "app/logging.h"

#include <QFile>
#include <QFileInfo>

namespace {

constexpr int kMaxRotatedFiles = 3;

QString decodeLines(const QByteArray& bytes, int maxLines, bool* truncated)
{
    QString text = QString::fromUtf8(bytes);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));

    if (text.endsWith(QLatin1Char('\n'))) {
        text.chop(1);
    }
    if (text.isEmpty()) {
        return QString();
    }

    QStringList lines = text.split(QLatin1Char('\n'));
    if (maxLines > 0 && lines.size() > maxLines) {
        lines = lines.mid(lines.size() - maxLines);
        *truncated = true;
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

} // namespace

QStringList LogReader::files()
{
    return files(Logger::currentLogFile());
}

QStringList LogReader::files(const QString& currentPath)
{
    QStringList result{currentPath};

    for (int index = 1; index <= kMaxRotatedFiles; ++index) {
        const QString path = QStringLiteral("%1.%2").arg(currentPath).arg(index);
        if (QFileInfo::exists(path)) {
            result.append(path);
        }
    }
    return result;
}

QString LogReader::displayName(const QString& path)
{
    return displayName(path, Logger::currentLogFile());
}

QString LogReader::displayName(const QString& path, const QString& currentPath)
{
    if (path == currentPath) {
        return QStringLiteral("Current log");
    }

    const QString prefix = currentPath + QLatin1Char('.');
    if (path.startsWith(prefix)) {
        return QStringLiteral("Previous log %1").arg(path.mid(prefix.size()));
    }
    return QFileInfo(path).fileName();
}

LogReader::Tail LogReader::readTail(const QString& path, int maxLines, qint64 maxBytes)
{
    Tail tail;

    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        return tail;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return tail;
    }

    tail.exists = true;
    tail.fileSize = info.size();
    tail.modifiedAt = info.lastModified();

    const qint64 window = qMax<qint64>(0, maxBytes);
    const qint64 offset = qMax<qint64>(0, info.size() - window);
    if (!file.seek(offset)) {
        return tail;
    }

    QByteArray bytes = file.readAll();
    if (offset > 0) {
        tail.truncated = true;
        const qsizetype newline = bytes.indexOf('\n');
        if (newline >= 0) {
            bytes.remove(0, newline + 1);
        }
    }

    tail.text = decodeLines(bytes, maxLines, &tail.truncated);
    return tail;
}

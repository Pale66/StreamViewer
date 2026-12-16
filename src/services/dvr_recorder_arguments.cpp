#include "services/dvr_recorder_arguments.h"

#include <QDateTime>
#include <QDir>
#include <QFile>

namespace {

// Converts a Netscape-format cookies file into the newline-delimited
// Set-Cookie lines understood by FFmpeg's HTTP protocol.
QString readCookies(const QString& cookiesFile)
{
    if (cookiesFile.isEmpty()) {
        return QString();
    }
    QFile file(cookiesFile);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString();
    }

    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QStringList cookies;
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (QByteArray line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        const QList<QByteArray> fields = line.split('\t');
        if (fields.size() < 7) {
            continue;
        }
        const QString name = QString::fromUtf8(fields.at(5)).trimmed();
        const QString value = QString::fromUtf8(fields.at(6)).trimmed();
        if (name.isEmpty()) {
            continue;
        }
        bool ok = true;
        const qint64 expiry = fields.at(4).trimmed().toLongLong(&ok);
        if (ok && expiry > 0 && expiry < now) {
            continue;
        }
        const QString domain = QString::fromUtf8(fields.at(0)).trimmed();
        const QString path = QString::fromUtf8(fields.at(2)).trimmed();
        QString cookie = QStringLiteral("%1=%2").arg(name, value);
        if (!domain.isEmpty()) {
            cookie += QStringLiteral("; Domain=%1").arg(domain);
        }
        if (!path.isEmpty() && path != QStringLiteral("/")) {
            cookie += QStringLiteral("; Path=%1").arg(path);
        }
        cookies.append(cookie);
    }
    return cookies.join(QLatin1Char('\n'));
}

bool hasHeader(const MediaInput& input, const QString& name, QString* value)
{
    for (auto iterator = input.httpHeaders.constBegin(); iterator != input.httpHeaders.constEnd(); ++iterator) {
        if (iterator.key().compare(name, Qt::CaseInsensitive) == 0) {
            if (value) {
                *value = iterator.value();
            }
            return true;
        }
    }
    return false;
}

void appendInputArguments(QStringList& arguments, const MediaInput& input, const QString& cookies)
{
    QString userAgent;
    if (hasHeader(input, QStringLiteral("User-Agent"), &userAgent) && !userAgent.isEmpty()) {
        arguments << QStringLiteral("-user_agent") << userAgent;
    }

    QStringList headerLines;
    for (auto iterator = input.httpHeaders.constBegin(); iterator != input.httpHeaders.constEnd(); ++iterator) {
        if (iterator.key().compare(QStringLiteral("User-Agent"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        const QString value = iterator.value().trimmed();
        if (!value.isEmpty()) {
            headerLines.append(QStringLiteral("%1: %2\r\n").arg(iterator.key(), value));
        }
    }
    if (!headerLines.isEmpty()) {
        arguments << QStringLiteral("-headers") << headerLines.join(QString());
    }
    if (!cookies.isEmpty()) {
        arguments << QStringLiteral("-cookies") << cookies;
    }

    arguments << QStringLiteral("-i") << input.url;
}

} // namespace

QStringList buildDvrRecorderArguments(const QList<MediaInput>& inputs, const QString& directory,
                                      const QString& cookiesFile)
{
    const QDir dir(directory);
    const QString cookies = readCookies(cookiesFile);
    QStringList arguments;
    arguments << QStringLiteral("-hide_banner") << QStringLiteral("-nostdin") << QStringLiteral("-loglevel")
              << QStringLiteral("warning") << QStringLiteral("-y");

    for (const MediaInput& input : inputs) {
        appendInputArguments(arguments, input, cookies);
    }

    int videoInput = -1;
    int audioInput = -1;
    for (int index = 0; index < inputs.size(); ++index) {
        if (videoInput < 0 && inputs.at(index).hasVideo) {
            videoInput = index;
        }
        if (audioInput < 0 && inputs.at(index).hasAudio) {
            audioInput = index;
        }
    }
    if (videoInput >= 0) {
        arguments << QStringLiteral("-map") << QStringLiteral("%1:v:0?").arg(videoInput);
    }
    if (audioInput >= 0) {
        arguments << QStringLiteral("-map") << QStringLiteral("%1:a:0?").arg(audioInput);
    }

    arguments << QStringLiteral("-c") << QStringLiteral("copy") << QStringLiteral("-avoid_negative_ts")
              << QStringLiteral("make_zero") << QStringLiteral("-f") << QStringLiteral("hls")
              << QStringLiteral("-hls_time") << QStringLiteral("2") << QStringLiteral("-hls_list_size")
              << QStringLiteral("0") << QStringLiteral("-hls_flags")
              << QStringLiteral("independent_segments+temp_file") << QStringLiteral("-hls_segment_filename")
              << dir.filePath(QStringLiteral("segment_%06d.ts")) << dir.filePath(QStringLiteral("source.m3u8"));
    return arguments;
}

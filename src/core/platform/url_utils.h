#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace platform_url {

// Adds a scheme when the pasted text has none and validates that the result is
// a web URL.
inline QUrl normalize(const QString& input)
{
    QString text = input.trimmed();
    if (text.isEmpty()) {
        return QUrl();
    }
    if (!text.contains(QStringLiteral("://"))) {
        text.prepend(QStringLiteral("https://"));
    }

    QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty()) {
        return QUrl();
    }

    const QString scheme = url.scheme().toLower();
    if (scheme != QStringLiteral("http") && scheme != QStringLiteral("https")) {
        return QUrl();
    }
    return url;
}

inline QString host(const QUrl& url)
{
    QString value = url.host().toLower();
    if (value.endsWith(QLatin1Char('.'))) {
        value.chop(1);
    }
    return value;
}

inline bool isHost(const QUrl& url, const QString& expected)
{
    return host(url) == expected;
}

inline bool isHostOrSubdomain(const QUrl& url, const QString& domain)
{
    const QString value = host(url);
    return value == domain || value.endsWith(QLatin1Char('.') + domain);
}

inline QStringList segments(const QUrl& url)
{
    return url.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
}

inline bool matchesName(const QString& value, const QString& pattern)
{
    return QRegularExpression(pattern).match(value).hasMatch();
}

} // namespace platform_url

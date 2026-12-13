#pragma once

#include <QByteArray>
#include <QRegularExpression>
#include <QString>

// Helpers for extracting profile metadata from platform responses.
namespace platform_metadata {

// Extracts the og:image URL from an HTML document. Returns an empty string when
// the document has no Open Graph image. Both attribute orders are accepted.
inline QString openGraphImage(const QByteArray& document)
{
    const QString html = QString::fromUtf8(document);

    static const QRegularExpression metaPattern(
        QStringLiteral(R"(<meta\b[^>]*property\s*=\s*["']og:image["'][^>]*>)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression contentPattern(
        QStringLiteral(R"(content\s*=\s*["']([^"']+)["'])"),
        QRegularExpression::CaseInsensitiveOption);

    const QRegularExpressionMatch meta = metaPattern.match(html);
    if (!meta.hasMatch()) {
        return QString();
    }

    const QRegularExpressionMatch content = contentPattern.match(meta.captured(0));
    if (!content.hasMatch()) {
        return QString();
    }

    QString url = content.captured(1);
    url.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return url;
}

} // namespace platform_metadata

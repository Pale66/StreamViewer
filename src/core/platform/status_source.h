#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QPair>
#include <QString>
#include <QUrl>

#include <optional>

// Result of one status probe: whether the channel is live and, when the
// platform exposes it, when the current broadcast started.
struct StatusProbeResult
{
    bool online = false;
    QDateTime startedAt;
};

// One HTTP request used to look up a channel's live status.
struct StatusLookupRequest
{
    QUrl url;
    QByteArray method = QByteArrayLiteral("GET");
    QByteArray body;
    QList<QPair<QByteArray, QByteArray>> headers;
};

// Description of how a platform exposes the live state of a channel.
//
// The platform adapter supplies the request (or ordered lookup requests) and
// knows how to interpret each response. The shared status service performs the
// HTTP work and falls back to yt-dlp probing when the lookup fails or cannot be
// interpreted. Parsing returns std::nullopt for an indeterminate response, so a
// platform change or bot page is never mistaken for an offline channel.
class IStatusSource
{
public:
    virtual ~IStatusSource() = default;

    // Lookup requests for the channel, most preferred first. An empty list
    // means the platform has no HTTP status source and the service falls back
    // to yt-dlp directly.
    virtual QList<StatusLookupRequest> lookupRequests(const QString& probeUrl,
                                                      const QString& platformChannelId) const = 0;

    // Interprets the response of the request at lookupIndex.
    virtual std::optional<StatusProbeResult> parseStatus(int lookupIndex, const QByteArray& response) const = 0;
};

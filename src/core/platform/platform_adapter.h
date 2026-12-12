#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

// Result of recognizing and parsing a channel URL.
struct ChannelUrl
{
    QString platformId;
    QString platformChannelId;
    QString canonicalUrl;
    QString displayName;
    QString probeUrl;
    QString thumbnailUrl;

    bool isValid() const
    {
        return !platformId.isEmpty() && !platformChannelId.isEmpty() && !canonicalUrl.isEmpty();
    }
};

// Platform-specific URL recognition and identity parsing.
//
// UI code never inspects platform URLs directly: it asks the registry for the
// matching adapter.
class IPlatformAdapter
{
public:
    virtual ~IPlatformAdapter() = default;

    virtual QString id() const = 0;
    virtual QString displayName() const = 0;
    virtual bool matches(const QUrl& url) const = 0;
    virtual std::optional<ChannelUrl> parse(const QString& input) const = 0;

    // Platform-specific thumbnail URL when it is available without
    // authentication; empty otherwise (the preview pipeline then falls back
    // to an extracted frame).
    virtual QString thumbnailUrl(const QString& platformChannelId) const
    {
        Q_UNUSED(platformChannelId);
        return QString();
    }

    // True when playback should hand the canonical page URL to the player and
    // let its yt-dlp integration resolve formats (required for platforms whose
    // live streams are only exposed as separate audio/video renditions).
    virtual bool prefersPagePlayback() const
    {
        return false;
    }
};

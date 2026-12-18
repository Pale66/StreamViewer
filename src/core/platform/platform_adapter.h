#pragma once

#include "core/platform/avatar_source.h"
#include "core/platform/chat_source.h"
#include "core/platform/status_source.h"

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

    // Describes where the platform exposes the channel's profile image. A null
    // source means the platform offers no unauthenticated avatar lookup and the
    // UI falls back to a generated placeholder.
    virtual const IAvatarSource* avatarSource() const
    {
        return nullptr;
    }

    // Describes how the platform reports live status over HTTP. A null source
    // means status probing falls back to yt-dlp for the platform.
    virtual const IStatusSource* statusSource() const
    {
        return nullptr;
    }

    // Describes the platform's anonymous popout chat page. A null source means
    // the platform has no chat tiles.
    virtual const IChatSource* chatSource() const
    {
        return nullptr;
    }

    // True when playback should hand the canonical page URL to the player and
    // let its yt-dlp integration resolve formats (required for platforms whose
    // live streams are only exposed as separate audio/video renditions).
    virtual bool prefersPagePlayback() const
    {
        return false;
    }
};

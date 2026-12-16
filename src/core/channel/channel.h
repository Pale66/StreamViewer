#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QString>

// A saved channel.
//
// `id` is the local database identity. `platformId` plus
// `platformChannelId` identify the channel on its platform and are used for
// duplicate detection.
struct Channel
{
    qint64 id = 0;
    QString platformId;
    QString platformChannelId;
    QString canonicalUrl;
    QString displayName;
    QString probeUrl;
    QString thumbnailUrl;
    bool online = false;
    QDateTime lastChecked;
    // Start of the current live broadcast when the platform exposes it. It is
    // refreshed by status probing and never persisted.
    QDateTime liveSince;
    QDateTime addedAt;

    bool isValid() const
    {
        return !platformId.isEmpty() && !platformChannelId.isEmpty() && !canonicalUrl.isEmpty();
    }
};

// True when both values refer to the same platform channel.
bool sameChannelIdentity(const Channel& first, const Channel& second);

// Deterministic sort: online first, then case-insensitive display name, then
// platform, then platform channel id.
bool channelLessThan(const Channel& first, const Channel& second);

Q_DECLARE_METATYPE(Channel)

#include "core/channel/channel.h"
#include "core/channel/channel_catalog.h"
#include "database/channel_store.h"

#include <QSignalSpy>
#include <QTest>

#include <algorithm>

namespace {

Channel makeChannel(const QString& name, const QString& platform, const QString& platformChannelId, bool online)
{
    Channel channel;
    channel.id = 0;
    channel.platformId = platform;
    channel.platformChannelId = platformChannelId;
    channel.canonicalUrl = QStringLiteral("https://example/%1").arg(platformChannelId);
    channel.displayName = name;
    channel.online = online;
    return channel;
}

ChannelUrl makeUrl(const QString& name, const QString& platform, const QString& platformChannelId)
{
    ChannelUrl url;
    url.platformId = platform;
    url.platformChannelId = platformChannelId;
    url.canonicalUrl = QStringLiteral("https://example/%1").arg(platformChannelId);
    url.displayName = name;
    url.probeUrl = url.canonicalUrl;
    return url;
}

class FakeStore final : public IChannelStore
{
public:
    QList<Channel> channels;
    qint64 nextId = 1;
    int updateStatusCalls = 0;

    QList<Channel> load(QString*) override { return channels; }

    bool add(Channel* channel, QString*) override
    {
        if (!channel) {
            return false;
        }
        channel->id = nextId++;
        channels.append(*channel);
        return true;
    }

    bool remove(qint64 channelId, QString*) override
    {
        channels.erase(std::remove_if(channels.begin(), channels.end(),
                                      [channelId](const Channel& channel) { return channel.id == channelId; }),
                       channels.end());
        return true;
    }

    bool updateStatus(qint64 channelId, bool online, const QDateTime& lastChecked, QString*) override
    {
        ++updateStatusCalls;
        for (Channel& channel : channels) {
            if (channel.id == channelId) {
                channel.online = online;
                channel.lastChecked = lastChecked;
                return true;
            }
        }
        return false;
    }

    bool clearStatuses(QString*) override
    {
        ++clearStatusCalls;
        for (Channel& channel : channels) {
            channel.online = false;
            channel.lastChecked = QDateTime();
        }
        return true;
    }

    int clearStatusCalls = 0;
};

} // namespace

class ChannelTest : public QObject
{
    Q_OBJECT

private slots:
    void sortsOnlineFirstThenName();
    void sortingIsCaseInsensitive();
    void catalogAddsAndRejectsDuplicates();
    void catalogRemovesChannels();
    void catalogAppliesStatus();
    void catalogInvalidatesStatuses();
};

void ChannelTest::sortsOnlineFirstThenName()
{
    QList<Channel> channels;
    channels << makeChannel(QStringLiteral("Zulu"), QStringLiteral("twitch"), QStringLiteral("z"), false)
             << makeChannel(QStringLiteral("alpha"), QStringLiteral("twitch"), QStringLiteral("b"), false)
             << makeChannel(QStringLiteral("Beta"), QStringLiteral("twitch"), QStringLiteral("beta"), true)
             << makeChannel(QStringLiteral("alpha"), QStringLiteral("twitch"), QStringLiteral("a"), false)
             << makeChannel(QStringLiteral("Alpha"), QStringLiteral("kick"), QStringLiteral("z"), false);

    std::sort(channels.begin(), channels.end(), channelLessThan);

    QCOMPARE(channels.at(0).displayName, QStringLiteral("Beta"));
    QVERIFY(channels.at(0).online);

    QCOMPARE(channels.at(1).displayName, QStringLiteral("Alpha"));
    QCOMPARE(channels.at(1).platformId, QStringLiteral("kick"));

    QCOMPARE(channels.at(2).platformChannelId, QStringLiteral("a"));
    QCOMPARE(channels.at(3).platformChannelId, QStringLiteral("b"));
    QCOMPARE(channels.at(4).displayName, QStringLiteral("Zulu"));
}

void ChannelTest::sortingIsCaseInsensitive()
{
    const Channel lower = makeChannel(QStringLiteral("gamma"), QStringLiteral("twitch"), QStringLiteral("g"), false);
    const Channel upper = makeChannel(QStringLiteral("Gamma"), QStringLiteral("twitch"), QStringLiteral("h"), false);

    // Case-insensitive names compare equal, so the platform channel id breaks
    // the tie.
    QVERIFY(channelLessThan(lower, upper));
    QVERIFY(!channelLessThan(upper, lower));
}

void ChannelTest::catalogAddsAndRejectsDuplicates()
{
    FakeStore store;
    ChannelCatalog catalog(store);
    QSignalSpy channelsChanged(&catalog, &ChannelCatalog::channelsChanged);

    QString error;
    QVERIFY2(catalog.add(makeUrl(QStringLiteral("Streamer"), QStringLiteral("twitch"), QStringLiteral("streamer")),
                         &error),
             qPrintable(error));
    QCOMPARE(catalog.channels().size(), 1);
    QVERIFY(catalog.channels().first().id > 0);
    QCOMPARE(channelsChanged.count(), 1);

    QVERIFY(catalog.findByIdentity(QStringLiteral("TWITCH"), QStringLiteral("streamer")) != nullptr);

    error.clear();
    QVERIFY(!catalog.add(makeUrl(QStringLiteral("Streamer"), QStringLiteral("twitch"), QStringLiteral("streamer")),
                         &error));
    QCOMPARE(error, QStringLiteral("This channel is already saved."));
    QCOMPARE(catalog.channels().size(), 1);

    error.clear();
    const ChannelUrl invalid;
    QVERIFY(!catalog.add(invalid, &error));
    QVERIFY(!error.isEmpty());

    QVERIFY(catalog.findByIdentity(QStringLiteral("twitch"), QStringLiteral("missing")) == nullptr);
    QVERIFY(catalog.find(9999) == nullptr);
}

void ChannelTest::catalogRemovesChannels()
{
    FakeStore store;
    ChannelCatalog catalog(store);
    QVERIFY(catalog.add(makeUrl(QStringLiteral("One"), QStringLiteral("twitch"), QStringLiteral("one"))));
    QVERIFY(catalog.add(makeUrl(QStringLiteral("Two"), QStringLiteral("kick"), QStringLiteral("two"))));

    QSignalSpy removedSpy(&catalog, &ChannelCatalog::channelRemoved);
    const qint64 removedId = catalog.channels().first().id;
    QVERIFY(catalog.remove(removedId));
    QCOMPARE(removedSpy.count(), 1);
    QCOMPARE(catalog.channels().size(), 1);
    QVERIFY(catalog.find(removedId) == nullptr);
    QCOMPARE(store.channels.size(), 1);

    QString error;
    QVERIFY(!catalog.remove(removedId, &error));
    QVERIFY(!error.isEmpty());
}

void ChannelTest::catalogAppliesStatus()
{
    FakeStore store;
    ChannelCatalog catalog(store);
    QVERIFY(catalog.add(makeUrl(QStringLiteral("Streamer"), QStringLiteral("twitch"), QStringLiteral("streamer"))));

    const qint64 channelId = catalog.channels().first().id;
    const QDateTime checkedAt = QDateTime::fromString(QStringLiteral("2026-12-11T10:00:00Z"), Qt::ISODate);
    const QDateTime startedAt = checkedAt.addSecs(-3 * 3600);
    QSignalSpy updatedSpy(&catalog, &ChannelCatalog::channelUpdated);

    QVERIFY(catalog.applyStatus(channelId, true, startedAt, checkedAt));
    QCOMPARE(updatedSpy.count(), 1);
    QCOMPARE(store.updateStatusCalls, 1);
    QVERIFY(catalog.find(channelId)->online);
    QCOMPARE(catalog.find(channelId)->lastChecked, checkedAt);
    QCOMPARE(catalog.find(channelId)->liveSince, startedAt);

    // Going offline drops the broadcast start time.
    QVERIFY(catalog.applyStatus(channelId, false, startedAt, checkedAt.addSecs(60)));
    QVERIFY(!catalog.find(channelId)->online);
    QVERIFY(!catalog.find(channelId)->liveSince.isValid());

    QVERIFY(!catalog.applyStatus(9999, true, startedAt, checkedAt));
}

void ChannelTest::catalogInvalidatesStatuses()
{
    FakeStore store;
    ChannelCatalog catalog(store);
    QVERIFY(catalog.add(makeUrl(QStringLiteral("Online"), QStringLiteral("twitch"), QStringLiteral("online"))));
    QVERIFY(catalog.add(makeUrl(QStringLiteral("Offline"), QStringLiteral("twitch"), QStringLiteral("offline"))));

    const qint64 onlineId = catalog.channels().first().id;
    const qint64 offlineId = catalog.channels().last().id;
    const QDateTime checkedAt = QDateTime::fromString(QStringLiteral("2026-12-11T10:00:00Z"), Qt::ISODate);
    QVERIFY(catalog.applyStatus(onlineId, true, checkedAt.addSecs(-3600), checkedAt));
    store.channels[0].lastChecked = checkedAt;
    store.clearStatusCalls = 0;

    QSignalSpy updatedSpy(&catalog, &ChannelCatalog::channelUpdated);
    QString error;
    QVERIFY2(catalog.invalidateStatuses(&error), qPrintable(error));
    QCOMPARE(store.clearStatusCalls, 1);
    QCOMPARE(updatedSpy.count(), 0);
    QVERIFY(!catalog.find(onlineId)->online);
    QVERIFY(!catalog.find(onlineId)->lastChecked.isValid());
    QVERIFY(!catalog.find(onlineId)->liveSince.isValid());
    QVERIFY(!catalog.find(offlineId)->online);

    // Nothing persisted means no extra database write.
    QVERIFY(catalog.invalidateStatuses(&error));
    QCOMPARE(store.clearStatusCalls, 1);
}

QTEST_GUILESS_MAIN(ChannelTest)

#include "test_channel.moc"

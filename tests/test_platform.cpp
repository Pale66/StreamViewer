#include "core/channel/channel.h"
#include "core/platform/platform_registry.h"

#include <QTest>

class PlatformTest : public QObject
{
    Q_OBJECT

private slots:
    void twitchChannelUrls();
    void kickChannelUrls();
    void youtubeChannelUrls();
    void invalidUrls();
    void platformRegistryRecognizes();
    void channelIdentity();
    void avatarLookups();
    void chatSources();
};

void PlatformTest::twitchChannelUrls()
{
    PlatformRegistry registry;

    const auto parsed = registry.parse(QStringLiteral("https://www.twitch.tv/SomeStreamer"));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->platformId, QStringLiteral("twitch"));
    QCOMPARE(parsed->platformChannelId, QStringLiteral("somestreamer"));
    QCOMPARE(parsed->displayName, QStringLiteral("SomeStreamer"));
    QCOMPARE(parsed->canonicalUrl, QStringLiteral("https://www.twitch.tv/somestreamer"));
    QCOMPARE(parsed->probeUrl, parsed->canonicalUrl);
    QVERIFY(parsed->thumbnailUrl.contains(QStringLiteral("somestreamer")));

    const auto bare = registry.parse(QStringLiteral("twitch.tv/another_name"));
    QVERIFY(bare.has_value());
    QCOMPARE(bare->platformChannelId, QStringLiteral("another_name"));
}

void PlatformTest::kickChannelUrls()
{
    PlatformRegistry registry;

    const auto parsed = registry.parse(QStringLiteral("https://kick.com/Some-Channel"));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->platformId, QStringLiteral("kick"));
    QCOMPARE(parsed->platformChannelId, QStringLiteral("some-channel"));
    QCOMPARE(parsed->canonicalUrl, QStringLiteral("https://kick.com/some-channel"));
}

void PlatformTest::youtubeChannelUrls()
{
    PlatformRegistry registry;

    const auto handle = registry.parse(QStringLiteral("https://www.youtube.com/@SomeHandle"));
    QVERIFY(handle.has_value());
    QCOMPARE(handle->platformId, QStringLiteral("youtube"));
    QCOMPARE(handle->platformChannelId, QStringLiteral("handle:somehandle"));
    QCOMPARE(handle->canonicalUrl, QStringLiteral("https://www.youtube.com/@SomeHandle"));
    QCOMPARE(handle->probeUrl, QStringLiteral("https://www.youtube.com/@SomeHandle/live"));

    const auto channel = registry.parse(QStringLiteral("youtube.com/channel/UCabcDEF123"));
    QVERIFY(channel.has_value());
    QCOMPARE(channel->platformChannelId, QStringLiteral("channel:UCabcDEF123"));

    const auto custom = registry.parse(QStringLiteral("https://youtube.com/c/SomeName"));
    QVERIFY(custom.has_value());
    QCOMPARE(custom->platformChannelId, QStringLiteral("c:SomeName"));

    const auto user = registry.parse(QStringLiteral("https://youtube.com/user/olduser"));
    QVERIFY(user.has_value());
    QCOMPARE(user->platformChannelId, QStringLiteral("user:olduser"));

    const auto watch = registry.parse(QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk"));
    QVERIFY(watch.has_value());
    QCOMPARE(watch->platformChannelId, QStringLiteral("video:abcdefghijk"));
    QVERIFY(watch->thumbnailUrl.contains(QStringLiteral("abcdefghijk")));

    const auto shortUrl = registry.parse(QStringLiteral("https://youtu.be/abcdefghijk"));
    QVERIFY(shortUrl.has_value());
    QCOMPARE(shortUrl->platformChannelId, QStringLiteral("video:abcdefghijk"));

    const auto live = registry.parse(QStringLiteral("https://www.youtube.com/live/abcdefghijk"));
    QVERIFY(live.has_value());
    QCOMPARE(live->platformChannelId, QStringLiteral("video:abcdefghijk"));

    const IPlatformAdapter* adapter = registry.adapterForId(QStringLiteral("youtube"));
    QVERIFY(adapter != nullptr);
    QVERIFY(adapter->prefersPagePlayback());
}

void PlatformTest::invalidUrls()
{
    PlatformRegistry registry;

    QVERIFY(!registry.parse(QString()).has_value());
    QVERIFY(!registry.parse(QStringLiteral("https://example.com/somechannel")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("https://www.twitch.tv/directory")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("https://www.twitch.tv/videos/123456")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("https://kick.com/browse")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("https://www.youtube.com/")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("ftp://twitch.tv/name")).has_value());
    QVERIFY(!registry.parse(QStringLiteral("javascript:alert(1)")).has_value());
}

void PlatformTest::platformRegistryRecognizes()
{
    PlatformRegistry registry;

    QCOMPARE(registry.platformIds().size(), 3);
    QVERIFY(registry.adapterForId(QStringLiteral("TWITCH")) != nullptr);
    QVERIFY(registry.adapterForId(QStringLiteral("kick")) != nullptr);
    QVERIFY(registry.adapterForId(QStringLiteral("youtube")) != nullptr);
    QVERIFY(registry.adapterForId(QStringLiteral("vimeo")) == nullptr);
}

void PlatformTest::channelIdentity()
{
    Channel first;
    first.platformId = QStringLiteral("twitch");
    first.platformChannelId = QStringLiteral("name");

    Channel second = first;
    QVERIFY(sameChannelIdentity(first, second));

    second.platformId = QStringLiteral("TWITCH");
    QVERIFY(sameChannelIdentity(first, second));

    second.platformChannelId = QStringLiteral("other");
    QVERIFY(!sameChannelIdentity(first, second));
}

void PlatformTest::avatarLookups()
{
    PlatformRegistry registry;

    const QByteArray openGraph =
        "<html><head><meta property=\"og:image\" "
        "content=\"https://static-cdn.jtvnw.net/avatar.png\"></head></html>";

    const IPlatformAdapter* twitch = registry.adapterForId(QStringLiteral("twitch"));
    QVERIFY(twitch != nullptr);
    const IAvatarSource* twitchSource = twitch->avatarSource();
    QVERIFY(twitchSource != nullptr);
    const QList<QUrl> twitchLookups =
        twitchSource->lookupUrls(QStringLiteral("https://www.twitch.tv/somestreamer"),
                                 QStringLiteral("somestreamer"));
    QCOMPARE(twitchLookups.size(), 1);
    QCOMPARE(twitchLookups.first().toString(), QStringLiteral("https://www.twitch.tv/somestreamer"));
    QCOMPARE(twitchSource->avatarUrl(0, openGraph),
             QStringLiteral("https://static-cdn.jtvnw.net/avatar.png"));
    QVERIFY(twitchSource->avatarUrl(0, "<html></html>").isEmpty());

    const IPlatformAdapter* kick = registry.adapterForId(QStringLiteral("kick"));
    QVERIFY(kick != nullptr);
    const IAvatarSource* kickSource = kick->avatarSource();
    QVERIFY(kickSource != nullptr);
    const QList<QUrl> kickLookups =
        kickSource->lookupUrls(QStringLiteral("https://kick.com/xqc"), QStringLiteral("xqc"));
    QCOMPARE(kickLookups.size(), 2);
    QCOMPARE(kickLookups.at(0).toString(), QStringLiteral("https://kick.com/api/v2/channels/xqc"));
    QCOMPARE(kickLookups.at(1).toString(), QStringLiteral("https://kick.com/xqc"));
    QCOMPARE(kickSource->avatarUrl(
                 0, QByteArrayLiteral("{\"user\":{\"profile_pic\":\"https://files.kick.com/p.png\"}}")),
             QStringLiteral("https://files.kick.com/p.png"));
    QCOMPARE(kickSource->avatarUrl(1, openGraph),
             QStringLiteral("https://static-cdn.jtvnw.net/avatar.png"));
    QVERIFY(kickSource->avatarUrl(0, QByteArrayLiteral("<html></html>")).isEmpty());
    QVERIFY(kickSource->avatarUrl(2, openGraph).isEmpty());

    const IPlatformAdapter* youtube = registry.adapterForId(QStringLiteral("youtube"));
    QVERIFY(youtube != nullptr);
    const IAvatarSource* youtubeSource = youtube->avatarSource();
    QVERIFY(youtubeSource != nullptr);
    const QList<QUrl> youtubeLookups =
        youtubeSource->lookupUrls(QStringLiteral("https://www.youtube.com/@SomeHandle"),
                                  QStringLiteral("handle:somehandle"));
    QCOMPARE(youtubeLookups.size(), 1);
    QCOMPARE(youtubeLookups.first().toString(), QStringLiteral("https://www.youtube.com/@SomeHandle"));
    QVERIFY(youtubeSource
                ->lookupUrls(QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk"),
                             QStringLiteral("video:abcdefghijk"))
                .isEmpty());

    // The content attribute may appear before the property attribute.
    QCOMPARE(youtubeSource->avatarUrl(
                 0, "<meta content=\"https://yt3.googleusercontent.com/a.png\" property=\"og:image\">"),
             QStringLiteral("https://yt3.googleusercontent.com/a.png"));
}

void PlatformTest::chatSources()
{
    PlatformRegistry registry;

    const IPlatformAdapter* twitch = registry.adapterForId(QStringLiteral("twitch"));
    QVERIFY(twitch != nullptr);
    const IChatSource* chat = twitch->chatSource();
    QVERIFY(chat != nullptr);
    QCOMPARE(chat->chatUrl(QStringLiteral("SomeStreamer")).toString(),
             QStringLiteral("https://www.twitch.tv/popout/somestreamer/chat"));
    QVERIFY(!chat->chatUrl(QString()).isValid());

    QVERIFY(chat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.twitch.tv/popout/somestreamer/chat"))));
    QVERIFY(chat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.twitch.tv/popout/somestreamer/chat/"))));
    QVERIFY(chat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.twitch.tv/popout/somestreamer/chat?popout="))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl(QStringLiteral("https://www.twitch.tv/somestreamer"))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl(QStringLiteral("https://www.twitch.tv/popout/"))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl(QStringLiteral("https://www.twitch.tv/popout/x/videos"))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl(QStringLiteral("https://example.com/popout/x/chat"))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl(QStringLiteral("http://www.twitch.tv/popout/x/chat"))));
    QVERIFY(!chat->isAllowedChatUrl(QUrl()));

    const IPlatformAdapter* kick = registry.adapterForId(QStringLiteral("kick"));
    QVERIFY(kick != nullptr);
    const IChatSource* kickChat = kick->chatSource();
    QVERIFY(kickChat != nullptr);
    QCOMPARE(kickChat->chatUrl(QStringLiteral("Some-Channel")).toString(),
             QStringLiteral("https://kick.com/popout/some-channel/chat"));
    QVERIFY(!kickChat->chatUrl(QString()).isValid());
    QVERIFY(!kickChat->chatUrl(QStringLiteral("bad/name")).isValid());

    QVERIFY(kickChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://kick.com/popout/some-channel/chat"))));
    QVERIFY(kickChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://kick.com/popout/some-channel/chat/"))));
    QVERIFY(kickChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://kick.com/popout/some-channel/chat?foo=bar"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://kick.com/some-channel"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://kick.com/popout/"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://kick.com/popout//chat"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://kick.com/popout/x/videos"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://www.kick.com/popout/x/chat"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("https://example.com/popout/x/chat"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl(QStringLiteral("http://kick.com/popout/x/chat"))));
    QVERIFY(!kickChat->isAllowedChatUrl(QUrl()));

    const IPlatformAdapter* youtube = registry.adapterForId(QStringLiteral("youtube"));
    QVERIFY(youtube != nullptr);
    const IChatSource* youtubeChat = youtube->chatSource();
    QVERIFY(youtubeChat != nullptr);
    QCOMPARE(youtubeChat->chatUrl(QStringLiteral("video:abcdefghijk")).toString(),
             QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1"));
    QVERIFY(!youtubeChat->chatUrl(QStringLiteral("video:short")).isValid());
    QVERIFY(!youtubeChat->chatUrl(QStringLiteral("handle:somehandle")).isValid());
    QCOMPARE(youtubeChat->chatUrl(
                 QStringLiteral("handle:somehandle"),
                 QUrl(QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk")))
                 .toString(),
             QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1"));
    QCOMPARE(youtubeChat->chatUrl(
                 QStringLiteral("channel:UCabcdef"),
                 QUrl(QStringLiteral("https://www.youtube.com/live/abcdefghijk")))
                 .toString(),
             QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1"));
    QCOMPARE(youtubeChat->chatUrl(
                 QStringLiteral("handle:somehandle"),
                 QUrl(QStringLiteral("https://youtu.be/abcdefghijk")))
                 .toString(),
             QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1"));
    QVERIFY(!youtubeChat->chatUrl(
                 QStringLiteral("handle:somehandle"),
                 QUrl(QStringLiteral("https://example.com/watch?v=abcdefghijk")))
                 .isValid());
    QVERIFY(!youtubeChat->chatUrl(
                 QStringLiteral("handle:somehandle"),
                 QUrl(QStringLiteral("https://www.youtube.com/@somehandle/live")))
                 .isValid());

    QVERIFY(youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1"))));
    QVERIFY(youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/live_chat?is_popout=1&v=abcdefghijk"))));
    QVERIFY(youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/live_chat/?v=abcdefghijk"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/live_chat?is_popout=1"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://www.youtube.com/live_chat/extra?v=abcdefghijk"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("https://example.com/live_chat?v=abcdefghijk"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(
        QUrl(QStringLiteral("http://www.youtube.com/live_chat?v=abcdefghijk"))));
    QVERIFY(!youtubeChat->isAllowedChatUrl(QUrl()));
}

QTEST_GUILESS_MAIN(PlatformTest)

#include "test_platform.moc"

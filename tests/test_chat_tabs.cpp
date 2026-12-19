#include "core/chat/chat_tabs.h"

#include "core/platform/platform_registry.h"
#include "core/player/player_session.h"

#include <QTest>

#include <memory>
#include <vector>

namespace {

struct SessionFixture
{
    std::unique_ptr<PlayerSession> session;

    SessionFixture(int number, const QString& id, const QString& platform, const QString& platformChannelId,
                   const QString& displayName)
        : session(std::make_unique<PlayerSession>())
    {
        session->number = number;
        session->id = id;
        session->channel.platformId = platform;
        session->channel.platformChannelId = platformChannelId;
        session->channel.displayName = displayName;
        session->state = PlaybackState::Playing;
    }

    const PlayerSession* get() const { return session.get(); }
};

} // namespace

class ChatTabsTest : public QObject
{
    Q_OBJECT

private slots:
    void buildsTwitchTabsInOpenOrder();
    void buildsTabsForAllChatPlatformsRegardlessOfState();
    void youtubeTabRequiresVideoOrResolvedPage();
    void selectionStaysOnSelectedTab();
    void removalSelectsAdjacentOrFirst();
    void emptyAndRepopulated();
};

void ChatTabsTest::buildsTwitchTabsInOpenOrder()
{
    PlatformRegistry registry;
    std::vector<SessionFixture> fixtures;
    fixtures.emplace_back(5, QStringLiteral("ses_5"), QStringLiteral("twitch"),
                          QStringLiteral("zeta"), QStringLiteral("Zeta"));
    fixtures.emplace_back(2, QStringLiteral("ses_2"), QStringLiteral("twitch"),
                          QStringLiteral("alpha"), QStringLiteral("Alpha"));
    fixtures.emplace_back(9, QStringLiteral("ses_9"), QStringLiteral("twitch"),
                          QStringLiteral("mid"), QString());

    QList<const PlayerSession*> sessions;
    for (const SessionFixture& fixture : fixtures) {
        sessions.append(fixture.get());
    }

    const QList<chat_tabs::ChatTab> tabs = chat_tabs::buildTabs(sessions, registry);
    QCOMPARE(tabs.size(), 3);
    QCOMPARE(tabs.at(0).sessionId, QStringLiteral("ses_2"));
    QCOMPARE(tabs.at(0).title, QStringLiteral("Alpha"));
    QCOMPARE(tabs.at(0).platformId, QStringLiteral("twitch"));
    QCOMPARE(tabs.at(0).url, QUrl(QStringLiteral("https://www.twitch.tv/popout/alpha/chat")));
    QCOMPARE(tabs.at(1).sessionId, QStringLiteral("ses_5"));
    QCOMPARE(tabs.at(2).sessionId, QStringLiteral("ses_9"));
    QCOMPARE(tabs.at(2).title, QStringLiteral("mid"));
    QCOMPARE(tabs.at(2).url, QUrl(QStringLiteral("https://www.twitch.tv/popout/mid/chat")));
}

void ChatTabsTest::buildsTabsForAllChatPlatformsRegardlessOfState()
{
    PlatformRegistry registry;
    SessionFixture twitch(1, QStringLiteral("ses_1"), QStringLiteral("twitch"), QStringLiteral("chan"),
                          QStringLiteral("Chan"));
    SessionFixture kick(2, QStringLiteral("ses_2"), QStringLiteral("kick"), QStringLiteral("kickname"),
                        QStringLiteral("KickName"));
    SessionFixture youtube(3, QStringLiteral("ses_3"), QStringLiteral("youtube"),
                           QStringLiteral("handle:some"), QStringLiteral("Some"));
    youtube.session->stream.pageUrl = QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk");
    SessionFixture idleTwitch(4, QStringLiteral("ses_4"), QStringLiteral("twitch"),
                              QStringLiteral("offline"), QStringLiteral("Offline"));
    SessionFixture unknown(5, QStringLiteral("ses_5"), QStringLiteral("vimeo"),
                           QStringLiteral("other"), QStringLiteral("Other"));
    twitch.session->state = PlaybackState::Stopped;
    idleTwitch.session->state = PlaybackState::Error;

    const QList<chat_tabs::ChatTab> tabs = chat_tabs::buildTabs(
        {twitch.get(), kick.get(), youtube.get(), idleTwitch.get(), unknown.get(), nullptr}, registry);
    QCOMPARE(tabs.size(), 4);
    QCOMPARE(tabs.at(0).sessionId, QStringLiteral("ses_1"));
    QCOMPARE(tabs.at(0).platformId, QStringLiteral("twitch"));
    QCOMPARE(tabs.at(1).sessionId, QStringLiteral("ses_2"));
    QCOMPARE(tabs.at(1).platformId, QStringLiteral("kick"));
    QCOMPARE(tabs.at(1).url, QUrl(QStringLiteral("https://kick.com/popout/kickname/chat")));
    QCOMPARE(tabs.at(2).sessionId, QStringLiteral("ses_3"));
    QCOMPARE(tabs.at(2).platformId, QStringLiteral("youtube"));
    QCOMPARE(tabs.at(2).url,
             QUrl(QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1")));
    QCOMPARE(tabs.at(3).sessionId, QStringLiteral("ses_4"));
}

void ChatTabsTest::youtubeTabRequiresVideoOrResolvedPage()
{
    PlatformRegistry registry;
    SessionFixture handle(1, QStringLiteral("ses_1"), QStringLiteral("youtube"),
                          QStringLiteral("handle:some"), QStringLiteral("Some"));
    QVERIFY(chat_tabs::buildTabs({handle.get()}, registry).isEmpty());

    handle.session->stream.pageUrl = QStringLiteral("https://example.com/not-a-video");
    QVERIFY(chat_tabs::buildTabs({handle.get()}, registry).isEmpty());

    handle.session->stream.pageUrl = QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk");
    QList<chat_tabs::ChatTab> tabs = chat_tabs::buildTabs({handle.get()}, registry);
    QCOMPARE(tabs.size(), 1);
    QCOMPARE(tabs.first().url,
             QUrl(QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1")));

    SessionFixture video(2, QStringLiteral("ses_2"), QStringLiteral("youtube"),
                         QStringLiteral("video:abcdefghijk"), QStringLiteral("Video"));
    tabs = chat_tabs::buildTabs({video.get()}, registry);
    QCOMPARE(tabs.size(), 1);
    QCOMPARE(tabs.first().url,
             QUrl(QStringLiteral("https://www.youtube.com/live_chat?v=abcdefghijk&is_popout=1")));
}

void ChatTabsTest::selectionStaysOnSelectedTab()
{
    chat_tabs::Selection selection;
    const QList<chat_tabs::ChatTab> first = {
        {QStringLiteral("ses_1"), QStringLiteral("One"), QUrl(QStringLiteral("https://www.twitch.tv/popout/one/chat"))},
        {QStringLiteral("ses_2"), QStringLiteral("Two"), QUrl(QStringLiteral("https://www.twitch.tv/popout/two/chat"))},
    };
    selection.setTabs(first);
    QCOMPARE(selection.selectedSessionId(), QStringLiteral("ses_1"));
    QVERIFY(selection.select(QStringLiteral("ses_2")));
    QVERIFY(!selection.select(QStringLiteral("ses_404")));
    QCOMPARE(selection.selectedSessionId(), QStringLiteral("ses_2"));
    QVERIFY(selection.selectedTab() != nullptr);
    QCOMPARE(selection.selectedTab()->title, QStringLiteral("Two"));

    const QList<chat_tabs::ChatTab> grown = {
        {QStringLiteral("ses_0"), QStringLiteral("Zero"), QUrl(QStringLiteral("https://www.twitch.tv/popout/zero/chat"))},
        first.at(0),
        first.at(1),
        {QStringLiteral("ses_3"), QStringLiteral("Three"), QUrl(QStringLiteral("https://www.twitch.tv/popout/three/chat"))},
    };
    selection.setTabs(grown);
    QCOMPARE(selection.selectedSessionId(), QStringLiteral("ses_2"));
}

void ChatTabsTest::removalSelectsAdjacentOrFirst()
{
    const QList<chat_tabs::ChatTab> tabs = {
        {QStringLiteral("ses_1"), QStringLiteral("One"), QUrl(QStringLiteral("https://www.twitch.tv/popout/one/chat"))},
        {QStringLiteral("ses_2"), QStringLiteral("Two"), QUrl(QStringLiteral("https://www.twitch.tv/popout/two/chat"))},
        {QStringLiteral("ses_3"), QStringLiteral("Three"), QUrl(QStringLiteral("https://www.twitch.tv/popout/three/chat"))},
    };

    chat_tabs::Selection middle;
    middle.setTabs(tabs);
    QVERIFY(middle.select(QStringLiteral("ses_2")));
    middle.setTabs({tabs.at(0), tabs.at(2)});
    QCOMPARE(middle.selectedSessionId(), QStringLiteral("ses_3"));

    chat_tabs::Selection last;
    last.setTabs(tabs);
    QVERIFY(last.select(QStringLiteral("ses_3")));
    last.setTabs({tabs.at(0), tabs.at(1)});
    QCOMPARE(last.selectedSessionId(), QStringLiteral("ses_2"));

    chat_tabs::Selection first;
    first.setTabs(tabs);
    QVERIFY(first.select(QStringLiteral("ses_1")));
    first.setTabs({tabs.at(1), tabs.at(2)});
    QCOMPARE(first.selectedSessionId(), QStringLiteral("ses_2"));
}

void ChatTabsTest::emptyAndRepopulated()
{
    const chat_tabs::ChatTab one{
        QStringLiteral("ses_7"), QStringLiteral("Seven"),
        QUrl(QStringLiteral("https://www.twitch.tv/popout/seven/chat"))};

    chat_tabs::Selection selection;
    selection.setTabs({});
    QVERIFY(selection.selectedSessionId().isEmpty());
    QVERIFY(selection.selectedTab() == nullptr);

    selection.setTabs({one});
    QCOMPARE(selection.selectedSessionId(), QStringLiteral("ses_7"));

    selection.setTabs({});
    QVERIFY(selection.selectedSessionId().isEmpty());
    QVERIFY(selection.selectedTab() == nullptr);
}

QTEST_GUILESS_MAIN(ChatTabsTest)

#include "test_chat_tabs.moc"

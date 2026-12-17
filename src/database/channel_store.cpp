#include "database/channel_store.h"

#include "database/database.h"

#include "sqlite3.h"

#include <QDateTime>
#include <QLoggingCategory>

namespace {

void setError(QString* target, const QString& message)
{
    if (target) {
        *target = message;
    }
}

QString storeError(sqlite3* db)
{
    return QString::fromUtf8(sqlite3_errmsg(db));
}

QDateTime parseDateTime(const QString& text)
{
    if (text.isEmpty()) {
        return QDateTime();
    }
    QDateTime value = QDateTime::fromString(text, Qt::ISODateWithMs);
    if (!value.isValid()) {
        value = QDateTime::fromString(text, Qt::ISODate);
    }
    return value;
}

void bindText(sqlite3_stmt* statement, int index, const QString& value)
{
    const QByteArray utf8 = value.toUtf8();
    sqlite3_bind_text(statement, index, utf8.constData(), utf8.size(), SQLITE_TRANSIENT);
}

void bindDateTime(sqlite3_stmt* statement, int index, const QDateTime& value)
{
    if (!value.isValid()) {
        sqlite3_bind_null(statement, index);
        return;
    }
    bindText(statement, index, value.toUTC().toString(Qt::ISODateWithMs));
}

QString columnText(sqlite3_stmt* statement, int index)
{
    const unsigned char* text = sqlite3_column_text(statement, index);
    return text ? QString::fromUtf8(reinterpret_cast<const char*>(text)) : QString();
}

} // namespace

ChannelStore::ChannelStore(Database& database)
    : m_database(database)
{
}

QList<Channel> ChannelStore::load(QString* error)
{
    QList<Channel> channels;
    if (!m_database.isOpen()) {
        setError(error, QStringLiteral("The database is not open."));
        return channels;
    }

    const char* sql =
        "SELECT id, platform_id, platform_channel_id, canonical_url, display_name, probe_url,"
        "       thumbnail_url, online, last_checked, added_at"
        " FROM channels ORDER BY display_name COLLATE NOCASE ASC, platform_id ASC, platform_channel_id ASC;";

    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(m_database.handle(), sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(m_database.handle()));
        return channels;
    }

    while (sqlite3_step(statement) == SQLITE_ROW) {
        Channel channel;
        channel.id = sqlite3_column_int64(statement, 0);
        channel.platformId = columnText(statement, 1);
        channel.platformChannelId = columnText(statement, 2);
        channel.canonicalUrl = columnText(statement, 3);
        channel.displayName = columnText(statement, 4);
        channel.probeUrl = columnText(statement, 5);
        channel.thumbnailUrl = columnText(statement, 6);
        channel.online = sqlite3_column_int(statement, 7) != 0;
        channel.lastChecked = parseDateTime(columnText(statement, 8));
        channel.addedAt = parseDateTime(columnText(statement, 9));
        channels.append(channel);
    }

    sqlite3_finalize(statement);
    return channels;
}

bool ChannelStore::add(Channel* channel, QString* error)
{
    if (!channel || !channel->isValid()) {
        setError(error, QStringLiteral("The channel is not valid."));
        return false;
    }
    if (!m_database.isOpen()) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    const char* sql =
        "INSERT INTO channels (platform_id, platform_channel_id, canonical_url, display_name,"
        "                      probe_url, thumbnail_url, online, last_checked, added_at)"
        " VALUES (?, ?, ?, ?, ?, ?, ?, NULL, ?);";

    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(m_database.handle(), sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(m_database.handle()));
        return false;
    }

    const QDateTime addedAt = channel->addedAt.isValid() ? channel->addedAt : QDateTime::currentDateTimeUtc();
    bindText(statement, 1, channel->platformId);
    bindText(statement, 2, channel->platformChannelId);
    bindText(statement, 3, channel->canonicalUrl);
    bindText(statement, 4, channel->displayName);
    bindText(statement, 5, channel->probeUrl);
    bindText(statement, 6, channel->thumbnailUrl);
    sqlite3_bind_int(statement, 7, 0);
    bindDateTime(statement, 8, addedAt);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);

    if (result != SQLITE_DONE) {
        if (result == SQLITE_CONSTRAINT) {
            setError(error, QStringLiteral("This channel is already saved."));
        } else {
            setError(error, storeError(m_database.handle()));
        }
        return false;
    }

    channel->id = sqlite3_last_insert_rowid(m_database.handle());
    channel->addedAt = addedAt;
    channel->online = false;
    channel->lastChecked = QDateTime();
    return true;
}

bool ChannelStore::remove(qint64 channelId, QString* error)
{
    if (!m_database.isOpen()) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(m_database.handle(), "DELETE FROM channels WHERE id = ?;", -1, &statement, nullptr)
        != SQLITE_OK) {
        setError(error, storeError(m_database.handle()));
        return false;
    }
    sqlite3_bind_int64(statement, 1, channelId);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);

    if (result != SQLITE_DONE) {
        setError(error, storeError(m_database.handle()));
        return false;
    }
    return true;
}

bool ChannelStore::updateStatus(qint64 channelId, bool online, const QDateTime& lastChecked, QString* error)
{
    if (!m_database.isOpen()) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(m_database.handle(),
                           "UPDATE channels SET online = ?, last_checked = ? WHERE id = ?;",
                           -1,
                           &statement,
                           nullptr)
        != SQLITE_OK) {
        setError(error, storeError(m_database.handle()));
        return false;
    }
    sqlite3_bind_int(statement, 1, online ? 1 : 0);
    bindDateTime(statement, 2, lastChecked);
    sqlite3_bind_int64(statement, 3, channelId);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);

    if (result != SQLITE_DONE) {
        setError(error, storeError(m_database.handle()));
        return false;
    }
    return true;
}

bool ChannelStore::clearStatuses(QString* error)
{
    if (!m_database.isOpen()) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    char* message = nullptr;
    const int result = sqlite3_exec(m_database.handle(),
                                    "UPDATE channels SET online = 0, last_checked = NULL;",
                                    nullptr, nullptr, &message);
    if (result != SQLITE_OK) {
        setError(error, message ? QString::fromUtf8(message) : storeError(m_database.handle()));
        sqlite3_free(message);
        return false;
    }
    return true;
}

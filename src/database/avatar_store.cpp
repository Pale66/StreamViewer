#include "database/avatar_store.h"

#include "database/database.h"

#include "sqlite3.h"

#include <QBuffer>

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

QByteArray encodePng(const QImage& image, bool* ok)
{
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    *ok = image.save(&buffer, "PNG");
    return png;
}

} // namespace

AvatarStore::AvatarStore(Database& database)
    : m_database(database)
{
}

QList<StoredAvatar> AvatarStore::load(QString* error)
{
    QList<StoredAvatar> avatars;
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return avatars;
    }

    sqlite3_stmt* statement = nullptr;
    const char* sql = "SELECT channel_id, image, source_url, fetched_at FROM channel_avatars;";
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(db));
        return avatars;
    }

    while (sqlite3_step(statement) == SQLITE_ROW) {
        StoredAvatar avatar;
        avatar.channelId = sqlite3_column_int64(statement, 0);
        avatar.sourceUrl = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 2)));
        avatar.fetchedAt = parseDateTime(QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(statement, 3))));

        const void* blob = sqlite3_column_blob(statement, 1);
        const int size = sqlite3_column_bytes(statement, 1);
        if (blob && size > 0) {
            avatar.image.loadFromData(static_cast<const uchar*>(blob), size);
        }

        // A corrupt row is skipped rather than failing the whole load.
        if (avatar.isValid()) {
            avatars.append(avatar);
        }
    }

    sqlite3_finalize(statement);
    return avatars;
}

bool AvatarStore::save(const StoredAvatar& avatar, QString* error)
{
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }
    if (!avatar.isValid()) {
        setError(error, QStringLiteral("The avatar is incomplete."));
        return false;
    }

    bool encoded = false;
    const QByteArray png = encodePng(avatar.image, &encoded);
    if (!encoded) {
        setError(error, QStringLiteral("The avatar could not be encoded as PNG."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    const char* sql =
        "INSERT INTO channel_avatars (channel_id, image, source_url, fetched_at)"
        " VALUES (?, ?, ?, ?)"
        " ON CONFLICT(channel_id) DO UPDATE SET"
        " image=excluded.image, source_url=excluded.source_url, fetched_at=excluded.fetched_at;";
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(db));
        return false;
    }

    sqlite3_bind_int64(statement, 1, avatar.channelId);
    sqlite3_bind_blob(statement, 2, png.constData(), png.size(), SQLITE_TRANSIENT);

    const QByteArray sourceUrl = avatar.sourceUrl.toUtf8();
    sqlite3_bind_text(statement, 3, sourceUrl.constData(), sourceUrl.size(), SQLITE_TRANSIENT);

    const QByteArray fetchedAt = avatar.fetchedAt.toUTC().toString(Qt::ISODateWithMs).toUtf8();
    sqlite3_bind_text(statement, 4, fetchedAt.constData(), fetchedAt.size(), SQLITE_TRANSIENT);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        setError(error, storeError(db));
        return false;
    }
    return true;
}

bool AvatarStore::remove(qint64 channelId, QString* error)
{
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(db, "DELETE FROM channel_avatars WHERE channel_id=?;", -1, &statement, nullptr)
        != SQLITE_OK) {
        setError(error, storeError(db));
        return false;
    }
    sqlite3_bind_int64(statement, 1, channelId);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        setError(error, storeError(db));
        return false;
    }
    return true;
}

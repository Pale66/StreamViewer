#include "database/database.h"

#include "sqlite3.h"

#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>

#include <utility>

namespace {

QString lastError(sqlite3* db)
{
    return QString::fromUtf8(sqlite3_errmsg(db));
}

bool exec(sqlite3* db, const char* sql, QString* error)
{
    char* message = nullptr;
    const int result = sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (result != SQLITE_OK) {
        if (error) {
            *error = message ? QString::fromUtf8(message) : lastError(db);
        }
        sqlite3_free(message);
        return false;
    }
    sqlite3_free(message);
    return true;
}

int queryInt(sqlite3* db, const char* sql, int fallback)
{
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK) {
        return fallback;
    }

    int value = fallback;
    if (sqlite3_step(statement) == SQLITE_ROW) {
        value = sqlite3_column_int(statement, 0);
    }
    sqlite3_finalize(statement);
    return value;
}

} // namespace

Database::Database(QString path)
    : m_path(std::move(path))
{
}

Database::~Database()
{
    close();
}

Database::Database(Database&& other) noexcept
    : m_path(std::move(other.m_path))
    , m_db(other.m_db)
{
    other.m_db = nullptr;
    other.m_path.clear();
}

Database& Database::operator=(Database&& other) noexcept
{
    if (this != &other) {
        close();
        m_path = std::move(other.m_path);
        m_db = other.m_db;
        other.m_db = nullptr;
        other.m_path.clear();
    }
    return *this;
}

bool Database::open(QString* error)
{
    if (m_db) {
        return true;
    }

    const QFileInfo info(m_path);
    if (!info.absoluteDir().exists()) {
        QDir().mkpath(info.absolutePath());
    }

    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX;
    const int result = sqlite3_open_v2(m_path.toUtf8().constData(), &m_db, flags, nullptr);
    if (result != SQLITE_OK) {
        if (error) {
            *error = m_db ? lastError(m_db) : QStringLiteral("Could not open the database.");
        }
        if (m_db) {
            sqlite3_close(m_db);
            m_db = nullptr;
        }
        return false;
    }

    sqlite3_busy_timeout(m_db, 5000);
    if (!exec(m_db, "PRAGMA journal_mode=WAL;", error)) {
        close();
        return false;
    }
    if (!exec(m_db, "PRAGMA foreign_keys=ON;", error)) {
        close();
        return false;
    }
    return true;
}

void Database::close()
{
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
}

bool Database::isOpen() const
{
    return m_db != nullptr;
}

int Database::schemaVersion() const
{
    if (!m_db) {
        return 0;
    }
    return queryInt(m_db, "PRAGMA user_version;", 0);
}

bool Database::migrate(QString* error)
{
    if (!m_db) {
        if (error) {
            *error = QStringLiteral("The database is not open.");
        }
        return false;
    }

    const int version = schemaVersion();
    if (version > kSchemaVersion) {
        if (error) {
            *error = QStringLiteral("The database schema version %1 is newer than this application supports (%2).")
                         .arg(version)
                         .arg(kSchemaVersion);
        }
        return false;
    }

    if (version < 1) {
        if (!exec(m_db, "BEGIN IMMEDIATE;", error)) {
            return false;
        }

        const bool created = exec(m_db,
                                  "CREATE TABLE IF NOT EXISTS channels ("
                                  "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
                                  "  platform_id TEXT NOT NULL,"
                                  "  platform_channel_id TEXT NOT NULL,"
                                  "  canonical_url TEXT NOT NULL,"
                                  "  display_name TEXT NOT NULL,"
                                  "  probe_url TEXT NOT NULL,"
                                  "  thumbnail_url TEXT NOT NULL DEFAULT '',"
                                  "  online INTEGER NOT NULL DEFAULT 0,"
                                  "  last_checked TEXT,"
                                  "  added_at TEXT NOT NULL,"
                                  "  UNIQUE(platform_id, platform_channel_id)"
                                  ");",
                                  error);

        if (!created || !exec(m_db, "PRAGMA user_version=1;", error) || !exec(m_db, "COMMIT;", error)) {
            exec(m_db, "ROLLBACK;", nullptr);
            return false;
        }
    }

    if (version < 2) {
        if (!exec(m_db, "BEGIN IMMEDIATE;", error)) {
            return false;
        }

        // Avatars live next to the channel list so startup can render them
        // without any network access. Deleting a channel deletes its avatar.
        const bool created = exec(m_db,
                                  "CREATE TABLE IF NOT EXISTS channel_avatars ("
                                  "  channel_id INTEGER PRIMARY KEY"
                                  "    REFERENCES channels(id) ON DELETE CASCADE,"
                                  "  image BLOB NOT NULL,"
                                  "  source_url TEXT NOT NULL,"
                                  "  fetched_at TEXT NOT NULL"
                                  ");",
                                  error);

        if (!created || !exec(m_db, "PRAGMA user_version=2;", error) || !exec(m_db, "COMMIT;", error)) {
            exec(m_db, "ROLLBACK;", nullptr);
            return false;
        }
    }

    if (version < 3) {
        if (!exec(m_db, "BEGIN IMMEDIATE;", error)) {
            return false;
        }

        // Settings mirror the former config.ini section/key layout.
        const bool created = exec(m_db,
                                  "CREATE TABLE IF NOT EXISTS settings ("
                                  "  key TEXT PRIMARY KEY,"
                                  "  value TEXT NOT NULL"
                                  ");",
                                  error);

        if (!created || !exec(m_db, "PRAGMA user_version=3;", error) || !exec(m_db, "COMMIT;", error)) {
            exec(m_db, "ROLLBACK;", nullptr);
            return false;
        }
    }

    if (version < 4) {
        if (!exec(m_db, "BEGIN IMMEDIATE;", error)) {
            return false;
        }

        // Online state, check timestamps, and derived platform URLs are runtime
        // data. Keep only the channel identity and user-facing metadata.
        const bool migrated =
            exec(m_db, "ALTER TABLE channels DROP COLUMN probe_url;", error)
            && exec(m_db, "ALTER TABLE channels DROP COLUMN thumbnail_url;", error)
            && exec(m_db, "ALTER TABLE channels DROP COLUMN online;", error)
            && exec(m_db, "ALTER TABLE channels DROP COLUMN last_checked;", error)
            && exec(m_db, "PRAGMA user_version=4;", error)
            && exec(m_db, "COMMIT;", error);
        if (!migrated) {
            exec(m_db, "ROLLBACK;", nullptr);
            return false;
        }
    }

    return true;
}

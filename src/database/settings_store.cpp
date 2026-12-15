#include "database/settings_store.h"

#include "database/database.h"

#include "sqlite3.h"

#include <QFileInfo>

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

bool execSql(sqlite3* db, const char* sql, QString* error)
{
    char* message = nullptr;
    const int result = sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (result != SQLITE_OK) {
        setError(error, message ? QString::fromUtf8(message) : storeError(db));
        sqlite3_free(message);
        return false;
    }
    sqlite3_free(message);
    return true;
}

QString columnText(sqlite3_stmt* statement, int column)
{
    const unsigned char* text = sqlite3_column_text(statement, column);
    return text ? QString::fromUtf8(reinterpret_cast<const char*>(text)) : QString();
}

} // namespace

SettingsStore::SettingsStore(Database& database)
    : m_database(database)
{
}

Config SettingsStore::load(QString* error) const
{
    QHash<QString, QString> values;
    if (!readAll(values, error)) {
        return Config{};
    }
    return Config::fromValues(values);
}

bool SettingsStore::save(const Config& config, QString* error)
{
    return writeAll(config, error);
}

bool SettingsStore::saveSidebarWidth(int width, QString* error)
{
    const int clamped = qBound(Config::kSidebarMinWidth, width, Config::kSidebarMaxWidth);
    return writeValue(QStringLiteral("ui/sidebar_width"), QString::number(clamped), error);
}

bool SettingsStore::loadOrMigrate(const QString& legacyIniPath, Config& config, QString* error)
{
    QHash<QString, QString> values;
    if (!readAll(values, error)) {
        return false;
    }

    if (!values.isEmpty()) {
        config = Config::fromValues(values);
        return true;
    }

    Config initial;
    if (!legacyIniPath.isEmpty() && QFileInfo::exists(legacyIniPath)) {
        initial = Config::loadIni(legacyIniPath);
    }
    if (!save(initial, error)) {
        return false;
    }
    config = initial;
    return true;
}

bool SettingsStore::readAll(QHash<QString, QString>& values, QString* error) const
{
    values.clear();
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    const char* sql = "SELECT key, value FROM settings;";
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(db));
        return false;
    }

    int result = SQLITE_ROW;
    while ((result = sqlite3_step(statement)) == SQLITE_ROW) {
        values.insert(columnText(statement, 0), columnText(statement, 1));
    }
    if (result != SQLITE_DONE) {
        setError(error, storeError(db));
        sqlite3_finalize(statement);
        return false;
    }

    sqlite3_finalize(statement);
    return true;
}

bool SettingsStore::writeAll(const Config& config, QString* error)
{
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    if (!execSql(db, "BEGIN IMMEDIATE;", error)) {
        return false;
    }

    const QHash<QString, QString> values = Config::toValues(config);
    for (auto iterator = values.constBegin(); iterator != values.constEnd(); ++iterator) {
        if (!writeValue(iterator.key(), iterator.value(), error)) {
            execSql(db, "ROLLBACK;", nullptr);
            return false;
        }
    }

    if (!execSql(db, "COMMIT;", error)) {
        execSql(db, "ROLLBACK;", nullptr);
        return false;
    }
    return true;
}

bool SettingsStore::writeValue(const QString& key, const QString& value, QString* error)
{
    sqlite3* db = m_database.handle();
    if (!db) {
        setError(error, QStringLiteral("The database is not open."));
        return false;
    }

    sqlite3_stmt* statement = nullptr;
    const char* sql =
        "INSERT INTO settings (key, value) VALUES (?, ?)"
        " ON CONFLICT(key) DO UPDATE SET value=excluded.value;";
    if (sqlite3_prepare_v2(db, sql, -1, &statement, nullptr) != SQLITE_OK) {
        setError(error, storeError(db));
        return false;
    }

    const QByteArray keyUtf8 = key.toUtf8();
    const QByteArray valueUtf8 = value.toUtf8();
    sqlite3_bind_text(statement, 1, keyUtf8.constData(), keyUtf8.size(), SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, valueUtf8.constData(), valueUtf8.size(), SQLITE_TRANSIENT);

    const int result = sqlite3_step(statement);
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        setError(error, storeError(db));
        return false;
    }
    return true;
}

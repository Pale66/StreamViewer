#pragma once

#include "app/config.h"

#include <QHash>
#include <QString>

class Database;

// Persists Config in the SQLite settings table as section/key rows. Missing
// rows fall back to defaults, and keys outside Config are left untouched.
class SettingsStore final
{
public:
    explicit SettingsStore(Database& database);

    Config load(QString* error = nullptr) const;

    // Writes every known setting in a single transaction.
    bool save(const Config& config, QString* error = nullptr);

    // Writes only the remembered sidebar width.
    bool saveSidebarWidth(int width, QString* error = nullptr);

    // Imports a legacy config.ini when the settings table is empty, then
    // returns the active configuration. An empty table without a legacy file
    // is seeded with defaults.
    bool loadOrMigrate(const QString& legacyIniPath, Config& config, QString* error = nullptr);

private:
    bool readAll(QHash<QString, QString>& values, QString* error) const;
    bool writeAll(const Config& config, QString* error);
    bool writeValue(const QString& key, const QString& value, QString* error);

    Database& m_database;
};

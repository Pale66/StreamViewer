#pragma once

#include <QString>

struct sqlite3;

// Thin owner of the SQLite connection and the versioned schema.
class Database
{
public:
    static constexpr int kSchemaVersion = 4;

    explicit Database(QString path);
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&& other) noexcept;
    Database& operator=(Database&& other) noexcept;

    bool open(QString* error = nullptr);
    void close();
    bool isOpen() const;
    int schemaVersion() const;

    bool migrate(QString* error = nullptr);

    sqlite3* handle() const { return m_db; }
    QString path() const { return m_path; }

private:
    QString m_path;
    sqlite3* m_db = nullptr;
};

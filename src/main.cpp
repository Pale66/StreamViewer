#include "app/application.h"
#include "app/config.h"
#include "app/logging.h"
#include "database/database.h"
#include "database/settings_store.h"

#include <QApplication>
#include <QIcon>
#include <QMessageBox>
#include <QPalette>
#include <QStyleFactory>

#include <utility>

namespace {

void applyDarkPalette()
{
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette palette;
    palette.setColor(QPalette::Window, QColor(27, 29, 34));
    palette.setColor(QPalette::WindowText, QColor(230, 232, 236));
    palette.setColor(QPalette::Base, QColor(34, 37, 43));
    palette.setColor(QPalette::AlternateBase, QColor(42, 45, 52));
    palette.setColor(QPalette::ToolTipBase, QColor(42, 45, 52));
    palette.setColor(QPalette::ToolTipText, QColor(230, 232, 236));
    palette.setColor(QPalette::Text, QColor(230, 232, 236));
    palette.setColor(QPalette::Button, QColor(38, 41, 48));
    palette.setColor(QPalette::ButtonText, QColor(230, 232, 236));
    palette.setColor(QPalette::BrightText, QColor(255, 107, 107));
    palette.setColor(QPalette::Link, QColor(61, 126, 255));
    palette.setColor(QPalette::Highlight, QColor(61, 126, 255));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::PlaceholderText, QColor(122, 127, 138));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(122, 127, 138));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(122, 127, 138));
    QApplication::setPalette(palette);
}

} // namespace

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("StreamViewer"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Stream Viewer"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QCoreApplication::setOrganizationName(QStringLiteral("StreamViewer"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/icons/StreamViewer.png")));

    applyDarkPalette();

    Database database(Config::databasePath());
    QString error;
    if (!database.open(&error)) {
        qCritical("Could not open the settings database: %s", qPrintable(error));
        QMessageBox::critical(nullptr, QStringLiteral("Stream Viewer"), error);
        return 1;
    }
    if (!database.migrate(&error)) {
        qCritical("Could not prepare the settings database: %s", qPrintable(error));
        QMessageBox::critical(nullptr, QStringLiteral("Stream Viewer"), error);
        return 1;
    }

    SettingsStore settings(database);
    Config config;
    if (!settings.loadOrMigrate(Config::legacyPath(), config, &error)) {
        qCritical("Could not load the settings: %s", qPrintable(error));
        QMessageBox::critical(nullptr, QStringLiteral("Stream Viewer"), error);
        return 1;
    }

    Logger::install(config);
    qInfo("Starting Stream Viewer 0.1.0 (database: %s, log: %s)",
          qPrintable(database.path()),
          qPrintable(Logger::currentLogFile()));

    int exitCode = 0;
    {
        Application core(config, std::move(database));
        if (!core.initialize(&error)) {
            qCritical("Startup failed: %s", qPrintable(error));
            QMessageBox::critical(nullptr, QStringLiteral("Stream Viewer"), error);
            Logger::shutdown();
            return 1;
        }

        core.show();
        exitCode = application.exec();
        core.shutdown();
    }

    Logger::shutdown();
    return exitCode;
}

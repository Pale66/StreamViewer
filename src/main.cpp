#include "app/application.h"
#include "app/config.h"
#include "app/logging.h"

#include <QApplication>
#include <QMessageBox>
#include <QPalette>
#include <QStyleFactory>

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

    applyDarkPalette();

    const Config config = Config::load(Config::defaultPath());
    Logger::install(config);
    qInfo("Starting Stream Viewer 0.1.0 (config: %s, log: %s)",
          qPrintable(config.filePath),
          qPrintable(Logger::currentLogFile()));

    int exitCode = 0;
    {
        Application core(config);
        QString error;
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

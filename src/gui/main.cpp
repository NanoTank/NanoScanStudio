// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("NanoTank"));
    app.setApplicationName(QStringLiteral("NanoScanStudio"));
    app.setApplicationVersion(QStringLiteral(NANOSCANSTUDIO_VERSION));
    app.setApplicationDisplayName(QStringLiteral("NanoScan Studio"));
    app.setDesktopFileName(QStringLiteral("io.github.nanotank.NanoScanStudio"));
    QIcon icon;
    const QDir iconRoot(QStringLiteral(":/app-icons"));
    for (const QString &size : iconRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        icon.addFile(iconRoot.filePath(size + QStringLiteral("/apps/nanoscanstudio.png")));
    app.setWindowIcon(icon);

    const QLocale locale;
    QTranslator qtTranslations;
    if (qtTranslations.load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                            QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(&qtTranslations);

    QTranslator translations;
    if (translations.load(locale, QStringLiteral("nanoscanstudio"), QStringLiteral("_"), QStringLiteral(":/i18n")))
        app.installTranslator(&translations);

    NanoScanStudio::MainWindow window;
    window.show();
    return app.exec();
}

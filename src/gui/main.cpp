// SPDX-License-Identifier: GPL-3.0-or-later
#include "mainwindow.h"

#include <QApplication>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QStyle>
#include <QTranslator>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("NanoTank"));
    app.setApplicationName(QStringLiteral("NanoScanStudio"));
    app.setApplicationDisplayName(QStringLiteral("NanoScan Studio"));
    app.setDesktopFileName(QStringLiteral("io.github.nanotank.NanoScanStudio"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("scanner"), app.style()->standardIcon(QStyle::SP_ComputerIcon)));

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

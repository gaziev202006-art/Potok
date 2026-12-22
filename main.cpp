#include <QApplication>
#include <QCoreApplication>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include "mainwindow.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Potok"));
    QCoreApplication::setApplicationName(QStringLiteral("Potok"));
    app.setStyle(QStringLiteral("Fusion"));

    // Русские стандартные кнопки и диалоги Qt
    QTranslator qtTr;
    const QLocale ru(QLocale::Russian);
    if (qtTr.load(ru, QStringLiteral("qtbase"), QStringLiteral("_"),
                  QCoreApplication::applicationDirPath() + QStringLiteral("/translations"))
        || qtTr.load(ru, QStringLiteral("qtbase"), QStringLiteral("_"),
                     QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        app.installTranslator(&qtTr);
    }

    MainWindow w;
    w.show();
    return app.exec();
}
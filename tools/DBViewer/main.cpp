#include "viewer.h"
#include <QApplication>
#include <QTranslator>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("DBViewer");
    app.setOrganizationName("AGTTools");
    app.setApplicationVersion("1.0.0");
    QTranslator translator;
    if (translator.load(app.applicationDirPath() + "/resources/qtbase_zh_CN.qm"))
        app.installTranslator(&translator);
    Viewer viewer;
    viewer.show();
    return app.exec();
}

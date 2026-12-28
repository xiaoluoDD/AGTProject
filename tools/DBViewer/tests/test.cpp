#include "../viewer.h"
#include <QtWidgets>
#include <QSqlQuery>
#include <iostream>
#include <windows.h>

static void check(bool ok, QString what)
{
    if (!ok) throw "FAIL " + what;
    std::cout << "OK " << what.toStdString() << std::endl;
}

class ViewerTest {
public:
    void run() {
        Viewer w;
        auto wait = [&] {
            QElapsedTimer timer;
            timer.start();
            while (w.busy && timer.elapsed()<30000) {
                QApplication::processEvents();
                QThread::msleep(5);
            }
            QApplication::processEvents();
            if (w.busy || !w.loginError->text().isEmpty())
                throw w.status->text()+" "+w.loginError->text();
        };
        auto rows = [&]{return w.view->model()->rowCount();};
        auto value = [&](int r, int c){return w.view->model()->index(r,c).data().toString();};
        w.resize(1120,690);
        w.setAttribute(Qt::WA_DontShowOnScreen);
        w.show();
        wait();
        w.grab().save("login.png");
        check(w.dictionary.size()==17,"dictionary");
        w.connectTo(true);
        wait();
        check(w.tables->count()==3 && rows()==100 && w.next->isEnabled(),"demo page");
        check(value(0,0)=="240","sort by primary key");
        w.grab().save("demo.png");
        w.next->click();
        wait();
        check(rows()==100 && value(0,0)=="140","page two");
        w.field->setCurrentIndex(w.field->findData(1));
        w.match->setCurrentIndex(Filter::Equal);
        w.term->setText("2103");
        w.apply();
        wait();
        check(rows()==40 && !w.next->isEnabled(),"slot filter");
        w.when->setCurrentIndex(w.when->findData(6));
        w.from->setTime(QTime(10,0));
        w.until->setTime(QTime(10,59,59));
        w.apply();
        wait();
        check(rows()==10 && value(0,1)=="2103","demo date and field");
        w.grab().save("filter.png");
        w.exportData("demo.csv");
        wait();
        QFile csv("demo.csv");
        check(csv.open(QIODevice::ReadOnly) && csv.readAll().count('\n')==11,"demo CSV");
        w.reset();
        wait();
        w.tables->setCurrentRow(1);
        wait();
        check(rows()==1,"switch tables");
        w.disconnectDb();
        wait();
        if (!qEnvironmentVariableIsSet("VIEWER_TEST_PORT")) return;
        Login l{"127.0.0.1","viewer",qEnvironmentVariable("VIEWER_TEST_SECRET"),"agt_database",
                qEnvironmentVariableIntValue("VIEWER_TEST_PORT"),true,false};
        w.port->setValue(l.port);
        w.user->setText(l.user);
        w.password->setText(l.password);
        w.connectTo(false);
        wait();
        check(w.screens->currentIndex()==1 && rows()==100 && w.tables->count()==2,"TLS MySQL login and table list");
        check(value(0,2)=="模拟车型" && value(0,0)=="731","Chinese and ordered results");
        check(value(0,4)=="2026-01-02 12:34:56.123456","native datetime precision");
        check(value(0,5)=="98765432101234567890.12","decimal precision");
        check(value(0,6)=="[二进制]","binary marker");
        check(value(0,7)=="NULL" && value(0,8).isEmpty(),"NULL and empty text");
        check(!QSettings().value("profiles").toList().first().toMap().values().contains(l.password),"no stored password");
        w.exportData("all.csv");
        wait();
        QFile all("all.csv");
        check(all.open(QIODevice::ReadOnly),"export all pages");
        auto bytes = all.readAll();
        check(bytes.startsWith("\xEF\xBB\xBF") && bytes.count('\n')==732 && bytes.contains("'=1+1"),"CSV row count, BOM and formula");
        auto lines = bytes.split('\n');
        for (int i=1; i<=731; ++i)
            if (!lines[i].startsWith("\"" + QByteArray::number(732-i) + "\",")) throw QString("Unexpected CSV record");
        check(true,"CSV ordered IDs without gaps");
        w.term->setText("模拟");
        w.field->setCurrentIndex(w.field->findData(2));
        w.when->setCurrentIndex(w.when->findData(4));
        w.from->setDate(QDate(2026,1,2));
        w.until->setDate(QDate(2026,1,2));
        w.until->setTime(QTime(12,34,56));
        w.apply();
        wait();
        check(rows()==100 && value(0,2)=="模拟车型","prepared native datetime");
        w.term->setText("' OR 1=1 -- ");
        w.apply();
        wait();
        check(rows()==0,"literal filter");
        w.match->setCurrentIndex(Filter::IsNull);
        w.field->setCurrentIndex(w.field->findData(7));
        w.when->setCurrentIndex(w.when->findData(3));
        w.apply();
        wait();
        check(rows()==100 && value(0,7)=="NULL","text time and NULL filter");
        w.tables->setCurrentRow(1);
        wait();
        check(value(0,0)=="ok","quoted identifiers");
        w.disconnectDb();
        wait();
        Database db;
        try {
            db.open(l);
            {
                QSqlQuery q(QSqlDatabase::database("viewer"));
                check(q.exec("SELECT @@session.transaction_read_only"),"check session");
                check(q.next() && q.value(0).toInt()==1,"read only transaction default");
            }
            db.close();
            if (qEnvironmentVariableIsSet("VIEWER_TEST_NATIVE")) {
                l.user = "legacy";
                db.open(l);
                wchar_t dllPath[4096] = {};
                const auto module = GetModuleHandleW(L"mysql_native_password.dll");
                if (module) {
                    GetModuleFileNameW(module, dllPath, 4096);
                    auto actual = QDir::fromNativeSeparators(QString::fromWCharArray(dllPath));
                    check(actual.startsWith(QCoreApplication::applicationDirPath(),Qt::CaseInsensitive),
                          "portable authentication DLL: "+actual);
                }
                db.close();
                check(true,"native password");
            }
        } catch (...) {
            db.close();
            throw;
        }
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc,argv);
    QCoreApplication::setApplicationName("DBViewerTest");
    QCoreApplication::setOrganizationName("DBViewerTesting");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,QDir::currentPath());
    QTimer timer;
    QObject::connect(&timer,&QTimer::timeout,[]{
        if (auto box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            std::cerr << box->text().toStdString() << std::endl;
            std::exit(2);
        }
    });
    timer.start(100);
    try { ViewerTest().run(); }
    catch (const QString &message) {
        std::cerr << message.toStdString() << std::endl;
        return 1;
    }
    return 0;
}

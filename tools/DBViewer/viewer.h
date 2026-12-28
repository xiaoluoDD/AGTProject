#pragma once
#include "database.h"
#include <QJsonObject>
#include <QThread>
#include <QWidget>

class QStackedWidget;
class QLabel;
class QLineEdit;
class QSpinBox;
class QComboBox;
class QCheckBox;
class QDateTimeEdit;
class QPushButton;
class QListWidget;
class QTableView;
class Grid;

class Viewer : public QWidget {
public:
    Viewer();
    ~Viewer() override;
private:
    friend class ViewerTest;
    QThread thread;
    QObject *worker = new QObject;
    Database db;
    QStackedWidget *screens;
    QWidget *loginPage(), *browserPage();
    QComboBox *profiles, *schemas, *field, *match, *when, *limit;
    QLineEdit *host, *user, *password, *schema, *search, *term;
    QCheckBox *tls, *aliases;
    QSpinBox *port;
    QLabel *loginError, *session, *tableName, *notice, *status, *pages;
    QListWidget *tables;
    QDateTimeEdit *from, *until;
    QPushButton *prev, *next, *exportBtn;
    QTableView *view;
    Grid *grid;
    QWidget *panel;
    QJsonObject dictionary;
    QStringList names;
    QString table;
    QList<Column> fields;
    Filter applied;
    bool busy = false, demo = false;
    template<class Job, class Done>
    void submit(QString message, Job job, Done done);
    void error(QString message);
    void loadProfiles();
    void loadProfile(int i);
    void saveProfile(const Login &login);
    void connectTo(bool sample);
    void disconnectDb();
    void loadTables();
    void listTables();
    void selectTable();
    void populate();
    void reset();
    void apply();
    void fetch(Filter f);
    void exportData(const QString &path);
    void showHelp();
    QString title(const QString &name) const;
    QString caption(int index) const;
    QStringList headings() const;
};

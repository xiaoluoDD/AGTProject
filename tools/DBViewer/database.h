#pragma once

#include <QDateTime>
#include <QSqlDatabase>
#include <QStringList>
#include <QVariant>

struct Login {
    QString host, user, password, schema;
    int port = 3306;
    bool tls = true, demo = false;
};

struct Column {
    QString name, type;
    bool key = false;
    bool binary() const;
    bool date() const;
    bool text() const;
};

struct Filter {
    enum Match { Contains, Equal, IsNull };
    int column = -1, time = -1, sort = -1, size = 100, page = 0;
    Match match = Contains;
    QString value;
    QDateTime start, end;
    bool descending = true;
};

using Row = QList<QString>;
struct Page {
    QList<Row> rows;
    bool more = false;
};

class Database {
public:
    void close();
    QStringList open(const Login &login);
    QStringList tables(const QString &schema);
    QList<Column> columns(const QString &table);
    Page fetch(const Filter &filter);
    int exportCsv(Filter filter, const QString &path, const QStringList &headings);
private:
    QSqlQuery run(const QString &sql, const QVariantList &values = {});
    void createDemo();
    QSqlDatabase db;
    QStringList schemas, names;
    QString currentSchema, qualified;
    QList<Column> fields;
    bool demo = false;
};

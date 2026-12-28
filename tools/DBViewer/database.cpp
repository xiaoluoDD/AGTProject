#include "database.h"

#include <algorithm>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>

static QString quoteName(QString name)
{
    return "\x60" + name.replace("\x60", "\x60\x60") + "\x60";
}

static QString explain(const QSqlError &e)
{
    const int code = e.nativeErrorCode().toInt();
    QString hint = "查询未完成，请核对账号权限和表结构。";
    if (code == 1045 || code == 1130)
        hint = "登录被拒绝，请核对账号、密码和授权来源地址。";
    if (code == 1044 || code == 1142)
        hint = "无权读取目标库或表，请联系管理员分配只读权限。";
    if (code == 1049)
        hint = "数据库不存在，请检查库名，或留空后重新连接。";
    if (code == 2002 || code == 2003 || code == 2005)
        hint = "无法连接服务器，请检查地址、端口、网络和 MySQL 服务。";
    if (code == 2026 || code == 3159)
        hint = "安全连接失败，请联系管理员确认服务器的 TLS 配置。";
    if (code == 2013 || code == 2006 || code == 3024)
        hint = "连接中断或查询超时，请重新连接并缩小查询范围。";
    return hint + "\n\n" + e.text();
}

bool Column::binary() const
{
    static const QRegularExpression rx("^(binary|varbinary|.*blob|geometry.*|.*point|.*linestring|.*polygon)\\b");
    return rx.match(type.section('(',0,0)).hasMatch();
}

bool Column::text() const
{
    return type.contains("char") || type.endsWith("text") || type == "json";
}

bool Column::date() const
{
    return type == "date" || type.startsWith("datetime") || type.startsWith("timestamp");
}

QSqlQuery Database::run(const QString &sql, const QVariantList &values)
{
    QSqlQuery q(db);
    q.setForwardOnly(true);
    if (values.isEmpty()) {
        if (!q.exec(sql)) throw explain(q.lastError());
    } else {
        if (!q.prepare(sql)) throw explain(q.lastError());
        for (const auto &v : values) q.addBindValue(v);
        if (!q.exec()) throw explain(q.lastError());
    }
    return q;
}

void Database::close()
{
    schemas.clear();
    names.clear();
    fields.clear();
    if (db.isValid()) {
        const QString name = db.connectionName();
        db.close();
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
}

QStringList Database::open(const Login &login)
{
    close();
    demo = login.demo;
    const QString driver = demo ? "QSQLITE" : "QMYSQL";
    if (!QSqlDatabase::isDriverAvailable(driver))
        throw QString("缺少 %1 驱动，请完整解压软件包。").arg(driver);
    db = QSqlDatabase::addDatabase(driver, "viewer");
    if (!db.isValid()) throw QString("驱动加载失败，请重新解压原始软件包，保留所有 DLL 文件。");
    if (demo) {
        db.setDatabaseName(":memory:");
        if (!db.open()) throw explain(db.lastError());
        createDemo();
        schemas << "agt_demo";
    } else {
        db.setHostName(login.host);
        db.setPort(login.port);
        db.setDatabaseName(login.schema);
        db.setConnectOptions("MYSQL_OPT_CONNECT_TIMEOUT=6;MYSQL_OPT_READ_TIMEOUT=20;"
                             "MYSQL_OPT_WRITE_TIMEOUT=10;MYSQL_OPT_LOCAL_INFILE=0;"
                             "MYSQL_OPT_SSL_MODE=" + QString(login.tls ? "REQUIRED" : "PREFERRED"));
        if (!db.open(login.user, login.password)) throw explain(db.lastError());
        run("SET SESSION TRANSACTION READ ONLY");
        run("SET SESSION max_execution_time = 15000");
        if (login.tls) {
            auto check = run("SHOW SESSION STATUS LIKE 'Ssl_cipher'");
            if (!check.next() || check.value(1).toString().isEmpty())
                throw QString("当前连接未加密，已中止。请联系管理员检查 TLS。");
        }
        auto q = run("SHOW DATABASES");
        const QStringList system = {"mysql","information_schema","performance_schema","sys","ndbinfo"};
        while (q.next()) {
            QString name = q.value(0).toString();
            if (!system.contains(name, Qt::CaseInsensitive)) schemas << name;
        }
        if (q.lastError().isValid()) throw explain(q.lastError());
        if (schemas.isEmpty()) throw QString("账号没有可见的业务数据库。请联系管理员核对授权。");
        if (!login.schema.isEmpty()) {
            const int i = schemas.indexOf(login.schema);
            if (i >= 0) schemas.move(i,0);
            else throw QString("找不到指定业务库，请核对名称和大小写，或留空后连接。");
        }
    }
    return schemas;
}

QStringList Database::tables(const QString &schema)
{
    names.clear();
    fields.clear();
    if (!schemas.contains(schema)) throw QString("请选择已授权的数据库。");
    currentSchema = schema;
    auto q = run(demo ? "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name"
                      : "SHOW FULL TABLES FROM " + quoteName(schema) + " WHERE Table_type='BASE TABLE'");
    while (q.next()) names << q.value(0).toString();
    if (q.lastError().isValid()) throw explain(q.lastError());
    names.sort(Qt::CaseInsensitive);
    if (names.contains("data_records")) names.move(names.indexOf("data_records"),0);
    return names;
}

QList<Column> Database::columns(const QString &table)
{
    fields.clear();
    if (!names.contains(table)) throw QString("请选择列表中的表。");
    qualified = (demo ? QString() : quoteName(currentSchema) + ".") + quoteName(table);
    auto q = run(demo ? "PRAGMA table_info(" + qualified + ")" : "SHOW COLUMNS FROM " + qualified);
    while (q.next()) {
        fields << Column{q.value(demo ? 1 : 0).toString(), q.value(demo ? 2 : 1).toString().toLower(),
                         demo ? q.value(5).toInt() > 0 : q.value(3).toString() == "PRI"};
    }
    if (q.lastError().isValid()) throw explain(q.lastError());
    if (fields.isEmpty()) throw QString("无可读取字段。");
    return fields;
}

Page Database::fetch(const Filter &f)
{
    if (fields.isEmpty() || f.page < 0 || f.size <= 0 || f.size > 1000)
        throw QString("请重新选择数据表。");
    auto column = [&](int i) {
        if (i < 0 || i >= fields.size() || fields.at(i).binary()) throw QString("请选择有效字段。");
        return quoteName(fields.at(i).name);
    };
    QStringList select, where, order;
    QVariantList values;
    for (const auto &field : fields) {
        QString expr = quoteName(field.name);
        if (field.binary()) {
            expr = "CASE WHEN " + expr + " IS NULL THEN NULL ELSE '[二进制]' END";
        } else if (!demo) {
            if (field.type.startsWith("bit(")) expr = "CAST(" + expr + " AS UNSIGNED)";
            // Read times, decimals and large integers as displayed on the server.
            expr = "LEFT(CAST(" + expr + " AS CHAR CHARACTER SET utf8mb4),4097)";
        }
        select << expr;
    }
    if (f.column >= 0) {
        const QString c = column(f.column);
        if (f.match == Filter::IsNull) {
            where << c + " IS NULL";
        } else {
            where << (f.match == Filter::Equal ? c + " = ?" : "INSTR(" + c + ", ?) > 0");
            values << f.value;
        }
    }
    if (f.time >= 0) {
        const QString c = column(f.time);
        if (!f.start.isValid() || !f.end.isValid() || f.start > f.end)
            throw QString("请检查起止时间，开始时间不能晚于结束时间。");
        bool day = fields.at(f.time).type == "date";
        const QString format = day ? "yyyy-MM-dd" : "yyyy-MM-dd HH:mm:ss";
        where << c + " >= ?" << c + " < ?";
        values << f.start.toString(format) << (day ? f.end.addDays(1) : f.end.addSecs(1)).toString(format);
    }
    const QString direction = f.descending ? " DESC" : " ASC";
    if (f.sort >= 0) order << column(f.sort) + direction;
    for (int i = 0; i < fields.size(); ++i)
        if (fields[i].key && i != f.sort) order << quoteName(fields[i].name) + direction;
    QString sql = "SELECT " + select.join(",") + " FROM " + qualified;
    if (!where.isEmpty()) sql += " WHERE " + where.join(" AND ");
    if (!order.isEmpty()) sql += " ORDER BY " + order.join(",");
    sql += " LIMIT " + QString::number(f.size + 1) + " OFFSET " + QString::number(qint64(f.page)*f.size);
    auto q = run(sql,values);
    Page result;
    while (q.next()) {
        if (result.rows.size() == f.size) {
            result.more = true;
            break;
        }
        Row row;
        for (int i = 0; i < fields.size(); ++i) {
            const QVariant v = q.value(i);
            if (v.isNull()) row << QString();
            else {
                QString s = v.toString();
                if (s.isNull()) s = QStringLiteral("");
                if (s.size() > 4096 && s.toUcs4().size() > 4096)
                    throw QString("单元格超过 4096 个字符，无法完整展示。请缩小筛选范围或请管理员协助导出。");
                row << s;
            }
        }
        result.rows << row;
    }
    if (q.lastError().isValid()) throw explain(q.lastError());
    return result;
}

static QByteArray csvLine(QStringList cells)
{
    static const QRegularExpression formula("^[\\s\\p{Cf}]*[=+@\\-＝＋＠－]|^[\\t\\r\\n]");
    static const QRegularExpression negative("^-\\d+(\\.\\d+)?$");
    for (auto &cell : cells) {
        if (cell.isNull()) cell = "NULL";
        if (formula.match(cell).hasMatch() && !negative.match(cell).hasMatch()) cell.prepend('\'');
        cell = '"' + cell.replace("\"","\"\"") + '"';
    }
    return (cells.join(',') + "\r\n").toUtf8();
}

int Database::exportCsv(Filter f, const QString &path, const QStringList &headings)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) throw file.errorString();
    auto write = [&](const QByteArray &bytes) {
        if (file.write(bytes) != bytes.size()) throw file.errorString();
    };
    write("\xEF\xBB\xBF");
    write(csvLine(headings));
    int total = 0;
    if (!demo) run("SET TRANSACTION ISOLATION LEVEL REPEATABLE READ");
    run(demo ? "BEGIN" : "START TRANSACTION WITH CONSISTENT SNAPSHOT, READ ONLY");
    try {
        const bool hasKey = std::any_of(fields.cbegin(), fields.cend(), [](const Column &c){return c.key;});
        f.size = hasKey ? 500 : 1000;
        for (f.page = 0; ; ++f.page) {
            if (QThread::currentThread()->isInterruptionRequested()) throw QString("已取消导出。");
            auto page = fetch(f);
            for (const auto &row : page.rows) write(csvLine(row));
            total += page.rows.size();
            if (!page.more) break;
            if (!hasKey) throw QString("此表缺少主键，无法确保跨页导出的准确性。请缩小至 1000 条以内。");
            if (total >= 50000) throw QString("结果超过 5 万行。请缩小时间或字段范围后再导出，未生成部分文件。");
        }
        run("COMMIT");
    } catch (...) {
        QSqlQuery rollback(db);
        rollback.exec("ROLLBACK");
        throw;
    }
    if (!file.commit()) throw file.errorString();
    return total;
}

// This is the only writable data source. It is newly created in memory for each demo.
void Database::createDemo()
{
    run("CREATE TABLE data_records(id INTEGER PRIMARY KEY,slot_no INT,status TEXT,model_name TEXT,"
        "model_code TEXT,count INT,time TEXT,record_source TEXT)");
    run("CREATE TABLE production_instruction_plc(seq_no INTEGER PRIMARY KEY,vehicle1 TEXT,vehicle2 TEXT,"
        "record_time TEXT,compare_status INT,mapped_seq INT)");
    run("CREATE TABLE production_instruction_errors(id INTEGER PRIMARY KEY,seq_no INT,error_time TEXT,error_message TEXT)");
    const QString stamp = QDate::currentDate().toString("yyyy-MM-dd");
    const QList<int> slotIds{2001,2002,2003,2103,2102,2101};
    const QStringList actions{"实托盘搬入","实托盘搬出","空托盘搬入","空托盘搬出"};
    for (int i = 1; i <= 240; ++i) {
        QString code = QString::number(101 + i%5);
        const QString t = stamp + QTime(8,0).addSecs(i*60).toString(" HH:mm:ss");
        run("INSERT INTO data_records VALUES(?,?,?,?,?,?,?,?)",
            {i, slotIds[i%6], actions[(i/6+i)%4], "演示车型 " + code, code,
             (i/6+i)%4 >= 2 ? 0 : 12, t, "plc"});
    }
    for (int i = 8; i <= 15; ++i) {
        run("INSERT INTO production_instruction_plc VALUES(?,?,?,?,?,?)",
            {i, "演示车型 101", i == 9 ? "演示车型 105" : "演示车型 101",
             stamp + " 10:30:00", i == 9 ? 3 : 2, i-7});
    }
    run("INSERT INTO production_instruction_errors VALUES(1,9,?,'演示记录：第 2 行车型不一致，请核对指示。')",
        {stamp + " 10:30:00"});
    run("PRAGMA query_only=ON");
}

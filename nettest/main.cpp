/*
 * nettest —— 8082 端口链路对照测试程序（独立程序，不依赖 AGT 代码）
 *
 * 作用：与 AGT 同机、同路径，同时开 3 条到服务端 8082 的连接，对照观察哪种流量会被“掐断”：
 *   A-small-5s : 小包（约 100 字节），每 5 秒 1 条
 *   B-big-5s   : 大包（约 1900 字节，需拆成 2 个 TCP 段），每 5 秒 1 条
 *   C-small-1s : 小包（约 100 字节），每 1 秒 1 条
 *
 * 安全约束（已对照服务端源码确认）：
 *   - 只发 {"action":"test", ...}，服务端只回 "test successful"，不会写库、不会取走计划数据。
 *   - 绝不发送 ping / show / insert 等业务 action，也不带 table/data/type/shift/instructionType 字段。
 *
 * 用法：
 *   nettest.exe [--host 172.29.229.241] [--port 8082] [--minutes 0] [--log-dir logs]
 *   --minutes 0 表示一直运行，直到按 Ctrl+C。
 */
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimer>
#include <QMetaObject>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

// ---------------------------------------------------------------- 日志
static QFile g_logFile;

static void logLine(const QString &conn, const QString &text)
{
    const QString line = QStringLiteral("[%1] [%2] %3")
                             .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz"),
                                  conn.leftJustified(10), text);
    if (g_logFile.isOpen()) {
        g_logFile.write(line.toUtf8());
        g_logFile.write("\n");
        g_logFile.flush(); // 每行都落盘，Ctrl+C 或断电也不丢
    }
    QTextStream(stdout) << line << "\n";
}

// ---------------------------------------------------------------- 探测连接
class Probe : public QObject
{
    Q_OBJECT
public:
    Probe(const QString &name, int targetBytes, int intervalMs,
          const QString &host, quint16 port, QObject *parent = nullptr)
        : QObject(parent), m_name(name), m_targetBytes(targetBytes),
          m_intervalMs(intervalMs), m_host(host), m_port(port)
    {
        m_sock = new QTcpSocket(this);
        // 强制不走系统代理（VPN/Clash 等会让 Qt 报 "proxy type is invalid"）
        m_sock->setProxy(QNetworkProxy::NoProxy);
        connect(m_sock, &QTcpSocket::connected, this, &Probe::onConnected);
        connect(m_sock, &QTcpSocket::disconnected, this, &Probe::onDisconnected);
        connect(m_sock, &QTcpSocket::readyRead, this, &Probe::onReadyRead);
        connect(m_sock, &QTcpSocket::errorOccurred, this, &Probe::onError);

        m_sendTimer.setInterval(m_intervalMs);
        connect(&m_sendTimer, &QTimer::timeout, this, &Probe::onSendTick);

        m_connectTimer.setSingleShot(true);
        connect(&m_connectTimer, &QTimer::timeout, this, &Probe::onConnectTimeout);

        m_reconnectTimer.setSingleShot(true);
        connect(&m_reconnectTimer, &QTimer::timeout, this, &Probe::start);
    }

    void start()
    {
        m_up = false;
        m_lastError.clear();
        logLine(m_name, QStringLiteral("开始连接 %1:%2 ...").arg(m_host).arg(m_port));
        m_connectTimer.start(5000);
        m_sock->connectToHost(m_host, m_port);
    }

    void shutdown()
    {
        m_sendTimer.stop();
        m_connectTimer.stop();
        m_reconnectTimer.stop();
        m_stopping = true;
        m_sock->abort();
    }

    void printSummary(const QString &title) const
    {
        logLine(m_name, QStringLiteral("%1 | 连接成功=%2 断开=%3 连接失败=%4 | 已发=%5 已收回复=%6 | 当前=%7")
                            .arg(title).arg(m_connectOk).arg(m_disconnects).arg(m_connectFail)
                            .arg(m_sentTotal).arg(m_replyTotal).arg(m_up ? "在线" : "离线"));
    }

private slots:
    void onConnected()
    {
        m_connectTimer.stop();
        m_up = true;
        ++m_connectOk;
        m_sessionTimer.start();
        m_lastRecv.start();
        m_lastSend.invalidate();
        m_sentSession = 0;
        m_replySession = 0;
        m_stalled = false;
        m_buf.clear();
        m_sendTimer.start();
        logLine(m_name, QStringLiteral("已连接 本地端口=%1 (第 %2 次成功)")
                            .arg(m_sock->localPort()).arg(m_connectOk));
        onSendTick(); // 连上立刻发第一条
    }

    void onReadyRead()
    {
        const QByteArray data = m_sock->readAll();
        m_buf.append(data);
        int replies = 0;
        int pos = 0;
        int lastEnd = 0;
        while ((pos = m_buf.indexOf("test successful", pos)) >= 0) {
            ++replies;
            pos += 15;
            lastEnd = pos;
        }
        // 丢弃已统计过的部分，只保留可能被拆包的尾部，避免重复计数
        m_buf = m_buf.mid(lastEnd);
        if (m_buf.size() > 14)
            m_buf = m_buf.right(14);
        if (replies > 0) {
            m_replySession += replies;
            m_replyTotal += replies;
            m_lastRecv.restart();
            if (m_stalled) {
                m_stalled = false;
                logLine(m_name, QStringLiteral("STALL 结束：恢复收到回复（本会话已发=%1 已回=%2）")
                                    .arg(m_sentSession).arg(m_replySession));
            }
        } else if (data.size() > 20) {
            logLine(m_name, QStringLiteral("收到非预期数据(%1 字节)：%2")
                                .arg(data.size()).arg(QString::fromUtf8(data.left(120))));
        }
    }

    void onSendTick()
    {
        if (m_sock->state() != QAbstractSocket::ConnectedState)
            return;

        // 卡死检测：持续发送但超过 10 秒没收到任何回复
        const qint64 sinceReply = m_lastRecv.elapsed();
        if (!m_stalled && sinceReply >= 10000 && m_sentSession > m_replySession) {
            m_stalled = true;
            logLine(m_name, QStringLiteral("STALL 开始：距上次回复 %1 s，已发=%2 已回=%3 未回=%4，bytesToWrite=%5，状态=%6")
                                .arg(sinceReply / 1000.0, 0, 'f', 1).arg(m_sentSession)
                                .arg(m_replySession).arg(m_sentSession - m_replySession)
                                .arg(m_sock->bytesToWrite()).arg(int(m_sock->state())));
        }

        const QByteArray payload = buildPayload();
        const qint64 n = m_sock->write(payload);
        if (n != payload.size()) {
            logLine(m_name, QStringLiteral("write 异常：期望 %1 字节，实际 %2，错误=%3")
                                .arg(payload.size()).arg(n).arg(m_sock->errorString()));
            return;
        }
        ++m_sentSession;
        ++m_sentTotal;
        m_lastSend.restart();
    }

    void onDisconnected()
    {
        const bool wasUp = m_up;
        m_up = false;
        m_sendTimer.stop();
        if (m_stopping || !wasUp)
            return;
        ++m_disconnects;

        const double life = m_sessionTimer.elapsed() / 1000.0;
        const double sinceReply = m_lastRecv.isValid() ? m_lastRecv.elapsed() / 1000.0 : -1;
        const double sinceSend = m_lastSend.isValid() ? m_lastSend.elapsed() / 1000.0 : -1;
        logLine(m_name, QStringLiteral("【断开】会话存活=%1 s | 距上次收到回复=%2 s | 距上次发送=%3 s | 本会话已发=%4 已回=%5 未回=%6 | bytesToWrite=%7 | 原因=%8")
                            .arg(life, 0, 'f', 1).arg(sinceReply, 0, 'f', 1).arg(sinceSend, 0, 'f', 1)
                            .arg(m_sentSession).arg(m_replySession).arg(m_sentSession - m_replySession)
                            .arg(m_sock->bytesToWrite())
                            .arg(m_lastError.isEmpty() ? QStringLiteral("(无 errorOccurred)") : m_lastError));
        scheduleReconnect();
    }

    void onError(QAbstractSocket::SocketError)
    {
        m_lastError = QStringLiteral("%1 (code=%2)").arg(m_sock->errorString()).arg(int(m_sock->error()));
        if (m_stopping)
            return;
        if (!m_up) { // 还没连上就出错 = 连接失败
            m_connectTimer.stop();
            ++m_connectFail;
            logLine(m_name, QStringLiteral("连接失败：%1").arg(m_lastError));
            scheduleReconnect();
        }
        // 已连接状态下的错误，等 disconnected 信号一起记录
    }

    void onConnectTimeout()
    {
        if (m_sock->state() == QAbstractSocket::ConnectedState)
            return;
        ++m_connectFail;
        logLine(m_name, QStringLiteral("连接超时(5s，SYN 无响应)"));
        m_sock->abort();
        scheduleReconnect();
    }

private:
    void scheduleReconnect()
    {
        if (m_stopping || m_reconnectTimer.isActive())
            return;
        m_reconnectTimer.start(3000);
    }

    QByteArray buildPayload()
    {
        QJsonObject o;
        o["action"] = QStringLiteral("test");
        o["tag"] = QStringLiteral("NETTEST");
        o["conn"] = m_name;
        o["seq"] = QStringLiteral("%1").arg(m_sentTotal + 1, 8, 10, QLatin1Char('0'));
        o["pad"] = QString();
        QByteArray base = QJsonDocument(o).toJson(QJsonDocument::Compact);
        const int padLen = qMax(0, m_targetBytes - base.size());
        o["pad"] = QString(padLen, QLatin1Char('x'));
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }

    QString m_name;
    int m_targetBytes;
    int m_intervalMs;
    QString m_host;
    quint16 m_port;

    QTcpSocket *m_sock = nullptr;
    QTimer m_sendTimer, m_connectTimer, m_reconnectTimer;
    QElapsedTimer m_sessionTimer, m_lastRecv, m_lastSend;
    QByteArray m_buf;
    QString m_lastError;

    bool m_up = false;
    bool m_stalled = false;
    bool m_stopping = false;
    int m_connectOk = 0, m_connectFail = 0, m_disconnects = 0;
    qint64 m_sentSession = 0, m_replySession = 0;
    qint64 m_sentTotal = 0, m_replyTotal = 0;
};

// ---------------------------------------------------------------- 入口
#ifdef Q_OS_WIN
static BOOL WINAPI ctrlHandler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        QMetaObject::invokeMethod(qApp, "quit", Qt::QueuedConnection);
        return TRUE;
    }
    return FALSE;
}
#endif

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    // 应用级别也禁用代理；并让控制台按 UTF-8 显示中文
    QNetworkProxyFactory::setUseSystemConfiguration(false);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
#ifdef Q_OS_WIN
    SetConsoleOutputCP(CP_UTF8);
#endif

    QCommandLineParser parser;
    parser.setApplicationDescription("8082 链路对照测试（只发 action=test）");
    parser.addHelpOption();
    QCommandLineOption optHost("host", "服务端 IP", "ip", "172.29.229.241");
    QCommandLineOption optPort("port", "服务端端口", "port", "8082");
    QCommandLineOption optMin("minutes", "运行分钟数，0=一直运行", "min", "0");
    QCommandLineOption optLog("log-dir", "日志目录", "dir", "logs");
    parser.addOption(optHost);
    parser.addOption(optPort);
    parser.addOption(optMin);
    parser.addOption(optLog);
    parser.process(app);

    const QString host = parser.value(optHost);
    const quint16 port = quint16(parser.value(optPort).toUInt());
    const int minutes = parser.value(optMin).toInt();

    QDir().mkpath(parser.value(optLog));
    g_logFile.setFileName(QDir(parser.value(optLog)).filePath(
        QStringLiteral("nettest_%1.log").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"))));
    g_logFile.open(QIODevice::WriteOnly | QIODevice::Append);

    logLine("MAIN", QStringLiteral("nettest 启动：目标 %1:%2，运行时长=%3；日志=%4")
                        .arg(host).arg(port)
                        .arg(minutes > 0 ? QStringLiteral("%1 分钟").arg(minutes) : QStringLiteral("不限(Ctrl+C 结束)"))
                        .arg(g_logFile.fileName()));
    logLine("MAIN", "仅发送 action=test；对照 AGT 的 19s 断连：A=小包5s B=大包5s C=小包1s");

    QList<Probe *> probes;
    probes << new Probe("A-small5s", 100, 5000, host, port)
           << new Probe("B-big5s", 1900, 5000, host, port)
           << new Probe("C-small1s", 100, 1000, host, port);
    for (Probe *p : std::as_const(probes))
        p->start();

    QTimer summary;
    QObject::connect(&summary, &QTimer::timeout, [&]() {
        for (Probe *p : std::as_const(probes))
            p->printSummary("统计");
    });
    summary.start(5 * 60 * 1000); // 每 5 分钟一次小结

    if (minutes > 0)
        QTimer::singleShot(minutes * 60 * 1000, &app, &QCoreApplication::quit);

#ifdef Q_OS_WIN
    SetConsoleCtrlHandler(ctrlHandler, TRUE);
#endif

    const int rc = app.exec();

    logLine("MAIN", "收到退出信号，最终统计：");
    for (Probe *p : std::as_const(probes)) {
        p->printSummary("最终");
        p->shutdown();
    }
    logLine("MAIN", "nettest 结束");
    g_logFile.close();
    return rc;
}

#include "main.moc"

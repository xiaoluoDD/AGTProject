/*
 * nettest —— 8082 端口链路对照测试程序（独立程序，不依赖 AGT 代码）
 *
 * 目的：服务端“卡住”时，同一时刻对比三层，判断是哪一层先不响应：
 *   1) ICMP ping        —— 服务端机器网络层是否正常
 *   2) TCP 握手耗时     —— 服务端系统层是否还在接受连接
 *   3) 应用层往返时间   —— 已有连接上每条消息从发出到收到回复的时间
 * 另有一路“本机对照连接”：连本程序内置的回声服务（127.0.0.1），
 * 用来排除“本机/本程序自己卡”的可能。
 *
 * 业务连接（连服务端 8082，只发 action=test）：
 *   A-small5s : 小包(约100字节)  每5秒1条
 *   B-big5s   : 大包(约1900字节) 每5秒1条
 *   C-small1s : 小包(约100字节)  每1秒1条
 *   L-local1s : 小包，连本机内置回声服务（对照组）
 *
 * 安全约束（已对照服务端源码确认）：
 *   - 只发 {"action":"test", ...}，服务端只回 "test successful"，不会写库、不会取走计划数据。
 *   - 绝不发送 ping / show / insert 等业务 action，也不带 table/data/type/shift/instructionType 字段。
 *   - 握手探测只做“连上就关”，不发送任何数据。
 *
 * 用法：
 *   nettest.exe [--host 172.29.229.241] [--port 8082] [--minutes 0] [--log-dir logs]
 *               [--handshake-interval 5] [--no-icmp] [--no-control]
 *   --minutes 0 表示一直运行，直到按 Ctrl+C。
 *   --handshake-interval 0 表示关闭握手探测。
 */
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QQueue>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QVector>
#include <atomic>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#endif

// ---------------------------------------------------------------- 全局时钟与日志
static QElapsedTimer g_clock;   // 程序启动后的单调时钟(ms)
static QFile g_logFile;
static QMutex g_logMutex;

static void logLine(const QString &conn, const QString &text)
{
    const QString line = QStringLiteral("[%1] [%2] %3")
                             .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz"),
                                  conn.leftJustified(10), text);
    QMutexLocker lock(&g_logMutex);
    if (g_logFile.isOpen()) {
        g_logFile.write(line.toUtf8());
        g_logFile.write("\n");
        g_logFile.flush(); // 每行都落盘，Ctrl+C 或断电也不丢
    }
    QTextStream(stdout) << line << "\n";
}

// ---------------------------------------------------------------- 各层最近状态（用于 STALL/断开时同步快照）
struct Sample { qint64 at; bool ok; int ms; };
static QMutex g_layerMutex;
static QVector<Sample> g_icmpRing, g_hsRing;
static std::atomic<bool> g_icmpEverOk{false};

static void ringAdd(QVector<Sample> &r, bool ok, int ms)
{
    QMutexLocker l(&g_layerMutex);
    const qint64 now = g_clock.elapsed();
    r.append(Sample{now, ok, ms});
    while (!r.isEmpty() && now - r.first().at > 20000)
        r.removeFirst();
}

static QString ringDesc(const QVector<Sample> &r, qint64 windowMs)
{
    const qint64 now = g_clock.elapsed();
    int n = 0, bad = 0, mx = 0;
    for (const Sample &s : r) {
        if (now - s.at > windowMs)
            continue;
        ++n;
        if (!s.ok) ++bad; else mx = qMax(mx, s.ms);
    }
    return QStringLiteral("失败%1/共%2 最大%3ms").arg(bad).arg(n).arg(mx);
}

static QString layerSnapshot()
{
    QMutexLocker l(&g_layerMutex);
    const QString icmp = g_icmpEverOk.load() ? ringDesc(g_icmpRing, 12000) : QStringLiteral("无数据/被禁ping");
    const QString hs = g_hsRing.isEmpty() ? QStringLiteral("无数据") : ringDesc(g_hsRing, 12000);
    return QStringLiteral("近12s各层[ICMP %1 | 握手 %2]").arg(icmp, hs);
}

// ---------------------------------------------------------------- RTT 统计
struct RttStats {
    qint64 n = 0, sum = 0, max = 0;
    int c1 = 0, c5 = 0, c10 = 0;
    void add(qint64 ms) {
        ++n; sum += ms; max = qMax(max, ms);
        if (ms >= 1000) ++c1;
        if (ms >= 5000) ++c5;
        if (ms >= 10000) ++c10;
    }
    QString text() const {
        return QStringLiteral("RTT 平均=%1ms 最大=%2ms | ≥1s:%3 ≥5s:%4 ≥10s:%5")
            .arg(n ? sum / n : 0).arg(max).arg(c1).arg(c5).arg(c10);
    }
};

// ---------------------------------------------------------------- 业务探测连接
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

    void printMinute()
    {
        logLine(m_name, QStringLiteral("分钟统计 | 本分钟 已发=%1 已回=%2 断开=%3 连接失败=%4 | %5 | 当前=%6 未回队列=%7")
                            .arg(m_minSent).arg(m_minReply).arg(m_minDisc).arg(m_minFail)
                            .arg(m_minRtt.text()).arg(m_up ? "在线" : "离线").arg(m_pending.size()));
        m_minSent = m_minReply = m_minDisc = m_minFail = 0;
        m_minRtt = RttStats();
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
        m_pending.clear();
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
            const qint64 now = g_clock.elapsed();
            qint64 maxRtt = 0, minRtt = -1;
            int matched = 0;
            for (int i = 0; i < replies && !m_pending.isEmpty(); ++i) {
                const qint64 rtt = now - m_pending.dequeue();
                m_minRtt.add(rtt);
                maxRtt = qMax(maxRtt, rtt);
                minRtt = (minRtt < 0) ? rtt : qMin(minRtt, rtt);
                ++matched;
            }
            m_replySession += replies;
            m_replyTotal += replies;
            m_minReply += replies;
            m_lastRecv.restart();
            if (maxRtt >= 1000) {
                logLine(m_name, QStringLiteral("RTT慢：本次收到 %1 条回复，最慢 %2 ms，最快 %3 ms，仍未回队列=%4")
                                    .arg(matched).arg(maxRtt).arg(minRtt).arg(m_pending.size()));
            }
            if (m_stalled) {
                m_stalled = false;
                logLine(m_name, QStringLiteral("STALL 结束：恢复收到回复（本会话已发=%1 已回=%2）| %3")
                                    .arg(m_sentSession).arg(m_replySession).arg(layerSnapshot()));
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
            logLine(m_name, QStringLiteral("STALL 开始：距上次回复 %1 s，已发=%2 已回=%3 未回=%4，bytesToWrite=%5，状态=%6 | %7")
                                .arg(sinceReply / 1000.0, 0, 'f', 1).arg(m_sentSession)
                                .arg(m_replySession).arg(m_sentSession - m_replySession)
                                .arg(m_sock->bytesToWrite()).arg(int(m_sock->state()))
                                .arg(layerSnapshot()));
        }

        const QByteArray payload = buildPayload();
        const qint64 n = m_sock->write(payload);
        if (n != payload.size()) {
            logLine(m_name, QStringLiteral("write 异常：期望 %1 字节，实际 %2，错误=%3")
                                .arg(payload.size()).arg(n).arg(m_sock->errorString()));
            return;
        }
        m_pending.enqueue(g_clock.elapsed());
        ++m_sentSession;
        ++m_sentTotal;
        ++m_minSent;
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
        ++m_minDisc;

        const double life = m_sessionTimer.elapsed() / 1000.0;
        const double sinceReply = m_lastRecv.isValid() ? m_lastRecv.elapsed() / 1000.0 : -1;
        const double sinceSend = m_lastSend.isValid() ? m_lastSend.elapsed() / 1000.0 : -1;
        logLine(m_name, QStringLiteral("【断开】会话存活=%1 s | 距上次收到回复=%2 s | 距上次发送=%3 s | 本会话已发=%4 已回=%5 未回=%6 | bytesToWrite=%7 | 原因=%8 | %9")
                            .arg(life, 0, 'f', 1).arg(sinceReply, 0, 'f', 1).arg(sinceSend, 0, 'f', 1)
                            .arg(m_sentSession).arg(m_replySession).arg(m_sentSession - m_replySession)
                            .arg(m_sock->bytesToWrite())
                            .arg(m_lastError.isEmpty() ? QStringLiteral("(无 errorOccurred)") : m_lastError)
                            .arg(layerSnapshot()));
        m_pending.clear();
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
            ++m_minFail;
            logLine(m_name, QStringLiteral("连接失败：%1 | %2").arg(m_lastError, layerSnapshot()));
            scheduleReconnect();
        }
        // 已连接状态下的错误，等 disconnected 信号一起记录
    }

    void onConnectTimeout()
    {
        if (m_sock->state() == QAbstractSocket::ConnectedState)
            return;
        ++m_connectFail;
        ++m_minFail;
        logLine(m_name, QStringLiteral("连接超时(5s，SYN 无响应) | %1").arg(layerSnapshot()));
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
    QQueue<qint64> m_pending; // 已发未回的发送时刻(ms)，按顺序与回复一一对应

    bool m_up = false;
    bool m_stalled = false;
    bool m_stopping = false;
    int m_connectOk = 0, m_connectFail = 0, m_disconnects = 0;
    qint64 m_sentSession = 0, m_replySession = 0;
    qint64 m_sentTotal = 0, m_replyTotal = 0;
    // 每分钟统计
    int m_minSent = 0, m_minReply = 0, m_minDisc = 0, m_minFail = 0;
    RttStats m_minRtt;
};

// ---------------------------------------------------------------- TCP 握手探测（只连不发，连上就关）
class HandshakeProbe : public QObject
{
    Q_OBJECT
public:
    HandshakeProbe(const QString &host, quint16 port, int intervalSec, QObject *parent = nullptr)
        : QObject(parent), m_host(host), m_port(port)
    {
        m_timeout.setSingleShot(true);
        connect(&m_timeout, &QTimer::timeout, this, &HandshakeProbe::onTimeout);
        connect(&m_tick, &QTimer::timeout, this, &HandshakeProbe::tick);
        m_tick.start(intervalSec * 1000);
    }

    void shutdown()
    {
        m_tick.stop();
        finish();
    }

    void printMinute()
    {
        logLine("HANDSHAKE", QStringLiteral("分钟统计 | 次数=%1 成功=%2 失败/超时=%3 | 成功耗时 平均=%4ms 最大=%5ms")
                                 .arg(m_n).arg(m_ok).arg(m_fail)
                                 .arg(m_ok ? m_sumMs / m_ok : 0).arg(m_maxMs));
        m_n = m_ok = m_fail = 0;
        m_sumMs = 0;
        m_maxMs = 0;
    }

private slots:
    void tick()
    {
        if (m_sock)
            return; // 上一次还没结束
        m_sock = new QTcpSocket(this);
        m_sock->setProxy(QNetworkProxy::NoProxy);
        connect(m_sock, &QTcpSocket::connected, this, &HandshakeProbe::onConnected);
        connect(m_sock, &QTcpSocket::errorOccurred, this, &HandshakeProbe::onError);
        connect(m_sock, &QTcpSocket::disconnected, this, &HandshakeProbe::finish);
        m_t0 = g_clock.elapsed();
        m_connected = false;
        m_timeout.start(4000);
        m_sock->connectToHost(m_host, m_port);
    }

    void onConnected()
    {
        m_timeout.stop();
        m_connected = true;
        const int ms = int(g_clock.elapsed() - m_t0);
        record(true, ms);
        if (ms >= 500)
            logLine("HANDSHAKE", QStringLiteral("握手慢：%1 ms").arg(ms));
        m_sock->disconnectFromHost();
        QTcpSocket *s = m_sock;
        QTimer::singleShot(3000, this, [this, s]() { if (m_sock == s) finish(); });
    }

    void onError(QAbstractSocket::SocketError)
    {
        if (m_connected || !m_sock)
            return;
        m_timeout.stop();
        const int ms = int(g_clock.elapsed() - m_t0);
        record(false, ms);
        logLine("HANDSHAKE", QStringLiteral("握手失败：%1 (耗时 %2 ms)").arg(m_sock->errorString()).arg(ms));
        finish();
    }

    void onTimeout()
    {
        if (!m_sock || m_connected)
            return;
        record(false, 4000);
        logLine("HANDSHAKE", QStringLiteral("握手超时：>4s 无 SYN-ACK"));
        finish();
    }

    void finish()
    {
        m_timeout.stop();
        if (m_sock) {
            QTcpSocket *s = m_sock;
            m_sock = nullptr;
            s->disconnect(this);
            s->abort();
            s->deleteLater();
        }
    }

private:
    void record(bool ok, int ms)
    {
        ++m_n;
        if (ok) { ++m_ok; m_sumMs += ms; m_maxMs = qMax(m_maxMs, qint64(ms)); }
        else ++m_fail;
        ringAdd(g_hsRing, ok, ms);
    }

    QString m_host;
    quint16 m_port;
    QTimer m_tick, m_timeout;
    QTcpSocket *m_sock = nullptr;
    qint64 m_t0 = 0;
    bool m_connected = false;
    int m_n = 0, m_ok = 0, m_fail = 0;
    qint64 m_sumMs = 0, m_maxMs = 0;
};

// ---------------------------------------------------------------- ICMP ping（独立线程，每秒 1 次）
class IcmpThread : public QThread
{
public:
    IcmpThread(const QString &host, QObject *parent = nullptr) : QThread(parent), m_host(host) {}
    void requestStop() { m_stop = true; }

    void printMinute()
    {
        QMutexLocker l(&m_mutex);
        logLine("ICMP", QStringLiteral("分钟统计 | 发送=%1 丢失=%2 | 成功RTT 平均=%3ms 最大=%4ms")
                            .arg(m_sent).arg(m_lost).arg((m_sent - m_lost) > 0 ? m_sumMs / (m_sent - m_lost) : 0).arg(m_maxMs));
        m_sent = m_lost = 0;
        m_sumMs = m_maxMs = 0;
    }

protected:
    void run() override
    {
#ifdef Q_OS_WIN
        const QHostAddress ha(m_host);
        if (ha.protocol() != QAbstractSocket::IPv4Protocol) {
            logLine("ICMP", "目标不是 IPv4 地址，跳过 ICMP 探测");
            return;
        }
        const IPAddr addr = htonl(ha.toIPv4Address());
        HANDLE h = IcmpCreateFile();
        if (h == INVALID_HANDLE_VALUE) {
            logLine("ICMP", "IcmpCreateFile 失败，跳过 ICMP 探测");
            return;
        }
        char sendData[] = "nettest-icmp";
        BYTE reply[sizeof(ICMP_ECHO_REPLY) + 64];
        int consecutiveLost = 0;
        bool warnedNoIcmp = false;

        while (!m_stop) {
            const qint64 t0 = g_clock.elapsed();
            const DWORD n = IcmpSendEcho(h, addr, sendData, sizeof(sendData), nullptr,
                                         reply, sizeof(reply), 1000);
            bool ok = false;
            int rtt = 0;
            if (n > 0) {
                const ICMP_ECHO_REPLY *r = reinterpret_cast<const ICMP_ECHO_REPLY *>(reply);
                ok = (r->Status == IP_SUCCESS);
                rtt = int(r->RoundTripTime);
            }
            {
                QMutexLocker l(&m_mutex);
                ++m_sent;
                if (ok) { m_sumMs += rtt; m_maxMs = qMax<qint64>(m_maxMs, rtt); } else ++m_lost;
            }
            if (ok) {
                g_icmpEverOk = true;
                if (consecutiveLost > 0)
                    logLine("ICMP", QStringLiteral("恢复：此前连续丢失 %1 次").arg(consecutiveLost));
                consecutiveLost = 0;
                if (rtt >= 200)
                    logLine("ICMP", QStringLiteral("延迟高：%1 ms").arg(rtt));
            } else {
                ++consecutiveLost;
                if (g_icmpEverOk) {
                    logLine("ICMP", QStringLiteral("丢失（超时/不可达）连续第 %1 次").arg(consecutiveLost));
                } else if (consecutiveLost == 5 && !warnedNoIcmp) {
                    warnedNoIcmp = true;
                    logLine("ICMP", "前 5 次全部无响应：目标可能禁 ping，ICMP 数据仅供参考（不计入判断）");
                }
            }
            ringAdd(g_icmpRing, ok, rtt);

            // 凑够 1 秒一次，期间可被中断
            while (!m_stop && g_clock.elapsed() - t0 < 1000)
                QThread::msleep(20);
        }
        IcmpCloseHandle(h);
#else
        logLine("ICMP", "非 Windows 平台，未实现 ICMP 探测");
#endif
    }

private:
    QString m_host;
    std::atomic<bool> m_stop{false};
    QMutex m_mutex;
    int m_sent = 0, m_lost = 0;
    qint64 m_sumMs = 0, m_maxMs = 0;
};

// ---------------------------------------------------------------- 本机对照回声服务（每个 '}' 回一条 test successful）
class EchoServer : public QObject
{
    Q_OBJECT
public:
    explicit EchoServer(QObject *parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *s = m_server.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [s]() {
                    const QByteArray d = s->readAll();
                    const int cnt = d.count('}');
                    for (int i = 0; i < cnt; ++i)
                        s->write("{\"message\":\"test successful\",\"success\":true}");
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }

private:
    QTcpServer m_server;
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
    g_clock.start();
    QCoreApplication app(argc, argv);

    // 应用级别禁用代理；并让控制台按 UTF-8 显示中文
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
    QCommandLineOption optHs("handshake-interval", "握手探测间隔(秒)，0=关闭", "sec", "5");
    QCommandLineOption optNoIcmp("no-icmp", "关闭 ICMP 探测");
    QCommandLineOption optNoCtl("no-control", "关闭本机对照连接");
    parser.addOption(optHost);
    parser.addOption(optPort);
    parser.addOption(optMin);
    parser.addOption(optLog);
    parser.addOption(optHs);
    parser.addOption(optNoIcmp);
    parser.addOption(optNoCtl);
    parser.process(app);

    // 防止重复启动（之前出现过后台残留多个实例，会污染数据）
    QLockFile lock(QDir::temp().filePath("nettest_8082.lock"));
    if (!lock.tryLock(0)) {
        QTextStream(stdout) << "已有另一个 nettest 正在运行，本次不启动。请先在任务管理器中结束所有 nettest.exe。\n";
        return 2;
    }

    const QString host = parser.value(optHost);
    const quint16 port = quint16(parser.value(optPort).toUInt());
    const int minutes = parser.value(optMin).toInt();
    const int hsInterval = parser.value(optHs).toInt();

    QDir().mkpath(parser.value(optLog));
    g_logFile.setFileName(QDir(parser.value(optLog)).filePath(
        QStringLiteral("nettest_%1.log").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"))));
    g_logFile.open(QIODevice::WriteOnly | QIODevice::Append);

    QStringList localIps;
    for (const QHostAddress &a : QNetworkInterface::allAddresses())
        if (a.protocol() == QAbstractSocket::IPv4Protocol && !a.isLoopback())
            localIps << a.toString();
    logLine("MAIN", QStringLiteral("nettest 启动：目标 %1:%2，运行时长=%3；本机=%4(%5)；日志=%6")
                        .arg(host).arg(port)
                        .arg(minutes > 0 ? QStringLiteral("%1 分钟").arg(minutes) : QStringLiteral("不限(Ctrl+C 结束)"))
                        .arg(QHostInfo::localHostName(), localIps.join(","), g_logFile.fileName()));
    logLine("MAIN", "仅发送 action=test。A=小包5s B=大包5s C=小包1s L=本机对照；另有 握手探测 与 ICMP 探测");
    logLine("MAIN", "判读：STALL/断开行末尾附带“近12s各层[ICMP|握手]”，据此区分 网络层/系统层/应用层");

    QList<Probe *> probes;
    probes << new Probe("A-small5s", 100, 5000, host, port)
           << new Probe("B-big5s", 1900, 5000, host, port)
           << new Probe("C-small1s", 100, 1000, host, port);

    EchoServer *echo = nullptr;
    if (!parser.isSet(optNoCtl)) {
        echo = new EchoServer(&app);
        if (echo->start()) {
            probes << new Probe("L-local1s", 100, 1000, "127.0.0.1", echo->port());
            logLine("MAIN", QStringLiteral("本机对照服务已启动：127.0.0.1:%1").arg(echo->port()));
        } else {
            logLine("MAIN", "本机对照服务启动失败，已跳过");
        }
    }
    for (Probe *p : std::as_const(probes))
        p->start();

    HandshakeProbe *hs = nullptr;
    if (hsInterval > 0)
        hs = new HandshakeProbe(host, port, hsInterval, &app);

    IcmpThread *icmp = nullptr;
    if (!parser.isSet(optNoIcmp)) {
        icmp = new IcmpThread(host, &app);
        icmp->start();
    }

    QTimer summary;
    QObject::connect(&summary, &QTimer::timeout, [&]() {
        logLine("MAIN", "------ 每分钟统计 ------");
        if (icmp) icmp->printMinute();
        if (hs) hs->printMinute();
        for (Probe *p : std::as_const(probes))
            p->printMinute();
    });
    summary.start(60 * 1000);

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
    if (hs) hs->shutdown();
    if (icmp) {
        icmp->requestStop();
        icmp->wait(3000);
    }
    logLine("MAIN", "nettest 结束");
    g_logFile.close();
    return rc;
}

#include "main.moc"

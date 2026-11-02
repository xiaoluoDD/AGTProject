#include "tcpclient.h"
#include "./ui_tcpclient.h"
#include "dbworker.h"
#include "dataprocessworker.h"
#include <QMessageBox>
#include <QDateTime>
#include <QTextCursor>
#include <QTextDocument>
#include <QHeaderView>
#include <QFileDialog>
#include <QTextStream>
#include <QStringConverter>
#include <QTableWidgetItem>
#include <QListWidget>
#include <QSet>
#include <QHash>
#include <algorithm>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QSqlDriver>
#include <QCoreApplication>
#include <QScreen>
#include <QGuiApplication>
#include <QFile>
#include <QTimer>
#include <QThread>
#include <QDebug>
#include <QMetaObject>
#include <QInputDialog>
#include <QCloseEvent>
#include <QMouseEvent>
#include <QCursor>
#include <QEvent>
#include <QLoggingCategory>
#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QSettings>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLineEdit>
#include <QLabel>
#include <QScrollArea>
#include <QFrame>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QPlainTextEdit>
#include <QCheckBox>
#include <QDateEdit>
#include <QDateTimeEdit>
#include <QColor>
#include <QBrush>
#include <QVector>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonParseError>
#include <QTimeEdit>
#include <QTime>
#include <QPainter>
#include <cmath>

namespace ProductionInstructionColumn {
constexpr int kSeq = 0;
constexpr int kProductionLine = 1;
constexpr int kVehicle1 = 2;
constexpr int kVehicle2 = 3;
constexpr int kVehicle3 = 4;
constexpr int kServerConfirm = 5;
constexpr int kVehicleFirst = kVehicle1;
constexpr int kVehicleLast = kVehicle3;
// 右侧空托盘工作表：序号 | 映射 | 产线 | 车型1 | 车型2 | 车型3
constexpr int kPlcMapping = 1;
constexpr int kPlcProductionLine = 2;
constexpr int kPlcVehicle1 = 3;
constexpr int kPlcVehicle2 = 4;
constexpr int kPlcVehicle3 = 5;
constexpr int kPlcVehicleFirst = kPlcVehicle1;
constexpr int kPlcVehicleLast = kPlcVehicle3;
constexpr int kInTransitRowCount = 7;
constexpr int kDataStartRow = 0; ///< 工作表从第0行开始
constexpr int kWorkDbSeqOffset = 8; ///< 工作表 row0 对应库 seq_no=8（1-7 为路上区）
// 左侧实托盘搬出表列：序号 | 车型1 | 车型2 | 车型3
constexpr int kInTransitVehicle1 = 1;
constexpr int kInTransitVehicle2 = 2;
constexpr int kInTransitVehicle3 = 3;
constexpr int kInTransitVehicleFirst = kInTransitVehicle1;
constexpr int kInTransitVehicleLast = kInTransitVehicle3;
// 右侧空托盘返回表列：序号 | 映射 | 产线 | 车型1 | 车型2 | 车型3
constexpr int kPlcInTransitMapping = 1;
constexpr int kPlcInTransitProductionLine = 2;
constexpr int kPlcInTransitVehicle1 = 3;
constexpr int kPlcInTransitVehicle2 = 4;
constexpr int kPlcInTransitVehicle3 = 5;
constexpr int kPlcInTransitVehicleFirst = kPlcInTransitVehicle1;
constexpr int kPlcInTransitVehicleLast = kPlcInTransitVehicle3;
// TEMP_TEST：路上区显示车型代码，测试结束后删除本开关及相关 helper 调用。
constexpr bool kTempShowInTransitModelCode = true;
constexpr int kInTransitVehicleNameRole = Qt::UserRole;

QString formatProductionLineFromJson(const QJsonValue &lineValue)
{
    QString lineStr;
    if (lineValue.isDouble()) {
        lineStr = QString::number(static_cast<int>(lineValue.toDouble()));
    } else {
        lineStr = lineValue.toString().trimmed();
    }
    if (lineStr == QStringLiteral("1")) {
        return QStringLiteral("1L");
    }
    if (lineStr == QStringLiteral("2")) {
        return QStringLiteral("2L");
    }
    return lineStr;
}


QString parseAssemblyIdFromJsonObject(const QJsonObject &item)
{
    QString assemblyId = item.value(QStringLiteral("assembly_id")).toString().trimmed();
    if (assemblyId.isEmpty()) {
        assemblyId = item.value(QStringLiteral("assembly_number")).toString().trimmed();
    }
    return assemblyId;
}
} // namespace ProductionInstructionColumn

namespace {
constexpr int kPlcInputSourceRole = Qt::UserRole + 1;
constexpr int kPlcMappedSeqRole = Qt::UserRole + 2;
const QString kPlcInputSourceConfirm = QStringLiteral("confirm");
const QString kPlcInputSourceManual = QStringLiteral("manual");

QString plcInputSource(const QTableWidget *table, int row)
{
    if (!table || row < 0 || row >= table->rowCount()) {
        return QString();
    }
    if (QTableWidgetItem *item = table->item(row, ProductionInstructionColumn::kPlcMapping)) {
        return item->data(kPlcInputSourceRole).toString().trimmed();
    }
    return QString();
}

void setPlcInputSource(QTableWidget *table, int row, const QString &source)
{
    if (!table || row < 0 || row >= table->rowCount()) {
        return;
    }
    QTableWidgetItem *item = table->item(row, ProductionInstructionColumn::kPlcMapping);
    if (!item) {
        item = new QTableWidgetItem();
        item->setTextAlignment(Qt::AlignCenter);
        table->setItem(row, ProductionInstructionColumn::kPlcMapping, item);
    }
    item->setData(kPlcInputSourceRole, source);
}

void refreshPlcMappingDisplay(QTableWidget *table, int row)
{
    if (!table || row < 0 || row >= table->rowCount()) {
        return;
    }
    QTableWidgetItem *item = table->item(row, ProductionInstructionColumn::kPlcMapping);
    if (!item) {
        item = new QTableWidgetItem();
        item->setTextAlignment(Qt::AlignCenter);
        table->setItem(row, ProductionInstructionColumn::kPlcMapping, item);
    }

    const QString source = item->data(kPlcInputSourceRole).toString().trimmed();
    if (source == kPlcInputSourceManual) {
        item->setText(QStringLiteral("手动"));
    } else {
        const int mappedSeq = item->data(kPlcMappedSeqRole).toInt();
        item->setText(mappedSeq > 0 ? QString::number(mappedSeq) : QString());
    }
}
} // namespace

namespace ModelBindingCamry {

bool isDualLineCamryPart(const QString &vehiclePartName)
{
    return vehiclePartName == QStringLiteral("凯美瑞前悬")
           || vehiclePartName == QStringLiteral("凯美瑞后悬")
           || vehiclePartName == QStringLiteral("凯美瑞摆臂");
}

QString assemblyNumberForLine(const QString &productionLine)
{
    if (productionLine == QStringLiteral("1L")) {
        return QStringLiteral("X7");
    }
    if (productionLine == QStringLiteral("2L")) {
        return QStringLiteral("XF");
    }
    return QString();
}
} // namespace ModelBindingCamry

/**
 * @brief TwoLevelHeaderView构造函数
 */
TwoLevelHeaderView::TwoLevelHeaderView(Qt::Orientation orientation, QWidget *parent)
    : QHeaderView(orientation, parent)
{
    setDefaultSectionSize(100);
    setMinimumSectionSize(50);
    setMinimumHeight(100);
    setFixedHeight(100); // 固定高度确保二级表头有足够空间，加班信息可以完整显示
}

/**
 * @brief 设置一级表头文本
 */
void TwoLevelHeaderView::setFirstLevelHeader(int section, const QString &text)
{
    m_firstLevelHeaders[section] = text;
}

/**
 * @brief 设置二级表头文本
 */
void TwoLevelHeaderView::setSecondLevelHeader(int section, const QString &text)
{
    m_secondLevelHeaders[section] = text;
}

/**
 * @brief 设置列索引到一级表头索引的映射
 */
void TwoLevelHeaderView::setSectionToFirstLevel(int section, int firstLevelIndex)
{
    m_sectionToFirstLevel[section] = firstLevelIndex;
}

/**
 * @brief 获取二级表头文本
 */
QString TwoLevelHeaderView::getSecondLevelHeader(int section) const
{
    return m_secondLevelHeaders.value(section, "");
}

/**
 * @brief 获取一级表头文本
 */
QString TwoLevelHeaderView::getFirstLevelHeader(int section) const
{
    int firstLevelIndex = m_sectionToFirstLevel.value(section, -1);
    if (firstLevelIndex >= 0) {
        return m_firstLevelHeaders.value(firstLevelIndex, "");
    }
    return "";
}

/**
 * @brief 获取列索引对应的一级表头索引
 */
int TwoLevelHeaderView::getFirstLevelIndex(int section) const
{
    return m_sectionToFirstLevel.value(section, -1);
}

void TwoLevelHeaderView::shiftSectionMapsBeforeInsert(int insertPos)
{
    QMap<int, QString> oldS = m_secondLevelHeaders;
    QMap<int, int> oldF = m_sectionToFirstLevel;
    m_secondLevelHeaders.clear();
    m_sectionToFirstLevel.clear();
    for (auto it = oldS.constBegin(); it != oldS.constEnd(); ++it) {
        const int k = it.key();
        const int nk = k >= insertPos ? k + 1 : k;
        m_secondLevelHeaders.insert(nk, it.value());
    }
    for (auto it = oldF.constBegin(); it != oldF.constEnd(); ++it) {
        const int k = it.key();
        const int nk = k >= insertPos ? k + 1 : k;
        m_sectionToFirstLevel.insert(nk, it.value());
    }
}

void TwoLevelHeaderView::shiftSectionMapsAfterRemove(int removedSection)
{
    QMap<int, QString> oldS = m_secondLevelHeaders;
    QMap<int, int> oldF = m_sectionToFirstLevel;
    m_secondLevelHeaders.clear();
    m_sectionToFirstLevel.clear();
    for (auto it = oldS.constBegin(); it != oldS.constEnd(); ++it) {
        const int k = it.key();
        if (k == removedSection) {
            continue;
        }
        const int nk = k > removedSection ? k - 1 : k;
        m_secondLevelHeaders.insert(nk, it.value());
    }
    for (auto it = oldF.constBegin(); it != oldF.constEnd(); ++it) {
        const int k = it.key();
        if (k == removedSection) {
            continue;
        }
        const int nk = k > removedSection ? k - 1 : k;
        m_sectionToFirstLevel.insert(nk, it.value());
    }
}

/**
 * @brief 重写paintEvent以确保二级表头正确绘制
 */
void TwoLevelHeaderView::paintEvent(QPaintEvent *e)
{
    // 先调用基类方法绘制基础表头
    QHeaderView::paintEvent(e);
    
    // 绘制一级表头（跨越多个列）
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, false); // P3：表头文字无需抗锯齿，降低弱显卡绘制成本
    
    // 遍历所有一级表头组
    QSet<int> processedFirstLevels; // 记录已处理的一级表头
    
    for (int col = 0; col < count(); ++col) {
        int firstLevelIndex = m_sectionToFirstLevel.value(col, -1);
        if (firstLevelIndex >= 0 && m_firstLevelHeaders.contains(firstLevelIndex)) {
            if (processedFirstLevels.contains(firstLevelIndex)) {
                continue; // 已经处理过这个一级表头
            }
            processedFirstLevels.insert(firstLevelIndex);
            
            // 找到该一级表头的所有列
            QList<int> relatedColumns;
            for (int i = 0; i < count(); ++i) {
                if (m_sectionToFirstLevel.value(i, -1) == firstLevelIndex) {
                    relatedColumns.append(i);
                }
            }
            
            if (relatedColumns.isEmpty()) {
                continue;
            }
            
            // 计算一级表头的区域
            int firstCol = relatedColumns.first();
            int startX = sectionPosition(firstCol) - offset();
            int totalWidth = 0;
            for (int c : relatedColumns) {
                totalWidth += sectionSize(c);
            }
            
            int headerHeight = viewport()->height();
            QRect firstLevelRect(startX, 0, totalWidth, headerHeight / 2);
            
            // 只绘制可见区域
            if (firstLevelRect.right() < 0 || firstLevelRect.left() > viewport()->width()) {
                continue; // 不在可见区域，跳过
            }
            
            // 绘制一级表头背景
            QStyleOptionHeader option;
            initStyleOption(&option);
            option.rect = firstLevelRect;
            option.section = firstCol;
            option.textAlignment = Qt::AlignCenter;
            style()->drawControl(QStyle::CE_HeaderSection, &option, &painter, this);
            
            // 绘制一级表头文本
            QString firstLevelText = m_firstLevelHeaders[firstLevelIndex];
            painter.setPen(palette().color(QPalette::Text));
            painter.drawText(firstLevelRect, Qt::AlignCenter, firstLevelText);
        }
    }
}

/**
 * @brief 绘制表头区域
 */
void TwoLevelHeaderView::paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const
{
    if (!rect.isValid() || !painter) {
        return;
    }
    
    painter->save();
    
    // 获取一级表头索引
    int firstLevelIndex = m_sectionToFirstLevel.value(logicalIndex, -1);
    
    // 判断是否是二级表头列
    bool hasSecondLevel = m_secondLevelHeaders.contains(logicalIndex);
    bool hasFirstLevel = (firstLevelIndex >= 0 && m_firstLevelHeaders.contains(firstLevelIndex));
    
    if (hasFirstLevel) {
        // 只绘制二级表头部分（下半部分）
        // 一级表头在paintEvent中统一绘制
        // 如果有二级表头文本，才绘制二级表头部分
        if (hasSecondLevel) {
            QRect secondLevelRect = rect;
            secondLevelRect.setTop(rect.top() + rect.height() / 2);
            secondLevelRect.setHeight(rect.height() / 2);
            
            // 绘制二级表头背景
            QStyleOptionHeader secondOption;
            initStyleOption(&secondOption);
            secondOption.rect = secondLevelRect;
            secondOption.section = logicalIndex;
            secondOption.textAlignment = Qt::AlignCenter;
            style()->drawControl(QStyle::CE_HeaderSection, &secondOption, painter, this);
            
            // 绘制二级表头文本
            QString secondLevelText = m_secondLevelHeaders.value(logicalIndex, "");
            painter->setPen(palette().color(QPalette::Text));
            painter->drawText(secondLevelRect, Qt::AlignCenter, secondLevelText);
        }
        // 如果没有二级表头文本，则不绘制二级表头部分（休息列的情况）
    } else if (hasSecondLevel) {
        // 只有二级表头，没有一级表头（单级表头）
        QStyleOptionHeader option;
        initStyleOption(&option);
        option.rect = rect;
        option.section = logicalIndex;
        option.textAlignment = Qt::AlignCenter;
        style()->drawControl(QStyle::CE_HeaderSection, &option, painter, this);
        QString text = m_secondLevelHeaders.value(logicalIndex, "");
        painter->setPen(palette().color(QPalette::Text));
        painter->drawText(rect, Qt::AlignCenter, text);
    } else {
        // 普通表头，调用基类方法
        QHeaderView::paintSection(painter, rect, logicalIndex);
    }
    
    painter->restore();
}

/**
 * @brief 计算表头区域大小
 */
QSize TwoLevelHeaderView::sectionSizeFromContents(int logicalIndex) const
{
    QSize size = QHeaderView::sectionSizeFromContents(logicalIndex);
    // 增加高度以容纳两级表头
    if (m_secondLevelHeaders.contains(logicalIndex) || m_sectionToFirstLevel.contains(logicalIndex)) {
        size.setHeight(qMax(size.height() * 2, 80));
    }
    return size;
}

/**
 * @brief 重写sizeHint以确保表头有足够的高度
 */
QSize TwoLevelHeaderView::sizeHint() const
{
    QSize size = QHeaderView::sizeHint();
    // 如果有二级表头，增加高度
    if (!m_secondLevelHeaders.isEmpty() || !m_sectionToFirstLevel.isEmpty()) {
        size.setHeight(qMax(size.height(), 80));
    }
    return size;
}

/**
 * @brief 重写minimumSizeHint以确保表头有最小高度
 */
QSize TwoLevelHeaderView::minimumSizeHint() const
{
    QSize size = QHeaderView::minimumSizeHint();
    if (!m_secondLevelHeaders.isEmpty() || !m_sectionToFirstLevel.isEmpty()) {
        size.setHeight(qMax(size.height(), 80));
    }
    return size;
}

/**
 * @brief 构造函数
 * @param parent 父窗口指针
 */
tcpClient::tcpClient(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::tcpClient)
    , m_socket(new QTcpSocket(this))
    , m_serverSocket(new QTcpSocket(this))
    , m_connectionTimer(new QTimer(this))
    , m_serverConnectionTimer(new QTimer(this))
    , m_shiftCheckTimer(new QTimer(this))
    , m_dayShiftStart(7, 15, 0)      // 默认白班开始时间
    , m_dayShiftEnd(17, 30, 0)       // 默认白班结束时间
    , m_nightShiftStart(17, 30, 0)    // 默认夜班开始时间
    , m_nightShiftEnd(7, 15, 0)       // 默认夜班结束时间
    , m_shiftConfigLoaded(false)      // 班次设置未加载
    , m_visualizationDataTimer(new QTimer(this))
    , m_projectGroupDataTimer(new QTimer(this))
    , m_shiftDisplayAutoResetTimer(new QTimer(this))
    , m_plcAutoReconnectTimer(new QTimer(this))
    , m_serverAutoReconnectTimer(new QTimer(this))
    , m_serverHeartbeatTimer(new QTimer(this))
    , m_serverHeartbeatPongTimer(new QTimer(this))
    , m_serverHeartbeatRetryCount(0)
    , m_projectGroupShiftAutoResetTimer(new QTimer(this))
    , m_projectGroupStatsRefreshTimer(new QTimer(this))
    , m_isConnected(false)
    , m_isServerConnected(false)
    , m_isAutoReconnecting(false)
    , m_plcManualDisconnect(false)
    , m_serverManualDisconnect(false)
    , m_fullTrayCount(0)
    , m_password("")
    , m_isPasswordSet(false)
    , plannedCountLabel(nullptr)
    , actualCountLabel(nullptr)
    , delayedCountLabel(nullptr)
    , section4CountLabel(nullptr)
    , totalCountLabel(nullptr)
    , exceptionTableWidget(nullptr)
    , pushButtonProjectGroupPage(nullptr)
    , pushButtonModelSummaryPage(nullptr)
    , projectGroupPage(nullptr)
    , projectGroupRealOutCardsLayout(nullptr)
    , projectGroupEmptyInCardsLayout(nullptr)
    , projectGroupShiftButton(nullptr)
    , assemblyIndicatorTable(nullptr)
    , pushButtonProductionInstructionComparePage(nullptr)
    , productionInstructionComparePage(nullptr)
    , m_productionInstructionServerInTransitTable(nullptr)
    , m_productionInstructionPlcInTransitTable(nullptr)
    , m_productionInstructionServerTable(nullptr)
    , m_productionInstructionPlcTable(nullptr)
    , m_productionInstructionErrorTable(nullptr)
    , m_productionInstructionHistoryRecordDialog(nullptr)
    , m_productionInstructionHistoryTypeCombo(nullptr)
    , m_productionInstructionHistoryDateModeCombo(nullptr)
    , m_productionInstructionHistoryDateEdit(nullptr)
    , m_productionInstructionHistoryTable(nullptr)
    , m_productionInstructionRealtimeRecordDialog(nullptr)
    , m_productionInstructionRealtimeTable(nullptr)
    , checkBoxExceptionPopup(nullptr)
    , checkBoxProductionInstructionDoubleClickEdit(nullptr)
    , m_enableExceptionPopup(false)
    , m_allowProductionInstructionDoubleClickEdit(false)
    , m_productionInstructionPlcComparePaused(false)
    , m_productionInstructionPlcPauseButton(nullptr)
    , m_productionInstructionPlcExceptionButton(nullptr)
    , m_productionInstructionPlcCompareStateLabel(nullptr)
    , m_productionInstructionPlcExceptionRow(-1)
    , m_plannedCount(100)
    , m_plannedSection2Count(0)
    , m_plannedMealCount(0)
    , m_actualCount(89)
    , m_delayedCount(0)
    , m_section4Count(0)
    , m_plannedOvertimeCount(0)
    , m_totalCount(0)
    , m_currentDisplayShift("current")
    , m_projectGroupDisplayShift("current")
    , m_displayedPlannedCount(100)
    , m_displayedActualCount(89)
    , m_displayedDelayedCount(0)
    , m_displayedSection4Count(0)
    , m_displayedTotalCount(0)
    , m_section1ActualCount(0)
    , m_section2ActualCount(0)
    , m_section3ActualCount(0)
    , m_section4ActualCount(0)
    , m_mealActualCount(0)
    , m_overtimeActualCount(0)
    , m_displayedSection1ActualCount(0)
    , m_displayedSection2ActualCount(0)
    , m_displayedSection3ActualCount(0)
    , m_displayedSection4ActualCount(0)
    , m_displayedMealActualCount(0)
    , m_displayedOvertimeActualCount(0)
    , m_realTrayBatchCount(0)
    , m_emptyTrayBatchCount(0)
    , m_realEntranceLongPressTimer(nullptr)
    , m_emptyEntranceLongPressTimer(nullptr)
    , m_dbHost("localhost")
    , m_dbPort(3306)
    , m_dbName("agt_database")
    , m_dbUsername("agt_user1")
    , m_dbPassword("root123.")
    , m_logFile(nullptr)
    , m_logStream(nullptr)
{
    // 设置静态实例指针
    s_instance = this;

    // 添加插件路径，确保能找到MySQL驱动
    QString appDir = QCoreApplication::applicationDirPath();
    QString pluginPath = appDir + "/plugins/sqldrivers";
    QString pluginPath2 = appDir;  // 也检查exe同目录
    QCoreApplication::addLibraryPath(pluginPath);
    QCoreApplication::addLibraryPath(pluginPath2);
    qDebug() << "应用程序目录:" << appDir;
    qDebug() << "插件路径1:" << pluginPath;
    qDebug() << "插件路径2:" << pluginPath2;

    qDebug() << "tcpClient constructor started";

    try {
        ui->setupUi(this);
        qDebug() << "UI setup completed";

        // 初始化日志系统（在其他初始化之前）
        initLogSystem();
        qDebug() << "initLogSystem completed";

        setupUI();
        qDebug() << "setupUI completed";

        // 实滑槽「三车间滑槽出口」/ 空滑槽「三车间滑槽入口」：长按3秒弹出清空全部车型确认
        m_realEntranceLongPressTimer = new QTimer(this);
        m_realEntranceLongPressTimer->setSingleShot(true);
        m_realEntranceLongPressTimer->setInterval(3000);
        connect(m_realEntranceLongPressTimer, &QTimer::timeout, this, &tcpClient::onRealEntranceLongPressTimeout);
        m_emptyEntranceLongPressTimer = new QTimer(this);
        m_emptyEntranceLongPressTimer->setSingleShot(true);
        m_emptyEntranceLongPressTimer->setInterval(3000);
        connect(m_emptyEntranceLongPressTimer, &QTimer::timeout, this, &tcpClient::onEmptyEntranceLongPressTimeout);

        setupTable();
        qDebug() << "setupTable completed";

        setupVehicleBindingTable();
        qDebug() << "setupVehicleBindingTable completed";

        initDatabase();
        qDebug() << "initDatabase completed";

        startDataProcessWorker();
        qDebug() << "startDataProcessWorker completed";

        initPasswordTable();
        qDebug() << "initPasswordTable completed";

        loadPassword();
        qDebug() << "loadPassword completed";

        // 延迟更新密码显示，确保UI已准备好
        QTimer::singleShot(100, this, &tcpClient::updatePasswordDisplay);

        loadModelBindingsFromDb();
        qDebug() << "loadModelBindingsFromDb completed";

        loadAssemblyPlanCountersFromDb();
        qDebug() << "loadAssemblyPlanCountersFromDb completed";

        loadProductionInstructionFromDb();
        qDebug() << "loadProductionInstructionFromDb completed";

        // P3：重 UI 数据延后到窗口 show 后分阶段加载，避免构造阶段卡死
        // （数据表 / 总成指示 / 统计）
        QTimer::singleShot(0, this, &tcpClient::deferredHeavyUiLoad);

        // 加载连接配置
        loadConnectionConfig();
        qDebug() << "loadConnectionConfig completed";
        
        // 加载数据库/连接配置后延迟自动连接 PLC 和服务端
        QTimer::singleShot(500, this, &tcpClient::startAutoConnect);
        
        // 加载班次设置（延迟加载，确保UI已准备好）
        QTimer::singleShot(300, this, [this]() {
            loadShiftConfig();
            qDebug() << "loadShiftConfig completed";
        });

        // 连接PLC Socket信号槽
        connect(m_socket, &QTcpSocket::connected, this, &tcpClient::onSocketConnected);
        connect(m_socket, &QTcpSocket::disconnected, this, &tcpClient::onSocketDisconnected);
        connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::errorOccurred),
                this, &tcpClient::onSocketError);
        connect(m_socket, &QTcpSocket::readyRead, this, &tcpClient::onSocketReadyRead);

        // 连接PLC超时定时器
        connect(m_connectionTimer, &QTimer::timeout, this, &tcpClient::onConnectionTimeout);

        // 设置PLC连接超时时间（5秒）
        m_connectionTimer->setSingleShot(true);
        m_connectionTimer->setInterval(5000);
        
        // 连接PLC自动重连定时器
        connect(m_plcAutoReconnectTimer, &QTimer::timeout, this, &tcpClient::onPlcAutoReconnect);
        
        // 设置PLC自动重连定时器（每3秒检测一次）
        m_plcAutoReconnectTimer->setSingleShot(false);
        m_plcAutoReconnectTimer->setInterval(3000);
        
        // 连接服务端自动重连定时器
        connect(m_serverAutoReconnectTimer, &QTimer::timeout, this, &tcpClient::onServerAutoReconnect);
        m_serverAutoReconnectTimer->setSingleShot(false);
        m_serverAutoReconnectTimer->setInterval(3000);
        
        // 连接服务端Socket信号槽
        connect(m_serverSocket, &QTcpSocket::connected, this, &tcpClient::onServerSocketConnected);
        connect(m_serverSocket, &QTcpSocket::disconnected, this, &tcpClient::onServerSocketDisconnected);
        connect(m_serverSocket, QOverload<QAbstractSocket::SocketError>::of(&QTcpSocket::errorOccurred),
                this, &tcpClient::onServerSocketError);
        connect(m_serverSocket, &QTcpSocket::readyRead, this, &tcpClient::onServerSocketReadyRead);

        // 连接服务端超时定时器
        connect(m_serverConnectionTimer, &QTimer::timeout, this, &tcpClient::onServerConnectionTimeout);

        // 设置服务端连接超时时间（5秒）
        m_serverConnectionTimer->setSingleShot(true);
        m_serverConnectionTimer->setInterval(5000);

        // 连接服务端心跳定时器
        connect(m_serverHeartbeatTimer, &QTimer::timeout, this, &tcpClient::onServerHeartbeat);
        m_serverHeartbeatTimer->setSingleShot(false);
        m_serverHeartbeatTimer->setInterval(30000); // 每30秒发送一次ping
        connect(m_serverHeartbeatPongTimer, &QTimer::timeout, this, &tcpClient::onServerHeartbeatPongTimeout);
        m_serverHeartbeatPongTimer->setSingleShot(true);
        m_serverHeartbeatPongTimer->setInterval(15000); // 15秒内未收到pong则重发
        
        // 初始化班次检查定时器（每分钟检查一次）；顺带跨天清零服务端断联次数
        connect(m_shiftCheckTimer, &QTimer::timeout, this, [this]() {
            checkShiftChange();
            ensureServerDisconnectCountForToday();
            refreshPlcTestDialogDisconnectLabel();
        });
        m_shiftCheckTimer->setInterval(60000); // 60秒 = 1分钟
        m_shiftCheckTimer->start();
        
        // 初始化工程组记录界面班次自动恢复定时器（1分钟后恢复）
        connect(m_projectGroupShiftAutoResetTimer, &QTimer::timeout, this, &tcpClient::onProjectGroupShiftAutoReset);
        m_projectGroupShiftAutoResetTimer->setSingleShot(true);
        m_projectGroupShiftAutoResetTimer->setInterval(60000); // 60秒 = 1分钟

        // 异步写库完成后防抖刷新各车型搬运卡片（同一条 PLC 多行插入只刷一次）
        m_projectGroupStatsRefreshTimer->setSingleShot(true);
        m_projectGroupStatsRefreshTimer->setInterval(80);
        connect(m_projectGroupStatsRefreshTimer, &QTimer::timeout, this, [this]() {
            if (ui && ui->stackedWidget->currentWidget() == projectGroupPage
                && m_projectGroupDisplayShift == QStringLiteral("current")) {
                updateProjectGroupStatistics();
            } else {
                m_projectGroupStatsDirty = true;
            }
        });
        
        // 初始化可视化数据发送定时器（周期性发送便次统计，并链式触发工程组上报）
        connect(m_visualizationDataTimer, &QTimer::timeout, this, &tcpClient::sendVisualizationDataToServer);
        m_visualizationDataTimer->setInterval(5000); // P2：3秒改为5秒，降低主线程周期性负载
        // 注意：定时器在服务端连接成功后才启动
        
        // 初始化工程组数据发送定时器（单次触发，1秒后发送工程组数据）
        connect(m_projectGroupDataTimer, &QTimer::timeout, this, &tcpClient::sendProjectGroupDataToServer);
        m_projectGroupDataTimer->setSingleShot(true);
        m_projectGroupDataTimer->setInterval(1000); // 1秒
        
        // P2：界面日志批量刷新（普通日志合并，错误立即刷）
        m_logFlushTimer = new QTimer(this);
        m_logFlushTimer->setSingleShot(true);
        m_logFlushTimer->setInterval(300);
        connect(m_logFlushTimer, &QTimer::timeout, this, &tcpClient::flushPendingLogs);

        // 数据库健康检查定时器：周期探测，断线自动重连（失败时在 onDbHealthCheck 中放慢到 30 秒）
        m_dbHealthTimer = new QTimer(this);
        m_dbHealthTimer->setInterval(5000);
        connect(m_dbHealthTimer, &QTimer::timeout, this, &tcpClient::onDbHealthCheck);
        m_dbHealthTimer->start();
        
        // 初始化可视化数组（21个槽位，3列7行，位置0-20）
        m_realTraySlots.resize(21);
        for (int i = 0; i < 21; ++i) {
            m_realTraySlots[i] = "";
        }
        
        // 初始化空托盘可视化数组（21个槽位，3列7行，位置0-20）
        m_emptyTraySlots.resize(21);
        for (int i = 0; i < 21; ++i) {
            m_emptyTraySlots[i] = "";
        }

        updateConnectionStatus(false);

        // 在UI完全初始化后记录启动日志
        appendToLog("TCP客户端已启动");
        qInfo() << "AGT滑槽记录表客户端启动完成";
        
        // 如果已有保存的PLC连接配置且未连接，启动自动重连
        QString serverIP = ui->lineEditServerIP->text().trimmed();
        QString portStr = ui->lineEditPort->text().trimmed();
        if (!serverIP.isEmpty() && !portStr.isEmpty()) {
            bool ok;
            int port = portStr.toInt(&ok);
            if (ok && port > 0 && port <= 65535) {
                // 延迟启动自动重连，确保UI完全初始化
                QTimer::singleShot(1000, this, [this]() {
                    if (!m_isConnected && m_socket->state() != QAbstractSocket::ConnectedState) {
                        m_plcAutoReconnectTimer->start();
                        // 自动重连不写入日志
                    }
                });
            }
        }

        qDebug() << "tcpClient constructor completed successfully";
    } catch (const std::exception& e) {
        qDebug() << "Exception in constructor:" << e.what();
    } catch (...) {
        qDebug() << "Unknown exception in constructor";
    }
}

/**
 * @brief 析构函数
 */
tcpClient::~tcpClient()
{
    // 先断开收包，避免析构过程中再投递到工作线程
    if (m_socket) {
        disconnect(m_socket, &QTcpSocket::readyRead, this, &tcpClient::onSocketReadyRead);
    }
    stopWorkerThreads();

    // 断开连接并清理资源
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->disconnectFromHost();
    }
    if (m_serverSocket && m_serverSocket->state() == QAbstractSocket::ConnectedState) {
        m_serverSocket->disconnectFromHost();
    }
    // 清理日志系统资源
    if (m_logStream) {
        delete m_logStream;
        m_logStream = nullptr;
    }
    if (m_logFile) {
        m_logFile->close();
        delete m_logFile;
        m_logFile = nullptr;
    }

    // 清除静态实例指针
    s_instance = nullptr;

    delete ui;
}

/**
 * @brief 初始化用户界面
 */
void tcpClient::setupUI()
{
    setWindowTitle("AGT滑槽记录表");

    // 设置默认连接参数
    ui->lineEditServerIP->setText("142.2.21.100");
    ui->lineEditPort->setText("5001");

    // 设置日志区域为只读
    ui->textEditLog->setReadOnly(true);
    ui->textEditSend->setPlaceholderText("请输入要发送的数据...");

    // 创建便次统计信息页面和按钮
    pushButtonVisualizationPage = new QPushButton(this);
    pushButtonVisualizationPage->setText("便次统计信息");
    pushButtonVisualizationPage->setCheckable(true);
    pushButtonVisualizationPage->setObjectName("pushButtonVisualizationPage");
    
    // 将便次统计按钮插入到数据表格和车型绑定按钮之间
    ui->horizontalLayout_4->insertWidget(2, pushButtonVisualizationPage);
    
    // 创建工程组/各车型搬运页面和按钮
    pushButtonProjectGroupPage = new QPushButton(this);
    pushButtonProjectGroupPage->setText("各车型搬运数据");
    pushButtonProjectGroupPage->setCheckable(true);
    pushButtonProjectGroupPage->setObjectName("pushButtonProjectGroupPage");
    
    // 将各车型搬运数据按钮插入到便次统计按钮之后
    ui->horizontalLayout_4->insertWidget(3, pushButtonProjectGroupPage);

    // 车型汇总作为数据表格页面的操作按钮，点击后打开汇总窗口。
    pushButtonModelSummaryPage = new QPushButton(QStringLiteral("车型汇总"), this);
    pushButtonModelSummaryPage->setObjectName(QStringLiteral("pushButtonModelSummaryPage"));
    // horizontalLayout_5 的第3项是伸缩器，插入其前面即可紧邻“导出数据”。
    ui->horizontalLayout_5->insertWidget(3, pushButtonModelSummaryPage);
    connect(pushButtonModelSummaryPage, &QPushButton::clicked, this,
            &tcpClient::onModelSummaryPageClicked);

    
    // 隐藏兼容按钮用于旧页面切换代码，主界面不再提供总成指示表入口。
    pushButtonAssemblyIndicatorPage = new QPushButton(this);
    pushButtonAssemblyIndicatorPage->hide();

    pushButtonProductionInstructionComparePage = new QPushButton(this);
    pushButtonProductionInstructionComparePage->setText(QStringLiteral("生产指示对比"));
    pushButtonProductionInstructionComparePage->setCheckable(true);
    pushButtonProductionInstructionComparePage->setObjectName(QStringLiteral("pushButtonProductionInstructionComparePage"));
    // 放在车型绑定按钮前面。
    ui->horizontalLayout_4->insertWidget(4, pushButtonProductionInstructionComparePage);

    // 测试按钮放在车型绑定旁边，打开 PLC 收发日志弹窗。
    pushButtonPlcTest = new QPushButton(QStringLiteral("测试"), this);
    pushButtonPlcTest->setObjectName(QStringLiteral("pushButtonPlcTest"));
    {
        const int vehicleBindingIndex = ui->horizontalLayout_4->indexOf(ui->pushButtonVehicleBindingPage);
        if (vehicleBindingIndex >= 0) {
            ui->horizontalLayout_4->insertWidget(vehicleBindingIndex + 1, pushButtonPlcTest);
        } else {
            ui->horizontalLayout_4->addWidget(pushButtonPlcTest);
        }
    }
    connect(pushButtonPlcTest, &QPushButton::clicked, this, &tcpClient::onPlcTestDialogClicked);
    loadServerDisconnectCount();
    loadVisualizationJsonFormat();
    loadReportMode();
    
    // 创建便次统计信息页面（仅保留统计表格，占满整个界面）
    visualizationPage = new QWidget();
    visualizationPage->setObjectName("visualizationPage");
    QVBoxLayout* visualizationLayout = new QVBoxLayout(visualizationPage);
    visualizationLayout->setObjectName("visualizationLayout");
    visualizationLayout->setSpacing(15);
    visualizationLayout->setContentsMargins(20, 20, 20, 20);

    QGroupBox* statisticsGroupBox = new QGroupBox(visualizationPage);
    statisticsGroupBox->setTitle("统计信息");
    statisticsGroupBox->setStyleSheet(
        "QGroupBox {"
        "font-size: 14pt;"
        "font-weight: bold;"
        "border: 2px solid #d0d0d0;"
        "border-radius: 8px;"
        "margin-top: 10px;"
        "padding-top: 15px;"
        "}"
        "QGroupBox::title {"
        "subcontrol-origin: margin;"
        "left: 15px;"
        "padding: 0 8px 0 8px;"
        "}"
    );

    QVBoxLayout* statisticsMainLayout = new QVBoxLayout(statisticsGroupBox);
    statisticsMainLayout->setSpacing(10);
    statisticsMainLayout->setContentsMargins(15, 20, 15, 15);

    m_plannedCount = 100;
    m_displayedPlannedCount = m_plannedCount;
    m_actualCount = 89;
    m_displayedActualCount = m_actualCount;
    m_delayedCount = 0;
    m_displayedDelayedCount = m_delayedCount;
    m_section4Count = 0;
    m_displayedSection4Count = m_section4Count;
    m_totalCount = m_plannedCount + m_actualCount + m_delayedCount + m_section4Count;
    m_displayedTotalCount = m_totalCount;
    statisticsTableWidget = new QTableWidget(statisticsGroupBox);
    statisticsTableWidget->setColumnCount(4);
    statisticsTableWidget->setRowCount(6);
    statisticsTableWidget->setHorizontalHeaderLabels(QStringList() << "" << "计划便次" << "实际便次" << "差异");
    for (int c = 0; c < 4; ++c) {
    statisticsTableWidget->horizontalHeader()->setSectionResizeMode(c, QHeaderView::Stretch);
    }
    connect(statisticsTableWidget->horizontalHeader(), &QHeaderView::sectionDoubleClicked,
            this, &tcpClient::onStatisticsActualHeaderDoubleClicked);
    statisticsTableWidget->verticalHeader()->setVisible(false);
    statisticsTableWidget->verticalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    statisticsTableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    statisticsTableWidget->setSelectionBehavior(QAbstractItemView::SelectItems);
    statisticsTableWidget->setStyleSheet(
        "QTableWidget { font-size: 14pt; gridline-color: #d0d0d0; }"
        "QHeaderView::section { font-weight: bold; padding: 10px; background-color: #f0f0f0; font-size: 13pt; }"
        "QTableWidget::item { padding: 8px; }"
    );
    const QStringList rowNames = QStringList() << "第一节便次" << "第二节便次" << "吃饭时间" << "第三节便次" << "第四节便次" << "加班时间";
    for (int r = 0; r < 6; ++r) {
        QTableWidgetItem* nameItem = new QTableWidgetItem(rowNames[r]);
        nameItem->setTextAlignment(Qt::AlignCenter);
        nameItem->setFlags(nameItem->flags() & ~Qt::ItemIsEditable);
        statisticsTableWidget->setItem(r, 0, nameItem);
        for (int c = 1; c < 4; ++c) {
            QTableWidgetItem* cell = new QTableWidgetItem("");
            cell->setTextAlignment(Qt::AlignCenter);
            cell->setFlags(cell->flags() & ~Qt::ItemIsEditable);
            statisticsTableWidget->setItem(r, c, cell);
        }
    }
    plannedCountLabel = nullptr;
    actualCountLabel = nullptr;
    delayedCountLabel = nullptr;
    section4CountLabel = nullptr;
    totalCountLabel = nullptr;
    m_planTotal = m_plannedCount;
    statisticsTableWidget->installEventFilter(this);
    // 单元格区域实际由 viewport 接收鼠标事件，必须同时安装过滤器。
    statisticsTableWidget->viewport()->installEventFilter(this);
    statisticsMainLayout->addWidget(statisticsTableWidget, 1);

    shiftDisplayButton = new QPushButton(statisticsGroupBox);
    m_currentDisplayShift = "current";
    updateShiftDisplayButton();
    shiftDisplayButton->setStyleSheet(
        "QPushButton { font-size: 11pt; font-weight: bold; padding: 6px 12px; min-width: 80px;"
        "border: 2px solid #4CAF50; border-radius: 5px; background-color: #E8F5E9; }"
        "QPushButton:hover { background-color: #C8E6C9; }"
    );
    connect(shiftDisplayButton, &QPushButton::clicked, this, &tcpClient::onShiftDisplayButtonClicked);
    statisticsMainLayout->addWidget(shiftDisplayButton);

    updateStatisticsTableDisplay();
    visualizationLayout->addWidget(statisticsGroupBox, 1);

    // AGT路线部品、异常记录界面已移除；滑槽车型上报暂用空数组

    // 注意：统计信息加载在数据库初始化完成后进行

    // 连接页和数据表格由 .ui 提供；便次统计插入为 Index 2。
    ui->stackedWidget->insertWidget(2, visualizationPage);
    
    // 创建各车型搬运数据页面
    projectGroupPage = new QWidget();
    projectGroupPage->setObjectName("projectGroupPage");
    QVBoxLayout* projectGroupLayout = new QVBoxLayout(projectGroupPage);
    projectGroupLayout->setObjectName("projectGroupLayout");
    projectGroupLayout->setSpacing(12);
    projectGroupLayout->setContentsMargins(15, 15, 15, 15);

    const QString panelStyle =
        "QGroupBox {"
        "font-size: 16pt;"
        "font-weight: bold;"
        "color: #333333;"
        "border: 1px solid #c8c8c8;"
        "border-radius: 6px;"
        "margin-top: 14px;"
        "background-color: #f5f5f5;"
        "padding-top: 18px;"
        "}"
        "QGroupBox::title {"
        "subcontrol-origin: margin;"
        "left: 16px;"
        "padding: 0 8px;"
        "}";

    auto makeCardsPanel = [&panelStyle](QWidget *parent, const QString &title, QGridLayout **outCardsLayout,
                                        QPushButton **outClearButton) -> QGroupBox* {
        QGroupBox *box = new QGroupBox(title, parent);
        box->setStyleSheet(panelStyle);
        QVBoxLayout *boxLayout = new QVBoxLayout(box);
        boxLayout->setContentsMargins(12, 20, 12, 12);
        boxLayout->setSpacing(8);

        QHBoxLayout *toolRow = new QHBoxLayout();
        toolRow->setContentsMargins(0, 0, 0, 0);
        toolRow->addStretch();
        QPushButton *clearBtn = new QPushButton(QStringLiteral("一键清空"), box);
        clearBtn->setMinimumSize(100, 32);
        clearBtn->setMaximumHeight(32);
        clearBtn->setStyleSheet(
            "QPushButton {"
            "font-size: 10pt;"
            "font-weight: bold;"
            "padding: 4px 12px;"
            "border: 2px solid #E53935;"
            "border-radius: 4px;"
            "background-color: #FFEBEE;"
            "color: #C62828;"
            "}"
            "QPushButton:hover {"
            "background-color: #FFCDD2;"
            "border: 2px solid #D32F2F;"
            "}"
            "QPushButton:pressed {"
            "background-color: #EF9A9A;"
            "}");
        toolRow->addWidget(clearBtn);
        boxLayout->addLayout(toolRow);

        QScrollArea *scroll = new QScrollArea(box);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setStyleSheet("QScrollArea { background: transparent; border: none; }");

        QWidget *cardsHost = new QWidget(scroll);
        cardsHost->setStyleSheet("background: transparent;");
        QGridLayout *cardsLayout = new QGridLayout(cardsHost);
        cardsLayout->setContentsMargins(8, 8, 8, 8);
        cardsLayout->setHorizontalSpacing(12);
        cardsLayout->setVerticalSpacing(14);
        cardsLayout->setAlignment(Qt::AlignTop);
        scroll->setWidget(cardsHost);
        boxLayout->addWidget(scroll, 1);

        *outCardsLayout = cardsLayout;
        if (outClearButton) {
            *outClearButton = clearBtn;
        }
        return box;
    };

    QHBoxLayout *panelsLayout = new QHBoxLayout();
    panelsLayout->setSpacing(16);
    panelsLayout->setContentsMargins(0, 0, 0, 0);

    projectGroupRealOutCardsLayout = nullptr;
    projectGroupEmptyInCardsLayout = nullptr;
    QPushButton *realOutClearButton = nullptr;
    QPushButton *emptyInClearButton = nullptr;
    QGroupBox *realOutBox = makeCardsPanel(projectGroupPage, QStringLiteral("各部品实件搬运数据"),
                                           &projectGroupRealOutCardsLayout, &realOutClearButton);
    QGroupBox *emptyInBox = makeCardsPanel(projectGroupPage, QStringLiteral("各部品空托盘搬运数据"),
                                           &projectGroupEmptyInCardsLayout, &emptyInClearButton);
    if (realOutClearButton) {
        connect(realOutClearButton, &QPushButton::clicked, this, &tcpClient::onProjectGroupRealOutClearClicked);
    }
    if (emptyInClearButton) {
        connect(emptyInClearButton, &QPushButton::clicked, this, &tcpClient::onProjectGroupEmptyInClearClicked);
    }
    panelsLayout->addWidget(realOutBox, 1);
    panelsLayout->addWidget(emptyInBox, 1);
    projectGroupLayout->addLayout(panelsLayout, 1);

    // 班次按钮（右下角）
    QHBoxLayout* shiftButtonLayout = new QHBoxLayout();
    shiftButtonLayout->setContentsMargins(0, 5, 0, 5);
    shiftButtonLayout->setSpacing(0);
    shiftButtonLayout->addStretch();

    projectGroupShiftButton = new QPushButton(projectGroupPage);
    QString currentShift = getCurrentShift();
    projectGroupShiftButton->setText(currentShift);
    projectGroupShiftButton->setMinimumSize(80, 35);
    projectGroupShiftButton->setMaximumHeight(35);
    projectGroupShiftButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    projectGroupShiftButton->setStyleSheet(
        "QPushButton {"
        "font-size: 10pt;"
        "font-weight: bold;"
        "padding: 8px 12px;"
        "min-width: 80px;"
        "min-height: 35px;"
        "border: 2px solid #4CAF50;"
        "border-radius: 4px;"
        "background-color: #E8F5E9;"
        "color: #2E7D32;"
        "}"
        "QPushButton:hover {"
        "background-color: #C8E6C9;"
        "border: 2px solid #388E3C;"
        "}"
        "QPushButton:pressed {"
        "background-color: #A5D6A7;"
        "}"
    );
    shiftButtonLayout->addWidget(projectGroupShiftButton);
    connect(projectGroupShiftButton, &QPushButton::clicked, this, &tcpClient::onProjectGroupShiftButtonClicked);

    QWidget* shiftButtonWidget = new QWidget(projectGroupPage);
    shiftButtonWidget->setLayout(shiftButtonLayout);
    shiftButtonWidget->setMinimumHeight(60);
    shiftButtonWidget->setMaximumHeight(60);
    shiftButtonWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    projectGroupLayout->addWidget(shiftButtonWidget, 0);

    // 将各车型搬运数据页面插入到 stackedWidget（Index 3）
    ui->stackedWidget->insertWidget(3, projectGroupPage);
    
    // 创建总成指示表页面
    assemblyIndicatorPage = new QWidget();
    assemblyIndicatorPage->setObjectName("assemblyIndicatorPage");
    QVBoxLayout* assemblyIndicatorLayout = new QVBoxLayout(assemblyIndicatorPage);
    assemblyIndicatorLayout->setObjectName("assemblyIndicatorLayout");
    assemblyIndicatorLayout->setSpacing(10);
    assemblyIndicatorLayout->setContentsMargins(15, 15, 15, 15);
    
    // 创建总成指示表GroupBox
    QGroupBox* assemblyIndicatorBox = new QGroupBox(assemblyIndicatorPage);
    assemblyIndicatorBox->setTitle("总成指示表");
    assemblyIndicatorBox->setStyleSheet(
        "QGroupBox {"
        "font-size: 14pt;"
        "font-weight: bold;"
        "border: 2px solid #d0d0d0;"
        "border-radius: 8px;"
        "margin-top: 10px;"
        "padding-top: 15px;"
        "padding-bottom: 15px;"
        "}"
        "QGroupBox::title {"
        "subcontrol-origin: margin;"
        "left: 15px;"
        "padding: 0 8px 0 8px;"
        "}"
    );
    
    QVBoxLayout* assemblyIndicatorTableLayout = new QVBoxLayout(assemblyIndicatorBox);
    assemblyIndicatorTableLayout->setSpacing(10);
    assemblyIndicatorTableLayout->setContentsMargins(15, 15, 15, 15);
    
    // 创建水平布局，用于在左上方放置按钮
    QHBoxLayout* topButtonLayout = new QHBoxLayout();
    topButtonLayout->setContentsMargins(0, 0, 0, 0);
    
    // 创建加班时间选择按钮
    pushButtonOvertimeTime = new QPushButton(assemblyIndicatorBox);
    pushButtonOvertimeTime->setText("选择加班时间");
    pushButtonOvertimeTime->setObjectName("pushButtonOvertimeTime");
    pushButtonOvertimeTime->setMinimumSize(120, 30);
    topButtonLayout->addWidget(pushButtonOvertimeTime);
    
    // 创建保存按钮
    pushButtonSaveAssemblyIndicator = new QPushButton(assemblyIndicatorBox);
    pushButtonSaveAssemblyIndicator->setText("保存数据");
    pushButtonSaveAssemblyIndicator->setObjectName("pushButtonSaveAssemblyIndicator");
    pushButtonSaveAssemblyIndicator->setMinimumSize(100, 30);
    pushButtonSaveAssemblyIndicator->setVisible(true); // 显示保存按钮
    topButtonLayout->addWidget(pushButtonSaveAssemblyIndicator);
    
    // 创建当前表格按钮
    pushButtonCurrentTable = new QPushButton(assemblyIndicatorBox);
    pushButtonCurrentTable->setText("当前表格");
    pushButtonCurrentTable->setObjectName("pushButtonCurrentTable");
    pushButtonCurrentTable->setMinimumSize(100, 30);
    // 设置初始样式（选中状态，因为默认是当前表格模式）
    pushButtonCurrentTable->setStyleSheet(
        "QPushButton {"
        "background-color: #4CAF50;"
        "color: white;"
        "font-weight: bold;"
        "border: 2px solid #45a049;"
        "border-radius: 4px;"
        "padding: 5px 15px;"
        "}"
        "QPushButton:hover {"
        "background-color: #45a049;"
        "}"
    );
    pushButtonCurrentTable->setCheckable(true);
    pushButtonCurrentTable->setChecked(true); // 默认选中
    topButtonLayout->addWidget(pushButtonCurrentTable);
    
    // 创建历史表格按钮
    pushButtonHistoryTable = new QPushButton(assemblyIndicatorBox);
    pushButtonHistoryTable->setText("历史表格");
    pushButtonHistoryTable->setObjectName("pushButtonHistoryTable");
    pushButtonHistoryTable->setMinimumSize(100, 30);
    // 设置初始样式（未选中状态）
    pushButtonHistoryTable->setStyleSheet(
        "QPushButton {"
        "background-color: #f0f0f0;"
        "color: #333;"
        "font-weight: normal;"
        "border: 2px solid #ddd;"
        "border-radius: 4px;"
        "padding: 5px 15px;"
        "}"
        "QPushButton:hover {"
        "background-color: #e0e0e0;"
        "}"
    );
    pushButtonHistoryTable->setCheckable(true);
    pushButtonHistoryTable->setChecked(false); // 默认未选中
    topButtonLayout->addWidget(pushButtonHistoryTable);
    
    // 创建选择历史数据时间和班次按钮（初始隐藏）
    pushButtonSelectHistoryDateShift = new QPushButton(assemblyIndicatorBox);
    pushButtonSelectHistoryDateShift->setText("选择时间和班次");
    pushButtonSelectHistoryDateShift->setObjectName("pushButtonSelectHistoryDateShift");
    pushButtonSelectHistoryDateShift->setMinimumSize(120, 30);
    pushButtonSelectHistoryDateShift->setVisible(false); // 初始隐藏
    topButtonLayout->addWidget(pushButtonSelectHistoryDateShift);
    
    // 创建导出历史表格按钮（初始隐藏）
    pushButtonExportHistoryTable = new QPushButton(assemblyIndicatorBox);
    pushButtonExportHistoryTable->setText("导出表格");
    pushButtonExportHistoryTable->setObjectName("pushButtonExportHistoryTable");
    pushButtonExportHistoryTable->setMinimumSize(100, 30);
    pushButtonExportHistoryTable->setStyleSheet(
        "QPushButton {"
        "background-color: #2196F3;"
        "color: white;"
        "font-weight: bold;"
        "border: 2px solid #1976D2;"
        "border-radius: 4px;"
        "padding: 5px 15px;"
        "}"
        "QPushButton:hover {"
        "background-color: #1976D2;"
        "}"
    );
    pushButtonExportHistoryTable->setVisible(false); // 初始隐藏
    topButtonLayout->addWidget(pushButtonExportHistoryTable);
    
    // 初始化表格模式状态（默认显示当前表格）
    m_isHistoryTableMode = false;
    m_selectedHistoryDate = QDate(); // 初始化为无效日期
    m_selectedHistoryShift = ""; // 初始化为空字符串
    
    // 添加弹性空间，使按钮靠左
    topButtonLayout->addStretch();
    
    assemblyIndicatorTableLayout->addLayout(topButtonLayout);
    
    // 初始化加班时间为0
    m_overtimeHours = 0.0;
    
    // 创建总成指示表表格
    assemblyIndicatorTable = new QTableWidget(assemblyIndicatorBox);
    // 列：0-5 基础列 + 33 列时间（含休息列22）+ 末尾 1 列「总装引取合计」
    assemblyIndicatorTable->setColumnCount(40);
    
    // 创建自定义二级表头
    TwoLevelHeaderView* header = new TwoLevelHeaderView(Qt::Horizontal, assemblyIndicatorTable);
    assemblyIndicatorTable->setHorizontalHeader(header);
    
    // 设置基础列的二级表头（单级表头）
    header->setSecondLevelHeader(0, "车型名称");
    header->setSecondLevelHeader(1, "收容数");
    header->setSecondLevelHeader(2, "产量");
    header->setSecondLevelHeader(3, "生产总托数");
    header->setSecondLevelHeader(4, "节拍");
    header->setSecondLevelHeader(5, "托盘搬运");
    
    // 设置时间列的一级和二级表头
    // 9个时间列，每个细分为4列（15、30、45、60）
    QStringList timeHeaders = {
        "7:30-8:30\n17:15-18:15",
        "8:30-9:30\n18:15-19:15",
        "9:40-10:40\n19:25-20:25",
        "10:40-11:30\n20:25-21:15",
        "休息列",
        "12:15-13:15\n22:00-23:00",
        "13:15-14:15\n23:00-00:00",
        "14:25-15:25\n00:15-01:15",
        "15:25-16:15\n01:15-02:05"
    };
    
    int baseCol = 6; // 时间列从第6列开始
    // 设置9个时间列组的一级和二级表头
    int currentCol = baseCol; // 当前列索引
    int secondLevelValue = 15; // 二级表头起始值，从15开始
    int secondLevelCount = 0; // 二级表头计数器，用于计算最后一个
    
    // 先计算总共有多少个二级表头（8个时间列组 × 4列 = 32个）
    int totalSecondLevelHeaders = 8 * 4;
    
    for (int i = 0; i < 9; ++i) {
        // 设置一级表头文本（一级表头索引从0开始）
        header->setFirstLevelHeader(i, timeHeaders[i]);
        
        // 设置二级表头，并建立列索引到一级表头索引的映射
        // 休息列（i==4）只需要1列，不需要二级表头
        if (i == 4) {
            // 休息列：只有1列，只设置一级表头映射，不设置二级表头文本
            header->setSectionToFirstLevel(currentCol, i);
            // 不设置二级表头文本，这样就不会显示二级表头
            currentCol += 1; // 休息列只占1列
        } else {
            // 其他时间列：设置二级表头，每个时间列4列
            for (int j = 0; j < 4; ++j) {
                secondLevelCount++;
                // 设置当前值
                header->setSecondLevelHeader(currentCol, QString::number(secondLevelValue));
                
                // 判断是否是最后一个二级表头
                if (secondLevelCount == totalSecondLevelHeaders) {
                    // 最后一个：只加5，不加15（已经显示当前值，不需要更新secondLevelValue）
                } else {
                    // 判断是否是225，如果是则下一列加5
                    if (secondLevelValue == 225) {
                        secondLevelValue += 5; // 225的下一列：225 + 5 = 230
                    } else if (secondLevelCount == totalSecondLevelHeaders - 1) {
                        // 倒数第二个：加5（为最后一个做准备）
                        secondLevelValue += 5;
                    } else {
                        secondLevelValue += 15; // 其他每个加15
                    }
                }
                // 建立映射：列索引 -> 一级表头索引
                header->setSectionToFirstLevel(currentCol, i);
                currentCol += 1;
            }
        }
    }
    header->setSecondLevelHeader(39, QStringLiteral("合计"));

    assemblyIndicatorTable->setAlternatingRowColors(true);
    assemblyIndicatorTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    assemblyIndicatorTable->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked); // 允许双击编辑
    
    // 设置默认行高（每行数据会分成2行记录显示）
    assemblyIndicatorTable->verticalHeader()->setDefaultSectionSize(30); // 默认行高30px
    assemblyIndicatorTable->verticalHeader()->setMinimumSectionSize(30);
    
    // 设置表头高度为原来的2倍（默认约30px，设置为100px，因为需要显示两级表头，加班信息需要更多空间）
    header->setMinimumHeight(100);
    header->setDefaultSectionSize(100);
    header->setFixedHeight(100); // 固定高度确保二级表头有足够空间，加班信息可以完整显示
    
    // 设置表头文本换行显示（通过样式表实现，支持换行符\n）
    header->setStyleSheet(
        "QHeaderView::section {"
        "padding: 5px;"
        "text-align: center;"
        "word-wrap: break-word;"
        "}"
    );
    
    // 强制刷新表头以确保二级表头正确显示
    header->update();
    header->updateGeometry();
    header->repaint(); // 强制重绘
    
    // 设置列宽模式：收容数、产量、生产总托数、节拍、托盘搬运这几列固定宽度，其他列自适应
    // 列0: 车型名称 - 固定宽度，增加宽度以完整显示车型名称
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(0, 120);
    
    // 列1: 收容数 - 固定宽度，显示最多3个字
    header->setSectionResizeMode(1, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(1, 60);
    
    // 列2: 产量 - 固定宽度，显示最多3个字
    header->setSectionResizeMode(2, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(2, 60);
    
    // 列3: 生产总托数 - 固定宽度，增加宽度以完整显示
    header->setSectionResizeMode(3, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(3, 90);
    
    // 列4: 节拍 - 固定宽度，显示最多3个字
    header->setSectionResizeMode(4, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(4, 60);
    
    // 列5: 托盘搬运 - 固定宽度，显示最多3个字（需要换行）
    header->setSectionResizeMode(5, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(5, 60);
    
    // 列6-38: 时间列；列39: 合计列固定宽度
    for (int i = 6; i <= 38; ++i) {
        if (i == 22) {
            header->setSectionResizeMode(i, QHeaderView::Fixed);
            assemblyIndicatorTable->setColumnWidth(i, 60);
        } else {
            header->setSectionResizeMode(i, QHeaderView::Stretch);
        }
    }
    header->setSectionResizeMode(39, QHeaderView::Fixed);
    assemblyIndicatorTable->setColumnWidth(39, 64);
    
    // 设置表格单元格文本换行显示（对于固定宽度的列）
    assemblyIndicatorTable->setWordWrap(true);
    
    // 设置表格样式，确保从托盘搬运列开始的单元格能够正确显示上下两行
    // 保留边框线，但设置网格线颜色与背景色匹配以实现颜色串联效果
    assemblyIndicatorTable->setStyleSheet(
        "QTableWidget {"
        "border: 1px solid #dee2e6;"
        "gridline-color: #dee2e6;"
        "}"
        "QTableWidget::item {"
        "padding: 2px;"
        "}"
    );
    assemblyIndicatorTable->setShowGrid(true); // 显示网格线
    
    // 让表格占据GroupBox内的所有可用空间
    assemblyIndicatorTableLayout->addWidget(assemblyIndicatorTable, 1);
    
    // 设置总成指示表区域可以扩展，占据更多空间
    assemblyIndicatorLayout->addWidget(assemblyIndicatorBox, 1);
    
    // 总成指示表已停用，不再加入主界面，并释放旧页面控件。
    delete assemblyIndicatorPage;
    assemblyIndicatorPage = nullptr;
    assemblyIndicatorTable = nullptr;
    pushButtonOvertimeTime = nullptr;
    pushButtonSaveAssemblyIndicator = nullptr;
    pushButtonCurrentTable = nullptr;
    pushButtonHistoryTable = nullptr;
    pushButtonSelectHistoryDateShift = nullptr;
    pushButtonExportHistoryTable = nullptr;

    setupProductionInstructionComparePage();
    ui->stackedWidget->insertWidget(4, productionInstructionComparePage);

    // 连接界面切换按钮信号槽
    connect(ui->pushButtonConnectionPage, &QPushButton::clicked, this, &tcpClient::onConnectionPageClicked);
    connect(ui->pushButtonTablePage, &QPushButton::clicked, this, &tcpClient::onTablePageClicked);
    connect(pushButtonVisualizationPage, &QPushButton::clicked, this, &tcpClient::onVisualizationPageClicked);
    connect(pushButtonProjectGroupPage, &QPushButton::clicked, this, &tcpClient::onProjectGroupPageClicked);
    connect(pushButtonProductionInstructionComparePage, &QPushButton::clicked, this, &tcpClient::onProductionInstructionComparePageClicked);
    connect(ui->pushButtonVehicleBindingPage, &QPushButton::clicked, this, &tcpClient::onVehicleBindingPageClicked);

    // 连接按钮信号槽
    connect(ui->pushButtonConnect, &QPushButton::clicked, this, &tcpClient::onConnectClicked);
    connect(ui->pushButtonDisconnect, &QPushButton::clicked, this, &tcpClient::onDisconnectClicked);
    connect(ui->pushButtonSend, &QPushButton::clicked, this, &tcpClient::onSendClicked);
    connect(ui->pushButtonClear, &QPushButton::clicked, this, &tcpClient::onClearClicked);
    connect(ui->pushButtonSetPassword, &QPushButton::clicked, this, &tcpClient::onSetPasswordClicked);
    
    // 连接数据库配置按钮信号槽
    connect(ui->pushButtonSaveDbConfig, &QPushButton::clicked, this, &tcpClient::onSaveDatabaseConfigClicked);
    connect(ui->pushButtonTestDbConnection, &QPushButton::clicked, this, &tcpClient::onTestDatabaseConnectionClicked);
    
    // 在PLC连接设置区域添加保存按钮
    pushButtonSavePlcConfig = new QPushButton(ui->groupBoxConnection);
    pushButtonSavePlcConfig->setText("保存配置");
    pushButtonSavePlcConfig->setObjectName("pushButtonSavePlcConfig");
    ui->horizontalLayout->addWidget(pushButtonSavePlcConfig);
    connect(pushButtonSavePlcConfig, &QPushButton::clicked, this, &tcpClient::onSavePlcConnectionConfigClicked);
    
    // 创建服务端连接设置区域
    groupBoxServerConnection = new QGroupBox(ui->connectionPage);
    groupBoxServerConnection->setTitle("服务端连接设置");
    groupBoxServerConnection->setObjectName("groupBoxServerConnection");
    
    QHBoxLayout* serverConnectionLayout = new QHBoxLayout(groupBoxServerConnection);
    serverConnectionLayout->setObjectName("serverConnectionLayout");
    
    QLabel* labelServerIP = new QLabel(groupBoxServerConnection);
    labelServerIP->setText("服务器IP:");
    serverConnectionLayout->addWidget(labelServerIP);
    
    lineEditServerIP = new QLineEdit(groupBoxServerConnection);
    lineEditServerIP->setMinimumSize(120, 0);
    lineEditServerIP->setPlaceholderText("服务端IP地址");
    serverConnectionLayout->addWidget(lineEditServerIP);
    
    QLabel* labelServerPort = new QLabel(groupBoxServerConnection);
    labelServerPort->setText("端口:");
    serverConnectionLayout->addWidget(labelServerPort);
    
    lineEditServerPort = new QLineEdit(groupBoxServerConnection);
    lineEditServerPort->setMinimumSize(80, 0);
    lineEditServerPort->setPlaceholderText("端口号");
    serverConnectionLayout->addWidget(lineEditServerPort);
    
    pushButtonServerConnect = new QPushButton(groupBoxServerConnection);
    pushButtonServerConnect->setText("连接");
    pushButtonServerConnect->setObjectName("pushButtonServerConnect");
    serverConnectionLayout->addWidget(pushButtonServerConnect);
    
    pushButtonServerDisconnect = new QPushButton(groupBoxServerConnection);
    pushButtonServerDisconnect->setText("断开");
    pushButtonServerDisconnect->setObjectName("pushButtonServerDisconnect");
    pushButtonServerDisconnect->setEnabled(false);
    serverConnectionLayout->addWidget(pushButtonServerDisconnect);
    
    pushButtonSaveServerConfig = new QPushButton(groupBoxServerConnection);
    pushButtonSaveServerConfig->setText("保存配置");
    pushButtonSaveServerConfig->setObjectName("pushButtonSaveServerConfig");
    serverConnectionLayout->addWidget(pushButtonSaveServerConfig);
    
    // 创建服务端连接状态标签
    labelServerConnectionStatus = new QLabel(groupBoxServerConnection);
    labelServerConnectionStatus->setText("未连接");
    labelServerConnectionStatus->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    serverConnectionLayout->addWidget(labelServerConnectionStatus);
    
    QSpacerItem* serverSpacer = new QSpacerItem(40, 20, QSizePolicy::Policy::Expanding, QSizePolicy::Policy::Minimum);
    serverConnectionLayout->addItem(serverSpacer);
    
    // 将服务端连接设置插入到PLC连接设置之后
    ui->verticalLayout_2->insertWidget(1, groupBoxServerConnection);
    
    // 连接服务端连接配置按钮信号槽
    connect(pushButtonSaveServerConfig, &QPushButton::clicked, this, &tcpClient::onSaveServerConnectionConfigClicked);
    connect(pushButtonServerConnect, &QPushButton::clicked, this, &tcpClient::onServerConnectClicked);
    connect(pushButtonServerDisconnect, &QPushButton::clicked, this, &tcpClient::onServerDisconnectClicked);
    
    // 创建班次设置区域
    groupBoxShiftConfig = new QGroupBox(ui->connectionPage);
    groupBoxShiftConfig->setTitle("班次设置");
    groupBoxShiftConfig->setObjectName("groupBoxShiftConfig");
    
    QGridLayout* shiftConfigLayout = new QGridLayout(groupBoxShiftConfig);
    shiftConfigLayout->setObjectName("shiftConfigLayout");
    shiftConfigLayout->setSpacing(10);
    shiftConfigLayout->setContentsMargins(15, 15, 15, 15);
    
    // 白班设置
    QLabel* labelDayShift = new QLabel(groupBoxShiftConfig);
    labelDayShift->setText("白班:");
    labelDayShift->setStyleSheet("font-weight: bold;");
    shiftConfigLayout->addWidget(labelDayShift, 0, 0);
    
    QLabel* labelDayShiftStart = new QLabel(groupBoxShiftConfig);
    labelDayShiftStart->setText("开始时间:");
    shiftConfigLayout->addWidget(labelDayShiftStart, 0, 1);
    
    timeEditDayShiftStart = new QTimeEdit(groupBoxShiftConfig);
    timeEditDayShiftStart->setDisplayFormat("HH:mm");
    timeEditDayShiftStart->setTime(QTime(7, 15, 0)); // 默认7:15
    timeEditDayShiftStart->setMinimumSize(100, 0);
    shiftConfigLayout->addWidget(timeEditDayShiftStart, 0, 2);
    
    QLabel* labelDayShiftEnd = new QLabel(groupBoxShiftConfig);
    labelDayShiftEnd->setText("结束时间:");
    shiftConfigLayout->addWidget(labelDayShiftEnd, 0, 3);
    
    timeEditDayShiftEnd = new QTimeEdit(groupBoxShiftConfig);
    timeEditDayShiftEnd->setDisplayFormat("HH:mm");
    timeEditDayShiftEnd->setTime(QTime(17, 30, 0)); // 默认17:30
    timeEditDayShiftEnd->setMinimumSize(100, 0);
    shiftConfigLayout->addWidget(timeEditDayShiftEnd, 0, 4);
    
    // 夜班设置
    QLabel* labelNightShift = new QLabel(groupBoxShiftConfig);
    labelNightShift->setText("夜班:");
    labelNightShift->setStyleSheet("font-weight: bold;");
    shiftConfigLayout->addWidget(labelNightShift, 1, 0);
    
    QLabel* labelNightShiftStart = new QLabel(groupBoxShiftConfig);
    labelNightShiftStart->setText("开始时间:");
    shiftConfigLayout->addWidget(labelNightShiftStart, 1, 1);
    
    timeEditNightShiftStart = new QTimeEdit(groupBoxShiftConfig);
    timeEditNightShiftStart->setDisplayFormat("HH:mm");
    timeEditNightShiftStart->setTime(QTime(17, 30, 0)); // 默认17:30
    timeEditNightShiftStart->setMinimumSize(100, 0);
    shiftConfigLayout->addWidget(timeEditNightShiftStart, 1, 2);
    
    QLabel* labelNightShiftEnd = new QLabel(groupBoxShiftConfig);
    labelNightShiftEnd->setText("结束时间:");
    shiftConfigLayout->addWidget(labelNightShiftEnd, 1, 3);
    
    timeEditNightShiftEnd = new QTimeEdit(groupBoxShiftConfig);
    timeEditNightShiftEnd->setDisplayFormat("HH:mm");
    timeEditNightShiftEnd->setTime(QTime(7, 15, 0)); // 默认次日7:15
    timeEditNightShiftEnd->setMinimumSize(100, 0);
    shiftConfigLayout->addWidget(timeEditNightShiftEnd, 1, 4);
    
    // 保存按钮
    pushButtonSaveShiftConfig = new QPushButton(groupBoxShiftConfig);
    pushButtonSaveShiftConfig->setText("保存设置");
    pushButtonSaveShiftConfig->setObjectName("pushButtonSaveShiftConfig");
    shiftConfigLayout->addWidget(pushButtonSaveShiftConfig, 2, 0, 1, 5);

    // 异常弹窗提示开关
    checkBoxExceptionPopup = new QCheckBox(groupBoxShiftConfig);
    checkBoxExceptionPopup->setText("异常记录弹窗提示");
    checkBoxExceptionPopup->setChecked(m_enableExceptionPopup);
    shiftConfigLayout->addWidget(checkBoxExceptionPopup, 3, 0, 1, 5);

    checkBoxProductionInstructionDoubleClickEdit = new QCheckBox(groupBoxShiftConfig);
    checkBoxProductionInstructionDoubleClickEdit->setText(
        QStringLiteral("允许双击修改车型（生产指示对比页：上路途/工作区）"));
    checkBoxProductionInstructionDoubleClickEdit->setChecked(m_allowProductionInstructionDoubleClickEdit);
    shiftConfigLayout->addWidget(checkBoxProductionInstructionDoubleClickEdit, 4, 0, 1, 5);
    
    // 将班次设置插入到ED软件连接设置之后
    ui->verticalLayout_2->insertWidget(3, groupBoxShiftConfig);
    
    // 连接班次设置按钮信号槽
    connect(pushButtonSaveShiftConfig, &QPushButton::clicked, this, &tcpClient::onSaveShiftConfigClicked);
    connect(checkBoxExceptionPopup, &QCheckBox::toggled, this, &tcpClient::onExceptionPopupSwitchToggled);
    connect(checkBoxProductionInstructionDoubleClickEdit, &QCheckBox::toggled, this,
            &tcpClient::onProductionInstructionDoubleClickEditToggled);
    
    // 生产指示对比页区域名称设置（保存到数据库 connection_configs）
    groupBoxAreaNames = new QGroupBox(ui->connectionPage);
    groupBoxAreaNames->setTitle(QStringLiteral("生产指示对比页区域名称"));
    groupBoxAreaNames->setObjectName("groupBoxAreaNames");
    QGridLayout* areaNamesLayout = new QGridLayout(groupBoxAreaNames);
    areaNamesLayout->setContentsMargins(15, 15, 15, 15);
    areaNamesLayout->setSpacing(10);
    const QString areaCaptions[4] = {QStringLiteral("左上区域："), QStringLiteral("中上区域："),
                                     QStringLiteral("左下区域："), QStringLiteral("中下区域：")};
    for (int i = 0; i < 4; ++i) {
        QLabel* caption = new QLabel(areaCaptions[i], groupBoxAreaNames);
        m_areaNameEdits[i] = new QLineEdit(m_areaNames[i], groupBoxAreaNames);
        m_areaNameEdits[i]->setMaxLength(20);
        m_areaNameEdits[i]->setMinimumWidth(180);
        areaNamesLayout->addWidget(caption, i / 2, (i % 2) * 2);
        areaNamesLayout->addWidget(m_areaNameEdits[i], i / 2, (i % 2) * 2 + 1);
    }
    QPushButton* pushButtonSaveAreaNames = new QPushButton(QStringLiteral("保存名称"), groupBoxAreaNames);
    QPushButton* pushButtonResetAreaNames = new QPushButton(QStringLiteral("恢复默认"), groupBoxAreaNames);
    QHBoxLayout* areaNamesButtons = new QHBoxLayout();
    areaNamesButtons->addStretch();
    areaNamesButtons->addWidget(pushButtonResetAreaNames);
    areaNamesButtons->addWidget(pushButtonSaveAreaNames);
    areaNamesLayout->addLayout(areaNamesButtons, 2, 0, 1, 4);
    areaNamesLayout->setColumnStretch(1, 1);
    areaNamesLayout->setColumnStretch(3, 1);
    ui->verticalLayout_2->insertWidget(4, groupBoxAreaNames);
    connect(pushButtonSaveAreaNames, &QPushButton::clicked, this, &tcpClient::onSaveAreaNamesClicked);
    connect(pushButtonResetAreaNames, &QPushButton::clicked, this, &tcpClient::onResetAreaNamesClicked);

    // 加载数据库配置到界面
    loadDatabaseConfig();

    // 连接表格操作按钮信号槽
    connect(ui->pushButtonClearTable, &QPushButton::clicked, this, &tcpClient::onClearTableClicked);
    connect(ui->pushButtonDeleteTable, &QPushButton::clicked, this, &tcpClient::onDeleteTableClicked);
    connect(ui->pushButtonExportTable, &QPushButton::clicked, this, &tcpClient::onExportTableClicked);

    // 连接车型绑定表格操作按钮信号槽
    connect(ui->pushButtonAddVehicle, &QPushButton::clicked, this, &tcpClient::onAddVehicleClicked);
    connect(ui->pushButtonDeleteVehicle, &QPushButton::clicked, this, &tcpClient::onDeleteVehicleClicked);
    connect(ui->pushButtonClearVehicleTable, &QPushButton::clicked, this, &tcpClient::onClearVehicleTableClicked);
    connect(ui->pushButtonExportVehicleTable, &QPushButton::clicked, this, &tcpClient::onExportVehicleTableClicked);

    // 连接数据解析信号槽
    connect(this, &tcpClient::dataParsed, this, &tcpClient::onDataParsed);

    // 初始化按钮状态
    ui->pushButtonDisconnect->setEnabled(false);
    ui->pushButtonSend->setEnabled(false);
    ui->textEditSend->setEnabled(false);

    // 设置初始界面为数据表格界面
    ui->stackedWidget->setCurrentIndex(1);
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(true);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(false);

    // 显示并设置导出表格按钮
    if (ui->pushButtonExportTable) {
        ui->pushButtonExportTable->setVisible(true);
        ui->pushButtonExportTable->setText("导出数据");
    }
    
    // 设置清空表格按钮文本为"按日期删除"
    if (ui->pushButtonClearTable) {
        ui->pushButtonClearTable->setText("按日期删除");
    }
    
    // 隐藏上方状态标签
    ui->labelStatus->setVisible(false);
    // 右下角连接状态标签（3个TCP连接状态）
    // 创建水平布局容器，用于右对齐
    QHBoxLayout* statusLayout = new QHBoxLayout();
    statusLayout->setContentsMargins(0, 0, 0, 0);
    statusLayout->setSpacing(10);
    
    // 添加弹性空间，使标签靠右
    statusLayout->addStretch();
    
    // PLC连接状态标签
    labelConnectionStatus = new QLabel(this);
    labelConnectionStatus->setText("PLC: 未连接");
    labelConnectionStatus->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    labelConnectionStatus->setStyleSheet("QLabel { color: red; font-weight: bold; }");
    statusLayout->addWidget(labelConnectionStatus);
    
    // 服务端连接状态标签
    QLabel* labelServerStatus = new QLabel(this);
    labelServerStatus->setText("服务端: 未连接");
    labelServerStatus->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    labelServerStatus->setStyleSheet("QLabel { color: red; font-weight: bold; }");
    statusLayout->addWidget(labelServerStatus);
    m_labelServerStatus = labelServerStatus; // 保存引用
    
    // 浣跨敤Qt榛樿鏍峰紡`r`n    labelConnectionStatus->setStyleSheet("");
    // 将状态布局添加到主布局底部
    ui->verticalLayout->addLayout(statusLayout);

    // 应用现代化样式
    applyModernStyle();
}

/**
 * @brief 应用现代化样式
 */
void tcpClient::applyModernStyle()
{
    // 尝试从外部文件加载样式
    QFile styleFile("style.qss");
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        QString styleSheet = QLatin1String(styleFile.readAll());
        this->setStyleSheet(styleSheet);
        styleFile.close();
        // 延迟记录日志，确保UI已准备好
        QTimer::singleShot(100, this, [this]() {
            appendToLog("已从外部文件加载样式表");
        });
    } else {
        // 如果外部文件不存在，使用内置样式
        // 宸茬鐢ㄥ唴缃牱寮忥紝浣跨敤Qt榛樿鏍峰紡
        // applyBuiltinStyle();
        this->setStyleSheet("");

        // 鏄惧紡閲嶇疆鎵€鏈夋寜閽殑鏍峰紡
        if (ui) {
            ui->pushButtonConnectionPage->setStyleSheet("");
            ui->pushButtonTablePage->setStyleSheet("");
            pushButtonVisualizationPage->setStyleSheet("");
            ui->pushButtonVehicleBindingPage->setStyleSheet("");
            ui->pushButtonClearTable->setStyleSheet("");
            ui->pushButtonDeleteTable->setStyleSheet("");
            ui->pushButtonConnect->setStyleSheet("");
            ui->pushButtonDisconnect->setStyleSheet("");
        }

        // 寤惰繜璁板綍鏃ュ織
        QTimer::singleShot(100, this, [this]() {
            appendToLog("宸叉竻绌鸿嚜瀹氫箟鏍峰紡锛屼娇鐢≦t榛樿鏍峰紡");
        });

    }
}
void tcpClient::applyBuiltinStyle()
{
    // 主窗口样式
    QString mainWindowStyle = R"(
        QWidget {
            font-family: 'Microsoft YaHei', 'Segoe UI', Arial, sans-serif;
            font-size: 9pt;
            background-color: #f5f5f5;
        }

        QGroupBox {
            font-weight: bold;
            border: 2px solid #d0d0d0;
            border-radius: 8px;
            margin-top: 10px;
            padding-top: 10px;
            background-color: white;
        }

        QGroupBox::title {
            subcontrol-origin: margin;
            left: 10px;
            padding: 0 8px 0 8px;
            color: #2c3e50;
            background-color: white;
        }
    )";

    // 按钮样式
    QString buttonStyle = R"(
        QPushButton {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #3498db, stop: 1 #2980b9);
            border: none;
            color: white;
            padding: 8px 16px;
            border-radius: 6px;
            font-weight: bold;
            min-height: 20px;
        }

        QPushButton:hover {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #5dade2, stop: 1 #3498db);
        }

        QPushButton:pressed {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #2980b9, stop: 1 #21618c);
        }

        QPushButton:disabled {
            background: #bdc3c7;
            color: #7f8c8d;
        }
    )";

    // 连接按钮特殊样式
    QString connectButtonStyle = R"(
        QPushButton#pushButtonConnect {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #27ae60, stop: 1 #229954);
        }

        QPushButton#pushButtonConnect:hover {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #58d68d, stop: 1 #27ae60);
        }

        QPushButton#pushButtonDisconnect {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #e74c3c, stop: 1 #c0392b);
        }

        QPushButton#pushButtonDisconnect:hover {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #ec7063, stop: 1 #e74c3c);
        }
    )";

    // 危险操作按钮样式
    QString dangerButtonStyle = R"(
        QPushButton#pushButtonClearTable,
        QPushButton#pushButtonDeleteTable,
        QPushButton#pushButtonClearVehicleTable,
        QPushButton#pushButtonDeleteVehicle {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #e74c3c, stop: 1 #c0392b);
        }

        QPushButton#pushButtonClearTable:hover,
        QPushButton#pushButtonDeleteTable:hover,
        QPushButton#pushButtonClearVehicleTable:hover,
        QPushButton#pushButtonDeleteVehicle:hover {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #ec7063, stop: 1 #e74c3c);
        }
    )";

    // 导航按钮样式
    QString navButtonStyle = R"(
        QPushButton#pushButtonConnectionPage,
        QPushButton#pushButtonTablePage,
        QPushButton#pushButtonVisualizationPage,
        QPushButton#pushButtonVehicleBindingPage,
        QPushButton#pushButtonProductionInstructionComparePage {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #34495e, stop: 1 #2c3e50);
            border: none;
            color: white;
            padding: 10px 20px;
            border-radius: 6px;
            font-weight: bold;
            min-height: 25px;
        }

        QPushButton#pushButtonConnectionPage:hover,
        QPushButton#pushButtonTablePage:hover,
        QPushButton#pushButtonVisualizationPage:hover,
        QPushButton#pushButtonProjectGroupPage:hover,
        QPushButton#pushButtonAssemblyIndicatorPage:hover,
        QPushButton#pushButtonProductionInstructionComparePage:hover,
        QPushButton#pushButtonVehicleBindingPage:hover {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #5d6d7e, stop: 1 #34495e);
        }

        QPushButton#pushButtonConnectionPage:checked,
        QPushButton#pushButtonTablePage:checked,
        QPushButton#pushButtonVisualizationPage:checked,
        QPushButton#pushButtonProjectGroupPage:checked,
        QPushButton#pushButtonAssemblyIndicatorPage:checked,
        QPushButton#pushButtonProductionInstructionComparePage:checked,
        QPushButton#pushButtonVehicleBindingPage:checked {
            background: qlineargradient(x1: 0, y1: 0, x2: 0, y2: 1,
                                      stop: 0 #3498db, stop: 1 #2980b9);
            border: 2px solid #2980b9;
        }
    )";

    // 输入框样式
    QString inputStyle = R"(
        QLineEdit, QTextEdit {
            border: 2px solid #bdc3c7;
            border-radius: 6px;
            padding: 6px;
            background-color: white;
            selection-background-color: #3498db;
        }

        QLineEdit:focus, QTextEdit:focus {
            border-color: #3498db;
            outline: none;
        }

        QLineEdit:hover, QTextEdit:hover {
            border-color: #95a5a6;
        }
    )";

    // 表格样式
    QString tableStyle = R"(
        QTableWidget {
            background-color: white;
            alternate-background-color: #f8f9fa;
            gridline-color: #dee2e6;
            border: 1px solid #dee2e6;
            border-radius: 6px;
            selection-background-color: #3498db;
            selection-color: white;
        }

        QTableWidget::item {
            padding: 8px;
            border-bottom: 1px solid #dee2e6;
        }

        QTableWidget::item:selected {
            background-color: #3498db;
            color: white;
        }

        QHeaderView::section {
            background-color: #34495e;
            color: white;
            padding: 10px;
            border: none;
            font-weight: bold;
        }

        QHeaderView::section:hover {
            background-color: #5d6d7e;
        }
    )";

    // 状态标签样式
    QString statusStyle = R"(
        QLabel#labelConnectionStatus {
            padding: 8px 12px;
            border-radius: 6px;
            font-weight: bold;
            font-size: 10pt;
        }
    )";

    // 组合所有样式
    QString completeStyle = mainWindowStyle + buttonStyle + connectButtonStyle +
                            dangerButtonStyle + navButtonStyle + inputStyle +
                            tableStyle + statusStyle;

    // 应用样式
    this->setStyleSheet(completeStyle);
}

/**
 * @brief 初始化表格
 */
void tcpClient::setupTable()
{
    // 设置表格列数和标题
    ui->tableWidget->setColumnCount(6);
    QStringList headers;
    headers << "滑槽号" << "送入送出状态" << "车型代码" << "车型名称" << "数量（件）" << "时间";
    ui->tableWidget->setHorizontalHeaderLabels(headers);

    // 设置表格属性
    ui->tableWidget->setAlternatingRowColors(true);
    ui->tableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableWidget->setSortingEnabled(false); // 禁用排序，改为筛选功能

    // 设置表格为只读模式，防止用户修改数据
    ui->tableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);

    // 设置列宽 - 优化各列宽度分配
    // 滑槽号 - 固定宽度，内容较短
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    ui->tableWidget->setColumnWidth(0, 80);

    // 送入送出状态 - 固定宽度，内容固定
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    ui->tableWidget->setColumnWidth(1, 120);

    // 车型代码 - 固定宽度，内容较短
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    ui->tableWidget->setColumnWidth(2, 100);

    // 车型名称 - 固定宽度，内容较短
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    ui->tableWidget->setColumnWidth(3, 120);

    // 数量（件） - 固定宽度，内容较短
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Fixed);
    ui->tableWidget->setColumnWidth(4, 100);

    // 时间 - 自适应宽度，确保完整显示
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);

    // 设置表格最小宽度，确保时间列有足够空间
    ui->tableWidget->setMinimumWidth(700);

    // 连接表头点击信号，实现筛选功能
    connect(ui->tableWidget->horizontalHeader(), &QHeaderView::sectionClicked, this, &tcpClient::onTableHeaderClicked);
    
    // 延迟记录列宽设置到日志，确保UI已准备好
    QTimer::singleShot(200, this, [this]() {
        appendToLog("数据表格列宽设置完成：滑槽号(80px), 状态(120px), 代码(100px), 名称(120px), 数量(100px), 时间(自适应)");
        appendToLog("数据表格已设置为只读模式，防止数据被误修改");
        appendToLog("点击表头可进行筛选操作");
    });

/* SUMMARY_BLOCK_REMOVED */
    if (false) {
    QGroupBox *summaryGroup = new QGroupBox(QStringLiteral("车型汇总"), ui->tablePage);
    summaryGroup->setMaximumHeight(320);
    QVBoxLayout *summaryLayout = new QVBoxLayout(summaryGroup);
    QHBoxLayout *summaryFilterLayout = new QHBoxLayout();
    summaryFilterLayout->addWidget(new QLabel(QStringLiteral("类型："), summaryGroup));
    QComboBox *summaryStatus = new QComboBox(summaryGroup);
    summaryStatus->addItem(QStringLiteral("实托盘搬出"), QStringLiteral("实托盘搬出"));
    summaryStatus->addItem(QStringLiteral("空托盘搬入"), QStringLiteral("空托盘搬入"));
    summaryFilterLayout->addWidget(summaryStatus);
    summaryFilterLayout->addWidget(new QLabel(QStringLiteral("从："), summaryGroup));
    QDateEdit *summaryStart = new QDateEdit(QDate::currentDate(), summaryGroup);
    summaryStart->setCalendarPopup(true);
    summaryFilterLayout->addWidget(summaryStart);
    summaryFilterLayout->addWidget(new QLabel(QStringLiteral("到："), summaryGroup));
    QDateEdit *summaryEnd = new QDateEdit(QDate::currentDate(), summaryGroup);
    summaryEnd->setCalendarPopup(true);
    summaryFilterLayout->addWidget(summaryEnd);
    QPushButton *summaryToday = new QPushButton(QStringLiteral("今天"), summaryGroup);
    QPushButton *summaryYesterday = new QPushButton(QStringLiteral("昨天"), summaryGroup);
    QPushButton *summaryWeek = new QPushButton(QStringLiteral("近7天"), summaryGroup);
    QPushButton *summaryMonth = new QPushButton(QStringLiteral("近30天"), summaryGroup);
    QPushButton *summaryThisMonth = new QPushButton(QStringLiteral("本月"), summaryGroup);
    for (QPushButton *button : {summaryToday, summaryYesterday, summaryWeek, summaryMonth, summaryThisMonth}) {
        summaryFilterLayout->addWidget(button);
    }
    QPushButton *summaryQuery = new QPushButton(QStringLiteral("查询"), summaryGroup);
    summaryFilterLayout->addWidget(summaryQuery);
    summaryLayout->addLayout(summaryFilterLayout);

    QTableWidget *summaryTable = new QTableWidget(summaryGroup);
    summaryTable->setColumnCount(2);
    summaryTable->setHorizontalHeaderLabels(QStringList() << QStringLiteral("车型") << QStringLiteral("数量"));
    summaryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    summaryTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    summaryTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    summaryTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    summaryTable->setMinimumHeight(150);
    summaryLayout->addWidget(summaryTable);
    QLabel *summaryTotal = new QLabel(summaryGroup);
    summaryTotal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    summaryLayout->addWidget(summaryTotal);
    ui->verticalLayout_5->addWidget(summaryGroup);

    const auto refreshSummary = [=]() {
        summaryTable->setRowCount(0);
        const QDate startDate = summaryStart->date();
        const QDate endDate = summaryEnd->date();
        if (startDate > endDate) {
            summaryTotal->setText(QStringLiteral("开始日期不能晚于结束日期"));
            return;
        }
        QSqlDatabase db = QSqlDatabase::database();
        if (!db.isOpen()) {
            summaryTotal->setText(QStringLiteral("数据库未打开"));
            return;
        }
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT model_name, COUNT(*) FROM data_records "
            "WHERE status = ? AND time >= ? AND time < ? "
            "GROUP BY model_name ORDER BY COUNT(*) DESC, model_name ASC"));
        query.addBindValue(summaryStatus->currentData().toString());
        query.addBindValue(startDate.toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral(" 00:00:00"));
        query.addBindValue(endDate.addDays(1).toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral(" 00:00:00"));
        if (!query.exec()) {
            summaryTotal->setText(QStringLiteral("查询失败：%1").arg(query.lastError().text()));
            return;
        }
        int total = 0;
        while (query.next()) {
            const QString model = query.value(0).toString().trimmed();
            if (model.isEmpty()) {
                continue;
            }
            const int count = query.value(1).toInt();
            const int row = summaryTable->rowCount();
            summaryTable->insertRow(row);
            summaryTable->setItem(row, 0, new QTableWidgetItem(model));
            summaryTable->setItem(row, 1, new QTableWidgetItem(QString::number(count)));
            total += count;
        }
        summaryTotal->setText(QStringLiteral("合计：%1 条记录").arg(total));
    };
    const auto setSummaryRange = [=](const QDate &start, const QDate &end) {
        summaryStart->setDate(start);
        summaryEnd->setDate(end);
        refreshSummary();
    };
    connect(summaryToday, &QPushButton::clicked, this, [=]() { setSummaryRange(QDate::currentDate(), QDate::currentDate()); });
    connect(summaryYesterday, &QPushButton::clicked, this, [=]() {
        const QDate date = QDate::currentDate().addDays(-1);
        setSummaryRange(date, date);
    });
    connect(summaryWeek, &QPushButton::clicked, this, [=]() { setSummaryRange(QDate::currentDate().addDays(-6), QDate::currentDate()); });
    connect(summaryMonth, &QPushButton::clicked, this, [=]() { setSummaryRange(QDate::currentDate().addDays(-29), QDate::currentDate()); });
    connect(summaryThisMonth, &QPushButton::clicked, this, [=]() {
        const QDate today = QDate::currentDate();
        setSummaryRange(QDate(today.year(), today.month(), 1), today);
    });
    connect(summaryQuery, &QPushButton::clicked, this, refreshSummary);
    connect(summaryStatus, qOverload<int>(&QComboBox::currentIndexChanged), this, refreshSummary);
    refreshSummary();
    QTimer::singleShot(1000, summaryQuery, [summaryQuery]() { summaryQuery->click(); });
    }
}

/**
 * @brief 初始化车型绑定表格
 */
void tcpClient::setupVehicleBindingTable()
{
    // 车型绑定由服务端下发，界面仅展示，隐藏手工维护区域
    if (ui->groupBoxVehicleBindingInput) {
        ui->groupBoxVehicleBindingInput->setVisible(false);
    }
    if (ui->pushButtonDeleteVehicle) {
        ui->pushButtonDeleteVehicle->setVisible(false);
    }
    if (ui->pushButtonClearVehicleTable) {
        ui->pushButtonClearVehicleTable->setVisible(false);
    }
    if (ui->horizontalLayout_9) {
        ui->horizontalLayout_9->setContentsMargins(0, 0, 0, 0);
        ui->horizontalLayout_9->setSpacing(0);
    }

    // 设置表格列数和标题（序号、装配编号、车型代码、车型名称、数量、当前托数）
    ui->tableWidgetVehicleBinding->setColumnCount(6);
    QStringList headers;
    headers << "序号" << "装配编号" << "车型代码" << "车型名称" << "数量" << "当前托数";
    ui->tableWidgetVehicleBinding->setHorizontalHeaderLabels(headers);

    // 设置表格属性
    ui->tableWidgetVehicleBinding->setAlternatingRowColors(true);
    ui->tableWidgetVehicleBinding->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableWidgetVehicleBinding->setSortingEnabled(true);

    // 只读展示，数据由服务端同步
    ui->tableWidgetVehicleBinding->setEditTriggers(QAbstractItemView::NoEditTriggers);

    // 序号固定宽度，其余列自适应
    ui->tableWidgetVehicleBinding->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    ui->tableWidgetVehicleBinding->setColumnWidth(0, 60);
    for (int i = 1; i < 6; ++i) {
        ui->tableWidgetVehicleBinding->horizontalHeader()->setSectionResizeMode(i, QHeaderView::Stretch);
    }
}

/**
 * @brief 初始化生产指示对比界面（左/中各为上路途区+下工作区，右：报错记录）
 */
void tcpClient::setupProductionInstructionComparePage()
{
    productionInstructionComparePage = new QWidget();
    productionInstructionComparePage->setObjectName(QStringLiteral("productionInstructionComparePage"));

    QHBoxLayout *mainLayout = new QHBoxLayout(productionInstructionComparePage);
    mainLayout->setSpacing(12);
    mainLayout->setContentsMargins(15, 15, 15, 15);

    const int kWorkRowCount = tcpClient::kProductionInstructionRowCount;
    const int kInTransitRows = ProductionInstructionColumn::kInTransitRowCount;

    auto configureTableRows = [](QTableWidget *table) {
        if (!table) {
            return;
        }
        table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        table->verticalHeader()->setDefaultSectionSize(28);
    };

    auto makeSeqItem = [](int row) {
        QTableWidgetItem *seqItem = new QTableWidgetItem(QString::number(row + 1));
        seqItem->setTextAlignment(Qt::AlignCenter);
        seqItem->setFlags(seqItem->flags() & ~Qt::ItemIsEditable);
        return seqItem;
    };

    auto initInTransitTable = [kInTransitRows, makeSeqItem, configureTableRows](QTableWidget **outTable,
                                                                               QWidget *parent,
                                                                               bool withMappingAndLine) {
        *outTable = new QTableWidget(parent);
        (*outTable)->setColumnCount(withMappingAndLine ? 6 : 4);
        (*outTable)->setRowCount(kInTransitRows);
        if (withMappingAndLine) {
            // TEMP_TEST：表头标明含代码，测试结束后改回「车型1/2/3」。
            (*outTable)->setHorizontalHeaderLabels(
                QStringList() << QStringLiteral("序号") << QStringLiteral("映射") << QStringLiteral("产线")
                              << QStringLiteral("车型1\n代码") << QStringLiteral("车型2\n代码")
                              << QStringLiteral("车型3\n代码"));
        } else {
            (*outTable)->setHorizontalHeaderLabels(
                QStringList() << QStringLiteral("序号") << QStringLiteral("车型1\n代码")
                              << QStringLiteral("车型2\n代码") << QStringLiteral("车型3\n代码"));
        }
        (*outTable)->verticalHeader()->setVisible(false);
        (*outTable)->setAlternatingRowColors(false);
        (*outTable)->setEditTriggers(QAbstractItemView::NoEditTriggers);
        (*outTable)->setSelectionMode(QAbstractItemView::NoSelection);
        (*outTable)->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(0, 50);
        if (withMappingAndLine) {
            (*outTable)->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
            (*outTable)->setColumnWidth(1, 50);
            (*outTable)->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
            (*outTable)->setColumnWidth(2, 50);
            for (int col = ProductionInstructionColumn::kPlcInTransitVehicleFirst;
                 col <= ProductionInstructionColumn::kPlcInTransitVehicleLast; ++col) {
                (*outTable)->horizontalHeader()->setSectionResizeMode(col, QHeaderView::Stretch);
            }
        } else {
            for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
                 col <= ProductionInstructionColumn::kInTransitVehicleLast; ++col) {
                (*outTable)->horizontalHeader()->setSectionResizeMode(col, QHeaderView::Stretch);
            }
        }
        configureTableRows(*outTable);
        // TEMP_TEST：显示车型代码时行高加大，避免两行文字被裁切。
        const int inTransitRowHeight = ProductionInstructionColumn::kTempShowInTransitModelCode ? 40 : 28;
        (*outTable)->setFixedHeight(inTransitRowHeight * kInTransitRows + 36);
        (*outTable)->verticalHeader()->setDefaultSectionSize(inTransitRowHeight);
        (*outTable)->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        for (int row = 0; row < kInTransitRows; ++row) {
            (*outTable)->setItem(row, 0, makeSeqItem(row));
            for (int c = 1; c < (*outTable)->columnCount(); ++c) {
                QTableWidgetItem *item = new QTableWidgetItem(QString());
                item->setTextAlignment(Qt::AlignCenter);
                (*outTable)->setItem(row, c, item);
            }
        }
    };

    auto initWorkVehicleTable = [kWorkRowCount, makeSeqItem, configureTableRows](QTableWidget **outTable,
                                                                                QWidget *parent,
                                                                                bool withConfirm) {
        *outTable = new QTableWidget(parent);
        (*outTable)->setColumnCount(withConfirm ? 6 : 5);
        (*outTable)->setRowCount(kWorkRowCount);
        QStringList headers;
        headers << QStringLiteral("序号") << QStringLiteral("产线") << QStringLiteral("车型1")
                << QStringLiteral("车型2") << QStringLiteral("车型3");
        if (withConfirm) {
            headers << QStringLiteral("确认");
        }
        (*outTable)->setHorizontalHeaderLabels(headers);
        (*outTable)->verticalHeader()->setVisible(false);
        (*outTable)->setAlternatingRowColors(true);
        (*outTable)->setEditTriggers(QAbstractItemView::NoEditTriggers);
        (*outTable)->setSelectionMode(QAbstractItemView::NoSelection);
        (*outTable)->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(0, 50);
        (*outTable)->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(1, 50);
        (*outTable)->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        (*outTable)->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        (*outTable)->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
        if (withConfirm) {
            (*outTable)->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
            (*outTable)->setColumnWidth(5, 80);
        }
        configureTableRows(*outTable);
        (*outTable)->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        for (int row = 0; row < kWorkRowCount; ++row) {
            (*outTable)->setItem(row, 0, makeSeqItem(row));
            for (int c = ProductionInstructionColumn::kProductionLine;
                 c <= ProductionInstructionColumn::kVehicleLast;
                 ++c) {
                QTableWidgetItem *item = new QTableWidgetItem(QString());
                item->setTextAlignment(Qt::AlignCenter);
                (*outTable)->setItem(row, c, item);
            }
        }
    };

    auto initPlcWorkVehicleTable = [kWorkRowCount, makeSeqItem, configureTableRows](QTableWidget **outTable,
                                                                                   QWidget *parent) {
        *outTable = new QTableWidget(parent);
        (*outTable)->setColumnCount(6);
        (*outTable)->setRowCount(kWorkRowCount);
        (*outTable)->setHorizontalHeaderLabels(
            QStringList() << QStringLiteral("序号") << QStringLiteral("映射") << QStringLiteral("产线")
                          << QStringLiteral("车型1") << QStringLiteral("车型2") << QStringLiteral("车型3"));
        (*outTable)->verticalHeader()->setVisible(false);
        (*outTable)->setAlternatingRowColors(true);
        (*outTable)->setEditTriggers(QAbstractItemView::NoEditTriggers);
        (*outTable)->setSelectionMode(QAbstractItemView::NoSelection);
        (*outTable)->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(0, 50);
        (*outTable)->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(1, 50);
        (*outTable)->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
        (*outTable)->setColumnWidth(2, 50);
        (*outTable)->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        (*outTable)->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
        (*outTable)->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
        configureTableRows(*outTable);
        (*outTable)->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        for (int row = 0; row < kWorkRowCount; ++row) {
            (*outTable)->setItem(row, 0, makeSeqItem(row));
            for (int c = ProductionInstructionColumn::kPlcMapping;
                 c <= ProductionInstructionColumn::kPlcVehicleLast;
                 ++c) {
                QTableWidgetItem *item = new QTableWidgetItem(QString());
                item->setTextAlignment(Qt::AlignCenter);
                (*outTable)->setItem(row, c, item);
            }
        }
    };

    // —— 左侧：路上区 + 生产指示发送 ——
    QGroupBox *serverGroup = new QGroupBox(QStringLiteral("生产指示（服务端）"), productionInstructionComparePage);
    QVBoxLayout *serverLayout = new QVBoxLayout(serverGroup);
    serverLayout->setSpacing(8);

    QHBoxLayout *serverInTransitHeader = new QHBoxLayout();
    QLabel *serverInTransitLabel = new QLabel(m_areaNames[0], serverGroup);
    m_areaNameLabels[0] = serverInTransitLabel;
    serverInTransitLabel->setStyleSheet(QStringLiteral("font-weight: bold; color: #1565C0;"));
    QPushButton *serverInTransitClearButton = new QPushButton(QStringLiteral("清空车型"), serverGroup);
    serverInTransitClearButton->setMinimumHeight(28);
    serverInTransitHeader->addWidget(serverInTransitLabel);
    serverInTransitHeader->addStretch();
    serverInTransitHeader->addWidget(serverInTransitClearButton);
    serverLayout->addLayout(serverInTransitHeader);
    initInTransitTable(&m_productionInstructionServerInTransitTable, serverGroup, false);
    serverLayout->addWidget(m_productionInstructionServerInTransitTable, 0);
    connect(m_productionInstructionServerInTransitTable, &QTableWidget::cellDoubleClicked, this,
            &tcpClient::onProductionInstructionServerInTransitCellDoubleClicked);
    connect(serverInTransitClearButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionServerInTransitClearClicked);

    QHBoxLayout *serverWorkHeader = new QHBoxLayout();
    QLabel *serverWorkLabel = new QLabel(m_areaNames[2], serverGroup);
    m_areaNameLabels[2] = serverWorkLabel;
    serverWorkLabel->setStyleSheet(QStringLiteral("font-weight: bold;"));
    QPushButton *serverWorkClearButton = new QPushButton(QStringLiteral("一键清空"), serverGroup);
    serverWorkClearButton->setMinimumHeight(28);
    serverWorkHeader->addWidget(serverWorkLabel);
    serverWorkHeader->addStretch();
    serverWorkHeader->addWidget(serverWorkClearButton);
    serverLayout->addLayout(serverWorkHeader);
    QPushButton *serverSaveToHistoryButton =
        new QPushButton(QStringLiteral("保存到历史"), serverGroup);
    serverSaveToHistoryButton->setMinimumHeight(32);
    serverLayout->addWidget(serverSaveToHistoryButton);
    initWorkVehicleTable(&m_productionInstructionServerTable, serverGroup, true);
    updateProductionInstructionServerConfirmButtons();
    connect(m_productionInstructionServerTable, &QTableWidget::cellDoubleClicked, this,
            &tcpClient::onProductionInstructionServerCellDoubleClicked);
    connect(serverSaveToHistoryButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionServerSaveToHistoryClicked);
    connect(serverWorkClearButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionServerWorkClearClicked);
    serverLayout->addWidget(m_productionInstructionServerTable, 1);

    // —— 中间：空托盘返回 + 空托盘工作区 ——
    QGroupBox *plcGroup = new QGroupBox(QStringLiteral("车型对比（PLC）"), productionInstructionComparePage);
    QVBoxLayout *plcLayout = new QVBoxLayout(plcGroup);
    plcLayout->setSpacing(8);

    QHBoxLayout *plcInTransitHeader = new QHBoxLayout();
    QLabel *plcInTransitLabel = new QLabel(m_areaNames[1], plcGroup);
    m_areaNameLabels[1] = plcInTransitLabel;
    plcInTransitLabel->setStyleSheet(QStringLiteral("font-weight: bold; color: #1565C0;"));
    QPushButton *plcInTransitClearButton = new QPushButton(QStringLiteral("清空车型"), plcGroup);
    plcInTransitClearButton->setMinimumHeight(28);
    plcInTransitHeader->addWidget(plcInTransitLabel);
    plcInTransitHeader->addStretch();
    plcInTransitHeader->addWidget(plcInTransitClearButton);
    plcLayout->addLayout(plcInTransitHeader);
    initInTransitTable(&m_productionInstructionPlcInTransitTable, plcGroup, true);
    plcLayout->addWidget(m_productionInstructionPlcInTransitTable, 0);
    connect(m_productionInstructionPlcInTransitTable, &QTableWidget::cellDoubleClicked, this,
            &tcpClient::onProductionInstructionPlcInTransitCellDoubleClicked);
    connect(plcInTransitClearButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionPlcInTransitClearClicked);

    QHBoxLayout *plcWorkHeader = new QHBoxLayout();
    QLabel *plcWorkLabel = new QLabel(m_areaNames[3], plcGroup);
    m_areaNameLabels[3] = plcWorkLabel;
    plcWorkLabel->setStyleSheet(QStringLiteral("font-weight: bold;"));
    QLabel *plcCompareStateLabel = new QLabel(QStringLiteral("状态：自动运行"), plcGroup);
    plcCompareStateLabel->setStyleSheet(QStringLiteral("color: #2E7D32;"));
    QPushButton *plcPauseButton = new QPushButton(QStringLiteral("暂停对比"), plcGroup);
    QPushButton *plcExceptionButton = new QPushButton(QStringLiteral("异常处理"), plcGroup);
    QPushButton *plcWorkClearButton = new QPushButton(QStringLiteral("一键清空"), plcGroup);
    plcPauseButton->setMinimumHeight(32);
    plcExceptionButton->setMinimumHeight(32);
    plcWorkClearButton->setMinimumHeight(28);
    // 异常处理窗口用于随时查看异常/暂存报文，不依赖当前是否存在活动异常行。
    plcExceptionButton->setEnabled(true);
    m_productionInstructionPlcPauseButton = plcPauseButton;
    m_productionInstructionPlcExceptionButton = plcExceptionButton;
    m_productionInstructionPlcCompareStateLabel = plcCompareStateLabel;
    plcWorkHeader->addWidget(plcWorkLabel);
    plcWorkHeader->addStretch();
    plcWorkHeader->addWidget(plcWorkClearButton);
    plcLayout->addLayout(plcWorkHeader);
    QHBoxLayout *plcExceptionHeader = new QHBoxLayout();
    // 状态显示在车型对比标题下一行（左侧），按钮靠右
    plcExceptionHeader->addWidget(plcCompareStateLabel);
    plcExceptionHeader->addStretch();
    plcExceptionHeader->addWidget(plcPauseButton);
    plcExceptionHeader->addWidget(plcExceptionButton);
    plcLayout->addLayout(plcExceptionHeader);
    initPlcWorkVehicleTable(&m_productionInstructionPlcTable, plcGroup);
    connect(m_productionInstructionPlcTable, &QTableWidget::cellDoubleClicked, this,
            &tcpClient::onProductionInstructionPlcCellDoubleClicked);
    connect(plcPauseButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionPlcPauseClicked);
    connect(plcExceptionButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionPlcExceptionClicked);
    connect(plcWorkClearButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionPlcWorkClearClicked);
    plcLayout->addWidget(m_productionInstructionPlcTable, 1);

    refreshProductionInstructionInTransitRowStatuses();

    QGroupBox *errorGroup = new QGroupBox(QStringLiteral("报错记录"), productionInstructionComparePage);
    QVBoxLayout *errorLayout = new QVBoxLayout(errorGroup);
    QPushButton *errorSaveToHistoryButton = new QPushButton(QStringLiteral("保存到历史"), errorGroup);
    errorSaveToHistoryButton->setMinimumHeight(32);
    errorLayout->addWidget(errorSaveToHistoryButton);
    m_productionInstructionErrorTable = new QTableWidget(errorGroup);
    m_productionInstructionErrorTable->setColumnCount(3);
    m_productionInstructionErrorTable->setHorizontalHeaderLabels(
        QStringList() << QStringLiteral("序号") << QStringLiteral("时间") << QStringLiteral("报错信息"));
    m_productionInstructionErrorTable->setAlternatingRowColors(true);
    m_productionInstructionErrorTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_productionInstructionErrorTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_productionInstructionErrorTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_productionInstructionErrorTable->setColumnWidth(0, 50);
    m_productionInstructionErrorTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_productionInstructionErrorTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_productionInstructionErrorTable->setRowCount(0);
    connect(errorSaveToHistoryButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionErrorsSaveToHistoryClicked);
    errorLayout->addWidget(m_productionInstructionErrorTable, 1);

    QGroupBox *dataRecordGroup = new QGroupBox(QStringLiteral("数据记录"), productionInstructionComparePage);
    QHBoxLayout *dataRecordLayout = new QHBoxLayout(dataRecordGroup);
    QPushButton *historyRecordButton = new QPushButton(QStringLiteral("历史记录"), dataRecordGroup);
    QPushButton *realtimeRecordButton = new QPushButton(QStringLiteral("实时记录"), dataRecordGroup);
    historyRecordButton->setMinimumHeight(36);
    realtimeRecordButton->setMinimumHeight(36);
    dataRecordLayout->addWidget(historyRecordButton);
    dataRecordLayout->addWidget(realtimeRecordButton);

    QWidget *rightColumn = new QWidget(productionInstructionComparePage);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightColumn);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(8);
    rightLayout->addWidget(errorGroup, 1);
    rightLayout->addWidget(dataRecordGroup);

    connect(historyRecordButton, &QPushButton::clicked, this, &tcpClient::onProductionInstructionHistoryRecordClicked);
    connect(realtimeRecordButton, &QPushButton::clicked, this, &tcpClient::onProductionInstructionRealtimeRecordClicked);

    mainLayout->addWidget(serverGroup, 1);
    mainLayout->addWidget(plcGroup, 1);
    mainLayout->addWidget(rightColumn, 1);
}

void tcpClient::updateProductionInstructionServerConfirmButtons()
{
    if (!m_productionInstructionServerTable) {
        return;
    }
    const int confirmCol = ProductionInstructionColumn::kServerConfirm;
    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        if (m_productionInstructionServerTable->cellWidget(row, confirmCol)) {
            continue;
        }
        QPushButton *confirmBtn = new QPushButton(QStringLiteral("确认"), m_productionInstructionServerTable);
        confirmBtn->setMinimumHeight(28);
        connect(confirmBtn, &QPushButton::clicked, this, [this, row]() {
            onProductionInstructionServerRowConfirmed(row);
        });
        m_productionInstructionServerTable->setCellWidget(row, confirmCol, confirmBtn);
    }
    refreshProductionInstructionServerRowStatuses();
}

void tcpClient::refreshProductionInstructionServerConfirmButtonBindings()
{
    if (!m_productionInstructionServerTable) {
        return;
    }

    const int confirmCol = ProductionInstructionColumn::kServerConfirm;
    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        QPushButton *confirmBtn = qobject_cast<QPushButton *>(
            m_productionInstructionServerTable->cellWidget(row, confirmCol));
        if (!confirmBtn) {
            continue;
        }
        confirmBtn->disconnect();
        connect(confirmBtn, &QPushButton::clicked, this, [this, row]() {
            onProductionInstructionServerRowConfirmed(row);
        });
    }
}

void tcpClient::shiftProductionInstructionServerRowsUp(int fromRow)
{
    if (!m_productionInstructionServerTable || fromRow < ProductionInstructionColumn::kDataStartRow) {
        return;
    }

    const int rowCount = m_productionInstructionServerTable->rowCount();
    if (fromRow >= rowCount) {
        return;
    }

    auto copyServerRowCells = [this](int srcRow, int dstRow) {
        for (int col = ProductionInstructionColumn::kProductionLine; col <= ProductionInstructionColumn::kVehicleLast;
             ++col) {
            QTableWidgetItem *srcItem = m_productionInstructionServerTable->item(srcRow, col);
            const QString text = srcItem ? srcItem->text().trimmed() : QString();

            QTableWidgetItem *dstItem = m_productionInstructionServerTable->item(dstRow, col);
            if (!dstItem) {
                dstItem = new QTableWidgetItem();
                dstItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionServerTable->setItem(dstRow, col, dstItem);
            }
            dstItem->setText(text);
        }
    };

    for (int row = fromRow; row < rowCount - 1; ++row) {
        copyServerRowCells(row + 1, row);
    }
    clearProductionInstructionServerRow(rowCount - 1);

    QSet<int> newConfirmedRows;
    for (int row : m_productionInstructionServerConfirmedRows) {
        if (row < fromRow) {
            newConfirmedRows.insert(row);
        } else if (row > fromRow) {
            newConfirmedRows.insert(row - 1);
        }
    }
    m_productionInstructionServerConfirmedRows = newConfirmedRows;

    QMap<int, QString> newRowTimes;
    for (auto it = m_productionInstructionServerRowTimes.constBegin();
         it != m_productionInstructionServerRowTimes.constEnd();
         ++it) {
        const int row = it.key();
        if (row < fromRow) {
            newRowTimes.insert(row, it.value());
        } else if (row > fromRow) {
            newRowTimes.insert(row - 1, it.value());
        }
    }
    m_productionInstructionServerRowTimes = newRowTimes;

    refreshProductionInstructionServerConfirmButtonBindings();
    refreshProductionInstructionServerRowStatuses();
}

void tcpClient::shiftProductionInstructionPlcWorkRowsUp(int fromRow)
{
    if (!m_productionInstructionPlcTable || fromRow < ProductionInstructionColumn::kDataStartRow) {
        return;
    }

    const int rowCount = m_productionInstructionPlcTable->rowCount();
    if (fromRow >= rowCount) {
        return;
    }

    auto copyPlcWorkRowCells = [this](int srcRow, int dstRow) {
        for (int col = ProductionInstructionColumn::kPlcMapping;
             col <= ProductionInstructionColumn::kPlcVehicleLast;
             ++col) {
            QTableWidgetItem *srcItem = m_productionInstructionPlcTable->item(srcRow, col);
            const QString text = srcItem ? srcItem->text().trimmed() : QString();

            QTableWidgetItem *dstItem = m_productionInstructionPlcTable->item(dstRow, col);
            if (!dstItem) {
                dstItem = new QTableWidgetItem();
                dstItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcTable->setItem(dstRow, col, dstItem);
            }
            dstItem->setText(text);
            // 上移工作行时必须同步复制来源/映射元数据，否则目标行可能
            // 残留上一条确认行的标记，导致手动录入被误判为确认来源。
            if (col == ProductionInstructionColumn::kPlcMapping) {
                dstItem->setData(kPlcInputSourceRole,
                                 srcItem ? srcItem->data(kPlcInputSourceRole) : QVariant());
                dstItem->setData(kPlcMappedSeqRole,
                                 srcItem ? srcItem->data(kPlcMappedSeqRole) : QVariant());
            }
        }
    };

    for (int row = fromRow; row < rowCount - 1; ++row) {
        copyPlcWorkRowCells(row + 1, row);
    }
    clearProductionInstructionPlcWorkRow(rowCount - 1);

    auto remapRowSet = [fromRow](const QSet<int> &oldSet) {
        QSet<int> newSet;
        for (int row : oldSet) {
            if (row < fromRow) {
                newSet.insert(row);
            } else if (row > fromRow) {
                newSet.insert(row - 1);
            }
        }
        return newSet;
    };

    m_productionInstructionPlcPendingCompareRows =
        remapRowSet(m_productionInstructionPlcPendingCompareRows);
    m_productionInstructionPlcMatchSuccessRows =
        remapRowSet(m_productionInstructionPlcMatchSuccessRows);
    m_productionInstructionPlcMatchFailedRows =
        remapRowSet(m_productionInstructionPlcMatchFailedRows);

    QMap<int, QString> newRowTimes;
    for (auto it = m_productionInstructionPlcRowTimes.constBegin();
         it != m_productionInstructionPlcRowTimes.constEnd();
         ++it) {
        const int row = it.key();
        if (row < fromRow) {
            newRowTimes.insert(row, it.value());
        } else if (row > fromRow) {
            newRowTimes.insert(row - 1, it.value());
        }
    }
    m_productionInstructionPlcRowTimes = newRowTimes;

    for (int row = fromRow; row < rowCount; ++row) {
        applyProductionInstructionPlcRowStatus(row);
    }
}

void tcpClient::applyProductionInstructionServerRowStatus(int row)
{
    if (!m_productionInstructionServerTable || row < 0
        || row >= m_productionInstructionServerTable->rowCount()) {
        return;
    }

    const bool confirmed = m_productionInstructionServerConfirmedRows.contains(row);
    static const QColor kConfirmedGrayColor(217, 217, 217);

    for (int col = ProductionInstructionColumn::kProductionLine; col <= ProductionInstructionColumn::kVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
        if (!item) {
            continue;
        }
        if (confirmed) {
            item->setBackground(QBrush(kConfirmedGrayColor));
        } else {
            item->setData(Qt::BackgroundRole, QVariant());
        }
    }

    if (QPushButton *confirmBtn = qobject_cast<QPushButton *>(
            m_productionInstructionServerTable->cellWidget(row, ProductionInstructionColumn::kServerConfirm))) {
        if (confirmed) {
            confirmBtn->setText(QStringLiteral("已确认"));
            confirmBtn->setEnabled(false);
        } else {
            confirmBtn->setText(QStringLiteral("确认"));
            confirmBtn->setEnabled(true);
        }
    }
}

void tcpClient::applyProductionInstructionServerInTransitRowStatus(int row)
{
    if (!m_productionInstructionServerInTransitTable || row < 0
        || row >= ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }

    static const QColor kInTransitAreaColor(230, 243, 255);
    for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
         col <= ProductionInstructionColumn::kInTransitVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionServerInTransitTable->item(row, col);
        if (!item) {
            continue;
        }
        item->setBackground(QBrush(kInTransitAreaColor));
    }
}

int tcpClient::findProductionInstructionServerRowBySeq(int seqNo) const
{
    if (!m_productionInstructionServerTable || seqNo <= 0) {
        return -1;
    }

    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        int rowSeq = row + 1;
        if (QTableWidgetItem *seqItem = m_productionInstructionServerTable->item(row, 0)) {
            const int parsed = seqItem->text().trimmed().toInt();
            if (parsed > 0) {
                rowSeq = parsed;
            }
        }
        if (rowSeq == seqNo) {
            return row;
        }
    }
    return -1;
}

void tcpClient::adjustProductionInstructionPlcMappingsAfterServerShift(int fromServerRow)
{
    if (!m_productionInstructionPlcTable || fromServerRow < ProductionInstructionColumn::kDataStartRow) {
        return;
    }

    const int removedSeq = fromServerRow + 1;
    const int rowCount = m_productionInstructionPlcTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        QTableWidgetItem *mapItem =
            m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
        if (!mapItem) {
            continue;
        }
        const int mappedSeq = mapItem->text().trimmed().toInt();
        if (mappedSeq > removedSeq) {
            const int adjustedMappedSeq = mappedSeq - 1;
            mapItem->setData(kPlcMappedSeqRole, adjustedMappedSeq);
            mapItem->setText(QString::number(adjustedMappedSeq));
        }
    }
}

int tcpClient::moveProductionInstructionServerRowToPlc(int row)
{
    if (!m_productionInstructionServerTable || !m_productionInstructionPlcTable || row < 0
        || row >= m_productionInstructionServerTable->rowCount()
        || row < ProductionInstructionColumn::kDataStartRow) {
        return -1;
    }

    // 按序落到右侧第一个空行（不再与左侧同行号对应）
    int targetRow = -1;
    const int plcRowCount = m_productionInstructionPlcTable->rowCount();
    for (int r = ProductionInstructionColumn::kDataStartRow; r < plcRowCount; ++r) {
        bool hasData = false;
        for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
             col <= ProductionInstructionColumn::kPlcVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(r, col);
            if (item && !item->text().trimmed().isEmpty()) {
                hasData = true;
                break;
            }
        }
        if (!hasData) {
            targetRow = r;
            break;
        }
    }
    if (targetRow < 0) {
        appendToLog(QStringLiteral("生产指示对比：空托盘车型表已满，无法写入确认行"), true);
        return -1;
    }

    int mappedSeq = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionServerTable->item(row, 0)) {
        const int parsed = seqItem->text().trimmed().toInt();
        if (parsed > 0) {
            mappedSeq = parsed;
        }
    }

    auto setPlcCell = [this, targetRow](int col, const QString &text) {
        QTableWidgetItem *plcItem = m_productionInstructionPlcTable->item(targetRow, col);
        if (!plcItem) {
            plcItem = new QTableWidgetItem();
            plcItem->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionPlcTable->setItem(targetRow, col, plcItem);
        }
        plcItem->setText(text);
    };

    setPlcCell(ProductionInstructionColumn::kPlcMapping, QString::number(mappedSeq));
    QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(targetRow, ProductionInstructionColumn::kPlcMapping);
    if (mapItem) {
        mapItem->setData(kPlcMappedSeqRole, mappedSeq);
    }
    setPlcInputSource(m_productionInstructionPlcTable, targetRow, kPlcInputSourceConfirm);

    if (QTableWidgetItem *lineItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kProductionLine)) {
        setPlcCell(ProductionInstructionColumn::kPlcProductionLine, lineItem->text().trimmed());
    } else {
        setPlcCell(ProductionInstructionColumn::kPlcProductionLine, QString());
    }

    for (int i = 0; i < 3; ++i) {
        QTableWidgetItem *serverItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kVehicleFirst + i);
        setPlcCell(ProductionInstructionColumn::kPlcVehicleFirst + i,
                   serverItem ? serverItem->text().trimmed() : QString());
    }

    m_productionInstructionPlcPendingCompareRows.insert(targetRow);
    m_productionInstructionPlcMatchSuccessRows.remove(targetRow);
    m_productionInstructionPlcMatchFailedRows.remove(targetRow);
    m_productionInstructionPlcRowTimes[targetRow] =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    applyProductionInstructionPlcRowStatus(targetRow);
    refreshPlcMappingDisplay(m_productionInstructionPlcTable, targetRow);
    return targetRow;
}

void tcpClient::clearProductionInstructionServerRow(int row)
{
    if (!m_productionInstructionServerTable || row < 0
        || row >= m_productionInstructionServerTable->rowCount()) {
        return;
    }

    for (int col = ProductionInstructionColumn::kProductionLine; col <= ProductionInstructionColumn::kVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
        if (!item) {
            item = new QTableWidgetItem();
            item->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionServerTable->setItem(row, col, item);
        }
        item->setText(QString());
        item->setData(Qt::BackgroundRole, QVariant());
    }

    m_productionInstructionServerConfirmedRows.remove(row);
    m_productionInstructionServerRowTimes.remove(row);
    applyProductionInstructionServerRowStatus(row);
}

void tcpClient::clearProductionInstructionPlcWorkRow(int row)
{
    if (!m_productionInstructionPlcTable || row < ProductionInstructionColumn::kDataStartRow
        || row >= m_productionInstructionPlcTable->rowCount()) {
        return;
    }

    for (int col = ProductionInstructionColumn::kPlcMapping; col <= ProductionInstructionColumn::kPlcVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
        if (!item) {
            item = new QTableWidgetItem();
            item->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionPlcTable->setItem(row, col, item);
        }
        item->setText(QString());
        item->setData(Qt::BackgroundRole, QVariant());
    }

    m_productionInstructionPlcPendingCompareRows.remove(row);
    m_productionInstructionPlcSkippedRows.remove(row);
    m_productionInstructionPlcMatchSuccessRows.remove(row);
    m_productionInstructionPlcMatchFailedRows.remove(row);
    m_productionInstructionPlcRowTimes.remove(row);
    setPlcInputSource(m_productionInstructionPlcTable, row, QString());
    if (QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping)) {
        mapItem->setData(kPlcMappedSeqRole, 0);
    }
    applyProductionInstructionPlcRowStatus(row);
    refreshPlcMappingDisplay(m_productionInstructionPlcTable, row);
}

bool tcpClient::saveProductionInstructionServerRowToHistory(int row)
{
    if (!m_productionInstructionServerTable || row < ProductionInstructionColumn::kDataStartRow) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return false;
    }

    auto cellText = [this, row](int col) {
        QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
        return item ? item->text().trimmed() : QString();
    };

    const QString v1 = cellText(ProductionInstructionColumn::kVehicle1);
    const QString v2 = cellText(ProductionInstructionColumn::kVehicle2);
    const QString v3 = cellText(ProductionInstructionColumn::kVehicle3);
    if (v1.isEmpty() && v2.isEmpty() && v3.isEmpty()) {
        return false;
    }

    const QString archiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_server_history "
        "(archive_time, record_time, seq_no, production_line, vehicle1, vehicle2, vehicle3, confirmed) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(archiveTime);
    query.addBindValue(m_productionInstructionServerRowTimes.value(row));
    query.addBindValue(row + 1);
    query.addBindValue(cellText(ProductionInstructionColumn::kProductionLine));
    query.addBindValue(v1);
    query.addBindValue(v2);
    query.addBindValue(v3);
    query.addBindValue(m_productionInstructionServerConfirmedRows.contains(row) ? 1 : 0);
    if (!query.exec()) {
        appendToLog(QStringLiteral("保存生产指示历史第 %1 行失败: %2")
                       .arg(row + 1)
                       .arg(query.lastError().text()),
                   true);
        return false;
    }
    return true;
}

bool tcpClient::saveProductionInstructionPlcRowToHistory(int row, int compareStatus)
{
    if (!m_productionInstructionPlcTable || row < ProductionInstructionColumn::kDataStartRow) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return false;
    }

    auto cellText = [this, row](int col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
        return item ? item->text().trimmed() : QString();
    };

    const QString v1 = cellText(ProductionInstructionColumn::kPlcVehicle1);
    const QString v2 = cellText(ProductionInstructionColumn::kPlcVehicle2);
    const QString v3 = cellText(ProductionInstructionColumn::kPlcVehicle3);
    if (v1.isEmpty() && v2.isEmpty() && v3.isEmpty()) {
        return false;
    }

    const QString archiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const QString recordTime = m_productionInstructionPlcRowTimes.value(row).trimmed().isEmpty()
                                   ? archiveTime
                                   : m_productionInstructionPlcRowTimes.value(row).trimmed();
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_plc_history "
        "(archive_time, record_time, seq_no, mapped_seq, production_line, vehicle1, vehicle2, vehicle3, "
        "pending_compare, compare_status, input_source) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(archiveTime);
    query.addBindValue(recordTime);
    query.addBindValue(row + 1);
    const QString inputSource = plcInputSource(m_productionInstructionPlcTable, row);
    if (inputSource == kPlcInputSourceManual) {
        query.addBindValue(QVariant());
    } else {
        query.addBindValue(cellText(ProductionInstructionColumn::kPlcMapping).toInt());
    }
    query.addBindValue(cellText(ProductionInstructionColumn::kPlcProductionLine));
    query.addBindValue(v1);
    query.addBindValue(v2);
    query.addBindValue(v3);
    query.addBindValue(compareStatus == 1 ? 1 : 0);
    query.addBindValue(compareStatus);
    query.addBindValue(inputSource.isEmpty() ? kPlcInputSourceConfirm : inputSource);
    if (!query.exec()) {
        appendToLog(QStringLiteral("保存空托盘车型历史第 %1 行失败: %2")
                       .arg(row + 1)
                       .arg(query.lastError().text()),
                   true);
        return false;
    }
    return true;
}

void tcpClient::setProductionInstructionPlcInTransitCompareStatus(int row, int compareStatus)
{
    if (row < 0 || row >= ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }

    m_productionInstructionPlcInTransitSuccessRows.remove(row);
    m_productionInstructionPlcInTransitFailedRows.remove(row);

    if (compareStatus == 2) {
        m_productionInstructionPlcInTransitSuccessRows.insert(row);
    } else if (compareStatus == 3) {
        m_productionInstructionPlcInTransitFailedRows.insert(row);
    }
}

void tcpClient::shiftProductionInstructionPlcInTransitCompareStatusesUp()
{
    QSet<int> newSuccessRows;
    QSet<int> newFailedRows;
    for (int row = 1; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        if (m_productionInstructionPlcInTransitSuccessRows.contains(row)) {
            newSuccessRows.insert(row - 1);
        }
        if (m_productionInstructionPlcInTransitFailedRows.contains(row)) {
            newFailedRows.insert(row - 1);
        }
    }

    m_productionInstructionPlcInTransitSuccessRows = newSuccessRows;
    m_productionInstructionPlcInTransitFailedRows = newFailedRows;
}

int tcpClient::productionInstructionPlcSourceCompareStatus(int sourceRow) const
{
    if (m_productionInstructionPlcMatchSuccessRows.contains(sourceRow)) {
        return 2;
    }
    if (m_productionInstructionPlcMatchFailedRows.contains(sourceRow)) {
        return 3;
    }
    if (m_productionInstructionPlcPendingCompareRows.contains(sourceRow)) {
        return 1;
    }
    return 0;
}

void tcpClient::appendProductionInstructionInTransitRow(QTableWidget *table, const QStringList &vehicles,
                                                        bool isPlcSide)
{
    if (!table || table->rowCount() < ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }

    QStringList padded = vehicles;
    while (padded.size() < 3) {
        padded.append(QString());
    }

    auto rowHasData = [this, table](int row) -> bool {
        for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
             col <= ProductionInstructionColumn::kInTransitVehicleLast;
             ++col) {
            if (!inTransitVehicleNameFromItem(table->item(row, col)).isEmpty()) {
                return true;
            }
        }
        return false;
    };

    auto writeRow = [this, table, isPlcSide](int row, const QStringList &vals) {
        for (int i = 0; i < 3; ++i) {
            const int col = ProductionInstructionColumn::kInTransitVehicleFirst + i;
            QTableWidgetItem *item = table->item(row, col);
            if (!item) {
                item = new QTableWidgetItem();
                table->setItem(row, col, item);
            }
            setInTransitVehicleCell(item, vals.value(i));
        }
        if (isPlcSide) {
            applyProductionInstructionPlcInTransitRowStatus(row);
        } else {
            applyProductionInstructionServerInTransitRowStatus(row);
        }
    };

    auto copyRow = [this, table, isPlcSide](int fromRow, int toRow) {
        for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
             col <= ProductionInstructionColumn::kInTransitVehicleLast;
             ++col) {
            QTableWidgetItem *fromItem = table->item(fromRow, col);
            QTableWidgetItem *toItem = table->item(toRow, col);
            if (!toItem) {
                toItem = new QTableWidgetItem();
                table->setItem(toRow, col, toItem);
            }
            setInTransitVehicleCell(toItem, inTransitVehicleNameFromItem(fromItem));
        }
        if (isPlcSide) {
            applyProductionInstructionPlcInTransitRowStatus(toRow);
        } else {
            applyProductionInstructionServerInTransitRowStatus(toRow);
        }
    };

    int targetRow = -1;
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        if (!rowHasData(row)) {
            targetRow = row;
            break;
        }
    }

    if (targetRow < 0) {
        // 已满：挤掉第1行，新数据写入第7行
        if (isPlcSide) {
            shiftProductionInstructionPlcInTransitCompareStatusesUp();
        }
        for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount - 1; ++row) {
            copyRow(row + 1, row);
        }
        targetRow = ProductionInstructionColumn::kInTransitRowCount - 1;
        if (isPlcSide) {
            m_productionInstructionPlcInTransitSuccessRows.remove(targetRow);
            m_productionInstructionPlcInTransitFailedRows.remove(targetRow);
        }
    }

    writeRow(targetRow, padded);
}

void tcpClient::appendRealTrayOutToInTransit(const QStringList &vehicles)
{
    if (!m_productionInstructionServerInTransitTable) {
        return;
    }
    appendProductionInstructionInTransitRow(m_productionInstructionServerInTransitTable, vehicles, false);
    if (!saveProductionInstructionServerToDb()) {
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("保存实托盘搬出路途车型失败，表格已从数据库恢复"), true);
    }
}

void tcpClient::appendEmptyTrayReturnToInTransit(const QString &mapping,
                                                 const QString &productionLine,
                                                 const QStringList &vehicles)
{
    if (!m_productionInstructionPlcInTransitTable) {
        return;
    }

    // 空托盘返回固定以最新记录在最下方展示：每次确认先整体上移，再写第7行。
    shiftProductionInstructionPlcInTransitCompareStatusesUp();
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount - 1; ++row) {
        for (int col = ProductionInstructionColumn::kPlcInTransitMapping;
             col <= ProductionInstructionColumn::kPlcInTransitVehicleLast; ++col) {
            QTableWidgetItem *source = m_productionInstructionPlcInTransitTable->item(row + 1, col);
            QTableWidgetItem *target = m_productionInstructionPlcInTransitTable->item(row, col);
            if (!target) {
                target = new QTableWidgetItem();
                target->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcInTransitTable->setItem(row, col, target);
            }
            if (col >= ProductionInstructionColumn::kPlcInTransitVehicleFirst
                && col <= ProductionInstructionColumn::kPlcInTransitVehicleLast) {
                setInTransitVehicleCell(target, inTransitVehicleNameFromItem(source));
            } else {
                target->setText(source ? source->text().trimmed() : QString());
            }
        }
    }

    const int targetRow = ProductionInstructionColumn::kInTransitRowCount - 1;
    const auto setCell = [this, targetRow](int column, const QString &text) {
        QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(targetRow, column);
        if (!item) {
            item = new QTableWidgetItem();
            item->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionPlcInTransitTable->setItem(targetRow, column, item);
        }
        if (column >= ProductionInstructionColumn::kPlcInTransitVehicleFirst
            && column <= ProductionInstructionColumn::kPlcInTransitVehicleLast) {
            setInTransitVehicleCell(item, text);
        } else {
            item->setText(text.trimmed());
        }
    };

    setCell(ProductionInstructionColumn::kPlcInTransitMapping, mapping);
    setCell(ProductionInstructionColumn::kPlcInTransitProductionLine, productionLine);
    for (int i = 0; i < 3; ++i) {
        setCell(ProductionInstructionColumn::kPlcInTransitVehicleFirst + i, vehicles.value(i));
    }
    m_productionInstructionPlcInTransitSuccessRows.remove(targetRow);
    m_productionInstructionPlcInTransitFailedRows.remove(targetRow);
    refreshProductionInstructionInTransitRowStatuses();
}

void tcpClient::handleProductionInstructionCompareSuccess(int workRow, int compareStatus)
{
    if (workRow < ProductionInstructionColumn::kDataStartRow) {
        return;
    }

    int plcSeqNo = workRow + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionPlcTable->item(workRow, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            plcSeqNo = parsedSeq;
        }
    }

    int mappedSeq = 0;
    if (QTableWidgetItem *mapItem =
            m_productionInstructionPlcTable->item(workRow, ProductionInstructionColumn::kPlcMapping)) {
        mappedSeq = mapItem->text().trimmed().toInt();
    }
    int serverRow = findProductionInstructionServerRowBySeq(mappedSeq);
    if (serverRow < 0 && mappedSeq > 0) {
        serverRow = mappedSeq - 1;
    }

    QStringList plcModels;
    for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
         col <= ProductionInstructionColumn::kPlcVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(workRow, col);
        plcModels << (item ? item->text().trimmed() : QString());
    }

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("生产指示对比成功处理"))) {
        return;
    }
    if ((serverRow >= ProductionInstructionColumn::kDataStartRow
         && !saveProductionInstructionServerRowToHistory(serverRow))
        || !saveProductionInstructionPlcRowToHistory(workRow, compareStatus)) {
        db.rollback();
        appendToLog(QStringLiteral("生产指示对比成功处理失败：无法保存历史"), true);
        return;
    }
    if (serverRow >= ProductionInstructionColumn::kDataStartRow) {
        shiftProductionInstructionServerRowsUp(serverRow);
        adjustProductionInstructionPlcMappingsAfterServerShift(serverRow);
    }
    shiftProductionInstructionPlcWorkRowsUp(workRow);

    // “跳过当前行”只对正在处理的异常PLC报文生效。该报文一旦在后续行
    // 对比成功，之前保留为黄色的行必须重新参与后续报文对比，不能永久跳过。
    if (!m_productionInstructionPlcSkippedRows.isEmpty()) {
        const int restoredCount = m_productionInstructionPlcSkippedRows.size();
        m_productionInstructionPlcSkippedRows.clear();
        refreshProductionInstructionPlcRowStatuses();
        appendToLog(QStringLiteral("生产指示对比：异常报文已在后续行匹配成功，恢复%1条黄色行参与后续对比")
                        .arg(restoredCount),
                    false);
    }
    if (!saveProductionInstructionServerToDb(false)
        || !saveProductionInstructionPlcToDb(false)
        || !commitDatabaseTransaction(db, QStringLiteral("生产指示对比成功处理"))) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        loadProductionInstructionPlcFromDb();
        appendToLog(QStringLiteral("生产指示对比成功保存失败，工作表已从数据库恢复"), true);
        return;
    }

    appendToLog(QStringLiteral("生产指示对比：空托盘序号 %1（映射%2）三车型对比成功（%3 / %4 / %5），已入库并上移后续工作行")
                    .arg(plcSeqNo)
                    .arg(mappedSeq > 0 ? QString::number(mappedSeq) : QStringLiteral("-"))
                    .arg(plcModels.value(0))
                    .arg(plcModels.value(1))
                    .arg(plcModels.value(2)),
                false);
}

void tcpClient::handleProductionInstructionCompareFailure(int workRow)
{
    if (workRow < ProductionInstructionColumn::kDataStartRow) {
        return;
    }

    applyProductionInstructionPlcRowStatus(workRow);
    if (!saveProductionInstructionPlcToDb()) {
        loadProductionInstructionPlcFromDb();
        appendToLog(QStringLiteral("保存车型对比失败状态失败，工作表已从数据库恢复"), true);
    }
}

void tcpClient::applyProductionInstructionPlcRowStatus(int row)
{
    if (!m_productionInstructionPlcTable || row < 0
        || row >= m_productionInstructionPlcTable->rowCount()) {
        return;
    }

    static const QColor kPendingCompareColor(255, 236, 139);
    static const QColor kMatchSuccessColor(180, 230, 180);
    static const QColor kMatchFailedColor(255, 180, 180);

    QBrush rowBrush;
    bool hasRowBrush = false;
    if (m_productionInstructionPlcMatchSuccessRows.contains(row)) {
        rowBrush = QBrush(kMatchSuccessColor);
        hasRowBrush = true;
    } else if (m_productionInstructionPlcMatchFailedRows.contains(row)) {
        rowBrush = QBrush(kMatchFailedColor);
        hasRowBrush = true;
    } else if (m_productionInstructionPlcPendingCompareRows.contains(row)
               || m_productionInstructionPlcSkippedRows.contains(row)) {
        rowBrush = QBrush(kPendingCompareColor);
        hasRowBrush = true;
    }

    for (int col = ProductionInstructionColumn::kPlcMapping; col <= ProductionInstructionColumn::kPlcVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
        if (!item) {
            continue;
        }
        if (hasRowBrush) {
            item->setBackground(rowBrush);
        } else {
            item->setData(Qt::BackgroundRole, QVariant());
        }
    }
}

void tcpClient::applyProductionInstructionPlcInTransitRowStatus(int row)
{
    if (!m_productionInstructionPlcInTransitTable || row < 0
        || row >= ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }

    static const QColor kInTransitAreaColor(230, 243, 255);
    static const QColor kMatchSuccessColor(180, 230, 180);
    static const QColor kMatchFailedColor(255, 180, 180);

    QBrush rowBrush(kInTransitAreaColor);
    if (m_productionInstructionPlcInTransitSuccessRows.contains(row)) {
        rowBrush = QBrush(kMatchSuccessColor);
    } else if (m_productionInstructionPlcInTransitFailedRows.contains(row)) {
        rowBrush = QBrush(kMatchFailedColor);
    }

    for (int col = ProductionInstructionColumn::kPlcInTransitMapping;
         col <= ProductionInstructionColumn::kPlcInTransitVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(row, col);
        if (!item) {
            continue;
        }
        item->setBackground(rowBrush);
    }
}

void tcpClient::refreshProductionInstructionPlcRowStatuses()
{
    if (!m_productionInstructionPlcTable) {
        return;
    }
    for (int row = 0; row < m_productionInstructionPlcTable->rowCount(); ++row) {
        applyProductionInstructionPlcRowStatus(row);
    }
}

void tcpClient::refreshProductionInstructionInTransitRowStatuses()
{
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        applyProductionInstructionPlcInTransitRowStatus(row);
        applyProductionInstructionServerInTransitRowStatus(row);
    }
}

QString tcpClient::resolveVehicleNameByModelCode(unsigned int modelCode) const
{
    if (modelCode == 0 || !ui || !ui->tableWidgetVehicleBinding) {
        return QString();
    }

    const QString modelCodeStr = QString::number(modelCode);
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem *codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
        QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
        if (!codeItem || !nameItem) {
            continue;
        }
        if (codeItem->text().trimmed() == modelCodeStr) {
            return nameItem->text().trimmed();
        }
    }
    return QString();
}

QString tcpClient::resolveModelCodeByVehicleName(const QString &modelName) const
{
    const QString name = modelName.trimmed();
    if (name.isEmpty() || !ui || !ui->tableWidgetVehicleBinding) {
        return QString();
    }
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem *codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
        QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
        if (!codeItem || !nameItem) {
            continue;
        }
        if (nameItem->text().trimmed() == name) {
            return codeItem->text().trimmed();
        }
    }
    return QString();
}

QString tcpClient::formatInTransitVehicleDisplay(const QString &modelName) const
{
    const QString name = modelName.trimmed();
    if (name.isEmpty() || !ProductionInstructionColumn::kTempShowInTransitModelCode) {
        return name;
    }
    const QString code = resolveModelCodeByVehicleName(name);
    if (code.isEmpty()) {
        return name + QStringLiteral("\n代码:?");
    }
    return name + QStringLiteral("\n代码:") + code;
}

QString tcpClient::parseInTransitVehicleName(const QString &displayText) const
{
    const QString text = displayText.trimmed();
    if (text.isEmpty()) {
        return QString();
    }
    const int newline = text.indexOf(QChar('\n'));
    if (newline >= 0) {
        return text.left(newline).trimmed();
    }
    return text;
}

void tcpClient::setInTransitVehicleCell(QTableWidgetItem *item, const QString &modelName)
{
    if (!item) {
        return;
    }
    const QString name = modelName.trimmed();
    item->setData(ProductionInstructionColumn::kInTransitVehicleNameRole, name);
    item->setText(formatInTransitVehicleDisplay(name));
    item->setTextAlignment(Qt::AlignCenter);
}

QString tcpClient::inTransitVehicleNameFromItem(const QTableWidgetItem *item) const
{
    if (!item) {
        return QString();
    }
    const QVariant stored = item->data(ProductionInstructionColumn::kInTransitVehicleNameRole);
    if (stored.isValid() && !stored.toString().trimmed().isEmpty()) {
        return stored.toString().trimmed();
    }
    // 兼容旧格子或未写 UserRole 的拷贝路径
    return parseInTransitVehicleName(item->text());
}

void tcpClient::compareProductionInstructionPlcWithEmptyTrayIn(const QStringList &plcModelNames,
                                                               bool bypassDuplicateCheck)
{
    if (!m_productionInstructionPlcTable || plcModelNames.size() != 3) {
        return;
    }

    // 实时 PLC 重发要在「暂停入队 / 无黄行入队」之前丢掉。
    // 暂停分支若写在去重前面，不匹配后的第 2 包会进待处理队列，恢复时再比下一行。
    // 人工恢复、跳过重比等路径 bypassDuplicateCheck=true，队列里的独立记录仍逐条消费。
    const QString compareSignature = plcModelNames.join(QStringLiteral("\x1f"));
    const QDateTime now = QDateTime::currentDateTime();
    if (!bypassDuplicateCheck) {
        if (m_productionInstructionPlcExceptionReport.size() == 3
            && plcModelNames == m_productionInstructionPlcExceptionReport) {
            appendToLog(QStringLiteral("生产指示对比：忽略与当前异常相同的PLC重发（%1 / %2 / %3）")
                            .arg(plcModelNames.value(0), plcModelNames.value(1), plcModelNames.value(2)),
                        false);
            return;
        }
        if (compareSignature == m_lastProductionInstructionCompareSignature
            && m_lastProductionInstructionCompareTime.isValid()
            && m_lastProductionInstructionCompareTime.msecsTo(now) <= 5000) {
            appendToLog(QStringLiteral("生产指示对比：忽略5秒内重复的空托盘三车型报文（%1 / %2 / %3）")
                            .arg(plcModelNames.value(0), plcModelNames.value(1), plcModelNames.value(2)),
                        false);
            return;
        }
        if (!m_productionInstructionPlcPendingReports.isEmpty()
            && m_productionInstructionPlcPendingReports.last() == plcModelNames) {
            appendToLog(QStringLiteral("生产指示对比：忽略与待处理队尾相同的PLC重发（%1 / %2 / %3）")
                            .arg(plcModelNames.value(0), plcModelNames.value(1), plcModelNames.value(2)),
                        false);
            return;
        }
        m_lastProductionInstructionCompareSignature = compareSignature;
        m_lastProductionInstructionCompareTime = now;
    }

    if (m_productionInstructionPlcComparePaused) {
        m_productionInstructionPlcPendingReports.append(plcModelNames);
        saveProductionInstructionPlcPendingReportsToDb();
        updateProductionInstructionPlcCompareState();
        appendToLog(QStringLiteral("生产指示对比：当前已暂停，PLC车型报文暂存（待处理%1条）")
                        .arg(m_productionInstructionPlcPendingReports.size()),
                    false);
        return;
    }

    int targetRow = -1;
    const int rowCount = m_productionInstructionPlcTable->rowCount();
    if (m_productionInstructionPlcForcedCompareRow >= ProductionInstructionColumn::kDataStartRow
        && m_productionInstructionPlcForcedCompareRow < rowCount
        && m_productionInstructionPlcPendingCompareRows.contains(m_productionInstructionPlcForcedCompareRow)
        && !m_productionInstructionPlcSkippedRows.contains(m_productionInstructionPlcForcedCompareRow)
        && !m_productionInstructionPlcMatchSuccessRows.contains(m_productionInstructionPlcForcedCompareRow)
        && !m_productionInstructionPlcMatchFailedRows.contains(m_productionInstructionPlcForcedCompareRow)) {
        targetRow = m_productionInstructionPlcForcedCompareRow;
    }
    m_productionInstructionPlcForcedCompareRow = -1;
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        if (targetRow >= 0) {
            break;
        }
        if (m_productionInstructionPlcPendingCompareRows.contains(row)
            && !m_productionInstructionPlcSkippedRows.contains(row)
            && !m_productionInstructionPlcMatchSuccessRows.contains(row)
            && !m_productionInstructionPlcMatchFailedRows.contains(row)) {
            targetRow = row;
            break;
        }
    }
    if (targetRow < 0) {
        // 没有黄色行不代表报文无效。将其放回持久化待处理队列，供后续新增
        // 黄色行时自动处理，或由现场人员在异常处理界面人工选择。
        m_productionInstructionPlcPendingReports.append(plcModelNames);
        saveProductionInstructionPlcPendingReportsToDb();
        updateProductionInstructionPlcCompareState();
        appendToLog(QStringLiteral("生产指示对比：收到空托盘搬入三车型，但无待对比的黄色行，已持久化暂存（待处理%1条：%2 / %3 / %4）")
                        .arg(m_productionInstructionPlcPendingReports.size())
                        .arg(plcModelNames.value(0))
                        .arg(plcModelNames.value(1))
                        .arg(plcModelNames.value(2)),
                    false);
        return;
    }

    QStringList rowModels;
    rowModels.reserve(3);
    for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
         col <= ProductionInstructionColumn::kPlcVehicleLast;
         ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(targetRow, col);
        rowModels << (item ? item->text().trimmed() : QString());
    }

    auto normalizeMultiset = [](QStringList models) {
        for (QString &model : models) {
            model = model.trimmed();
        }
        std::sort(models.begin(), models.end());
        return models;
    };

    const QStringList plcSorted = normalizeMultiset(plcModelNames);
    const QStringList rowSorted = normalizeMultiset(rowModels);

    int seqNo = targetRow + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionPlcTable->item(targetRow, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            seqNo = parsedSeq;
        }
    }
    int mappedSeq = 0;
    if (QTableWidgetItem *mapItem =
            m_productionInstructionPlcTable->item(targetRow, ProductionInstructionColumn::kPlcMapping)) {
        mappedSeq = mapItem->text().trimmed().toInt();
    }

    m_productionInstructionPlcPendingCompareRows.remove(targetRow);

    if (plcSorted == rowSorted) {
        m_productionInstructionPlcMatchSuccessRows.insert(targetRow);
        applyProductionInstructionPlcRowStatus(targetRow);
        handleProductionInstructionCompareSuccess(targetRow);
        return;
    }

    m_productionInstructionPlcMatchFailedRows.insert(targetRow);
    applyProductionInstructionPlcRowStatus(targetRow);
    handleProductionInstructionCompareFailure(targetRow);
    m_productionInstructionPlcExceptionRow = targetRow;
    m_productionInstructionPlcExceptionReport = plcModelNames;
    m_productionInstructionPlcComparePaused = true;
    saveProductionInstructionPlcPendingReportsToDb();
    updateProductionInstructionPlcCompareState();

    const auto formatThreeModels = [](const QStringList &models) {
        QStringList parts;
        parts.reserve(3);
        for (int i = 0; i < 3; ++i) {
            const QString model = (i < models.size()) ? models.at(i).trimmed() : QString();
            parts << (model.isEmpty() ? QStringLiteral("（空）") : model);
        }
        return parts.join(QStringLiteral("、"));
    };

    const QString errorMessage =
        QStringLiteral("空托盘 序号%1（映射%2）对比失败：plc发送车型为%3，生产指示确定车型为%4")
            .arg(seqNo)
            .arg(mappedSeq > 0 ? QString::number(mappedSeq) : QStringLiteral("-"))
            .arg(formatThreeModels(plcModelNames))
            .arg(formatThreeModels(rowModels));
    const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    appendProductionInstructionErrorRecord(seqNo, errorTime, errorMessage);
    appendToLog(QStringLiteral("生产指示对比：%1").arg(errorMessage), true);
}

void tcpClient::onProductionInstructionPlcPauseClicked()
{
    m_productionInstructionPlcComparePaused = !m_productionInstructionPlcComparePaused;
    updateProductionInstructionPlcCompareState();

    if (m_productionInstructionPlcComparePaused) {
        appendToLog(QStringLiteral("生产指示对比：已暂停，后续PLC车型报文将暂存"), false);
        return;
    }

    // 存在当前异常时，“继续对比”表示认可并跳过本次异常：异常行保留红色记录，
    // 但清除当前异常上下文，随后从下一条黄色计划行继续处理后续报文。
    if (!m_productionInstructionPlcExceptionReport.isEmpty()) {
        const int exceptionRow = m_productionInstructionPlcExceptionRow;
        if (exceptionRow >= ProductionInstructionColumn::kDataStartRow
            && exceptionRow < m_productionInstructionPlcTable->rowCount()) {
            m_productionInstructionPlcPendingCompareRows.remove(exceptionRow);
            m_productionInstructionPlcMatchFailedRows.insert(exceptionRow);
            applyProductionInstructionPlcRowStatus(exceptionRow);
        }
        m_productionInstructionPlcExceptionRow = -1;
        m_productionInstructionPlcExceptionReport.clear();
        m_lastProductionInstructionCompareSignature.clear();
        m_lastProductionInstructionCompareTime = QDateTime();
        saveProductionInstructionPlcToDb();
        appendToLog(QStringLiteral("生产指示对比：人工继续，已认可并跳过当前异常，异常行保留红色，开始处理下一条"), false);
    }

    const QVector<QStringList> pendingReports = m_productionInstructionPlcPendingReports;
    m_productionInstructionPlcPendingReports.clear();
    saveProductionInstructionPlcPendingReportsToDb();
    appendToLog(QStringLiteral("生产指示对比：已继续，开始处理暂停期间暂存的%1条PLC车型报文")
                    .arg(pendingReports.size()),
                false);
    for (const QStringList &report : pendingReports) {
        compareProductionInstructionPlcWithEmptyTrayIn(report, true);
    }
    updateProductionInstructionPlcCompareState();
}

void tcpClient::updateProductionInstructionPlcCompareState()
{
    if (m_productionInstructionPlcCompareStateLabel) {
        const QString stateText = m_productionInstructionPlcComparePaused
                                       ? QStringLiteral("状态：已暂停（待处理%1条）")
                                             .arg(m_productionInstructionPlcPendingReports.size())
                                       : (m_productionInstructionPlcPendingReports.isEmpty()
                                              ? QStringLiteral("状态：自动运行")
                                              : QStringLiteral("状态：自动运行（待处理%1条）")
                                                    .arg(m_productionInstructionPlcPendingReports.size()));
        m_productionInstructionPlcCompareStateLabel->setText(stateText);
        m_productionInstructionPlcCompareStateLabel->setStyleSheet(
            m_productionInstructionPlcComparePaused
                ? QStringLiteral("color: #C62828;")
                : QStringLiteral("color: #2E7D32;"));
    }
    if (m_productionInstructionPlcPauseButton) {
        m_productionInstructionPlcPauseButton->setText(
            m_productionInstructionPlcComparePaused ? QStringLiteral("继续对比") : QStringLiteral("暂停对比"));
    }
    if (m_productionInstructionPlcExceptionButton) {
        m_productionInstructionPlcExceptionButton->setEnabled(true);
    }
}

void tcpClient::onProductionInstructionPlcExceptionClicked()
{
    const int row = m_productionInstructionPlcExceptionRow;
    const bool hasCurrentException =
        m_productionInstructionPlcTable
        && row >= ProductionInstructionColumn::kDataStartRow
        && row < m_productionInstructionPlcTable->rowCount()
        && m_productionInstructionPlcExceptionReport.size() == 3;
    if (!m_productionInstructionPlcTable) {
        return;
    }

    QStringList expectedModels;
    if (hasCurrentException) {
        for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
             col <= ProductionInstructionColumn::kPlcVehicleLast; ++col) {
            if (QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col)) {
                expectedModels << item->text().trimmed();
            } else {
                expectedModels << QString();
            }
        }
    }

    QMessageBox dialog(this);
    dialog.setWindowTitle(QStringLiteral("车型对比异常处理"));
    dialog.setText(QStringLiteral("当前对比失败，请选择处理方式。"));
    dialog.setInformativeText(
        hasCurrentException
            ? QStringLiteral("PLC当前计划车型：%1\n当前异常报文：%2\n\n请在下方列表选择需要处理的后续报文。")
                  .arg(expectedModels.join(QStringLiteral(" / ")))
                  .arg(m_productionInstructionPlcExceptionReport.join(QStringLiteral(" / ")))
            : QStringLiteral("当前没有未处理的异常报文。\n\n请在下方列表查看和处理暂存的后续报文。"));
    QListWidget *reportList = new QListWidget(&dialog);
    reportList->setSelectionMode(QAbstractItemView::SingleSelection);
    reportList->setMinimumHeight(150);
    for (int index = 0; index < m_productionInstructionPlcPendingReports.size(); ++index) {
        reportList->addItem(QStringLiteral("报文%1：%2")
                                .arg(index + 1)
                                .arg(m_productionInstructionPlcPendingReports.at(index).join(QStringLiteral(" / "))));
    }
    if (reportList->count() > 0) {
        reportList->setCurrentRow(0);
    } else {
        reportList->addItem(QStringLiteral("暂无待处理的后续报文"));
        reportList->item(0)->setFlags(Qt::NoItemFlags);
    }
    QComboBox *targetRowCombo = new QComboBox(&dialog);
    for (int targetRow = ProductionInstructionColumn::kDataStartRow;
         targetRow < m_productionInstructionPlcTable->rowCount(); ++targetRow) {
        if (!m_productionInstructionPlcPendingCompareRows.contains(targetRow)
            || m_productionInstructionPlcSkippedRows.contains(targetRow)
            || m_productionInstructionPlcMatchSuccessRows.contains(targetRow)
            || m_productionInstructionPlcMatchFailedRows.contains(targetRow)) {
            continue;
        }
        targetRowCombo->addItem(QStringLiteral("序号%1").arg(targetRow + 1), targetRow);
    }
    int contentRowIndex = -1;
    if (QGridLayout *messageLayout = qobject_cast<QGridLayout *>(dialog.layout())) {
        const int rowIndex = messageLayout->rowCount();
        contentRowIndex = rowIndex;
        messageLayout->addWidget(new QLabel(QStringLiteral("选择后续报文："), &dialog), rowIndex + 1, 0);
        const int columnSpan = qMax(1, messageLayout->columnCount());
        messageLayout->addWidget(reportList, rowIndex + 2, 0, 1, columnSpan);
        messageLayout->addWidget(new QLabel(QStringLiteral("对比计划行："), &dialog), rowIndex + 3, 0);
        messageLayout->addWidget(targetRowCombo, rowIndex + 3, 1, 1, qMax(1, columnSpan - 1));
    }
    dialog.setMinimumSize(900, 560);
    QPushButton *manualPassButton =
        dialog.addButton(QStringLiteral("人工确认通过"), QMessageBox::AcceptRole);
    QPushButton *skipRowButton =
        dialog.addButton(QStringLiteral("跳过当前计划行并重比"), QMessageBox::ActionRole);
    // 保留旧分支兼容性，但不再显示旧的二级报文管理按钮；报文统一在本窗口列表中处理。
    QPushButton *manageReportsButton =
        dialog.addButton(QStringLiteral("选择/删除后续报文"), QMessageBox::ActionRole);
    manageReportsButton->setVisible(false);
    QPushButton *extraVehicleButton =
        dialog.addButton(QStringLiteral("额外车辆，不消耗计划行"), QMessageBox::ActionRole);
    QPushButton *discardButton =
        dialog.addButton(QStringLiteral("作废本次PLC报文"), QMessageBox::DestructiveRole);

    QPushButton *compareSelectedReportButton =
        dialog.addButton(QStringLiteral("对比选中报文"), QMessageBox::ActionRole);
    QPushButton *deleteSelectedReportButton =
        dialog.addButton(QStringLiteral("删除选中报文"), QMessageBox::DestructiveRole);
    // QMessageBox 在没有标准按钮时会禁用标题栏关闭按钮；保留一个隐藏的
    // Cancel 作为内部关闭通道，不在界面上显示 Cancel。
    QPushButton *hiddenCloseButton = dialog.addButton(QMessageBox::Cancel);
    hiddenCloseButton->setVisible(false);
    dialog.setWindowFlags(dialog.windowFlags() | Qt::WindowCloseButtonHint);
    QHash<QAbstractButton *, bool> queuedReportButtons;
    queuedReportButtons.insert(compareSelectedReportButton, true);
    queuedReportButtons.insert(deleteSelectedReportButton, false);
    compareSelectedReportButton->setEnabled(!m_productionInstructionPlcPendingReports.isEmpty()
                                             && targetRowCombo->count() > 0);
    deleteSelectedReportButton->setEnabled(!m_productionInstructionPlcPendingReports.isEmpty());
    manualPassButton->setEnabled(hasCurrentException);
    skipRowButton->setEnabled(hasCurrentException);
    extraVehicleButton->setEnabled(hasCurrentException);
    discardButton->setEnabled(hasCurrentException);
    QAbstractButton *selectedActionButton = nullptr;
    for (QAbstractButton *button : {static_cast<QAbstractButton *>(manualPassButton),
                                    static_cast<QAbstractButton *>(skipRowButton),
                                    static_cast<QAbstractButton *>(extraVehicleButton),
                                    static_cast<QAbstractButton *>(discardButton),
                                    static_cast<QAbstractButton *>(manageReportsButton)}) {
        button->setVisible(false);
    }
    QWidget *currentActions = new QWidget(&dialog);
    QHBoxLayout *currentActionsLayout = new QHBoxLayout(currentActions);
    currentActionsLayout->setContentsMargins(0, 0, 0, 0);
    const auto addCurrentAction = [&](const QString &text, QAbstractButton *nativeButton) {
        QPushButton *button = new QPushButton(text, currentActions);
        currentActionsLayout->addWidget(button);
        connect(button, &QPushButton::clicked, &dialog, [&dialog, &selectedActionButton, nativeButton]() {
            selectedActionButton = nativeButton;
            dialog.done(QDialog::Accepted);
        });
        return button;
    };
    QPushButton *manualPassAction = addCurrentAction(QStringLiteral("人工确认通过"), manualPassButton);
    QPushButton *discardAction = addCurrentAction(QStringLiteral("作废本次PLC报文"), discardButton);
    QPushButton *skipRowAction = addCurrentAction(QStringLiteral("跳过当前计划行并重比"), skipRowButton);
    QPushButton *extraVehicleAction = addCurrentAction(QStringLiteral("额外车辆，不消耗计划行"), extraVehicleButton);
    manualPassAction->setEnabled(hasCurrentException);
    discardAction->setEnabled(hasCurrentException);
    skipRowAction->setEnabled(hasCurrentException);
    extraVehicleAction->setEnabled(hasCurrentException);
    if (QGridLayout *messageLayout = qobject_cast<QGridLayout *>(dialog.layout())) {
        messageLayout->addWidget(currentActions, qMax(0, contentRowIndex), 0, 1,
                                 qMax(1, messageLayout->columnCount()));
    }
    // QMessageBox 默认可能把按钮区放在自定义控件之前，重新放置按钮区，
    // 确保“删除/对比选中报文”始终显示在报文表格下方。
    if (QGridLayout *messageLayout = qobject_cast<QGridLayout *>(dialog.layout())) {
        if (QDialogButtonBox *buttonBox = dialog.findChild<QDialogButtonBox *>()) {
            messageLayout->removeWidget(buttonBox);
            messageLayout->addWidget(buttonBox, messageLayout->rowCount(), 0, 1,
                                     qMax(1, messageLayout->columnCount()));
        }
    }
    dialog.exec();

    if (queuedReportButtons.contains(dialog.clickedButton())) {
        const bool compareSelected = queuedReportButtons.value(dialog.clickedButton());
        const int selected = reportList->currentRow();
        if (selected < 0 || selected >= m_productionInstructionPlcPendingReports.size()) {
            QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先在列表中选择一条后续报文。"));
            return;
        }
        if (!compareSelected) {
            if (!showPasswordDialog(QStringLiteral("密码验证"),
                                     QStringLiteral("请输入密码以删除选中的PLC报文："))) {
                return;
            }
            const QString deletedReport =
                m_productionInstructionPlcPendingReports.at(selected).join(QStringLiteral(" / "));
            appendProductionInstructionErrorRecord(
                row + 1,
                QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                QStringLiteral("人工删除后续PLC报文：%1").arg(deletedReport));
            m_productionInstructionPlcPendingReports.removeAt(selected);
            saveProductionInstructionPlcPendingReportsToDb();
            updateProductionInstructionPlcCompareState();
            return;
        }

        const int targetRow = targetRowCombo->currentData().toInt();
        if (targetRow < ProductionInstructionColumn::kDataStartRow) {
            QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("当前没有可对比的计划行。"));
            return;
        }
        const QStringList selectedReport = m_productionInstructionPlcPendingReports.takeAt(selected);
        const int preservedExceptionRow = m_productionInstructionPlcExceptionRow;
        const QStringList preservedExceptionReport = m_productionInstructionPlcExceptionReport;
        // 这里只处理选中的后续报文，当前异常报文和异常计划行必须保留，
        // 由现场人员随后使用“人工确认/作废/跳过”等当前报文操作处理。
        m_productionInstructionPlcForcedCompareRow = targetRow;
        m_productionInstructionPlcComparePaused = false;
        m_lastProductionInstructionCompareSignature.clear();
        m_lastProductionInstructionCompareTime = QDateTime();
        saveProductionInstructionPlcPendingReportsToDb();
        updateProductionInstructionPlcCompareState();
        compareProductionInstructionPlcWithEmptyTrayIn(selectedReport, true);

        const bool selectedReportFailed =
            m_productionInstructionPlcExceptionRow != preservedExceptionRow
            || m_productionInstructionPlcExceptionReport != preservedExceptionReport;
        if (selectedReportFailed) {
            // 后续报文失败不能取代当前异常。撤销通用失败函数对目标行和
            // 当前异常上下文的修改，将报文放回原位置等待后续人工处理。
            const int failedRow = m_productionInstructionPlcExceptionRow;
            if (failedRow >= ProductionInstructionColumn::kDataStartRow
                && failedRow < m_productionInstructionPlcTable->rowCount()) {
                m_productionInstructionPlcMatchFailedRows.remove(failedRow);
                m_productionInstructionPlcPendingCompareRows.insert(failedRow);
                applyProductionInstructionPlcRowStatus(failedRow);
            }
            const int restoreIndex = qBound(0, selected,
                                            m_productionInstructionPlcPendingReports.size());
            m_productionInstructionPlcPendingReports.insert(restoreIndex, selectedReport);
            appendToLog(QStringLiteral("生产指示对比：选中的后续PLC报文对比失败，已保留原当前异常，并将该报文放回待处理队列"),
                        true);
        }

        // 后续报文成功时目标行会被上移删除；如果它位于原异常行之前，
        // 原异常行的实际行号也要同步减一。失败时没有上移，保持原行号。
        int restoredExceptionRow = preservedExceptionRow;
        if (!selectedReportFailed && targetRow < preservedExceptionRow) {
            --restoredExceptionRow;
        }
        // 无论后续报文成功或失败，当前异常A都必须继续作为唯一活动异常。
        m_productionInstructionPlcExceptionRow = restoredExceptionRow;
        m_productionInstructionPlcExceptionReport = preservedExceptionReport;
        m_productionInstructionPlcComparePaused = true;
        saveProductionInstructionPlcPendingReportsToDb();
        saveProductionInstructionPlcToDb();
        updateProductionInstructionPlcCompareState();
    } else if (selectedActionButton == manualPassButton) {
        if (!showPasswordDialog(QStringLiteral("密码验证"),
                                 QStringLiteral("请输入密码以人工确认车型对比通过："))) {
            return;
        }
        m_productionInstructionPlcMatchFailedRows.remove(row);
        m_productionInstructionPlcPendingCompareRows.remove(row);
        m_productionInstructionPlcMatchSuccessRows.insert(row);
        applyProductionInstructionPlcRowStatus(row);
        appendToLog(QStringLiteral("生产指示对比：序号%1由现场人工确认通过")
                        .arg(row + 1),
                    false);
        m_productionInstructionPlcExceptionRow = -1;
        m_productionInstructionPlcExceptionReport.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        handleProductionInstructionCompareSuccess(row, 4);
        updateProductionInstructionPlcCompareState();
    } else if (selectedActionButton == skipRowButton) {
        if (!showPasswordDialog(QStringLiteral("密码验证"),
                                 QStringLiteral("请输入密码以跳过当前生产指示行："))) {
            return;
        }

        const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        appendProductionInstructionErrorRecord(
            row + 1, errorTime,
            QStringLiteral("空托盘 序号%1 现场跳过当前计划行，使用本次PLC报文重新对比下一行")
                .arg(row + 1));
        const QStringList retryReport = m_productionInstructionPlcExceptionReport;
        m_productionInstructionPlcMatchFailedRows.remove(row);
        // 当前计划行保留在表格中并继续显示黄色，但加入“跳过匹配”集合，
        // 本次及后续PLC报文不会再次消耗这一行。
        m_productionInstructionPlcPendingCompareRows.insert(row);
        m_productionInstructionPlcSkippedRows.insert(row);
        applyProductionInstructionPlcRowStatus(row);
        m_productionInstructionPlcExceptionRow = -1;
        m_productionInstructionPlcExceptionReport.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        m_lastProductionInstructionCompareSignature.clear();
        m_lastProductionInstructionCompareTime = QDateTime();
        appendToLog(QStringLiteral("生产指示对比：当前计划行保留为黄色并跳过匹配，使用原PLC报文重新对比下一行"), false);

        // 当前报文优先重比；随后再处理暂停期间收到的报文。
        m_productionInstructionPlcComparePaused = false;
        updateProductionInstructionPlcCompareState();
        compareProductionInstructionPlcWithEmptyTrayIn(retryReport, true);
        const QVector<QStringList> pendingReports = m_productionInstructionPlcPendingReports;
        m_productionInstructionPlcPendingReports.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        for (const QStringList &report : pendingReports) {
            compareProductionInstructionPlcWithEmptyTrayIn(report, true);
        }
        updateProductionInstructionPlcCompareState();
    } else if (selectedActionButton == manageReportsButton) {
        QDialog reportDialog(this);
        reportDialog.setWindowTitle(QStringLiteral("后续PLC报文处理"));
        reportDialog.setMinimumSize(760, 460);
        QVBoxLayout *reportLayout = new QVBoxLayout(&reportDialog);
        reportLayout->addWidget(new QLabel(QStringLiteral("选择后续报文，并指定需要对比的计划行："), &reportDialog));
        QListWidget *reportList = new QListWidget(&reportDialog);
        for (int index = 0; index < m_productionInstructionPlcPendingReports.size(); ++index) {
            reportList->addItem(QStringLiteral("报文%1：%2")
                                    .arg(index + 1)
                                    .arg(m_productionInstructionPlcPendingReports.at(index).join(QStringLiteral(" / "))));
        }
        reportLayout->addWidget(reportList, 1);
        QHBoxLayout *targetLayout = new QHBoxLayout();
        targetLayout->addWidget(new QLabel(QStringLiteral("对比计划行："), &reportDialog));
        QComboBox *targetCombo = new QComboBox(&reportDialog);
        for (int targetRow = ProductionInstructionColumn::kDataStartRow;
             targetRow < m_productionInstructionPlcTable->rowCount(); ++targetRow) {
            if (!m_productionInstructionPlcPendingCompareRows.contains(targetRow)
                || m_productionInstructionPlcSkippedRows.contains(targetRow)
                || m_productionInstructionPlcMatchSuccessRows.contains(targetRow)
                || m_productionInstructionPlcMatchFailedRows.contains(targetRow)) {
                continue;
            }
            targetCombo->addItem(QStringLiteral("序号%1").arg(targetRow + 1), targetRow);
        }
        targetLayout->addWidget(targetCombo, 1);
        reportLayout->addLayout(targetLayout);
        QDialogButtonBox *reportButtons = new QDialogButtonBox(&reportDialog);
        QPushButton *compareSelectedButton = reportButtons->addButton(QStringLiteral("选中报文进行对比"), QDialogButtonBox::AcceptRole);
        QPushButton *deleteSelectedButton = reportButtons->addButton(QStringLiteral("删除选中报文"), QDialogButtonBox::DestructiveRole);
        reportButtons->addButton(QDialogButtonBox::Cancel);
        reportLayout->addWidget(reportButtons);
        connect(compareSelectedButton, &QPushButton::clicked, &reportDialog, &QDialog::accept);
        connect(deleteSelectedButton, &QPushButton::clicked, &reportDialog, [&]() {
            const int selected = reportList->currentRow();
            if (selected < 0 || selected >= m_productionInstructionPlcPendingReports.size()) {
                QMessageBox::warning(&reportDialog, QStringLiteral("提示"), QStringLiteral("请先选择一条后续报文。"));
                return;
            }
            if (!showPasswordDialog(QStringLiteral("密码验证"), QStringLiteral("请输入密码以删除选中的PLC报文："))) {
                return;
            }
            const QString deletedReport = m_productionInstructionPlcPendingReports.takeAt(selected).join(QStringLiteral(" / "));
            appendProductionInstructionErrorRecord(row + 1,
                                                   QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                                   QStringLiteral("人工删除后续PLC报文：%1").arg(deletedReport));
            saveProductionInstructionPlcPendingReportsToDb();
            reportList->takeItem(selected);
        });
        reportDialog.exec();
        if (reportDialog.result() == QDialog::Accepted) {
            const int selected = reportList->currentRow();
            const int targetRow = targetCombo->currentData().toInt();
            if (selected >= 0 && selected < m_productionInstructionPlcPendingReports.size()
                && targetRow >= ProductionInstructionColumn::kDataStartRow) {
                const QStringList selectedReport = m_productionInstructionPlcPendingReports.takeAt(selected);
                if (m_productionInstructionPlcExceptionReport.size() == 3) {
                    m_productionInstructionPlcPendingReports.prepend(m_productionInstructionPlcExceptionReport);
                    m_productionInstructionPlcMatchFailedRows.remove(m_productionInstructionPlcExceptionRow);
                    m_productionInstructionPlcPendingCompareRows.insert(m_productionInstructionPlcExceptionRow);
                    applyProductionInstructionPlcRowStatus(m_productionInstructionPlcExceptionRow);
                    m_productionInstructionPlcExceptionRow = -1;
                    m_productionInstructionPlcExceptionReport.clear();
                }
                m_productionInstructionPlcForcedCompareRow = targetRow;
                m_productionInstructionPlcComparePaused = false;
                saveProductionInstructionPlcPendingReportsToDb();
                updateProductionInstructionPlcCompareState();
                compareProductionInstructionPlcWithEmptyTrayIn(selectedReport, true);
                saveProductionInstructionPlcPendingReportsToDb();
            }
        }
    } else if (selectedActionButton == extraVehicleButton) {
        if (!showPasswordDialog(QStringLiteral("密码验证"),
                                 QStringLiteral("请输入密码以登记计划外车辆："))) {
            return;
        }

        const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        appendProductionInstructionErrorRecord(
            row + 1, errorTime,
            QStringLiteral("计划外车辆：PLC车型为%1；当前计划行保留待对比")
                .arg(m_productionInstructionPlcExceptionReport.join(QStringLiteral("、"))));
        m_productionInstructionPlcMatchFailedRows.remove(row);
        m_productionInstructionPlcPendingCompareRows.insert(row);
        m_productionInstructionPlcSkippedRows.remove(row);
        applyProductionInstructionPlcRowStatus(row);
        m_productionInstructionPlcExceptionRow = -1;
        m_productionInstructionPlcExceptionReport.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        m_productionInstructionPlcComparePaused = false;
        m_lastProductionInstructionCompareSignature.clear();
        m_lastProductionInstructionCompareTime = QDateTime();
        appendToLog(QStringLiteral("生产指示对比：当前PLC报文已登记为计划外车辆，当前计划行保持黄色待对比"), false);
        updateProductionInstructionPlcCompareState();
        saveProductionInstructionPlcToDb();

        const QVector<QStringList> pendingReports = m_productionInstructionPlcPendingReports;
        m_productionInstructionPlcPendingReports.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        for (const QStringList &report : pendingReports) {
            compareProductionInstructionPlcWithEmptyTrayIn(report, true);
        }
        updateProductionInstructionPlcCompareState();
    } else if (selectedActionButton == discardButton) {
        m_productionInstructionPlcMatchFailedRows.remove(row);
        m_productionInstructionPlcPendingCompareRows.insert(row);
        applyProductionInstructionPlcRowStatus(row);
        m_productionInstructionPlcExceptionRow = -1;
        m_productionInstructionPlcExceptionReport.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        m_productionInstructionPlcComparePaused = false;
        m_lastProductionInstructionCompareSignature.clear();
        m_lastProductionInstructionCompareTime = QDateTime();
        appendToLog(QStringLiteral("生产指示对比：已作废本次PLC车型报文，当前计划行恢复待对比"), false);
        updateProductionInstructionPlcCompareState();
        saveProductionInstructionPlcToDb();

        // 当前异常报文作废后，暂停期间收到的后续报文不能遗留在队列中；
        // 立即按接收顺序重新送入对比流程，避免报文“消失”。
        const QVector<QStringList> pendingReports = m_productionInstructionPlcPendingReports;
        m_productionInstructionPlcPendingReports.clear();
        saveProductionInstructionPlcPendingReportsToDb();
        for (const QStringList &report : pendingReports) {
            compareProductionInstructionPlcWithEmptyTrayIn(report, true);
        }
        updateProductionInstructionPlcCompareState();
    }
}

bool tcpClient::saveProductionInstructionPlcPendingReportsToDb(bool manageTransaction)
{
    QSqlDatabase db = QSqlDatabase::database();
    if (manageTransaction) {
        if (!beginDatabaseTransaction(db, QStringLiteral("生产指示对比：保存待处理PLC报文"))) {
            return false;
        }
    } else if (!db.isOpen()) {
        return false;
    }
    QSqlQuery clearQuery(db);
    if (!clearQuery.exec(QStringLiteral("DELETE FROM production_instruction_plc_pending_reports"))) {
        appendToLog(QStringLiteral("生产指示对比：清理待处理PLC报文失败: %1").arg(clearQuery.lastError().text()), true);
        if (manageTransaction) {
            db.rollback();
        }
        return false;
    }
    QSqlQuery insertQuery(db);
    insertQuery.prepare(QStringLiteral(
        "INSERT INTO production_instruction_plc_pending_reports "
        "(receive_time, vehicle1, vehicle2, vehicle3, report_status, is_current_exception, exception_row) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"));
    if (m_productionInstructionPlcExceptionReport.size() == 3) {
        insertQuery.addBindValue(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        insertQuery.addBindValue(m_productionInstructionPlcExceptionReport.value(0));
        insertQuery.addBindValue(m_productionInstructionPlcExceptionReport.value(1));
        insertQuery.addBindValue(m_productionInstructionPlcExceptionReport.value(2));
        insertQuery.addBindValue(QStringLiteral("exception"));
        insertQuery.addBindValue(1);
        insertQuery.addBindValue(m_productionInstructionPlcExceptionRow);
        if (!insertQuery.exec()) {
            appendToLog(QStringLiteral("生产指示对比：保存当前异常PLC报文失败: %1").arg(insertQuery.lastError().text()), true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }
    for (const QStringList &report : m_productionInstructionPlcPendingReports) {
        if (report.size() != 3) {
            continue;
        }
        insertQuery.clear();
        insertQuery.prepare(QStringLiteral(
            "INSERT INTO production_instruction_plc_pending_reports "
            "(receive_time, vehicle1, vehicle2, vehicle3, report_status, is_current_exception, exception_row) "
            "VALUES (?, ?, ?, ?, ?, ?, ?)"));
        insertQuery.addBindValue(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        insertQuery.addBindValue(report.value(0));
        insertQuery.addBindValue(report.value(1));
        insertQuery.addBindValue(report.value(2));
        insertQuery.addBindValue(QStringLiteral("queued"));
        insertQuery.addBindValue(0);
        insertQuery.addBindValue(QVariant());
        if (!insertQuery.exec()) {
            appendToLog(QStringLiteral("生产指示对比：保存待处理PLC报文失败: %1")
                            .arg(insertQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }
    if (manageTransaction
        && !commitDatabaseTransaction(db, QStringLiteral("生产指示对比：保存待处理PLC报文"))) {
        return false;
    }
    return true;
}

void tcpClient::loadProductionInstructionPlcPendingReportsFromDb()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT vehicle1, vehicle2, vehicle3, report_status, is_current_exception, exception_row "
        "FROM production_instruction_plc_pending_reports ORDER BY id ASC"));
    if (!query.exec()) {
        return;
    }
    m_productionInstructionPlcPendingReports.clear();
    m_productionInstructionPlcExceptionReport.clear();
    m_productionInstructionPlcExceptionRow = -1;
    m_productionInstructionPlcComparePaused = false;
    while (query.next()) {
        const QStringList report = {query.value(0).toString(), query.value(1).toString(), query.value(2).toString()};
        if (query.value(4).toInt() != 0) {
            m_productionInstructionPlcExceptionReport = report;
            m_productionInstructionPlcExceptionRow = query.value(5).toInt();
        } else {
            m_productionInstructionPlcPendingReports.append(report);
        }
    }
    // 重启恢复时，历史异常上下文本身不再强制暂停；只有确实存在待处理报文才显示暂停。
    m_productionInstructionPlcComparePaused = !m_productionInstructionPlcPendingReports.isEmpty();
    updateProductionInstructionPlcCompareState();
}

void tcpClient::refreshProductionInstructionServerRowStatuses()
{
    if (!m_productionInstructionServerTable) {
        return;
    }
    for (int row = 0; row < m_productionInstructionServerTable->rowCount(); ++row) {
        applyProductionInstructionServerRowStatus(row);
    }
}

void tcpClient::onProductionInstructionServerRowConfirmed(int row)
{
    if (!m_productionInstructionServerTable || row < ProductionInstructionColumn::kDataStartRow
        || row >= m_productionInstructionServerTable->rowCount()) {
        return;
    }

    if (m_productionInstructionServerConfirmedRows.contains(row)) {
        return;
    }

    bool hasVehicleData = false;
    for (int c = ProductionInstructionColumn::kVehicleFirst; c <= ProductionInstructionColumn::kVehicleLast; ++c) {
        QTableWidgetItem *item = m_productionInstructionServerTable->item(row, c);
        if (item && !item->text().trimmed().isEmpty()) {
            hasVehicleData = true;
            break;
        }
    }
    if (!hasVehicleData) {
        appendToLog(QStringLiteral("生产指示对比：第 %1 行无车型数据，无法确认").arg(row + 1), true);
        return;
    }

    QString sequenceNo;
    if (QTableWidgetItem *seqItem = m_productionInstructionServerTable->item(row, 0)) {
        sequenceNo = seqItem->text().trimmed();
    }
    if (sequenceNo.isEmpty()) {
        sequenceNo = QString::number(row + 1);
    }

    QStringList names;
    for (int c = ProductionInstructionColumn::kVehicleFirst; c <= ProductionInstructionColumn::kVehicleLast; ++c) {
        QTableWidgetItem *item = m_productionInstructionServerTable->item(row, c);
        names << (item ? item->text().trimmed() : QString());
    }

    QString productionLine;
    if (QTableWidgetItem *lineItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kProductionLine)) {
        productionLine = lineItem->text().trimmed();
    }

    m_productionInstructionServerConfirmedRows.insert(row);
    const int plcTargetRow = moveProductionInstructionServerRowToPlc(row);
    if (plcTargetRow < 0) {
        m_productionInstructionServerConfirmedRows.remove(row);
        applyProductionInstructionServerRowStatus(row);
        saveProductionInstructionServerToDb();
        return;
    }

    appendEmptyTrayReturnToInTransit(sequenceNo, productionLine, names);
    applyProductionInstructionServerRowStatus(row);
    saveProductionInstructionServerToDb();
    saveProductionInstructionPlcToDb();

    appendToLog(QStringLiteral("生产指示对比：序号 %1 已确认，写入车型对比第 %2 行，并同步滚动写入空托盘返回底行（映射=%3，产线 %4 / %5 / %6 / %7）")
                    .arg(sequenceNo)
                    .arg(plcTargetRow + 1)
                    .arg(sequenceNo)
                    .arg(productionLine.isEmpty() ? QStringLiteral("（空）") : productionLine)
                    .arg(names.value(0, QString()))
                    .arg(names.value(1, QString()))
                    .arg(names.value(2, QString())),
                false);

    // 新增黄色待对比行后，优先恢复最早暂存的PLC报文。一次只取一条，
    // 若仍无可用行，对比函数会将该报文重新持久化入队，不会形成循环或丢失。
    if (!m_productionInstructionPlcComparePaused
        && m_productionInstructionPlcExceptionReport.isEmpty()
        && !m_productionInstructionPlcPendingReports.isEmpty()) {
        const QStringList pendingReport = m_productionInstructionPlcPendingReports.takeFirst();
        saveProductionInstructionPlcPendingReportsToDb();
        appendToLog(QStringLiteral("生产指示对比：新增待对比行，自动恢复最早一条暂存PLC报文（剩余%1条）")
                        .arg(m_productionInstructionPlcPendingReports.size()),
                    false);
        compareProductionInstructionPlcWithEmptyTrayIn(pendingReport, true);
    }
}

void tcpClient::onProductionInstructionServerCellDoubleClicked(int row, int column)
{
    if (!m_allowProductionInstructionDoubleClickEdit) {
        return;
    }

    if (!m_productionInstructionServerTable || row < ProductionInstructionColumn::kDataStartRow
        || row >= m_productionInstructionServerTable->rowCount()) {
        return;
    }

    const bool isProductionLine = (column == ProductionInstructionColumn::kProductionLine);
    const bool isVehicle = (column >= ProductionInstructionColumn::kVehicleFirst
                            && column <= ProductionInstructionColumn::kVehicleLast);
    if (!isProductionLine && !isVehicle) {
        return;
    }

    if (m_productionInstructionServerConfirmedRows.contains(row)) {
        return;
    }

    QTableWidgetItem *cellItem = m_productionInstructionServerTable->item(row, column);
    if (!cellItem) {
        cellItem = new QTableWidgetItem(QString());
        cellItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionServerTable->setItem(row, column, cellItem);
    }

    const QString oldValue = cellItem->text().trimmed();
    int seqNo = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionServerTable->item(row, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            seqNo = parsedSeq;
        }
    }

    QDialog dialog(this);
    dialog.setMinimumWidth(320);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QComboBox *comboBox = new QComboBox(&dialog);
    comboBox->setEditable(false);

    QString columnName;
    if (isProductionLine) {
        dialog.setWindowTitle(QStringLiteral("修改生产指示产线"));
        columnName = QStringLiteral("产线");
        layout->addWidget(new QLabel(
            QStringLiteral("序号 %1 产线，请选择：").arg(seqNo), &dialog));
        comboBox->addItem(QStringLiteral("1L"), QStringLiteral("1L"));
        comboBox->addItem(QStringLiteral("2L"), QStringLiteral("2L"));
    } else {
        dialog.setWindowTitle(QStringLiteral("修改生产指示车型"));
        columnName =
            QStringLiteral("车型%1").arg(column - ProductionInstructionColumn::kVehicleFirst + 1);
        layout->addWidget(new QLabel(
            QStringLiteral("序号 %1 %2，请选择车型或清空：").arg(seqNo).arg(columnName), &dialog));
        comboBox->addItem(QStringLiteral("（清空）"), QString());
        for (const QString &model : getVehicleModelList()) {
            comboBox->addItem(model, model);
        }
    }

    int currentIndex = 0;
    if (!oldValue.isEmpty()) {
        const int foundIndex = comboBox->findData(oldValue);
        if (foundIndex >= 0) {
            currentIndex = foundIndex;
        } else if (!isProductionLine) {
            comboBox->addItem(oldValue, oldValue);
            currentIndex = comboBox->count() - 1;
        }
    }
    comboBox->setCurrentIndex(currentIndex);
    layout->addWidget(comboBox);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString newValue = comboBox->currentData().toString().trimmed();
    if (newValue == oldValue) {
        return;
    }

    cellItem->setText(newValue);
    if (!saveProductionInstructionServerToDb()) {
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("修改生产指示车型保存失败，表格已从数据库恢复"), true);
        return;
    }

    const auto displayValue = [](const QString &value) {
        return value.isEmpty() ? QStringLiteral("（空）") : value;
    };
    const QString errorMessage =
        QStringLiteral("序号%1 %2：由 %3 修改为 %4")
            .arg(seqNo)
            .arg(columnName)
            .arg(displayValue(oldValue))
            .arg(displayValue(newValue));
    const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    appendProductionInstructionErrorRecord(seqNo, errorTime, errorMessage);

    appendToLog(QStringLiteral("生产指示对比：%1").arg(errorMessage), false);
}

/**
 * @brief 删除车型对比里的一条黄色待对比行，并同步删除左侧对应的生产指示行
 *
 * 用于现场在异常处理里多删了PLC报文、导致后续对比顺序错位时的人工纠正。
 * 只允许删除黄色待对比行（对比失败的红色行请先在“异常处理”里处理）。
 * 删除后右侧、左侧后续行各自上移，并修正其余行的映射序号；空托盘返回不处理。
 */
void tcpClient::deleteProductionInstructionPlcCompareRow(int row)
{
    if (!m_productionInstructionPlcTable || !m_productionInstructionServerTable
        || row < ProductionInstructionColumn::kDataStartRow
        || row >= m_productionInstructionPlcTable->rowCount()) {
        return;
    }

    QStringList plcModels;
    bool hasVehicleData = false;
    for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
         col <= ProductionInstructionColumn::kPlcVehicleLast; ++col) {
        QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
        const QString text = item ? item->text().trimmed() : QString();
        plcModels << text;
        if (!text.isEmpty()) {
            hasVehicleData = true;
        }
    }
    if (!hasVehicleData) {
        return; // 空行无需处理
    }

    const bool isYellow = m_productionInstructionPlcPendingCompareRows.contains(row)
                          || m_productionInstructionPlcSkippedRows.contains(row);
    if (m_productionInstructionPlcMatchSuccessRows.contains(row)
        || m_productionInstructionPlcMatchFailedRows.contains(row) || !isYellow) {
        QMessageBox::information(this, QStringLiteral("无法删除"),
                                 QStringLiteral("只能删除黄色的待对比行。\n"
                                                "对比失败的红色行请先在“异常处理”中处理。"));
        return;
    }

    int plcSeqNo = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionPlcTable->item(row, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            plcSeqNo = parsedSeq;
        }
    }
    int mappedSeq = 0;
    if (QTableWidgetItem *mapItem =
            m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping)) {
        mappedSeq = mapItem->text().trimmed().toInt(); // “手动”行为0
    }

    // 左侧对应行：必须是已确认（灰色）行才一并删除。
    int serverRow = -1;
    QStringList serverModels;
    if (mappedSeq > 0) {
        const int found = findProductionInstructionServerRowBySeq(mappedSeq);
        if (found >= ProductionInstructionColumn::kDataStartRow
            && m_productionInstructionServerConfirmedRows.contains(found)) {
            serverRow = found;
            for (int col = ProductionInstructionColumn::kVehicleFirst;
                 col <= ProductionInstructionColumn::kVehicleLast; ++col) {
                QTableWidgetItem *item = m_productionInstructionServerTable->item(found, col);
                serverModels << (item ? item->text().trimmed() : QString());
            }
        }
    }

    const QString plcText = plcModels.join(QStringLiteral(" / "));
    const QString serverText = serverRow >= 0
                                   ? QStringLiteral("左侧生产指示 序号%1（%2）").arg(mappedSeq).arg(serverModels.join(QStringLiteral(" / ")))
                                   : QStringLiteral("无对应的左侧生产指示行");
    const QString detail = QStringLiteral("车型对比 序号%1（%2）\n%3").arg(plcSeqNo).arg(plcText).arg(serverText);

    if (!showPasswordDialog(QStringLiteral("删除待对比行"),
                            QStringLiteral("请输入密码以删除下列行：\n%1").arg(detail))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认删除"),
                              QStringLiteral("确定删除以下内容吗？删除后后续行会上移，不可恢复。\n\n%1").arg(detail),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("删除待对比行"))) {
        return;
    }

    // 其余状态下标重映射（shift函数不处理“跳过”集合和强制对比行）。
    QSet<int> remappedSkipped;
    for (int r : m_productionInstructionPlcSkippedRows) {
        if (r < row) {
            remappedSkipped.insert(r);
        } else if (r > row) {
            remappedSkipped.insert(r - 1);
        }
    }
    if (m_productionInstructionPlcForcedCompareRow == row) {
        m_productionInstructionPlcForcedCompareRow = -1;
    } else if (m_productionInstructionPlcForcedCompareRow > row) {
        --m_productionInstructionPlcForcedCompareRow;
    }
    if (m_productionInstructionPlcExceptionRow > row) {
        --m_productionInstructionPlcExceptionRow;
    }

    if (serverRow >= ProductionInstructionColumn::kDataStartRow) {
        shiftProductionInstructionServerRowsUp(serverRow);
        adjustProductionInstructionPlcMappingsAfterServerShift(serverRow);
    }
    shiftProductionInstructionPlcWorkRowsUp(row);
    m_productionInstructionPlcSkippedRows = remappedSkipped;
    refreshProductionInstructionPlcRowStatuses();

    const bool tablesSaved = saveProductionInstructionServerToDb(false)
                             && saveProductionInstructionPlcToDb(false)
                             && saveProductionInstructionPlcPendingReportsToDb(false);
    if (!tablesSaved || !commitDatabaseTransaction(db, QStringLiteral("删除待对比行"))) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        appendToLog(QStringLiteral("生产指示对比：删除待对比行保存失败，表格已从数据库恢复"), true);
        return;
    }
    updateProductionInstructionPlcCompareState();

    const QString message = QStringLiteral("空托盘 序号%1（映射%2）现场手动删除待对比行：%3；%4")
                                .arg(plcSeqNo)
                                .arg(mappedSeq > 0 ? QString::number(mappedSeq) : QStringLiteral("-"))
                                .arg(plcText)
                                .arg(serverRow >= 0 ? QStringLiteral("同时删除左侧生产指示序号%1").arg(mappedSeq)
                                                    : QStringLiteral("无对应左侧生产指示行"));
    const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    appendProductionInstructionErrorRecord(plcSeqNo, errorTime, message);
    appendToLog(QStringLiteral("生产指示对比：%1").arg(message), false);
}

void tcpClient::onProductionInstructionPlcCellDoubleClicked(int row, int column)
{
    // 双击序号列：输入密码后删除该待对比行及左侧对应的生产指示行（不受“允许双击修改车型”开关限制，由密码保护）。
    if (column == 0) {
        deleteProductionInstructionPlcCompareRow(row);
        return;
    }

    if (!m_allowProductionInstructionDoubleClickEdit) {
        return;
    }

    if (!m_productionInstructionPlcTable || row < ProductionInstructionColumn::kDataStartRow
        || row >= m_productionInstructionPlcTable->rowCount()) {
        return;
    }

    const bool isProductionLine = (column == ProductionInstructionColumn::kPlcProductionLine);
    const bool isVehicle = (column >= ProductionInstructionColumn::kPlcVehicleFirst
                            && column <= ProductionInstructionColumn::kPlcVehicleLast);
    if (!isProductionLine && !isVehicle) {
        return;
    }

    QTableWidgetItem *cellItem = m_productionInstructionPlcTable->item(row, column);
    if (!cellItem) {
        cellItem = new QTableWidgetItem(QString());
        cellItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionPlcTable->setItem(row, column, cellItem);
    }

    const QString oldValue = cellItem->text().trimmed();
    bool hadVehicleData = false;
    if (isVehicle) {
        for (int vehicleCol = ProductionInstructionColumn::kPlcVehicleFirst;
             vehicleCol <= ProductionInstructionColumn::kPlcVehicleLast; ++vehicleCol) {
            QTableWidgetItem *vehicleItem = m_productionInstructionPlcTable->item(row, vehicleCol);
            if (vehicleItem && !vehicleItem->text().trimmed().isEmpty()) {
                hadVehicleData = true;
                break;
            }
        }
    }
    int seqNo = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionPlcTable->item(row, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            seqNo = parsedSeq;
        }
    }

    QDialog dialog(this);
    dialog.setMinimumWidth(320);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    QComboBox *comboBox = new QComboBox(&dialog);
    comboBox->setEditable(false);

    QString columnName;
    if (isProductionLine) {
        dialog.setWindowTitle(QStringLiteral("修改空托盘产线"));
        columnName = QStringLiteral("产线");
        layout->addWidget(new QLabel(
            QStringLiteral("空托盘 序号 %1 产线，请选择：").arg(seqNo), &dialog));
        comboBox->addItem(QStringLiteral("1L"), QStringLiteral("1L"));
        comboBox->addItem(QStringLiteral("2L"), QStringLiteral("2L"));
    } else {
        dialog.setWindowTitle(QStringLiteral("修改空托盘车型"));
        columnName =
            QStringLiteral("车型%1").arg(column - ProductionInstructionColumn::kPlcVehicleFirst + 1);
        layout->addWidget(new QLabel(
            QStringLiteral("空托盘 序号 %1 %2，请选择车型或清空：").arg(seqNo).arg(columnName),
            &dialog));
        comboBox->addItem(QStringLiteral("（清空）"), QString());
        for (const QString &model : getVehicleModelList()) {
            comboBox->addItem(model, model);
        }
    }

    int currentIndex = 0;
    if (!oldValue.isEmpty()) {
        const int foundIndex = comboBox->findData(oldValue);
        if (foundIndex >= 0) {
            currentIndex = foundIndex;
        } else if (!isProductionLine) {
            comboBox->addItem(oldValue, oldValue);
            currentIndex = comboBox->count() - 1;
        }
    }
    comboBox->setCurrentIndex(currentIndex);
    layout->addWidget(comboBox);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString newValue = comboBox->currentData().toString().trimmed();
    if (newValue == oldValue) {
        return;
    }

    cellItem->setText(newValue);
    const QString oldSource = plcInputSource(m_productionInstructionPlcTable, row);
    // 空白行第一次录入车型即为“手动”入口。即使映射列之前因旧数据/行移动
    // 显示了自动序号，也不能把这次录入误判成左侧确认行。
    if (isVehicle && (!hadVehicleData || oldSource != kPlcInputSourceConfirm)) {
        QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
        if (!mapItem) {
            mapItem = new QTableWidgetItem();
            mapItem->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionPlcTable->setItem(row, ProductionInstructionColumn::kPlcMapping, mapItem);
        }
        mapItem->setData(kPlcInputSourceRole, kPlcInputSourceManual);
        mapItem->setData(kPlcMappedSeqRole, 0);
        mapItem->setText(QStringLiteral("手动"));
        m_productionInstructionPlcPendingCompareRows.insert(row);
        m_productionInstructionPlcMatchSuccessRows.remove(row);
        m_productionInstructionPlcMatchFailedRows.remove(row);
        if (!m_productionInstructionPlcRowTimes.contains(row)
            || m_productionInstructionPlcRowTimes.value(row).trimmed().isEmpty()) {
            m_productionInstructionPlcRowTimes[row] =
                QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        }
    } else if (isVehicle && oldSource == kPlcInputSourceConfirm) {
        QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
        if (mapItem) {
            mapItem->setData(kPlcInputSourceRole, kPlcInputSourceConfirm);
            if (mapItem->data(kPlcMappedSeqRole).toInt() <= 0) {
                mapItem->setData(kPlcMappedSeqRole, seqNo);
            }
            mapItem->setText(mapItem->data(kPlcMappedSeqRole).toInt() > 0
                                 ? QString::number(mapItem->data(kPlcMappedSeqRole).toInt())
                                 : QString());
        }
    }
    refreshPlcMappingDisplay(m_productionInstructionPlcTable, row);
    applyProductionInstructionPlcRowStatus(row);
    if (!saveProductionInstructionPlcToDb()) {
        loadProductionInstructionPlcFromDb();
        appendToLog(QStringLiteral("修改空托盘车型保存失败，表格已从数据库恢复"), true);
        return;
    }

    const auto displayValue = [](const QString &value) {
        return value.isEmpty() ? QStringLiteral("（空）") : value;
    };
    const QString errorMessage =
        QStringLiteral("空托盘 序号%1 %2：由 %3 修改为 %4")
            .arg(seqNo)
            .arg(columnName)
            .arg(displayValue(oldValue))
            .arg(displayValue(newValue));
    const QString errorTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    appendProductionInstructionErrorRecord(seqNo, errorTime, errorMessage);

    appendToLog(QStringLiteral("生产指示对比：%1").arg(errorMessage), false);
}

void tcpClient::onProductionInstructionServerInTransitCellDoubleClicked(int row, int column)
{
    if (!m_allowProductionInstructionDoubleClickEdit) {
        return;
    }
    if (!m_productionInstructionServerInTransitTable || row < 0
        || row >= ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }
    if (column < ProductionInstructionColumn::kInTransitVehicleFirst
        || column > ProductionInstructionColumn::kInTransitVehicleLast) {
        return;
    }

    QTableWidgetItem *cellItem = m_productionInstructionServerInTransitTable->item(row, column);
    if (!cellItem) {
        cellItem = new QTableWidgetItem(QString());
        cellItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionServerInTransitTable->setItem(row, column, cellItem);
    }

    const QString oldModel = inTransitVehicleNameFromItem(cellItem);
    const QStringList modelList = getVehicleModelList();

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("修改实托盘搬出车型"));
    dialog.setMinimumWidth(320);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    const QString columnName = QStringLiteral("车型%1")
                                   .arg(column - ProductionInstructionColumn::kInTransitVehicleFirst + 1);
    int seqNo = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionServerInTransitTable->item(row, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            seqNo = parsedSeq;
        }
    }

    layout->addWidget(new QLabel(
        QStringLiteral("实托盘搬出 序号 %1 %2，请选择车型或清空：").arg(seqNo).arg(columnName),
        &dialog));

    QComboBox *comboBox = new QComboBox(&dialog);
    comboBox->setEditable(false);
    comboBox->addItem(QStringLiteral("（清空）"), QString());
    for (const QString &model : modelList) {
        comboBox->addItem(model, model);
    }

    int currentIndex = 0;
    if (!oldModel.isEmpty()) {
        const int foundIndex = comboBox->findData(oldModel);
        if (foundIndex >= 0) {
            currentIndex = foundIndex;
        } else {
            comboBox->addItem(oldModel, oldModel);
            currentIndex = comboBox->count() - 1;
        }
    }
    comboBox->setCurrentIndex(currentIndex);
    layout->addWidget(comboBox);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString newModel = comboBox->currentData().toString().trimmed();
    if (newModel == oldModel) {
        return;
    }

    setInTransitVehicleCell(cellItem, newModel);
    applyProductionInstructionServerInTransitRowStatus(row);
    if (!saveProductionInstructionServerToDb()) {
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("修改实托盘搬出车型保存失败，表格已从数据库恢复"), true);
        return;
    }

    const auto displayModel = [](const QString &model) {
        return model.isEmpty() ? QStringLiteral("（空）") : model;
    };
    appendToLog(QStringLiteral("实托盘搬出 序号%1 %2：由 %3 修改为 %4")
                    .arg(seqNo)
                    .arg(columnName)
                    .arg(displayModel(oldModel))
                    .arg(displayModel(newModel)),
                false);
}

void tcpClient::onProductionInstructionPlcInTransitCellDoubleClicked(int row, int column)
{
    if (!m_allowProductionInstructionDoubleClickEdit) {
        return;
    }
    if (!m_productionInstructionPlcInTransitTable || row < 0
        || row >= ProductionInstructionColumn::kInTransitRowCount) {
        return;
    }
    if (column < ProductionInstructionColumn::kPlcInTransitVehicleFirst
        || column > ProductionInstructionColumn::kPlcInTransitVehicleLast) {
        return;
    }

    QTableWidgetItem *cellItem = m_productionInstructionPlcInTransitTable->item(row, column);
    if (!cellItem) {
        cellItem = new QTableWidgetItem(QString());
        cellItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionPlcInTransitTable->setItem(row, column, cellItem);
    }

    const QString oldModel = inTransitVehicleNameFromItem(cellItem);
    const QStringList modelList = getVehicleModelList();

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("修改空托盘返回车型"));
    dialog.setMinimumWidth(320);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);
    const QString columnName = QStringLiteral("车型%1")
                                   .arg(column - ProductionInstructionColumn::kPlcInTransitVehicleFirst + 1);
    int seqNo = row + 1;
    if (QTableWidgetItem *seqItem = m_productionInstructionPlcInTransitTable->item(row, 0)) {
        const int parsedSeq = seqItem->text().trimmed().toInt();
        if (parsedSeq > 0) {
            seqNo = parsedSeq;
        }
    }

    layout->addWidget(new QLabel(
        QStringLiteral("空托盘返回 序号 %1 %2，请选择车型或清空：").arg(seqNo).arg(columnName),
        &dialog));

    QComboBox *comboBox = new QComboBox(&dialog);
    comboBox->setEditable(false);
    comboBox->addItem(QStringLiteral("（清空）"), QString());
    for (const QString &model : modelList) {
        comboBox->addItem(model, model);
    }

    int currentIndex = 0;
    if (!oldModel.isEmpty()) {
        const int foundIndex = comboBox->findData(oldModel);
        if (foundIndex >= 0) {
            currentIndex = foundIndex;
        } else {
            comboBox->addItem(oldModel, oldModel);
            currentIndex = comboBox->count() - 1;
        }
    }
    comboBox->setCurrentIndex(currentIndex);
    layout->addWidget(comboBox);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const QString newModel = comboBox->currentData().toString().trimmed();
    if (newModel == oldModel) {
        return;
    }

    setInTransitVehicleCell(cellItem, newModel);
    applyProductionInstructionPlcInTransitRowStatus(row);
    if (!saveProductionInstructionPlcToDb()) {
        loadProductionInstructionPlcFromDb();
        appendToLog(QStringLiteral("修改空托盘返回车型保存失败，表格已从数据库恢复"), true);
        return;
    }

    const auto displayModel = [](const QString &model) {
        return model.isEmpty() ? QStringLiteral("（空）") : model;
    };
    appendToLog(QStringLiteral("空托盘返回 序号%1 %2：由 %3 修改为 %4")
                    .arg(seqNo)
                    .arg(columnName)
                    .arg(displayModel(oldModel))
                    .arg(displayModel(newModel)),
                false);
}

void tcpClient::onProductionInstructionServerInTransitClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空实托盘搬出"),
                            QStringLiteral("请输入密码以清空「实托盘搬出」当前全部车型："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空「实托盘搬出」上路途表中的全部车型吗？"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("清空实托盘搬出"))) {
        loadProductionInstructionServerFromDb();
        return;
    }

    clearProductionInstructionServerInTransitTable(false);
    const bool saved = saveProductionInstructionServerToDb(false);
    const bool committed = saved && commitDatabaseTransaction(db, QStringLiteral("清空实托盘搬出"));
    if (!saved || !committed) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("清空实托盘搬出失败，数据库未保存，界面已恢复"), true);
        return;
    }
    appendToLog(QStringLiteral("已清空实托盘搬出上路途表全部车型，并同步清空数据库"), false);
}

void tcpClient::onProductionInstructionPlcInTransitClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空空托盘返回"),
                            QStringLiteral("请输入密码以清空「空托盘返回」当前全部车型："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空「空托盘返回」上路途表中的全部车型吗？"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("清空空托盘返回"))) {
        loadProductionInstructionPlcFromDb();
        return;
    }

    clearProductionInstructionPlcInTransitTable(false);
    const bool saved = saveProductionInstructionPlcToDb(false);
    const bool committed = saved && commitDatabaseTransaction(db, QStringLiteral("清空空托盘返回"));
    if (!saved || !committed) {
        db.rollback();
        loadProductionInstructionPlcFromDb();
        appendToLog(QStringLiteral("清空空托盘返回失败，数据库未保存，界面已恢复"), true);
        return;
    }
    appendToLog(QStringLiteral("已清空空托盘返回上路途表全部车型，并同步清空数据库"), false);
}

void tcpClient::onProductionInstructionServerWorkClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空生产指示发送"),
                            QStringLiteral("请输入密码以清空「生产指示发送」全部产线与车型："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空「生产指示发送」工作区全部产线与车型数据吗？\n"
                                             "（序号保留，对应数据表同步清空）"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("一键清空生产指示"))) {
        loadProductionInstructionServerFromDb();
        return;
    }

    clearProductionInstructionServerInTransitTable(false);
    clearProductionInstructionServerTable();
    const bool saved = saveProductionInstructionServerToDb(false);
    const bool committed = saved && commitDatabaseTransaction(db, QStringLiteral("一键清空生产指示"));
    if (!saved || !committed) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("一键清空生产指示失败，实托盘搬出路途表和生产指示工作表均已恢复"), true);
        return;
    }
    refreshProductionInstructionServerConfirmButtonBindings();
    appendToLog(QStringLiteral("已一键清空实托盘搬出路途表和生产指示发送工作表，并同步清空数据库"), false);
}

void tcpClient::onProductionInstructionPlcWorkClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空空托盘车型"),
                            QStringLiteral("请输入密码以清空「空托盘车型」全部产线与车型："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空「空托盘车型」工作区全部产线与车型数据吗？\n"
                                             "（序号保留，对应数据表同步清空）"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("一键清空空托盘车型"))) {
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        return;
    }
    clearProductionInstructionPlcInTransitTable(false);
    clearProductionInstructionPlcTable();
    const bool saved = saveProductionInstructionPlcToDb(false)
                       && saveProductionInstructionPlcPendingReportsToDb(false);
    const bool committed = saved && commitDatabaseTransaction(db, QStringLiteral("一键清空空托盘车型"));
    if (!saved || !committed) {
        db.rollback();
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        appendToLog(QStringLiteral("清空空托盘车型失败，空托盘返回路途表、工作表和待处理报文均已恢复"), true);
        return;
    }
    appendToLog(QStringLiteral("已一键清空空托盘返回路途表、车型对比工作表和待处理报文，并同步清空数据库"), false);
}

void tcpClient::clearProductionInstructionServerInTransitTable(bool persist)
{
    if (!m_productionInstructionServerInTransitTable) {
        return;
    }
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
             col <= ProductionInstructionColumn::kInTransitVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionServerInTransitTable->item(row, col);
            if (!item) {
                item = new QTableWidgetItem(QString());
                m_productionInstructionServerInTransitTable->setItem(row, col, item);
            }
            setInTransitVehicleCell(item, QString());
        }
        applyProductionInstructionServerInTransitRowStatus(row);
    }
    if (persist) {
        saveProductionInstructionServerToDb();
    }
}

void tcpClient::clearProductionInstructionPlcInTransitTable(bool persist)
{
    if (!m_productionInstructionPlcInTransitTable) {
        return;
    }
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        for (int col = ProductionInstructionColumn::kPlcInTransitMapping;
             col <= ProductionInstructionColumn::kPlcInTransitVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(row, col);
            if (!item) {
                item = new QTableWidgetItem(QString());
                item->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcInTransitTable->setItem(row, col, item);
            }
            if (col >= ProductionInstructionColumn::kPlcInTransitVehicleFirst
                && col <= ProductionInstructionColumn::kPlcInTransitVehicleLast) {
                setInTransitVehicleCell(item, QString());
            } else {
                item->setText(QString());
            }
        }
        applyProductionInstructionPlcInTransitRowStatus(row);
    }
    m_productionInstructionPlcInTransitSuccessRows.clear();
    m_productionInstructionPlcInTransitFailedRows.clear();
    if (persist) {
        saveProductionInstructionPlcToDb();
    }
}

void tcpClient::clearProductionInstructionServerTable()
{
    if (!m_productionInstructionServerTable) {
        return;
    }

    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        clearProductionInstructionServerRow(row);
    }
    m_productionInstructionServerRowTimes.clear();
}

void tcpClient::clearProductionInstructionPlcTable()
{
    if (!m_productionInstructionPlcTable) {
        return;
    }

    const int rowCount = m_productionInstructionPlcTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        clearProductionInstructionPlcWorkRow(row);
    }
    m_productionInstructionPlcRowTimes.clear();
    m_productionInstructionPlcPendingReports.clear();
    m_productionInstructionPlcSkippedRows.clear();
    m_productionInstructionPlcExceptionRow = -1;
    m_productionInstructionPlcExceptionReport.clear();
    m_productionInstructionPlcComparePaused = false;
    updateProductionInstructionPlcCompareState();
}

bool tcpClient::isProductionInstructionServerTableFull() const
{
    if (!m_productionInstructionServerTable) {
        return false;
    }

    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        for (int col = ProductionInstructionColumn::kVehicleFirst; col <= ProductionInstructionColumn::kVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            if (!item || item->text().trimmed().isEmpty()) {
                return false;
            }
        }
    }
    return rowCount > ProductionInstructionColumn::kDataStartRow;
}

bool tcpClient::isProductionInstructionPlcTableFull() const
{
    if (!m_productionInstructionPlcTable) {
        return false;
    }

    const int rowCount = m_productionInstructionPlcTable->rowCount();
    for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
        bool hasData = false;
        for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
             col <= ProductionInstructionColumn::kPlcVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
            if (item && !item->text().trimmed().isEmpty()) {
                hasData = true;
                break;
            }
        }
        if (!hasData) {
            return false;
        }
    }
    return rowCount > ProductionInstructionColumn::kDataStartRow;
}

bool tcpClient::saveProductionInstructionServerToHistory()
{
    if (!m_productionInstructionServerTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("保存生产指示历史失败：数据库未连接"), true);
        return false;
    }

    const QString archiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_server_history "
        "(archive_time, record_time, seq_no, production_line, vehicle1, vehicle2, vehicle3, confirmed) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?)"));

    int savedCount = 0;
    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        auto cellText = [this, row](int col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            return item ? item->text().trimmed() : QString();
        };

        const QString v1 = cellText(ProductionInstructionColumn::kVehicle1);
        const QString v2 = cellText(ProductionInstructionColumn::kVehicle2);
        const QString v3 = cellText(ProductionInstructionColumn::kVehicle3);
        if (v1.isEmpty() && v2.isEmpty() && v3.isEmpty()) {
            continue;
        }

        const QString recordTime = m_productionInstructionServerRowTimes.value(row);
        query.addBindValue(archiveTime);
        query.addBindValue(recordTime);
        query.addBindValue(row + 1);
        query.addBindValue(cellText(ProductionInstructionColumn::kProductionLine));
        query.addBindValue(v1);
        query.addBindValue(v2);
        query.addBindValue(v3);
        query.addBindValue(m_productionInstructionServerConfirmedRows.contains(row) ? 1 : 0);
        if (!query.exec()) {
            appendToLog(QStringLiteral("保存生产指示历史第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(query.lastError().text()),
                        true);
            return false;
        }
        ++savedCount;
    }

    if (savedCount > 0) {
        appendToLog(QStringLiteral("生产指示对比：已将 %1 行生产指示保存到历史（%2）")
                        .arg(savedCount)
                        .arg(archiveTime),
                    false);
    }
    return true;
}

bool tcpClient::saveProductionInstructionPlcToHistory()
{
    if (!m_productionInstructionPlcTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return false;
    }

    const QString archiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_plc_history "
        "(archive_time, record_time, seq_no, mapped_seq, production_line, vehicle1, vehicle2, vehicle3, "
        "pending_compare, compare_status) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));

    int savedCount = 0;
    const int rowCount = m_productionInstructionPlcTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        auto cellText = [this, row](int col) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
            return item ? item->text().trimmed() : QString();
        };

        const QString v1 = cellText(ProductionInstructionColumn::kPlcVehicle1);
        const QString v2 = cellText(ProductionInstructionColumn::kPlcVehicle2);
        const QString v3 = cellText(ProductionInstructionColumn::kPlcVehicle3);
        if (v1.isEmpty() && v2.isEmpty() && v3.isEmpty()) {
            continue;
        }

        int compareStatus = 0;
        if (m_productionInstructionPlcMatchSuccessRows.contains(row)) {
            compareStatus = 2;
        } else if (m_productionInstructionPlcMatchFailedRows.contains(row)) {
            compareStatus = 3;
        } else if (m_productionInstructionPlcPendingCompareRows.contains(row)) {
            compareStatus = 1;
        }

        const QString recordTime = m_productionInstructionPlcRowTimes.value(row);
        query.addBindValue(archiveTime);
        query.addBindValue(recordTime);
        query.addBindValue(row + 1);
        query.addBindValue(cellText(ProductionInstructionColumn::kPlcMapping));
        query.addBindValue(cellText(ProductionInstructionColumn::kPlcProductionLine));
        query.addBindValue(v1);
        query.addBindValue(v2);
        query.addBindValue(v3);
        query.addBindValue(compareStatus == 1 ? 1 : 0);
        query.addBindValue(compareStatus);
        if (!query.exec()) {
            appendToLog(QStringLiteral("保存空托盘车型历史第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(query.lastError().text()),
                        true);
            return false;
        }
        ++savedCount;
    }

    if (savedCount > 0) {
        appendToLog(QStringLiteral("生产指示对比：已将 %1 行空托盘车型保存到历史（%2）")
                        .arg(savedCount)
                        .arg(archiveTime),
                    false);
    }
    return true;
}

bool tcpClient::saveProductionInstructionErrorsToHistory()
{
    if (!m_productionInstructionErrorTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("保存报错记录历史失败：数据库未连接"), true);
        return false;
    }

    const QString archiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_errors_history "
        "(archive_time, seq_no, error_time, error_message) VALUES (?, ?, ?, ?)"));

    int savedCount = 0;
    const int rowCount = m_productionInstructionErrorTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        QTableWidgetItem *seqItem = m_productionInstructionErrorTable->item(row, 0);
        QTableWidgetItem *timeItem = m_productionInstructionErrorTable->item(row, 1);
        QTableWidgetItem *msgItem = m_productionInstructionErrorTable->item(row, 2);

        const QString errorTime = timeItem ? timeItem->text().trimmed() : QString();
        const QString errorMessage = msgItem ? msgItem->text().trimmed() : QString();
        if (errorTime.isEmpty() && errorMessage.isEmpty()) {
            continue;
        }

        query.addBindValue(archiveTime);
        query.addBindValue(seqItem ? seqItem->text().toInt() : (row + 1));
        query.addBindValue(errorTime);
        query.addBindValue(errorMessage);
        if (!query.exec()) {
            appendToLog(QStringLiteral("保存报错记录历史第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(query.lastError().text()),
                        true);
            return false;
        }
        ++savedCount;
    }

    if (savedCount > 0) {
        appendToLog(QStringLiteral("生产指示对比：已将 %1 条报错记录保存到历史（%2）")
                        .arg(savedCount)
                        .arg(archiveTime),
                    false);
    }
    return true;
}

void tcpClient::clearProductionInstructionErrorTable()
{
    if (!m_productionInstructionErrorTable) {
        return;
    }
    m_productionInstructionErrorTable->setRowCount(0);
}

void tcpClient::archiveReadyProductionInstructionRowsToHistory()
{
    if (!m_productionInstructionServerTable || !m_productionInstructionPlcTable) {
        return;
    }

    // 保存规则：黄色待对比行必须保留；其余有车型数据的右侧行均可归档。
    // 手动行没有左侧映射，也要能够独立进入PLC历史并从工作区清除。
    struct EligibleRow {
        int plcRow = -1;
        int compareStatus = 0;
    };
    QVector<EligibleRow> eligibleRows;
    const int plcRowCount = m_productionInstructionPlcTable->rowCount();
    for (int plcRow = ProductionInstructionColumn::kDataStartRow; plcRow < plcRowCount; ++plcRow) {
        const bool isCompared = m_productionInstructionPlcMatchSuccessRows.contains(plcRow)
                                || m_productionInstructionPlcMatchFailedRows.contains(plcRow);
        // 颜色状态以成功/失败优先；即使旧状态集合残留 pending 标记，
        // 画面为红色或绿色的行也不能被误判为黄色。
        if (!isCompared
            && (m_productionInstructionPlcPendingCompareRows.contains(plcRow)
                || m_productionInstructionPlcSkippedRows.contains(plcRow))) {
            continue;
        }

        bool hasVehicleData = false;
        for (int col = ProductionInstructionColumn::kPlcVehicleFirst;
             col <= ProductionInstructionColumn::kPlcVehicleLast; ++col) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(plcRow, col);
            if (item && !item->text().trimmed().isEmpty()) {
                hasVehicleData = true;
                break;
            }
        }
        if (!hasVehicleData) {
            continue;
        }

        EligibleRow eligible;
        eligible.plcRow = plcRow;
        if (m_productionInstructionPlcMatchSuccessRows.contains(plcRow)) {
            eligible.compareStatus = 2;
        } else if (m_productionInstructionPlcMatchFailedRows.contains(plcRow)) {
            eligible.compareStatus = 3;
        }
        eligibleRows.append(eligible);
    }

    if (eligibleRows.isEmpty()) {
        appendToLog(QStringLiteral("生产指示对比：无可保存的非黄色工作行（黄色待对比行和路上7行均保留）"),
                    false);
        return;
    }

    std::sort(eligibleRows.begin(), eligibleRows.end(), [](const EligibleRow &a, const EligibleRow &b) {
        return a.plcRow > b.plcRow;
    });

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("生产指示对比：保存历史"))) {
        loadProductionInstructionServerFromDb();
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        return;
    }

    int savedCount = 0;
    int savedServerCount = 0;
    bool saveFailed = false;
    for (const EligibleRow &eligible : eligibleRows) {
        int mappedSeq = 0;
        if (QTableWidgetItem *mapItem =
                m_productionInstructionPlcTable->item(eligible.plcRow, ProductionInstructionColumn::kPlcMapping)) {
            mappedSeq = mapItem->text().trimmed().toInt();
        }
        int serverRow = findProductionInstructionServerRowBySeq(mappedSeq);

        // 有有效映射时同步归档并清除左侧行；手动行/失效映射只处理右侧行。
        if (serverRow >= ProductionInstructionColumn::kDataStartRow) {
            if (!saveProductionInstructionServerRowToHistory(serverRow)) {
                saveFailed = true;
                break;
            }
        }
        if (!saveProductionInstructionPlcRowToHistory(eligible.plcRow, eligible.compareStatus)) {
            saveFailed = true;
            break;
        }
        if (serverRow >= ProductionInstructionColumn::kDataStartRow) {
            shiftProductionInstructionServerRowsUp(serverRow);
            adjustProductionInstructionPlcMappingsAfterServerShift(serverRow);
            ++savedServerCount;
        }

        if (m_productionInstructionPlcExceptionRow == eligible.plcRow) {
            m_productionInstructionPlcExceptionRow = -1;
            m_productionInstructionPlcExceptionReport.clear();
            m_productionInstructionPlcComparePaused = false;
        } else if (m_productionInstructionPlcExceptionRow > eligible.plcRow) {
            --m_productionInstructionPlcExceptionRow;
        }
        shiftProductionInstructionPlcWorkRowsUp(eligible.plcRow);
        ++savedCount;
    }

    const bool tablesSaved = !saveFailed
                             && saveProductionInstructionServerToDb(false)
                             && saveProductionInstructionPlcToDb(false)
                             && saveProductionInstructionPlcPendingReportsToDb(false);
    const bool committed = tablesSaved
                           && commitDatabaseTransaction(db, QStringLiteral("生产指示对比：保存历史"));
    if (!tablesSaved || !committed) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        appendToLog(QStringLiteral("生产指示对比：保存历史失败，本次表格变动已全部回滚"), true);
        return;
    }

    updateProductionInstructionPlcCompareState();
    appendToLog(QStringLiteral("生产指示对比：已保存并清除右侧 %1 行非黄色数据，其中同步处理左侧 %2 行；黄色待对比行和路上7行保留")
                    .arg(savedCount)
                    .arg(savedServerCount),
                false);
}

void tcpClient::archiveProductionInstructionServerTable(bool autoTriggered)
{
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("归档生产指示"))) {
        return;
    }
    if (!saveProductionInstructionServerToHistory()) {
        db.rollback();
        return;
    }
    clearProductionInstructionServerTable();
    if (!saveProductionInstructionServerToDb(false)
        || !commitDatabaseTransaction(db, QStringLiteral("归档生产指示"))) {
        db.rollback();
        loadProductionInstructionServerFromDb();
        appendToLog(QStringLiteral("归档生产指示失败，工作表已从数据库恢复"), true);
        return;
    }
    appendToLog(autoTriggered
                    ? QStringLiteral("生产指示对比：生产指示表格已满（%1行），已自动保存到历史并清空")
                          .arg(kProductionInstructionRowCount)
                    : QStringLiteral("生产指示对比：生产指示已手动保存到历史并清空"),
                false);
}

void tcpClient::archiveProductionInstructionPlcTable(bool autoTriggered)
{
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("归档空托盘车型"))) {
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        return;
    }
    const bool historySaved = saveProductionInstructionPlcToHistory();
    if (historySaved) {
        clearProductionInstructionPlcTable();
    }
    const bool saved = historySaved
                       && saveProductionInstructionPlcToDb(false)
                       && saveProductionInstructionPlcPendingReportsToDb(false);
    const bool committed = saved && commitDatabaseTransaction(db, QStringLiteral("归档空托盘车型"));
    if (!saved || !committed) {
        db.rollback();
        loadProductionInstructionPlcFromDb();
        loadProductionInstructionPlcPendingReportsFromDb();
        appendToLog(QStringLiteral("归档空托盘车型失败，工作表和待处理报文均已恢复"), true);
        return;
    }
    appendToLog(autoTriggered
                    ? QStringLiteral("生产指示对比：空托盘车型表格已满（%1行），已自动保存到历史并清空")
                          .arg(kProductionInstructionRowCount)
                    : QStringLiteral("生产指示对比：空托盘车型已手动保存到历史并清空"),
                false);
}

void tcpClient::archiveProductionInstructionErrorsTable(bool autoTriggered)
{
    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("归档报错记录"))) {
        return;
    }
    if (!saveProductionInstructionErrorsToHistory()) {
        db.rollback();
        return;
    }
    clearProductionInstructionErrorTable();
    if (!saveProductionInstructionErrorsToDb(false)
        || !commitDatabaseTransaction(db, QStringLiteral("归档报错记录"))) {
        db.rollback();
        loadProductionInstructionErrorsFromDb();
        appendToLog(QStringLiteral("归档报错记录失败，当前报错表已从数据库恢复"), true);
        return;
    }
    appendToLog(autoTriggered
                    ? QStringLiteral("生产指示对比：报错记录已满，已自动保存到历史并清空")
                    : QStringLiteral("生产指示对比：报错记录已手动保存到历史并清空"),
                false);
}

void tcpClient::onProductionInstructionServerSaveToHistoryClicked()
{
    if (!showPasswordDialog(QStringLiteral("密码验证"),
                            QStringLiteral("请输入密码以保存生产指示到历史:"))) {
        return;
    }
    archiveReadyProductionInstructionRowsToHistory();
}

void tcpClient::onProductionInstructionPlcSaveToHistoryClicked()
{
    // 右侧保存到历史按钮已禁用，保留空实现以防误触
}

void tcpClient::onProductionInstructionErrorsSaveToHistoryClicked()
{
    archiveProductionInstructionErrorsTable(false);
}

bool tcpClient::appendProductionInstructionVehicleName(const QString &modelName,
                                                         const QString &productionLine)
{
    if (!m_productionInstructionServerTable || modelName.isEmpty()) {
        return false;
    }

    const QString receiveTime =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const int rowCount = m_productionInstructionServerTable->rowCount();
    const QString normalizedLine = productionLine.trimmed();

    auto rowProductionLine = [this](int row) -> QString {
        QTableWidgetItem *lineItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kProductionLine);
        return lineItem ? lineItem->text().trimmed() : QString();
    };

    auto rowHasVehicleData = [this](int row) -> bool {
        for (int col = ProductionInstructionColumn::kVehicleFirst; col <= ProductionInstructionColumn::kVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            if (item && !item->text().trimmed().isEmpty()) {
                return true;
            }
        }
        return false;
    };

    auto rowHasEmptyVehicleSlot = [this](int row) -> bool {
        for (int col = ProductionInstructionColumn::kVehicleFirst; col <= ProductionInstructionColumn::kVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            if (!item || item->text().trimmed().isEmpty()) {
                return true;
            }
        }
        return false;
    };

    auto rowIsBlank = [this, &rowProductionLine, &rowHasVehicleData](int row) -> bool {
        return !rowHasVehicleData(row) && rowProductionLine(row).isEmpty();
    };

    auto findTargetRow = [&]() -> int {
        for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
            if (m_productionInstructionServerConfirmedRows.contains(row)) {
                continue;
            }
            if (rowProductionLine(row) != normalizedLine) {
                continue;
            }
            if (rowHasEmptyVehicleSlot(row)) {
                return row;
            }
        }

        for (int row = ProductionInstructionColumn::kDataStartRow; row < rowCount; ++row) {
            if (m_productionInstructionServerConfirmedRows.contains(row)) {
                continue;
            }
            if (rowIsBlank(row)) {
                return row;
            }
        }
        return -1;
    };

    auto writeToRow = [this, &modelName, &normalizedLine, &receiveTime](int row) -> bool {
        QTableWidgetItem *lineItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kProductionLine);
        if (!lineItem) {
            lineItem = new QTableWidgetItem();
            lineItem->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionServerTable->setItem(row, ProductionInstructionColumn::kProductionLine,
                                                        lineItem);
        }
        if (!normalizedLine.isEmpty()) {
            lineItem->setText(normalizedLine);
        }

        for (int col = ProductionInstructionColumn::kVehicleFirst; col <= ProductionInstructionColumn::kVehicleLast;
             ++col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            if (item && !item->text().trimmed().isEmpty()) {
                continue;
            }
            if (!item) {
                item = new QTableWidgetItem();
                item->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionServerTable->setItem(row, col, item);
            }
            item->setText(modelName);
            m_productionInstructionServerRowTimes[row] = receiveTime;
            return true;
        }
        return false;
    };

    int targetRow = findTargetRow();
    if (targetRow >= 0 && writeToRow(targetRow)) {
        return true;
    }

    if (isProductionInstructionServerTableFull()) {
        // 左侧满表时，右侧仍可能通过“映射”引用其中的已确认计划行。
        // 这里不能再整体归档并清空，否则旧映射会在序号复用后误指向新计划。
        // 保留全部现有行并拒绝本次追加；assembly_plan 累计基准只推进到
        // 实际成功写入的数量，待现场完成对比腾出空间后，服务端重发即可补写。
        appendToLog(QStringLiteral("生产指示表格已满，仍有计划行待处理，已保留现有表格和PLC映射"), true);
    }

    appendToLog(QStringLiteral("生产指示表格已满，无法写入车型: %1（产线 %2）")
                    .arg(modelName, normalizedLine.isEmpty() ? QStringLiteral("（空）") : normalizedLine),
                true);
    return false;
}

QStringList tcpClient::handleModelBindingPalletCountChange(const QString &modelName, int oldCount,
                                                           int newCount, bool writeRealtimeRecord,
                                                           const QString &productionLine,
                                                           bool appendToProductionInstructionTable)
{
    QStringList appendedNames;
    if (modelName.isEmpty() || oldCount == newCount) {
        return appendedNames;
    }

    const int delta = newCount - oldCount;
    if (delta <= 0) {
        return appendedNames;
    }

    if (appendToProductionInstructionTable) {
        appendedNames.reserve(delta);
        for (int i = 0; i < delta; ++i) {
            if (appendProductionInstructionVehicleName(modelName, productionLine)) {
                appendedNames << modelName;
            }
        }
    }

    if (writeRealtimeRecord) {
        if (!appendedNames.isEmpty()) {
            if (!saveProductionInstructionServerToDb()) {
                loadProductionInstructionServerFromDb();
                appendToLog(QStringLiteral("托数变化保存生产指示失败，表格已从数据库恢复"), true);
                return QStringList();
            }
            appendProductionInstructionRealtimeRecord(appendedNames.join(QStringLiteral(",")));
        }
    }

    return appendedNames;
}

bool tcpClient::saveProductionInstructionServerToDb(bool manageTransaction)
{
    if (!m_productionInstructionServerTable || !m_productionInstructionServerInTransitTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (manageTransaction) {
        if (!beginDatabaseTransaction(db, QStringLiteral("保存生产指示"))) {
            return false;
        }
    } else if (!db.isOpen()) {
        return false;
    }

    QSqlQuery delQuery(db);
    if (!delQuery.exec(QStringLiteral("DELETE FROM production_instruction_server"))) {
        appendToLog(QStringLiteral("清空生产指示服务端表失败: %1").arg(delQuery.lastError().text()), true);
        if (manageTransaction) {
            db.rollback();
        }
        return false;
    }

    QSqlQuery insQuery(db);
    insQuery.prepare(QStringLiteral(
        "INSERT INTO production_instruction_server (seq_no, production_line, vehicle1, vehicle2, vehicle3, "
        "confirmed, record_time) VALUES (?, ?, ?, ?, ?, ?, ?)"));

    // 路上区：seq 1-7（无产线）；存库只写纯车型名，不含测试显示的代码行
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        auto vehicleName = [this, row](int col) {
            return inTransitVehicleNameFromItem(m_productionInstructionServerInTransitTable->item(row, col));
        };
        insQuery.addBindValue(row + 1);
        insQuery.addBindValue(QString());
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kInTransitVehicle1));
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kInTransitVehicle2));
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kInTransitVehicle3));
        insQuery.addBindValue(0);
        insQuery.addBindValue(QString());
        if (!insQuery.exec()) {
            appendToLog(QStringLiteral("保存生产指示服务端路上区第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(insQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }

    // 工作区：seq 8+
    const int rowCount = m_productionInstructionServerTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        auto cellText = [this, row](int col) {
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            return item ? item->text().trimmed() : QString();
        };

        const int seqNo = row + ProductionInstructionColumn::kWorkDbSeqOffset;
        insQuery.addBindValue(seqNo);
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kProductionLine));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kVehicle1));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kVehicle2));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kVehicle3));
        insQuery.addBindValue(m_productionInstructionServerConfirmedRows.contains(row) ? 1 : 0);
        insQuery.addBindValue(m_productionInstructionServerRowTimes.value(row));
        if (!insQuery.exec()) {
            appendToLog(QStringLiteral("保存生产指示服务端工作区第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(insQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }

    if (manageTransaction && !commitDatabaseTransaction(db, QStringLiteral("保存生产指示"))) {
        return false;
    }
    return true;
}

void tcpClient::loadProductionInstructionServerFromDb()
{
    if (!m_productionInstructionServerTable || !m_productionInstructionServerInTransitTable) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    m_productionInstructionServerConfirmedRows.clear();
    m_productionInstructionServerRowTimes.clear();

    // 清空路上区显示
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        for (int col = ProductionInstructionColumn::kInTransitVehicleFirst;
             col <= ProductionInstructionColumn::kInTransitVehicleLast;
             ++col) {
            if (QTableWidgetItem *item = m_productionInstructionServerInTransitTable->item(row, col)) {
                setInTransitVehicleCell(item, QString());
            }
        }
    }

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT seq_no, production_line, vehicle1, vehicle2, vehicle3, confirmed, record_time "
            "FROM production_instruction_server ORDER BY seq_no"))) {
        qWarning() << "加载生产指示服务端表失败:" << query.lastError().text();
        return;
    }

    if (!query.next()) {
        refreshProductionInstructionInTransitRowStatuses();
        updateProductionInstructionServerConfirmButtons();
        return;
    }

    do {
        const int seqNo = query.value(0).toInt();
        if (seqNo >= 1 && seqNo <= ProductionInstructionColumn::kInTransitRowCount) {
            const int row = seqNo - 1;
            for (int i = 0; i < 3; ++i) {
                const int col = ProductionInstructionColumn::kInTransitVehicleFirst + i;
                QTableWidgetItem *item = m_productionInstructionServerInTransitTable->item(row, col);
                if (!item) {
                    item = new QTableWidgetItem();
                    m_productionInstructionServerInTransitTable->setItem(row, col, item);
                }
                setInTransitVehicleCell(item, query.value(2 + i).toString());
            }
            continue;
        }

        if (seqNo < ProductionInstructionColumn::kWorkDbSeqOffset) {
            continue;
        }
        const int row = seqNo - ProductionInstructionColumn::kWorkDbSeqOffset;
        if (row < 0 || row >= m_productionInstructionServerTable->rowCount()) {
            continue;
        }

        QTableWidgetItem *lineItem =
            m_productionInstructionServerTable->item(row, ProductionInstructionColumn::kProductionLine);
        if (!lineItem) {
            lineItem = new QTableWidgetItem();
            lineItem->setTextAlignment(Qt::AlignCenter);
            m_productionInstructionServerTable->setItem(row, ProductionInstructionColumn::kProductionLine,
                                                        lineItem);
        }
        lineItem->setText(query.value(1).toString());

        for (int i = 0; i < 3; ++i) {
            const int col = ProductionInstructionColumn::kVehicleFirst + i;
            QTableWidgetItem *item = m_productionInstructionServerTable->item(row, col);
            if (!item) {
                item = new QTableWidgetItem();
                item->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionServerTable->setItem(row, col, item);
            }
            item->setText(query.value(2 + i).toString());
        }

        if (query.value(5).toInt() != 0) {
            m_productionInstructionServerConfirmedRows.insert(row);
        }

        const QString recordTime = query.value(6).toString().trimmed();
        if (!recordTime.isEmpty()) {
            m_productionInstructionServerRowTimes[row] = recordTime;
        }
    } while (query.next());

    refreshProductionInstructionInTransitRowStatuses();
    updateProductionInstructionServerConfirmButtons();
}

bool tcpClient::saveProductionInstructionPlcToDb(bool manageTransaction)
{
    if (!m_productionInstructionPlcTable || !m_productionInstructionPlcInTransitTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (manageTransaction) {
        if (!beginDatabaseTransaction(db, QStringLiteral("保存生产指示PLC"))) {
            return false;
        }
    } else if (!db.isOpen()) {
        return false;
    }

    QSqlQuery delQuery(db);
    if (!delQuery.exec(QStringLiteral("DELETE FROM production_instruction_plc"))) {
        appendToLog(QStringLiteral("清空生产指示PLC表失败: %1").arg(delQuery.lastError().text()), true);
        if (manageTransaction) {
            db.rollback();
        }
        return false;
    }

    QSqlQuery insQuery(db);
    insQuery.prepare(QStringLiteral(
        "INSERT INTO production_instruction_plc (seq_no, mapped_seq, production_line, vehicle1, vehicle2, "
        "vehicle3, pending_compare, record_time, compare_status, input_source) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));

    // 空托盘返回区：seq 1-7，保存确认时带入的映射、产线和车型（车型只存纯名称）。
    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        auto cellText = [this, row](int col) {
            QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(row, col);
            return item ? item->text().trimmed() : QString();
        };
        auto vehicleName = [this, row](int col) {
            return inTransitVehicleNameFromItem(m_productionInstructionPlcInTransitTable->item(row, col));
        };

        int compareStatus = 0;
        if (m_productionInstructionPlcInTransitSuccessRows.contains(row)) {
            compareStatus = 2;
        } else if (m_productionInstructionPlcInTransitFailedRows.contains(row)) {
            compareStatus = 3;
        }

        insQuery.addBindValue(row + 1);
        const QString mapping = cellText(ProductionInstructionColumn::kPlcInTransitMapping);
        insQuery.addBindValue(mapping.isEmpty() ? QVariant() : QVariant(mapping.toInt()));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kPlcInTransitProductionLine));
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kPlcInTransitVehicle1));
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kPlcInTransitVehicle2));
        insQuery.addBindValue(vehicleName(ProductionInstructionColumn::kPlcInTransitVehicle3));
        insQuery.addBindValue(0);
        insQuery.addBindValue(QString());
        insQuery.addBindValue(compareStatus);
        insQuery.addBindValue(mapping.isEmpty() ? QString() : kPlcInputSourceConfirm);
        if (!insQuery.exec()) {
            appendToLog(QStringLiteral("保存生产指示PLC路上区第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(insQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }

    // 工作区：seq 8+
    const int rowCount = m_productionInstructionPlcTable->rowCount();
    for (int row = 0; row < rowCount; ++row) {
        auto cellText = [this, row](int col) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
            return item ? item->text().trimmed() : QString();
        };

        int compareStatus = 0;
        if (m_productionInstructionPlcMatchSuccessRows.contains(row)) {
            compareStatus = 2;
        } else if (m_productionInstructionPlcMatchFailedRows.contains(row)) {
            compareStatus = 3;
        } else if (m_productionInstructionPlcPendingCompareRows.contains(row)) {
            compareStatus = 1;
        }

        const int seqNo = row + ProductionInstructionColumn::kWorkDbSeqOffset;
        QString inputSource = plcInputSource(m_productionInstructionPlcTable, row);
        const QString mappedText = cellText(ProductionInstructionColumn::kPlcMapping);
        bool hasRowData = false;
        for (int col = ProductionInstructionColumn::kPlcProductionLine;
             col <= ProductionInstructionColumn::kPlcVehicleLast; ++col) {
            if (!cellText(col).isEmpty()) {
                hasRowData = true;
                break;
            }
        }
        insQuery.addBindValue(seqNo);
        if (!hasRowData) {
            inputSource.clear();
            insQuery.addBindValue(QVariant());
            setPlcInputSource(m_productionInstructionPlcTable, row, QString());
            if (QTableWidgetItem *mapItem =
                    m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping)) {
                mapItem->setData(kPlcMappedSeqRole, 0);
            }
            m_productionInstructionPlcPendingCompareRows.remove(row);
            m_productionInstructionPlcMatchSuccessRows.remove(row);
            m_productionInstructionPlcMatchFailedRows.remove(row);
        } else if (inputSource == kPlcInputSourceManual) {
            insQuery.addBindValue(QVariant());
        } else if (mappedText.isEmpty()) {
            insQuery.addBindValue(QVariant());
            setPlcInputSource(m_productionInstructionPlcTable, row, kPlcInputSourceManual);
            inputSource = kPlcInputSourceManual;
        } else {
            const int mappedSeq = mappedText.toInt();
            insQuery.addBindValue(mappedSeq > 0 ? QVariant(mappedSeq) : QVariant());
            if (inputSource.isEmpty()) {
                // 只有左侧确认写入时才是 confirm；没有来源标记的数字映射
                // 可能是旧逻辑自动生成的序号，应按手动录入保存。
                setPlcInputSource(m_productionInstructionPlcTable, row, kPlcInputSourceManual);
                inputSource = kPlcInputSourceManual;
                if (QTableWidgetItem *mapItem =
                        m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping)) {
                    mapItem->setData(kPlcMappedSeqRole, 0);
                }
            }
        }
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kPlcProductionLine));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kPlcVehicle1));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kPlcVehicle2));
        insQuery.addBindValue(cellText(ProductionInstructionColumn::kPlcVehicle3));
        insQuery.addBindValue(compareStatus == 1 ? 1 : 0);
        insQuery.addBindValue(m_productionInstructionPlcRowTimes.value(row));
        insQuery.addBindValue(compareStatus);
        insQuery.addBindValue(inputSource);
        refreshPlcMappingDisplay(m_productionInstructionPlcTable, row);
        if (!insQuery.exec()) {
            appendToLog(QStringLiteral("保存生产指示PLC工作区第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(insQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }
    if (manageTransaction && !commitDatabaseTransaction(db, QStringLiteral("保存生产指示PLC"))) {
        return false;
    }
    return true;
}

void tcpClient::loadProductionInstructionPlcFromDb()
{
    if (!m_productionInstructionPlcTable || !m_productionInstructionPlcInTransitTable) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    m_productionInstructionPlcPendingCompareRows.clear();
    m_productionInstructionPlcMatchSuccessRows.clear();
    m_productionInstructionPlcMatchFailedRows.clear();
    m_productionInstructionPlcInTransitSuccessRows.clear();
    m_productionInstructionPlcInTransitFailedRows.clear();
    m_productionInstructionPlcRowTimes.clear();

    for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
        for (int col = ProductionInstructionColumn::kPlcInTransitMapping;
             col <= ProductionInstructionColumn::kPlcInTransitVehicleLast;
             ++col) {
            if (QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(row, col)) {
                item->setText(QString());
            }
        }
    }
    for (int row = 0; row < m_productionInstructionPlcTable->rowCount(); ++row) {
        for (int col = ProductionInstructionColumn::kPlcMapping;
             col <= ProductionInstructionColumn::kPlcVehicleLast;
             ++col) {
            if (QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col)) {
                item->setText(QString());
            }
        }
    }

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT seq_no, production_line, vehicle1, vehicle2, vehicle3, pending_compare, record_time, "
            "compare_status, mapped_seq, input_source FROM production_instruction_plc ORDER BY seq_no"))) {
        qWarning() << "加载生产指示PLC表失败:" << query.lastError().text();
        return;
    }

    if (!query.next()) {
        refreshProductionInstructionPlcRowStatuses();
        refreshProductionInstructionInTransitRowStatuses();
        return;
    }

    const QSqlRecord rec = query.record();
    const int mappedSeqIdx = rec.indexOf(QStringLiteral("mapped_seq"));
    const int inputSourceIdx = rec.indexOf(QStringLiteral("input_source"));

    do {
        const int seqNo = query.value(0).toInt();

        int compareStatus = 0;
        if (query.record().count() >= 8) {
            compareStatus = query.value(7).toInt();
        }
        if (compareStatus == 0 && query.record().count() >= 6 && query.value(5).toInt() != 0) {
            compareStatus = 1;
        }

        if (seqNo >= 1 && seqNo <= ProductionInstructionColumn::kInTransitRowCount) {
            // 旧版本由空托盘搬入写入的路上区记录没有 confirm 来源标记，升级后不再显示。
            const QString inputSource = inputSourceIdx >= 0
                                            ? query.value(inputSourceIdx).toString().trimmed()
                                            : QString();
            if (inputSource != kPlcInputSourceConfirm) {
                continue;
            }
            const int row = seqNo - 1;
            QTableWidgetItem *mappingItem =
                m_productionInstructionPlcInTransitTable->item(
                    row, ProductionInstructionColumn::kPlcInTransitMapping);
            if (!mappingItem) {
                mappingItem = new QTableWidgetItem();
                mappingItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcInTransitTable->setItem(
                    row, ProductionInstructionColumn::kPlcInTransitMapping, mappingItem);
            }
            mappingItem->setText(mappedSeqIdx >= 0 && !query.value(mappedSeqIdx).isNull()
                                     ? QString::number(query.value(mappedSeqIdx).toInt())
                                     : QString());

            QTableWidgetItem *lineItem =
                m_productionInstructionPlcInTransitTable->item(
                    row, ProductionInstructionColumn::kPlcInTransitProductionLine);
            if (!lineItem) {
                lineItem = new QTableWidgetItem();
                lineItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcInTransitTable->setItem(
                    row, ProductionInstructionColumn::kPlcInTransitProductionLine, lineItem);
            }
            lineItem->setText(query.value(1).toString());

            for (int i = 0; i < 3; ++i) {
                const int col = ProductionInstructionColumn::kPlcInTransitVehicleFirst + i;
                QTableWidgetItem *item = m_productionInstructionPlcInTransitTable->item(row, col);
                if (!item) {
                    item = new QTableWidgetItem();
                    m_productionInstructionPlcInTransitTable->setItem(row, col, item);
                }
                setInTransitVehicleCell(item, query.value(2 + i).toString());
            }
            if (compareStatus == 2) {
                m_productionInstructionPlcInTransitSuccessRows.insert(row);
            } else if (compareStatus == 3) {
                m_productionInstructionPlcInTransitFailedRows.insert(row);
            }
            continue;
        }

        if (seqNo < ProductionInstructionColumn::kWorkDbSeqOffset) {
            continue;
        }
        const int row = seqNo - ProductionInstructionColumn::kWorkDbSeqOffset;
        if (row < 0 || row >= m_productionInstructionPlcTable->rowCount()) {
            continue;
        }

        auto setPlcCell = [this, row](int col, const QString &text) {
            QTableWidgetItem *item = m_productionInstructionPlcTable->item(row, col);
            if (!item) {
                item = new QTableWidgetItem();
                item->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcTable->setItem(row, col, item);
            }
            item->setText(text);
        };

        if (mappedSeqIdx >= 0 && !query.value(mappedSeqIdx).isNull()) {
            const int mappedSeq = query.value(mappedSeqIdx).toInt();
            QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
            if (!mapItem) {
                mapItem = new QTableWidgetItem();
                mapItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcTable->setItem(row, ProductionInstructionColumn::kPlcMapping, mapItem);
            }
            mapItem->setData(kPlcMappedSeqRole, mappedSeq);
            mapItem->setData(kPlcInputSourceRole, QStringLiteral("confirm"));
            mapItem->setText(mappedSeq > 0 ? QString::number(mappedSeq) : QString());
        } else {
            // 兼容旧数据：无映射时默认同行号
            QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
            if (!mapItem) {
                mapItem = new QTableWidgetItem();
                mapItem->setTextAlignment(Qt::AlignCenter);
                m_productionInstructionPlcTable->setItem(row, ProductionInstructionColumn::kPlcMapping, mapItem);
            }
            mapItem->setData(kPlcMappedSeqRole, row + 1);
            mapItem->setData(kPlcInputSourceRole, QStringLiteral("confirm"));
            mapItem->setText(QString::number(row + 1));
        }

        setPlcCell(ProductionInstructionColumn::kPlcProductionLine, query.value(1).toString());
        for (int i = 0; i < 3; ++i) {
            setPlcCell(ProductionInstructionColumn::kPlcVehicleFirst + i, query.value(2 + i).toString());
        }

        bool hasRowData = false;
        for (int col = ProductionInstructionColumn::kPlcProductionLine;
             col <= ProductionInstructionColumn::kPlcVehicleLast; ++col) {
            QTableWidgetItem *dataItem = m_productionInstructionPlcTable->item(row, col);
            if (dataItem && !dataItem->text().trimmed().isEmpty()) {
                hasRowData = true;
                break;
            }
        }

        const QString inputSource = inputSourceIdx >= 0 ? query.value(inputSourceIdx).toString().trimmed() : QString();
        if (!hasRowData) {
            setPlcInputSource(m_productionInstructionPlcTable, row, QString());
            if (QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping)) {
                mapItem->setData(kPlcMappedSeqRole, 0);
            }
            m_productionInstructionPlcPendingCompareRows.remove(row);
        } else if (inputSource == kPlcInputSourceManual) {
            setPlcInputSource(m_productionInstructionPlcTable, row, kPlcInputSourceManual);
            QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
            if (mapItem) {
                mapItem->setData(kPlcMappedSeqRole, 0);
            }
            m_productionInstructionPlcPendingCompareRows.insert(row);
        } else {
            setPlcInputSource(m_productionInstructionPlcTable, row, kPlcInputSourceConfirm);
            QTableWidgetItem *mapItem = m_productionInstructionPlcTable->item(row, ProductionInstructionColumn::kPlcMapping);
            if (mapItem) {
                const int mappedSeq = mapItem->data(kPlcMappedSeqRole).toInt();
                mapItem->setData(kPlcMappedSeqRole, mappedSeq > 0 ? mappedSeq : (row + 1));
            }
        }

        if (compareStatus == 2) {
            m_productionInstructionPlcMatchSuccessRows.insert(row);
        } else if (compareStatus == 3) {
            m_productionInstructionPlcMatchFailedRows.insert(row);
        } else if (compareStatus == 1 && hasRowData) {
            m_productionInstructionPlcPendingCompareRows.insert(row);
        }

        const QString recordTime = query.value(6).toString().trimmed();
        if (!recordTime.isEmpty()) {
            m_productionInstructionPlcRowTimes[row] = recordTime;
        }
        refreshPlcMappingDisplay(m_productionInstructionPlcTable, row);
    } while (query.next());

    refreshProductionInstructionPlcRowStatuses();
    refreshProductionInstructionInTransitRowStatuses();
}

bool tcpClient::saveProductionInstructionErrorsToDb(bool manageTransaction)
{
    if (!m_productionInstructionErrorTable) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (manageTransaction) {
        if (!beginDatabaseTransaction(db, QStringLiteral("保存生产指示报错记录"))) {
            return false;
        }
    } else if (!db.isOpen()) {
        appendToLog(QStringLiteral("保存生产指示报错记录失败：数据库未连接"), true);
        return false;
    }

    QSqlQuery delQuery(db);
    if (!delQuery.exec(QStringLiteral("DELETE FROM production_instruction_errors"))) {
        appendToLog(QStringLiteral("清空生产指示报错记录表失败: %1").arg(delQuery.lastError().text()), true);
        if (manageTransaction) {
            db.rollback();
        }
        return false;
    }

    QSqlQuery insQuery(db);
    insQuery.prepare(QStringLiteral(
        "INSERT INTO production_instruction_errors (seq_no, error_time, error_message) VALUES (?, ?, ?)"));

    const int rowCount = m_productionInstructionErrorTable->rowCount();
    // 当前UI第0行是最新记录，反向写入数据库以保持自增id的时间顺序。
    for (int row = rowCount - 1; row >= 0; --row) {
        QTableWidgetItem *seqItem = m_productionInstructionErrorTable->item(row, 0);
        QTableWidgetItem *timeItem = m_productionInstructionErrorTable->item(row, 1);
        QTableWidgetItem *msgItem = m_productionInstructionErrorTable->item(row, 2);
        if (!timeItem && !msgItem) {
            continue;
        }

        const QString errorTime = timeItem ? timeItem->text().trimmed() : QString();
        const QString errorMessage = msgItem ? msgItem->text().trimmed() : QString();
        if (errorTime.isEmpty() && errorMessage.isEmpty()) {
            continue;
        }

        insQuery.addBindValue(seqItem ? seqItem->text().toInt() : (row + 1));
        insQuery.addBindValue(errorTime);
        insQuery.addBindValue(errorMessage);
        if (!insQuery.exec()) {
            appendToLog(QStringLiteral("保存生产指示报错记录第 %1 行失败: %2")
                            .arg(row + 1)
                            .arg(insQuery.lastError().text()),
                        true);
            if (manageTransaction) {
                db.rollback();
            }
            return false;
        }
    }
    if (manageTransaction
        && !commitDatabaseTransaction(db, QStringLiteral("保存生产指示报错记录"))) {
        return false;
    }
    return true;
}

void tcpClient::loadProductionInstructionErrorsFromDb()
{
    if (!m_productionInstructionErrorTable) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT seq_no, error_time, error_message "
            "FROM production_instruction_errors ORDER BY id DESC"))) {
        qWarning() << "加载生产指示报错记录表失败:" << query.lastError().text();
        return;
    }

    m_productionInstructionErrorTable->setRowCount(0);
    int row = 0;
    while (query.next()) {
        m_productionInstructionErrorTable->insertRow(row);

        QTableWidgetItem *seqItem = new QTableWidgetItem(query.value(0).toString());
        seqItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionErrorTable->setItem(row, 0, seqItem);

        QTableWidgetItem *timeItem = new QTableWidgetItem(query.value(1).toString());
        timeItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionErrorTable->setItem(row, 1, timeItem);

        QTableWidgetItem *msgItem = new QTableWidgetItem(query.value(2).toString());
        msgItem->setTextAlignment(Qt::AlignCenter);
        const QString errorMessage = msgItem->text();
        if (!errorMessage.isEmpty()) {
            msgItem->setToolTip(errorMessage);
        }
        m_productionInstructionErrorTable->setItem(row, 2, msgItem);
        ++row;
    }
}

void tcpClient::loadProductionInstructionFromDb()
{
    loadProductionInstructionServerFromDb();
    loadProductionInstructionPlcFromDb();
    loadProductionInstructionPlcPendingReportsFromDb();
    loadProductionInstructionErrorsFromDb();
    ensureProductionInstructionRealtimeTable();
    loadProductionInstructionRealtimeFromDb();
}

void tcpClient::ensureProductionInstructionRealtimeTable()
{
    if (m_productionInstructionRealtimeTable) {
        return;
    }

    m_productionInstructionRealtimeTable = new QTableWidget();
    m_productionInstructionRealtimeTable->setColumnCount(3);
    m_productionInstructionRealtimeTable->setHorizontalHeaderLabels(
        QStringList() << QStringLiteral("时间") << QStringLiteral("生产指示车型") << QStringLiteral("班次"));
    m_productionInstructionRealtimeTable->verticalHeader()->setVisible(false);
    m_productionInstructionRealtimeTable->setAlternatingRowColors(true);
    m_productionInstructionRealtimeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_productionInstructionRealtimeTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_productionInstructionRealtimeTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_productionInstructionRealtimeTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_productionInstructionRealtimeTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_productionInstructionRealtimeTable->setRowCount(0);
}

void tcpClient::insertProductionInstructionRealtimeRecordToDb(const QString &recordTime,
                                                              const QString &vehicleNames,
                                                              const QString &shiftType)
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO production_instruction_realtime (record_time, vehicle_names, shift_type) "
        "VALUES (?, ?, ?)"));
    query.addBindValue(recordTime);
    query.addBindValue(vehicleNames);
    query.addBindValue(shiftType);
    if (!query.exec()) {
        appendToLog(QStringLiteral("保存实时记录失败: %1").arg(query.lastError().text()), true);
    }
}

QString tcpClient::productionInstructionRealtimeShiftLabel()
{
    QString shiftType = getCurrentShift();
    if (shiftType == QStringLiteral("夜班")) {
        shiftType = QStringLiteral("晚班");
    }
    return shiftType;
}

void tcpClient::clearProductionInstructionRealtimeRecords()
{
    ensureProductionInstructionRealtimeTable();
    if (m_productionInstructionRealtimeTable) {
        m_productionInstructionRealtimeTable->setRowCount(0);
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral("DELETE FROM production_instruction_realtime"))) {
        appendToLog(QStringLiteral("清空生产指示实时记录失败: %1").arg(query.lastError().text()), true);
        return;
    }

    appendToLog(QStringLiteral("生产指示对比：已清空实时记录（%1）")
                    .arg(productionInstructionRealtimeShiftLabel()),
                false);
}

void tcpClient::purgeNonCurrentShiftProductionInstructionRealtimeRecords()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    QSqlQuery selectQuery(db);
    if (!selectQuery.exec(QStringLiteral(
            "SELECT id, record_time FROM production_instruction_realtime"))) {
        qWarning() << "查询生产指示实时记录失败:" << selectQuery.lastError().text();
        return;
    }

    QList<int> idsToDelete;
    while (selectQuery.next()) {
        const int id = selectQuery.value(0).toInt();
        const QDateTime recordDateTime = QDateTime::fromString(
            selectQuery.value(1).toString(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!isDateTimeInCurrentShiftWindow(recordDateTime)) {
            idsToDelete.append(id);
        }
    }

    if (idsToDelete.isEmpty()) {
        return;
    }

    QStringList placeholders;
    placeholders.reserve(idsToDelete.size());
    for (int i = 0; i < idsToDelete.size(); ++i) {
        placeholders << QStringLiteral("?");
    }

    QSqlQuery deleteQuery(db);
    deleteQuery.prepare(QStringLiteral("DELETE FROM production_instruction_realtime WHERE id IN (%1)")
                          .arg(placeholders.join(QStringLiteral(","))));
    for (int id : idsToDelete) {
        deleteQuery.addBindValue(id);
    }
    if (!deleteQuery.exec()) {
        qWarning() << "清理非当前班次实时记录失败:" << deleteQuery.lastError().text();
    }
}

void tcpClient::loadProductionInstructionRealtimeFromDb()
{
    ensureProductionInstructionRealtimeTable();

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    purgeNonCurrentShiftProductionInstructionRealtimeRecords();

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT record_time, vehicle_names, shift_type "
            "FROM production_instruction_realtime "
            "ORDER BY id DESC"))) {
        qWarning() << "加载生产指示实时记录失败:" << query.lastError().text();
        return;
    }

    m_productionInstructionRealtimeTable->setRowCount(0);
    while (query.next()) {
        const QDateTime recordDateTime = QDateTime::fromString(
            query.value(0).toString(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!isDateTimeInCurrentShiftWindow(recordDateTime)) {
            continue;
        }

        const int row = m_productionInstructionRealtimeTable->rowCount();
        m_productionInstructionRealtimeTable->insertRow(row);

        QTableWidgetItem *timeItem = new QTableWidgetItem(query.value(0).toString());
        timeItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionRealtimeTable->setItem(row, 0, timeItem);

        QTableWidgetItem *vehicleItem = new QTableWidgetItem(query.value(1).toString());
        vehicleItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionRealtimeTable->setItem(row, 1, vehicleItem);

        QTableWidgetItem *shiftItem = new QTableWidgetItem(query.value(2).toString());
        shiftItem->setTextAlignment(Qt::AlignCenter);
        m_productionInstructionRealtimeTable->setItem(row, 2, shiftItem);
    }
}

void tcpClient::appendProductionInstructionRealtimeRecord(const QString &vehicleNames)
{
    if (vehicleNames.trimmed().isEmpty()) {
        return;
    }

    ensureProductionInstructionRealtimeTable();
    purgeNonCurrentShiftProductionInstructionRealtimeRecords();

    const QString recordTime = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const QString shiftType = productionInstructionRealtimeShiftLabel();

    insertProductionInstructionRealtimeRecordToDb(recordTime, vehicleNames, shiftType);
    loadProductionInstructionRealtimeFromDb();
}

void tcpClient::setupProductionInstructionRealtimeRecordDialog()
{
    ensureProductionInstructionRealtimeTable();
    loadProductionInstructionRealtimeFromDb();

    if (!m_productionInstructionRealtimeRecordDialog) {
        m_productionInstructionRealtimeRecordDialog = new QDialog(this);
        m_productionInstructionRealtimeRecordDialog->setWindowTitle(QStringLiteral("实时记录"));
        m_productionInstructionRealtimeRecordDialog->setMinimumSize(900, 500);
        m_productionInstructionRealtimeRecordDialog->resize(1000, 600);
        m_productionInstructionRealtimeRecordDialog->setAttribute(Qt::WA_DeleteOnClose, false);

        QVBoxLayout *layout = new QVBoxLayout(m_productionInstructionRealtimeRecordDialog);
        layout->setContentsMargins(12, 12, 12, 12);
        layout->addWidget(m_productionInstructionRealtimeTable, 1);
    }

    m_productionInstructionRealtimeRecordDialog->show();
    m_productionInstructionRealtimeRecordDialog->raise();
    m_productionInstructionRealtimeRecordDialog->activateWindow();
}

void tcpClient::appendProductionInstructionErrorRecord(int seqNo, const QString &errorTime,
                                                       const QString &errorMessage)
{
    if (!m_productionInstructionErrorTable) {
        return;
    }

    // 最新错误始终显示在最上方。
    const int row = 0;
    m_productionInstructionErrorTable->insertRow(row);

    QTableWidgetItem *seqItem = new QTableWidgetItem(QString::number(seqNo));
    seqItem->setTextAlignment(Qt::AlignCenter);
    m_productionInstructionErrorTable->setItem(row, 0, seqItem);

    QTableWidgetItem *timeItem = new QTableWidgetItem(errorTime);
    timeItem->setTextAlignment(Qt::AlignCenter);
    m_productionInstructionErrorTable->setItem(row, 1, timeItem);

    QTableWidgetItem *msgItem = new QTableWidgetItem(errorMessage);
    msgItem->setTextAlignment(Qt::AlignCenter);
    if (!errorMessage.isEmpty()) {
        msgItem->setToolTip(errorMessage);
    }
    m_productionInstructionErrorTable->setItem(row, 2, msgItem);

    if (!saveProductionInstructionErrorsToDb()) {
        loadProductionInstructionErrorsFromDb();
        appendToLog(QStringLiteral("保存生产指示报错记录失败，报错表已从数据库恢复"), true);
    }
}

void tcpClient::syncModelBindingLastPalletCountsFromUi()
{
    m_modelBindingLastPalletCount.clear();
    if (!ui || !ui->tableWidgetVehicleBinding) {
        return;
    }

    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem *codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
        QTableWidgetItem *palletItem = ui->tableWidgetVehicleBinding->item(row, 5);
        if (!codeItem) {
            continue;
        }
        const QString vehicleCode = codeItem->text().trimmed();
        if (vehicleCode.isEmpty()) {
            continue;
        }
        m_modelBindingLastPalletCount[vehicleCode] = palletItem ? palletItem->text().toInt() : 0;
    }
}

bool tcpClient::areAllModelBindingPalletCountsZero() const
{
    if (!ui || !ui->tableWidgetVehicleBinding || ui->tableWidgetVehicleBinding->rowCount() == 0) {
        return false;
    }

    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
        if (!nameItem || nameItem->text().trimmed().isEmpty()) {
            continue;
        }
        QTableWidgetItem *palletItem = ui->tableWidgetVehicleBinding->item(row, 5);
        const int count = palletItem ? palletItem->text().toInt() : 0;
        if (count != 0) {
            return false;
        }
    }
    return true;
}

void tcpClient::setupProductionInstructionHistoryRecordDialog()
{
    if (m_productionInstructionHistoryRecordDialog) {
        return;
    }

    m_productionInstructionHistoryRecordDialog = new QDialog(this);
    m_productionInstructionHistoryRecordDialog->setWindowTitle(QStringLiteral("历史记录"));
    m_productionInstructionHistoryRecordDialog->setMinimumSize(1280, 700);
    m_productionInstructionHistoryRecordDialog->resize(1600, 900);
    m_productionInstructionHistoryRecordDialog->setAttribute(Qt::WA_DeleteOnClose, false);

    QVBoxLayout *mainLayout = new QVBoxLayout(m_productionInstructionHistoryRecordDialog);

    QHBoxLayout *filterLayout = new QHBoxLayout();
    filterLayout->addWidget(new QLabel(QStringLiteral("记录类型："),
                                       m_productionInstructionHistoryRecordDialog));

    m_productionInstructionHistoryTypeCombo = new QComboBox(m_productionInstructionHistoryRecordDialog);
    m_productionInstructionHistoryTypeCombo->addItem(QStringLiteral("生产指示"),
                                                     QStringLiteral("server"));
    m_productionInstructionHistoryTypeCombo->addItem(QStringLiteral("车型对比"),
                                                     QStringLiteral("plc"));
    m_productionInstructionHistoryTypeCombo->addItem(QStringLiteral("报错记录"),
                                                     QStringLiteral("errors"));
    filterLayout->addWidget(m_productionInstructionHistoryTypeCombo, 1);

    filterLayout->addWidget(new QLabel(QStringLiteral("日期："),
                                       m_productionInstructionHistoryRecordDialog));

    m_productionInstructionHistoryDateModeCombo = new QComboBox(m_productionInstructionHistoryRecordDialog);
    m_productionInstructionHistoryDateModeCombo->addItem(QStringLiteral("全部"));
    m_productionInstructionHistoryDateModeCombo->addItem(QStringLiteral("指定日期"));
    filterLayout->addWidget(m_productionInstructionHistoryDateModeCombo);

    m_productionInstructionHistoryDateEdit = new QDateEdit(m_productionInstructionHistoryRecordDialog);
    m_productionInstructionHistoryDateEdit->setCalendarPopup(true);
    m_productionInstructionHistoryDateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    m_productionInstructionHistoryDateEdit->setDate(QDate::currentDate());
    m_productionInstructionHistoryDateEdit->setEnabled(false);
    filterLayout->addWidget(m_productionInstructionHistoryDateEdit);

    QPushButton *viewButton = new QPushButton(QStringLiteral("查看"),
                                              m_productionInstructionHistoryRecordDialog);
    viewButton->setMinimumWidth(80);
    filterLayout->addWidget(viewButton);

    QPushButton *deleteButton = new QPushButton(QStringLiteral("删除记录"),
                                                m_productionInstructionHistoryRecordDialog);
    deleteButton->setMinimumWidth(80);
    filterLayout->addWidget(deleteButton);

    mainLayout->addLayout(filterLayout);

    m_productionInstructionHistoryTable = new QTableWidget(m_productionInstructionHistoryRecordDialog);
    m_productionInstructionHistoryTable->setAlternatingRowColors(true);
    m_productionInstructionHistoryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_productionInstructionHistoryTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_productionInstructionHistoryTable->verticalHeader()->setVisible(false);
    m_productionInstructionHistoryTable->setWordWrap(false);
    m_productionInstructionHistoryTable->setTextElideMode(Qt::ElideNone);
    m_productionInstructionHistoryTable->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_productionInstructionHistoryTable->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_productionInstructionHistoryTable->verticalHeader()->setDefaultSectionSize(38);
    m_productionInstructionHistoryTable->horizontalHeader()->setMinimumSectionSize(60);
    m_productionInstructionHistoryTable->horizontalHeader()->setStretchLastSection(false);
    mainLayout->addWidget(m_productionInstructionHistoryTable, 1);

    connect(m_productionInstructionHistoryDateModeCombo,
            QOverload<int>::of(&QComboBox::currentIndexChanged),
            this,
            [this](int index) {
                if (m_productionInstructionHistoryDateEdit) {
                    m_productionInstructionHistoryDateEdit->setEnabled(index == 1);
                }
            });
    connect(viewButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionHistoryViewClicked);
    connect(deleteButton, &QPushButton::clicked, this,
            &tcpClient::onProductionInstructionHistoryDeleteClicked);
}

void tcpClient::loadProductionInstructionHistoryRecords()
{
    if (!m_productionInstructionHistoryTable || !m_productionInstructionHistoryTypeCombo
        || !m_productionInstructionHistoryDateModeCombo) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("生产指示对比：数据库未连接，无法查询历史记录"), true);
        return;
    }

    const QString typeKey = m_productionInstructionHistoryTypeCombo->currentData().toString();
    const bool filterByDate = (m_productionInstructionHistoryDateModeCombo->currentIndex() == 1);
    const QString datePrefix = filterByDate && m_productionInstructionHistoryDateEdit
                                   ? m_productionInstructionHistoryDateEdit->date().toString(
                                         QStringLiteral("yyyy-MM-dd"))
                                   : QString();

    QString sql;
    QStringList headers;
    QString dateFilterColumn;
    if (typeKey == QStringLiteral("server")) {
        headers << QStringLiteral("序号") << QStringLiteral("时间") << QStringLiteral("产线")
                << QStringLiteral("车型1") << QStringLiteral("车型2") << QStringLiteral("车型3");
        dateFilterColumn = QStringLiteral("record_time");
        sql = QStringLiteral(
            "SELECT seq_no, record_time, production_line, vehicle1, vehicle2, vehicle3 "
            "FROM production_instruction_server_history");
    } else if (typeKey == QStringLiteral("plc")) {
        headers << QStringLiteral("序号") << QStringLiteral("映射/来源") << QStringLiteral("时间")
                << QStringLiteral("状态") << QStringLiteral("产线") << QStringLiteral("车型1")
                << QStringLiteral("车型2") << QStringLiteral("车型3");
        dateFilterColumn = QStringLiteral("COALESCE(NULLIF(record_time, ''), archive_time)");
        sql = QStringLiteral(
            "SELECT seq_no, mapped_seq, COALESCE(NULLIF(record_time, ''), archive_time), "
            "compare_status, production_line, vehicle1, vehicle2, "
            "vehicle3, input_source FROM production_instruction_plc_history");
    } else {
        headers << QStringLiteral("序号") << QStringLiteral("时间") << QStringLiteral("报错信息");
        dateFilterColumn = QStringLiteral("error_time");
        sql = QStringLiteral(
            "SELECT seq_no, error_time, error_message "
            "FROM production_instruction_errors_history");
    }

    if (filterByDate && !datePrefix.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + dateFilterColumn + QStringLiteral(" LIKE ?");
    }

    if (typeKey == QStringLiteral("errors")) {
        sql += QStringLiteral(" ORDER BY error_time DESC, seq_no ASC");
    } else {
        sql += QStringLiteral(" ORDER BY ") + dateFilterColumn + QStringLiteral(" DESC, seq_no ASC");
    }

    QSqlQuery query(db);
    query.prepare(sql);
    if (filterByDate && !datePrefix.isEmpty()) {
        query.addBindValue(datePrefix + QStringLiteral("%"));
    }

    if (!query.exec()) {
        appendToLog(QStringLiteral("生产指示对比：查询历史记录失败: %1").arg(query.lastError().text()),
                    true);
        return;
    }

    m_productionInstructionHistoryTable->clear();
    m_productionInstructionHistoryTable->setColumnCount(headers.size());
    m_productionInstructionHistoryTable->setHorizontalHeaderLabels(headers);
    m_productionInstructionHistoryTable->setRowCount(0);

    auto plcCompareStatusText = [](int compareStatus) -> QString {
        switch (compareStatus) {
        case 1:
            return QStringLiteral("待对比");
        case 2:
            return QStringLiteral("对比成功");
        case 4:
            return QStringLiteral("人工确认通过");
        case 3:
            return QStringLiteral("对比失败");
        default:
            return QString();
        }
    };

    auto plcCompareStatusBrush = [](int compareStatus) -> QBrush {
        static const QColor kPendingCompareColor(255, 236, 139);
        static const QColor kMatchSuccessColor(180, 230, 180);
        static const QColor kMatchFailedColor(255, 180, 180);
        switch (compareStatus) {
        case 1:
            return QBrush(kPendingCompareColor);
        case 2:
        case 4:
            return QBrush(kMatchSuccessColor);
        case 3:
            return QBrush(kMatchFailedColor);
        default:
            return QBrush();
        }
    };

    const QSqlRecord historyRecord = query.record();
    const int inputSourceIdx = historyRecord.indexOf(QStringLiteral("input_source"));

    int row = 0;
    while (query.next()) {
        m_productionInstructionHistoryTable->insertRow(row);

        if (typeKey == QStringLiteral("plc")) {
            const int compareStatus = query.value(3).toInt();
            const QString inputSource = inputSourceIdx >= 0 ? query.value(inputSourceIdx).toString().trimmed()
                                                            : QString();
            const QString mappedDisplay =
                inputSource == kPlcInputSourceManual ? QStringLiteral("手动") : query.value(1).toString();

            const QStringList cellTexts = {
                query.value(0).toString(),
                mappedDisplay,
                query.value(2).toString(),
                plcCompareStatusText(compareStatus),
                query.value(4).toString(),
                query.value(5).toString(),
                query.value(6).toString(),
                query.value(7).toString(),
            };

            const QBrush statusBrush = plcCompareStatusBrush(compareStatus);
            const bool hasStatusBrush = (compareStatus >= 1 && compareStatus <= 4);

            for (int col = 0; col < cellTexts.size(); ++col) {
                QTableWidgetItem *item = new QTableWidgetItem(cellTexts.value(col));
                item->setTextAlignment(Qt::AlignCenter);
                if (!cellTexts.value(col).isEmpty()) {
                    item->setToolTip(cellTexts.value(col));
                }
                if (hasStatusBrush && col >= 5) {
                    item->setBackground(statusBrush);
                }
                m_productionInstructionHistoryTable->setItem(row, col, item);
            }
        } else {
            for (int col = 0; col < headers.size(); ++col) {
                const QString text = query.value(col).toString();
                QTableWidgetItem *item = new QTableWidgetItem(text);
                item->setTextAlignment(Qt::AlignCenter);
                if (!text.isEmpty()) {
                    item->setToolTip(text);
                }
                m_productionInstructionHistoryTable->setItem(row, col, item);
            }
        }
        ++row;
    }

    QHeaderView *historyHeader = m_productionInstructionHistoryTable->horizontalHeader();
    historyHeader->setStretchLastSection(false);

    if (typeKey == QStringLiteral("server")) {
        historyHeader->setSectionResizeMode(0, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(0, 70);
        historyHeader->setSectionResizeMode(1, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(1, 190);
        historyHeader->setSectionResizeMode(2, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(2, 100);
        for (int col = 3; col <= 5; ++col) {
            historyHeader->setSectionResizeMode(col, QHeaderView::Fixed);
            m_productionInstructionHistoryTable->setColumnWidth(col, 240);
        }
    } else if (typeKey == QStringLiteral("plc")) {
        historyHeader->setSectionResizeMode(0, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(0, 70);
        historyHeader->setSectionResizeMode(1, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(1, 70);
        historyHeader->setSectionResizeMode(2, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(2, 190);
        historyHeader->setSectionResizeMode(3, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(3, 110);
        historyHeader->setSectionResizeMode(4, QHeaderView::Stretch);
        m_productionInstructionHistoryTable->setColumnWidth(4, 100);
        for (int col = 5; col <= 7; ++col) {
            historyHeader->setSectionResizeMode(col, QHeaderView::Fixed);
            m_productionInstructionHistoryTable->setColumnWidth(col, 240);
        }
    } else {
        historyHeader->setSectionResizeMode(0, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(0, 70);
        historyHeader->setSectionResizeMode(1, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(1, 190);
        historyHeader->setSectionResizeMode(2, QHeaderView::Fixed);
        m_productionInstructionHistoryTable->setColumnWidth(2, 900);
    }
}

void tcpClient::onProductionInstructionHistoryViewClicked()
{
    loadProductionInstructionHistoryRecords();
}

int tcpClient::deleteProductionInstructionHistoryByType(const QString &typeKey, const QDate &cutoffDate)
{
    QString tableName;
    QString timeColumn;
    if (typeKey == QStringLiteral("server")) {
        tableName = QStringLiteral("production_instruction_server_history");
        timeColumn = QStringLiteral("record_time");
    } else if (typeKey == QStringLiteral("plc")) {
        tableName = QStringLiteral("production_instruction_plc_history");
        timeColumn = QStringLiteral("record_time");
    } else if (typeKey == QStringLiteral("errors")) {
        tableName = QStringLiteral("production_instruction_errors_history");
        timeColumn = QStringLiteral("error_time");
    } else {
        return -1;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return -1;
    }

    const QString dateStr = cutoffDate.toString(QStringLiteral("yyyy-MM-dd"));
    const QString countSql =
        QStringLiteral("SELECT COUNT(*) FROM %1 WHERE DATE(%2) <= ?").arg(tableName, timeColumn);
    const QString deleteSql =
        QStringLiteral("DELETE FROM %1 WHERE DATE(%2) <= ?").arg(tableName, timeColumn);

    QSqlQuery countQuery(db);
    countQuery.prepare(countSql);
    countQuery.addBindValue(dateStr);
    if (!countQuery.exec() || !countQuery.next()) {
        return -1;
    }

    const int deleteCount = countQuery.value(0).toInt();
    if (deleteCount == 0) {
        return 0;
    }

    QSqlQuery deleteQuery(db);
    deleteQuery.prepare(deleteSql);
    deleteQuery.addBindValue(dateStr);
    if (!deleteQuery.exec()) {
        return -1;
    }

    return deleteCount;
}

void tcpClient::onProductionInstructionHistoryDeleteClicked()
{
    if (!showPasswordDialog(QStringLiteral("密码验证"),
                            QStringLiteral("请输入密码以删除历史记录:"))) {
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("删除历史记录"));
    dialog.setMinimumWidth(420);

    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QLabel *typeHint = new QLabel(QStringLiteral("请选择要删除的记录类型："), &dialog);
    layout->addWidget(typeHint);

    QCheckBox *selectAllCheckBox = new QCheckBox(QStringLiteral("全选"), &dialog);
    QCheckBox *serverCheckBox =
        new QCheckBox(QStringLiteral("生产指示"), &dialog);
    QCheckBox *plcCheckBox =
        new QCheckBox(QStringLiteral("空托盘车型"), &dialog);
    QCheckBox *errorsCheckBox =
        new QCheckBox(QStringLiteral("报错记录"), &dialog);

    serverCheckBox->setChecked(true);
    plcCheckBox->setChecked(true);
    errorsCheckBox->setChecked(true);
    selectAllCheckBox->setChecked(true);

    layout->addWidget(selectAllCheckBox);
    layout->addWidget(serverCheckBox);
    layout->addWidget(plcCheckBox);
    layout->addWidget(errorsCheckBox);

    auto syncSelectAllState = [selectAllCheckBox, serverCheckBox, plcCheckBox, errorsCheckBox]() {
        selectAllCheckBox->blockSignals(true);
        selectAllCheckBox->setChecked(serverCheckBox->isChecked() && plcCheckBox->isChecked()
                                      && errorsCheckBox->isChecked());
        selectAllCheckBox->blockSignals(false);
    };

    QObject::connect(selectAllCheckBox, &QCheckBox::toggled, &dialog, [=](bool checked) {
        serverCheckBox->setChecked(checked);
        plcCheckBox->setChecked(checked);
        errorsCheckBox->setChecked(checked);
    });
    QObject::connect(serverCheckBox, &QCheckBox::toggled, &dialog, syncSelectAllState);
    QObject::connect(plcCheckBox, &QCheckBox::toggled, &dialog, syncSelectAllState);
    QObject::connect(errorsCheckBox, &QCheckBox::toggled, &dialog, syncSelectAllState);

    QLabel *dateHint =
        new QLabel(QStringLiteral("选择日期（将删除该日期及之前的所有记录）："), &dialog);
    layout->addWidget(dateHint);

    QDateEdit *dateEdit = new QDateEdit(&dialog);
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    dateEdit->setDate(QDate::currentDate());
    layout->addWidget(dateEdit);

    QDialogButtonBox *buttonBox =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    QSet<QString> selectedTypes;
    if (serverCheckBox->isChecked()) {
        selectedTypes.insert(QStringLiteral("server"));
    }
    if (plcCheckBox->isChecked()) {
        selectedTypes.insert(QStringLiteral("plc"));
    }
    if (errorsCheckBox->isChecked()) {
        selectedTypes.insert(QStringLiteral("errors"));
    }

    if (selectedTypes.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请至少选择一种记录类型。"));
        return;
    }

    const QDate selectedDate = dateEdit->date();
    const QString dateText = selectedDate.toString(QStringLiteral("yyyy-MM-dd"));

    QStringList typeLabels;
    if (selectedTypes.contains(QStringLiteral("server"))) {
        typeLabels << QStringLiteral("生产指示");
    }
    if (selectedTypes.contains(QStringLiteral("plc"))) {
        typeLabels << QStringLiteral("空托盘车型");
    }
    if (selectedTypes.contains(QStringLiteral("errors"))) {
        typeLabels << QStringLiteral("报错记录");
    }

    const QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        QStringLiteral("确认删除"),
        QStringLiteral("确定要删除 %1 及之前的以下历史记录吗？\n\n%2\n\n此操作不可恢复！")
            .arg(dateText, typeLabels.join(QStringLiteral("、"))),
        QMessageBox::Yes | QMessageBox::No);

    if (reply != QMessageBox::Yes) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        QMessageBox::critical(this, QStringLiteral("错误"),
                              QStringLiteral("数据库未连接，无法删除历史记录。"));
        return;
    }

    struct DeleteResult {
        QString label;
        int count = 0;
        bool failed = false;
    };

    QVector<DeleteResult> results;
    auto appendResult = [&results](const QString &label) {
        DeleteResult result;
        result.label = label;
        results.append(result);
        return &results.last();
    };

    if (selectedTypes.contains(QStringLiteral("server"))) {
        DeleteResult *result = appendResult(QStringLiteral("生产指示"));
        result->count = deleteProductionInstructionHistoryByType(QStringLiteral("server"), selectedDate);
        result->failed = (result->count < 0);
    }
    if (selectedTypes.contains(QStringLiteral("plc"))) {
        DeleteResult *result = appendResult(QStringLiteral("空托盘车型"));
        result->count = deleteProductionInstructionHistoryByType(QStringLiteral("plc"), selectedDate);
        result->failed = (result->count < 0);
    }
    if (selectedTypes.contains(QStringLiteral("errors"))) {
        DeleteResult *result = appendResult(QStringLiteral("报错记录"));
        result->count = deleteProductionInstructionHistoryByType(QStringLiteral("errors"), selectedDate);
        result->failed = (result->count < 0);
    }

    QStringList summaryLines;
    int totalDeleted = 0;
    bool hasFailure = false;
    for (const DeleteResult &result : results) {
        if (result.failed) {
            hasFailure = true;
            summaryLines << QStringLiteral("%1：删除失败").arg(result.label);
        } else if (result.count == 0) {
            summaryLines << QStringLiteral("%1：无符合条件的记录").arg(result.label);
        } else {
            totalDeleted += result.count;
            summaryLines << QStringLiteral("%1：已删除 %2 条").arg(result.label).arg(result.count);
        }
    }

    if (hasFailure) {
        QMessageBox::critical(this, QStringLiteral("错误"),
                                QStringLiteral("部分历史记录删除失败，请查看日志。"));
        appendToLog(QStringLiteral("生产指示对比：删除历史记录失败（%1）").arg(dateText), true);
    } else if (totalDeleted == 0) {
        QMessageBox::information(this, QStringLiteral("提示"),
                                 QStringLiteral("没有找到 %1 及之前符合条件的记录。\n\n%2")
                                     .arg(dateText, summaryLines.join(QStringLiteral("\n"))));
    } else {
        QMessageBox::information(this, QStringLiteral("完成"),
                                 QStringLiteral("历史记录删除完成（%1 及之前）：\n\n%2")
                                     .arg(dateText, summaryLines.join(QStringLiteral("\n"))));
        appendToLog(QStringLiteral("生产指示对比：已删除 %1 及之前的历史记录，共 %2 条（%3）")
                        .arg(dateText)
                        .arg(totalDeleted)
                        .arg(typeLabels.join(QStringLiteral("、"))),
                    false);
    }

    loadProductionInstructionHistoryRecords();
}

void tcpClient::onProductionInstructionHistoryRecordClicked()
{
    setupProductionInstructionHistoryRecordDialog();
    if (!m_productionInstructionHistoryRecordDialog) {
        return;
    }

    if (m_productionInstructionHistoryDateModeCombo) {
        m_productionInstructionHistoryDateModeCombo->setCurrentIndex(0);
    }
    if (m_productionInstructionHistoryDateEdit) {
        m_productionInstructionHistoryDateEdit->setDate(QDate::currentDate());
        m_productionInstructionHistoryDateEdit->setEnabled(false);
    }
    if (m_productionInstructionHistoryTypeCombo) {
        m_productionInstructionHistoryTypeCombo->setCurrentIndex(0);
    }

    m_productionInstructionHistoryRecordDialog->show();
    m_productionInstructionHistoryRecordDialog->raise();
    m_productionInstructionHistoryRecordDialog->activateWindow();
    loadProductionInstructionHistoryRecords();
}

void tcpClient::onProductionInstructionRealtimeRecordClicked()
{
    setupProductionInstructionRealtimeRecordDialog();
}

/**
 * @brief 切换到连接界面
 */
void tcpClient::onConnectionPageClicked()
{
    // 检查是否需要密码验证
    if (m_isPasswordSet) {
        if (!showPasswordDialog("密码验证", "请输入系统设置密码:")) {
            // 密码验证失败或取消，恢复按钮状态
            // 先取消所有按钮的选中状态，避免出现多个选中状态
            ui->pushButtonConnectionPage->setChecked(false);
            ui->pushButtonTablePage->setChecked(false);
            pushButtonVisualizationPage->setChecked(false);
            pushButtonProjectGroupPage->setChecked(false);
            pushButtonAssemblyIndicatorPage->setChecked(false);
            pushButtonProductionInstructionComparePage->setChecked(false);
            ui->pushButtonVehicleBindingPage->setChecked(false);
            // 然后设置正确的按钮为选中状态
            ui->pushButtonTablePage->setChecked(true);
            return;
        }
    }

    ui->stackedWidget->setCurrentIndex(0);
    ui->pushButtonConnectionPage->setChecked(true);
    ui->pushButtonTablePage->setChecked(false);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(false);
}

/**
 * @brief 切换到表格界面
 */
void tcpClient::onTablePageClicked()
{
    ui->stackedWidget->setCurrentIndex(1);
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(true);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(false);
    ensureDataRecordsLoaded();
}

/**
 * @brief 切换到便次统计信息界面
 */
void tcpClient::onVisualizationPageClicked()
{
    ui->stackedWidget->setCurrentIndex(2);
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(false);
    pushButtonVisualizationPage->setChecked(true);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(false);
}

/**
 * @brief 切换到各车型搬运数据界面
 */
void tcpClient::onProjectGroupPageClicked()
{
    ui->stackedWidget->setCurrentWidget(projectGroupPage);
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(false);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(true);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(false);
    
    // 更新班次按钮文本
    if (projectGroupShiftButton) {
        QString currentShift = getCurrentShift();
        projectGroupShiftButton->setText(currentShift);
    }
    
    // 重置为显示当前班次
    m_projectGroupDisplayShift = "current";
    
    // 刷新各车型搬运数据卡片
    updateProjectGroupStatistics();
}

void tcpClient::onModelSummaryPageClicked()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("车型汇总"));
    dialog.setMinimumSize(980, 560);

    QVBoxLayout *mainLayout = new QVBoxLayout(&dialog);
    QHBoxLayout *filterLayout = new QHBoxLayout();
    filterLayout->addWidget(new QLabel(QStringLiteral("统计类型："), &dialog));
    QComboBox *statusCombo = new QComboBox(&dialog);
    statusCombo->addItem(QStringLiteral("实托盘搬出"), QStringLiteral("实托盘搬出"));
    statusCombo->addItem(QStringLiteral("空托盘搬入"), QStringLiteral("空托盘搬入"));
    filterLayout->addWidget(statusCombo);
    filterLayout->addWidget(new QLabel(QStringLiteral("开始时间："), &dialog));
    QDateTimeEdit *startDateEdit = new QDateTimeEdit(QDateTime(QDate::currentDate(), QTime(0, 0, 0)), &dialog);
    startDateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    startDateEdit->setCalendarPopup(true);
    filterLayout->addWidget(startDateEdit);
    filterLayout->addWidget(new QLabel(QStringLiteral("结束时间："), &dialog));
    QDateTimeEdit *endDateEdit = new QDateTimeEdit(QDateTime(QDate::currentDate().addDays(1), QTime(0, 0, 0)), &dialog);
    endDateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    endDateEdit->setCalendarPopup(true);
    endDateEdit->setToolTip(QStringLiteral("不包含该时刻"));
    filterLayout->addWidget(endDateEdit);
    mainLayout->addLayout(filterLayout);

    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    const auto shiftWindow = [this](const QString &shift, const QDateTime &anchor) {
        const QDate date = anchor.date();
        const QTime time = anchor.time();
        auto dayWindow = [this](const QDate &day) {
            QDateTime start(day, m_dayShiftStart);
            QDateTime end(day, m_dayShiftEnd);
            if (end <= start) {
                end = end.addDays(1);
            }
            return qMakePair(start, end);
        };
        auto nightWindowStarting = [this](const QDate &startDay) {
            QDateTime start(startDay, m_nightShiftStart);
            QDateTime end(startDay, m_nightShiftEnd);
            if (end <= start) {
                end = end.addDays(1);
            }
            return qMakePair(start, end);
        };
        if (shift == QStringLiteral("白班")) {
            const QDate day = time >= m_dayShiftStart ? date : date.addDays(-1);
            return dayWindow(day);
        }
        const QDate nightStartDay = time >= m_nightShiftStart ? date : date.addDays(-1);
        return nightWindowStarting(nightStartDay);
    };

    QHBoxLayout *quickLayout = new QHBoxLayout();
    quickLayout->addWidget(new QLabel(QStringLiteral("快捷范围："), &dialog));
    QPushButton *todayButton = new QPushButton(QStringLiteral("今天"), &dialog);
    QPushButton *yesterdayButton = new QPushButton(QStringLiteral("昨天"), &dialog);
    QPushButton *weekButton = new QPushButton(QStringLiteral("近7天"), &dialog);
    QPushButton *monthButton = new QPushButton(QStringLiteral("近30天"), &dialog);
    QPushButton *thisMonthButton = new QPushButton(QStringLiteral("本月"), &dialog);
    QPushButton *currentShiftButton = new QPushButton(QStringLiteral("当前班次"), &dialog);
    QPushButton *dayShiftButton = new QPushButton(QStringLiteral("白班"), &dialog);
    QPushButton *nightShiftButton = new QPushButton(QStringLiteral("夜班"), &dialog);
    for (QPushButton *button : {todayButton, yesterdayButton, weekButton, monthButton, thisMonthButton,
                                currentShiftButton, dayShiftButton, nightShiftButton}) {
        quickLayout->addWidget(button);
    }
    quickLayout->addStretch();
    QPushButton *queryButton = new QPushButton(QStringLiteral("查询"), &dialog);
    quickLayout->addWidget(queryButton);
    mainLayout->addLayout(quickLayout);

    QTableWidget *summaryTable = new QTableWidget(&dialog);
    summaryTable->setColumnCount(3);
    summaryTable->setHorizontalHeaderLabels(QStringList() << QStringLiteral("车型")
                                                           << QStringLiteral("托数")
                                                           << QStringLiteral("数量（件）"));
    summaryTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    summaryTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    summaryTable->setToolTip(QStringLiteral("双击车型可查看该时间范围内的明细（含具体时间）"));
    summaryTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    summaryTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    summaryTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    mainLayout->addWidget(summaryTable, 1);
    QLabel *totalLabel = new QLabel(&dialog);
    totalLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    mainLayout->addWidget(totalLabel);

    const auto showModelDetail = [=, &dialog](int row) {
        if (row < 0 || row >= summaryTable->rowCount()) {
            return;
        }
        QTableWidgetItem *modelItem = summaryTable->item(row, 0);
        if (!modelItem) {
            return;
        }
        const QString modelName = modelItem->text().trimmed();
        if (modelName.isEmpty()) {
            return;
        }
        const QDateTime startTime = startDateEdit->dateTime();
        const QDateTime endTime = endDateEdit->dateTime();
        if (startTime >= endTime) {
            QMessageBox::warning(&dialog, QStringLiteral("时间范围无效"),
                                 QStringLiteral("开始时间必须早于结束时间"));
            return;
        }
        QSqlDatabase db = QSqlDatabase::database();
        if (!db.isOpen()) {
            QMessageBox::warning(&dialog, QStringLiteral("查询失败"), QStringLiteral("数据库未打开"));
            return;
        }

        QDialog detailDialog(&dialog);
        detailDialog.setWindowTitle(QStringLiteral("车型明细 - %1").arg(modelName));
        detailDialog.setMinimumSize(900, 520);
        QVBoxLayout *detailLayout = new QVBoxLayout(&detailDialog);
        QLabel *rangeLabel = new QLabel(
            QStringLiteral("统计类型：%1　　时间：%2 ~ %3（不含结束时刻）")
                .arg(statusCombo->currentText())
                .arg(startTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
                .arg(endTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))),
            &detailDialog);
        rangeLabel->setWordWrap(true);
        detailLayout->addWidget(rangeLabel);

        QTableWidget *detailTable = new QTableWidget(&detailDialog);
        detailTable->setColumnCount(6);
        detailTable->setHorizontalHeaderLabels(
            QStringList() << QStringLiteral("序号") << QStringLiteral("时间") << QStringLiteral("滑槽号")
                          << QStringLiteral("状态") << QStringLiteral("车型代码") << QStringLiteral("数量（件）"));
        detailTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        detailTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        detailTable->setAlternatingRowColors(true);
        detailTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        detailTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        detailTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        detailTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        detailTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
        detailTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
        detailLayout->addWidget(detailTable, 1);

        QLabel *detailTotalLabel = new QLabel(&detailDialog);
        detailTotalLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        detailLayout->addWidget(detailTotalLabel);

        QSqlQuery detailQuery(db);
        detailQuery.prepare(QStringLiteral(
            "SELECT time, slot_no, status, model_code, count FROM data_records "
            "WHERE status = ? AND model_name = ? AND time >= ? AND time < ? "
            "ORDER BY time ASC, id ASC"));
        detailQuery.addBindValue(statusCombo->currentData().toString());
        detailQuery.addBindValue(modelName);
        detailQuery.addBindValue(startTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        detailQuery.addBindValue(endTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        if (!detailQuery.exec()) {
            detailTotalLabel->setText(QStringLiteral("查询失败：%1").arg(detailQuery.lastError().text()));
            detailDialog.exec();
            return;
        }

        int trayTotal = 0;
        int partTotal = 0;
        while (detailQuery.next()) {
            const int detailRow = detailTable->rowCount();
            detailTable->insertRow(detailRow);
            const QString timeText = detailQuery.value(0).toString();
            const QString slotText = detailQuery.value(1).toString();
            const QString statusText = detailQuery.value(2).toString();
            const QString codeText = detailQuery.value(3).toString();
            const int countValue = detailQuery.value(4).toInt();
            auto *seqItem = new QTableWidgetItem(QString::number(detailRow + 1));
            auto *timeItem = new QTableWidgetItem(timeText);
            auto *slotItem = new QTableWidgetItem(slotText);
            auto *statusItem = new QTableWidgetItem(statusText);
            auto *codeItem = new QTableWidgetItem(codeText);
            auto *countItem = new QTableWidgetItem(QString::number(countValue));
            seqItem->setTextAlignment(Qt::AlignCenter);
            timeItem->setTextAlignment(Qt::AlignCenter);
            slotItem->setTextAlignment(Qt::AlignCenter);
            statusItem->setTextAlignment(Qt::AlignCenter);
            codeItem->setTextAlignment(Qt::AlignCenter);
            countItem->setTextAlignment(Qt::AlignCenter);
            detailTable->setItem(detailRow, 0, seqItem);
            detailTable->setItem(detailRow, 1, timeItem);
            detailTable->setItem(detailRow, 2, slotItem);
            detailTable->setItem(detailRow, 3, statusItem);
            detailTable->setItem(detailRow, 4, codeItem);
            detailTable->setItem(detailRow, 5, countItem);
            ++trayTotal;
            partTotal += countValue;
        }
        detailTotalLabel->setText(QStringLiteral("共 %1 托，数量合计 %2 件")
                                      .arg(trayTotal)
                                      .arg(partTotal));
        detailDialog.exec();
    };

    connect(summaryTable, &QTableWidget::cellDoubleClicked, &dialog,
            [showModelDetail](int row, int) {
                showModelDetail(row);
            });

    const auto setRange = [=](const QDateTime &start, const QDateTime &end) {
        startDateEdit->setDateTime(start);
        endDateEdit->setDateTime(end);
        queryButton->click();
    };
    const auto dayStart = [](const QDate &date) {
        return QDateTime(date, QTime(0, 0, 0));
    };
    connect(todayButton, &QPushButton::clicked, &dialog, [=]() {
        const QDate today = QDate::currentDate();
        setRange(dayStart(today), dayStart(today.addDays(1)));
    });
    connect(yesterdayButton, &QPushButton::clicked, &dialog, [=]() {
        const QDate date = QDate::currentDate().addDays(-1);
        setRange(dayStart(date), dayStart(date.addDays(1)));
    });
    connect(weekButton, &QPushButton::clicked, &dialog, [=]() {
        const QDate today = QDate::currentDate();
        setRange(dayStart(today.addDays(-6)), dayStart(today.addDays(1)));
    });
    connect(monthButton, &QPushButton::clicked, &dialog, [=]() {
        const QDate today = QDate::currentDate();
        setRange(dayStart(today.addDays(-29)), dayStart(today.addDays(1)));
    });
    connect(thisMonthButton, &QPushButton::clicked, &dialog, [=]() {
        const QDate today = QDate::currentDate();
        setRange(dayStart(QDate(today.year(), today.month(), 1)), dayStart(today.addDays(1)));
    });
    connect(currentShiftButton, &QPushButton::clicked, &dialog, [this, setRange, shiftWindow]() {
        const QDateTime now = QDateTime::currentDateTime();
        const auto window = shiftWindow(getCurrentShift(), now);
        setRange(window.first, window.second);
    });
    connect(dayShiftButton, &QPushButton::clicked, &dialog, [setRange, shiftWindow]() {
        const auto window = shiftWindow(QStringLiteral("白班"), QDateTime::currentDateTime());
        setRange(window.first, window.second);
    });
    connect(nightShiftButton, &QPushButton::clicked, &dialog, [setRange, shiftWindow]() {
        const auto window = shiftWindow(QStringLiteral("夜班"), QDateTime::currentDateTime());
        setRange(window.first, window.second);
    });
    connect(queryButton, &QPushButton::clicked, &dialog, [=]() {
        summaryTable->setRowCount(0);
        const QDateTime startTime = startDateEdit->dateTime();
        const QDateTime endTime = endDateEdit->dateTime();
        if (startTime >= endTime) {
            totalLabel->setText(QStringLiteral("开始时间必须早于结束时间"));
            return;
        }
        QSqlDatabase db = QSqlDatabase::database();
        if (!db.isOpen()) {
            totalLabel->setText(QStringLiteral("数据库未打开"));
            return;
        }
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "SELECT model_name, COUNT(*) FROM data_records "
            "WHERE status = ? AND time >= ? AND time < ? "
            "GROUP BY model_name ORDER BY COUNT(*) DESC, model_name ASC"));
        query.addBindValue(statusCombo->currentData().toString());
        query.addBindValue(startTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        query.addBindValue(endTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        if (!query.exec()) {
            totalLabel->setText(QStringLiteral("查询失败：%1").arg(query.lastError().text()));
            return;
        }
        QMap<QString, int> bindingCounts;
        QSqlQuery bindingQuery(db);
        if (bindingQuery.exec(QStringLiteral("SELECT model_name, count FROM model_bindings ORDER BY id ASC"))) {
            while (bindingQuery.next()) {
                const QString bindingModel = bindingQuery.value(0).toString().trimmed();
                // 同一车型有多条绑定时，只采用绑定表中最前面的数量。
                if (!bindingModel.isEmpty() && !bindingCounts.contains(bindingModel)) {
                    bindingCounts.insert(bindingModel, bindingQuery.value(1).toInt());
                }
            }
        }
        int total = 0;
        while (query.next()) {
            const int row = summaryTable->rowCount();
            const QString modelName = query.value(0).toString().trimmed();
            if (modelName.isEmpty()) {
                continue;
            }
            const int trayCount = query.value(1).toInt();
            const int boundPartCount = bindingCounts.value(modelName, 0);
            const int quantity = trayCount * boundPartCount;
            summaryTable->insertRow(row);
            summaryTable->setItem(row, 0, new QTableWidgetItem(modelName));
            summaryTable->setItem(row, 1, new QTableWidgetItem(QString::number(trayCount)));
            summaryTable->setItem(row, 2, new QTableWidgetItem(QString::number(quantity)));
            total += quantity;
        }
        totalLabel->setText(QStringLiteral("合计：%1 件（%2 ~ %3，不含结束时刻）")
                                .arg(total)
                                .arg(startTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
                                .arg(endTime.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    });
    queryButton->click();
    dialog.exec();
}

/**
 * @brief 切换到生产指示对比界面
 */
void tcpClient::onProductionInstructionComparePageClicked()
{
    ui->stackedWidget->setCurrentIndex(4);
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(false);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(true);
    ui->pushButtonVehicleBindingPage->setChecked(false);
}

/**
 * @brief 切换到车型绑定界面
 */
void tcpClient::onVehicleBindingPageClicked()
{
    // 检查是否需要密码验证
    if (m_isPasswordSet) {
        if (!showPasswordDialog("密码验证", "请输入密码以进入车型绑定界面:")) {
            // 密码验证失败或取消，恢复按钮状态
            // 先取消所有按钮的选中状态，避免出现多个选中状态
            ui->pushButtonConnectionPage->setChecked(false);
            ui->pushButtonTablePage->setChecked(false);
            pushButtonVisualizationPage->setChecked(false);
            pushButtonProjectGroupPage->setChecked(false);
            pushButtonAssemblyIndicatorPage->setChecked(false);
            pushButtonProductionInstructionComparePage->setChecked(false);
            ui->pushButtonVehicleBindingPage->setChecked(false);
            // 恢复到数据表格页面
            ui->stackedWidget->setCurrentIndex(1);
            ui->pushButtonTablePage->setChecked(true);
            return;
        }
    }
    
    ui->stackedWidget->setCurrentIndex(5);  // 车型绑定在 Index 5（Index 4=生产指示对比）
    ui->pushButtonConnectionPage->setChecked(false);
    ui->pushButtonTablePage->setChecked(false);
    pushButtonVisualizationPage->setChecked(false);
    pushButtonProjectGroupPage->setChecked(false);
    pushButtonAssemblyIndicatorPage->setChecked(false);
    pushButtonProductionInstructionComparePage->setChecked(false);
    ui->pushButtonVehicleBindingPage->setChecked(true);
}

void tcpClient::onPlcTestDialogClicked()
{
    ensureServerDisconnectCountForToday();
    if (!m_plcTestDialog) {
        m_plcTestDialog = new QDialog(this);
        m_plcTestDialog->setWindowTitle(QStringLiteral("PLC收发测试"));
        m_plcTestDialog->setMinimumSize(860, 560);
        m_plcTestDialog->setAttribute(Qt::WA_DeleteOnClose, false);
        m_plcTestDialog->setModal(false);

        auto *layout = new QVBoxLayout(m_plcTestDialog);
        m_serverDisconnectCountLabel = new QLabel(m_plcTestDialog);
        m_serverDisconnectCountLabel->setStyleSheet(
            QStringLiteral("font-size: 11pt; font-weight: bold; color: #1565C0;"));
        layout->addWidget(m_serverDisconnectCountLabel);

        layout->addWidget(new QLabel(QStringLiteral("最近连接事件（断联 / 通讯超时 / 恢复）："), m_plcTestDialog));
        m_serverLinkEventEdit = new QPlainTextEdit(m_plcTestDialog);
        m_serverLinkEventEdit->setReadOnly(true);
        m_serverLinkEventEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
        m_serverLinkEventEdit->setMaximumBlockCount(100);
        m_serverLinkEventEdit->setFixedHeight(110);
        if (!m_serverLinkEvents.isEmpty()) {
            m_serverLinkEventEdit->setPlainText(m_serverLinkEvents.join(QChar('\n')));
        }
        layout->addWidget(m_serverLinkEventEdit);

        // 离线时长需要随时间走动，弹窗可见时每秒刷新一次统计文字
        auto *labelRefreshTimer = new QTimer(m_plcTestDialog);
        labelRefreshTimer->setInterval(1000);
        connect(labelRefreshTimer, &QTimer::timeout, this, [this]() {
            if (m_plcTestDialog && m_plcTestDialog->isVisible()) {
                refreshPlcTestDialogDisconnectLabel();
            }
        });
        labelRefreshTimer->start();

        layout->addWidget(new QLabel(
            QStringLiteral("PLC收发日志：完整记录 PLC 发来的全部原始数据（含非78字节），用于对照。"),
            m_plcTestDialog));
        m_plcTestLogEdit = new QPlainTextEdit(m_plcTestDialog);
        m_plcTestLogEdit->setReadOnly(true);
        m_plcTestLogEdit->setLineWrapMode(QPlainTextEdit::NoWrap);
        m_plcTestLogEdit->setMaximumBlockCount(3000);
        layout->addWidget(m_plcTestLogEdit, 1);

        auto *buttonRow = new QHBoxLayout();
        auto *clearButton = new QPushButton(QStringLiteral("清空收发日志"), m_plcTestDialog);
        auto *resetStatsButton = new QPushButton(QStringLiteral("重置连接统计"), m_plcTestDialog);
        auto *closeButton = new QPushButton(QStringLiteral("关闭"), m_plcTestDialog);
        buttonRow->addWidget(clearButton);
        buttonRow->addWidget(resetStatsButton);
        buttonRow->addStretch();
        buttonRow->addWidget(closeButton);
        layout->addLayout(buttonRow);

        connect(clearButton, &QPushButton::clicked, this, [this]() {
            m_plcIoLogBuffer.clear();
            if (m_plcTestLogEdit) {
                m_plcTestLogEdit->clear();
            }
        });
        connect(resetStatsButton, &QPushButton::clicked, this, [this]() {
            if (QMessageBox::question(m_plcTestDialog, QStringLiteral("重置连接统计"),
                                      QStringLiteral("确定要清零今日服务端连接统计吗？（不影响当前连接）"))
                != QMessageBox::Yes) {
                return;
            }
            resetServerLinkStats();
            // 清零时若正处于离线，离线起点改为现在，避免把清零前的离线时间继续累计进来
            if (!m_serverLinkUp && m_serverLinkDownSince.isValid()) {
                m_serverLinkDownSince = QDateTime::currentDateTime();
            }
            m_serverLinkEvents.clear();
            if (m_serverLinkEventEdit) {
                m_serverLinkEventEdit->clear();
            }
            appendServerLinkEvent(QStringLiteral("统计已手动重置"));
            saveServerDisconnectCount();
            refreshPlcTestDialogDisconnectLabel();
        });
        connect(closeButton, &QPushButton::clicked, m_plcTestDialog, &QDialog::hide);
        connect(m_plcTestDialog, &QDialog::finished, this, [this]() {
            // 隐藏后保留控件指针，下次直接 show；若被外部销毁则清空引用
            if (!m_plcTestDialog) {
                m_plcTestLogEdit = nullptr;
                m_serverDisconnectCountLabel = nullptr;
                m_serverLinkEventEdit = nullptr;
            }
        });

        if (!m_plcIoLogBuffer.isEmpty()) {
            m_plcTestLogEdit->setPlainText(m_plcIoLogBuffer.join(QChar('\n')));
            QTextCursor cursor = m_plcTestLogEdit->textCursor();
            cursor.movePosition(QTextCursor::End);
            m_plcTestLogEdit->setTextCursor(cursor);
        }
    }

    refreshPlcTestDialogDisconnectLabel();
    m_plcTestDialog->show();
    m_plcTestDialog->raise();
    m_plcTestDialog->activateWindow();
}

void tcpClient::appendPlcIoLog(const QString &message, bool isError)
{
    const QString timestamp = QDateTime::currentDateTime().toString(QStringLiteral("hh:mm:ss.zzz"));
    const QString line = QStringLiteral("[%1]%2 %3")
                             .arg(timestamp)
                             .arg(isError ? QStringLiteral(" [错误]") : QString())
                             .arg(message);
    m_plcIoLogBuffer.append(line);
    constexpr int kMaxLines = 3000;
    while (m_plcIoLogBuffer.size() > kMaxLines) {
        m_plcIoLogBuffer.removeFirst();
    }
    if (m_plcTestLogEdit) {
        m_plcTestLogEdit->appendPlainText(line);
        m_plcTestLogEdit->setMaximumBlockCount(3000);
    }
}

void tcpClient::logPlcReceivedPayload(const QByteArray &data)
{
    // 先完整留下 PLC 发来的原始字节，方便分包/粘包时对照。
    QStringList hexLines;
    for (int offset = 0; offset < data.size(); offset += 16) {
        const QByteArray chunk = data.mid(offset, qMin(16, data.size() - offset));
        hexLines.append(QStringLiteral("%1: %2")
                            .arg(offset, 4, 16, QChar('0'))
                            .arg(QString::fromLatin1(chunk.toHex(' ').toUpper()))
                            .toUpper());
    }
    appendPlcIoLog(QStringLiteral("接收 PLC 原始数据：%1 字节\n%2")
                       .arg(data.size())
                       .arg(hexLines.join(QChar('\n'))),
                   false);

    if (data.isEmpty()) {
        appendPlcIoLog(QStringLiteral("接收 PLC：空包"), true);
        return;
    }

    // 按 78 字节切分对照；不足一整帧的尾部单独标出，避免漏看。
    const QByteArray expectedHeader = QByteArray::fromHex("60004A00");
    int frameIndex = 0;
    int offset = 0;
    while (offset + 78 <= data.size()) {
        const QByteArray frame = data.mid(offset, 78);
        ++frameIndex;
        const bool headerOk = frame.left(4) == expectedHeader;
        QStringList traySummary;
        for (int i = 0; i < 3; ++i) {
            const unsigned char status = static_cast<unsigned char>(frame.at(4 + i));
            unsigned int modelCode = 0;
            if (status != 0x00) {
                const unsigned char low = static_cast<unsigned char>(frame.at(14 + i * 2));
                const unsigned char high = static_cast<unsigned char>(frame.at(15 + i * 2));
                modelCode = (static_cast<unsigned int>(high) << 8) | low;
            }
            traySummary.append(QStringLiteral("实%1=0x%2/代码%3")
                                   .arg(i + 1)
                                   .arg(status, 2, 16, QChar('0'))
                                   .arg(modelCode));
        }
        for (int i = 0; i < 3; ++i) {
            const unsigned char status = static_cast<unsigned char>(frame.at(7 + i));
            unsigned int modelCode = 0;
            if (status != 0x00) {
                const unsigned char low = static_cast<unsigned char>(frame.at(20 + i * 2));
                const unsigned char high = static_cast<unsigned char>(frame.at(21 + i * 2));
                modelCode = (static_cast<unsigned int>(high) << 8) | low;
            }
            traySummary.append(QStringLiteral("空%1=0x%2/代码%3")
                                   .arg(i + 1)
                                   .arg(status, 2, 16, QChar('0'))
                                   .arg(modelCode));
        }
        appendPlcIoLog(QStringLiteral("PLC帧#%1 @偏移%2：头%3；%4")
                           .arg(frameIndex)
                           .arg(offset)
                           .arg(headerOk ? QStringLiteral("OK(60 00 4A 00)")
                                         : QStringLiteral("异常(%1)").arg(
                                               QString::fromLatin1(frame.left(4).toHex(' ').toUpper())))
                           .arg(traySummary.join(QStringLiteral("；"))),
                       !headerOk);
        offset += 78;
    }

    if (offset < data.size()) {
        const QByteArray tail = data.mid(offset);
        appendPlcIoLog(QStringLiteral("PLC未满一帧残留：%1 字节，HEX=%2（业务不会处理，仅供对照）")
                           .arg(tail.size())
                           .arg(QString::fromLatin1(tail.toHex(' ').toUpper())),
                       true);
    }
    if (data.size() != 78) {
        appendPlcIoLog(QStringLiteral("提示：本次读取不是整好 78 字节（实际 %1）。完整 HEX 已记录，可对照是否粘包/半包。")
                           .arg(data.size()),
                       data.size() % 78 != 0);
    }
}

void tcpClient::ensureServerDisconnectCountForToday()
{
    const QDate today = QDate::currentDate();
    if (m_serverDisconnectCountDate == today) {
        return;
    }
    // 跨天：清零当日统计；若跨天时仍处于离线，则离线起点顺延到新一天 0 点，避免昨天的离线时长算进今天
    m_serverDisconnectCountDate = today;
    resetServerLinkStats();
    if (m_serverLinkDownSince.isValid()) {
        m_serverLinkDownSince = QDateTime(today, QTime(0, 0, 0));
    }
    saveServerDisconnectCount();
}

void tcpClient::resetServerLinkStats()
{
    m_serverDisconnectCount = 0;
    m_serverConnectSuccessCount = 0;
    m_serverConnectFailCount = 0;
    m_serverHeartbeatTimeoutCount = 0;
    m_serverOfflineSecs = 0;
    m_serverHeartbeatEpisodeCounted = false;
    m_serverLastDisconnectTime = QDateTime();
    m_serverLastDisconnectReason.clear();
}

void tcpClient::loadServerDisconnectCount()
{
    QSettings settings(QCoreApplication::applicationDirPath() + QStringLiteral("/config.ini"),
                       QSettings::IniFormat);
    const QString dateStr = settings.value(QStringLiteral("TestMonitor/ServerDisconnectDate")).toString();
    const QDate savedDate = QDate::fromString(dateStr, QStringLiteral("yyyy-MM-dd"));
    const QDate today = QDate::currentDate();
    m_serverDisconnectCountDate = today;
    if (savedDate == today) {
        m_serverDisconnectCount = qMax(0, settings.value(QStringLiteral("TestMonitor/ServerDisconnectCount"), 0).toInt());
        m_serverConnectSuccessCount = qMax(0, settings.value(QStringLiteral("TestMonitor/ServerConnectSuccessCount"), 0).toInt());
        m_serverConnectFailCount = qMax(0, settings.value(QStringLiteral("TestMonitor/ServerConnectFailCount"), 0).toInt());
        m_serverHeartbeatTimeoutCount = qMax(0, settings.value(QStringLiteral("TestMonitor/ServerHeartbeatTimeoutCount"), 0).toInt());
        m_serverOfflineSecs = qMax<qint64>(0, settings.value(QStringLiteral("TestMonitor/ServerOfflineSecs"), 0).toLongLong());
        m_serverLastDisconnectTime = QDateTime::fromString(
            settings.value(QStringLiteral("TestMonitor/ServerLastDisconnectTime")).toString(), Qt::ISODate);
        m_serverLastDisconnectReason = settings.value(QStringLiteral("TestMonitor/ServerLastDisconnectReason")).toString();
    } else {
        resetServerLinkStats();
        saveServerDisconnectCount();
    }
}

void tcpClient::saveServerDisconnectCount()
{
    QSettings settings(QCoreApplication::applicationDirPath() + QStringLiteral("/config.ini"),
                       QSettings::IniFormat);
    settings.setValue(QStringLiteral("TestMonitor/ServerDisconnectDate"),
                      m_serverDisconnectCountDate.toString(QStringLiteral("yyyy-MM-dd")));
    settings.setValue(QStringLiteral("TestMonitor/ServerDisconnectCount"), m_serverDisconnectCount);
    settings.setValue(QStringLiteral("TestMonitor/ServerConnectSuccessCount"), m_serverConnectSuccessCount);
    settings.setValue(QStringLiteral("TestMonitor/ServerConnectFailCount"), m_serverConnectFailCount);
    settings.setValue(QStringLiteral("TestMonitor/ServerHeartbeatTimeoutCount"), m_serverHeartbeatTimeoutCount);
    settings.setValue(QStringLiteral("TestMonitor/ServerOfflineSecs"), m_serverOfflineSecs);
    settings.setValue(QStringLiteral("TestMonitor/ServerLastDisconnectTime"),
                      m_serverLastDisconnectTime.isValid()
                          ? m_serverLastDisconnectTime.toString(Qt::ISODate) : QString());
    settings.setValue(QStringLiteral("TestMonitor/ServerLastDisconnectReason"), m_serverLastDisconnectReason);
    settings.sync();
}

void tcpClient::appendServerLinkEvent(const QString &text)
{
    const QString line = QStringLiteral("[%1] %2")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("MM-dd hh:mm:ss")), text);
    m_serverLinkEvents.append(line);
    while (m_serverLinkEvents.size() > 100) {
        m_serverLinkEvents.removeFirst();
    }
    if (m_serverLinkEventEdit) {
        m_serverLinkEventEdit->appendPlainText(line);
    }
}

void tcpClient::recordServerLinkUp()
{
    ensureServerDisconnectCountForToday();
    ++m_serverConnectSuccessCount;
    m_serverLinkUp = true;
    m_serverHeartbeatEpisodeCounted = false;

    QString detail = QStringLiteral("连接成功");
    if (m_serverLinkDownSince.isValid()) {
        const qint64 secs = qMax<qint64>(0, m_serverLinkDownSince.secsTo(QDateTime::currentDateTime()));
        m_serverOfflineSecs += secs;
        detail = QStringLiteral("连接恢复，本次离线 %1 秒").arg(secs);
        m_serverLinkDownSince = QDateTime();
    }
    appendServerLinkEvent(detail);
    saveServerDisconnectCount();
    refreshPlcTestDialogDisconnectLabel();
}

void tcpClient::recordServerLinkLost(const QString &reason)
{
    // 去重：对端关闭时 Qt 先发 errorOccurred 再发 disconnected，同一次丢失只计一次。
    // 之前用 m_isServerConnected 判断，而该标志在 errorOccurred 里已被置 false，导致这类断开漏计。
    if (!m_serverLinkUp) {
        return;
    }
    m_serverLinkUp = false;
    m_serverHeartbeatEpisodeCounted = false;
    ensureServerDisconnectCountForToday();

    if (m_serverManualDisconnect) {
        // 用户手动断开不是故障，不计入断联次数，也不统计离线时长
        appendServerLinkEvent(QStringLiteral("手动断开（不计入断联次数）"));
        refreshPlcTestDialogDisconnectLabel();
        return;
    }

    ++m_serverDisconnectCount;
    m_serverLastDisconnectTime = QDateTime::currentDateTime();
    m_serverLastDisconnectReason = reason;
    m_serverLinkDownSince = m_serverLastDisconnectTime;
    appendServerLinkEvent(QStringLiteral("断联 #%1：%2").arg(m_serverDisconnectCount).arg(reason));
    saveServerDisconnectCount();
    refreshPlcTestDialogDisconnectLabel();
}

void tcpClient::recordServerConnectFail(const QString &reason)
{
    if (m_serverManualDisconnect) {
        return;
    }
    ensureServerDisconnectCountForToday();
    ++m_serverConnectFailCount;
    saveServerDisconnectCount();
    // 离线期间自动重连每 3 秒失败一次，逐条写事件会刷屏，只在统计里累计
    refreshPlcTestDialogDisconnectLabel();
    Q_UNUSED(reason);
}

void tcpClient::recordServerHeartbeatTimeout()
{
    if (m_serverHeartbeatEpisodeCounted) {
        return;
    }
    m_serverHeartbeatEpisodeCounted = true;
    ensureServerDisconnectCountForToday();
    ++m_serverHeartbeatTimeoutCount;
    appendServerLinkEvent(QStringLiteral("通讯超时 #%1：已连接但心跳连续无应答").arg(m_serverHeartbeatTimeoutCount));
    saveServerDisconnectCount();
    refreshPlcTestDialogDisconnectLabel();
}

void tcpClient::refreshPlcTestDialogDisconnectLabel()
{
    if (!m_serverDisconnectCountLabel) {
        return;
    }
    ensureServerDisconnectCountForToday();

    // 累计离线 = 已结算 + 当前仍在离线的这一段
    qint64 offlineSecs = m_serverOfflineSecs;
    QString state;
    if (m_serverLinkUp) {
        state = QStringLiteral("已连接");
    } else if (m_serverLinkDownSince.isValid()) {
        const qint64 cur = qMax<qint64>(0, m_serverLinkDownSince.secsTo(QDateTime::currentDateTime()));
        offlineSecs += cur;
        state = QStringLiteral("离线中（已 %1 秒）").arg(cur);
    } else {
        state = QStringLiteral("未连接");
    }
    const qint64 h = offlineSecs / 3600;
    const qint64 m = (offlineSecs % 3600) / 60;
    const qint64 s = offlineSecs % 60;
    const QString offlineText = QStringLiteral("%1 小时 %2 分 %3 秒").arg(h).arg(m).arg(s);

    const QString lastText = m_serverLastDisconnectTime.isValid()
        ? QStringLiteral("%1  %2")
              .arg(m_serverLastDisconnectTime.toString(QStringLiteral("hh:mm:ss")), m_serverLastDisconnectReason)
        : QStringLiteral("今日暂无");

    m_serverDisconnectCountLabel->setText(
        QStringLiteral("今日服务端断联次数：%1　（日期 %2，每天自动清零；手动断开不计）\n"
                       "当前状态：%3　连接成功 %4 次　重连失败 %5 次　通讯超时 %6 次\n"
                       "累计离线：%7\n"
                       "最近断联：%8")
            .arg(m_serverDisconnectCount)
            .arg(m_serverDisconnectCountDate.toString(QStringLiteral("yyyy-MM-dd")))
            .arg(state)
            .arg(m_serverConnectSuccessCount)
            .arg(m_serverConnectFailCount)
            .arg(m_serverHeartbeatTimeoutCount)
            .arg(offlineText)
            .arg(lastText));
}

/**
 * @brief 按日期删除按钮点击处理
 */
void tcpClient::onClearTableClicked()
{
    // 检查是否需要密码验证
    if (m_isPasswordSet) {
        if (!showPasswordDialog("密码验证", "请输入密码以删除记录:")) {
            return;
        }
    }
    
    // 创建日期选择对话框
    QDialog dialog(this);
    dialog.setWindowTitle("选择删除日期");
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    
    // 日期选择
    QLabel* dateLabel = new QLabel("选择日期（将删除该日期及之前的所有记录）：", &dialog);
    QDateEdit* dateEdit = new QDateEdit(&dialog);
    dateEdit->setDate(QDate::currentDate());
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat("yyyy-MM-dd");
    QHBoxLayout* dateLayout = new QHBoxLayout();
    dateLayout->addWidget(dateLabel);
    dateLayout->addWidget(dateEdit);
    layout->addLayout(dateLayout);
    
    // 确定和取消按钮
    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);
    
    if (dialog.exec() != QDialog::Accepted) {
        return; // 用户取消了日期选择
    }
    
    QDate selectedDate = dateEdit->date();
    
    // 确认删除
    QMessageBox::StandardButton reply = QMessageBox::question(
        this, "确认删除",
        QString("确定要删除 %1 及之前的所有记录吗？\n此操作不可恢复！").arg(selectedDate.toString("yyyy-MM-dd")),
        QMessageBox::Yes | QMessageBox::No
    );
    
    if (reply != QMessageBox::Yes) {
        return; // 用户取消了删除
    }
    
    // 先查询要删除的记录数量
    QSqlQuery countQuery;
    countQuery.prepare("SELECT COUNT(*) FROM data_records WHERE DATE(time) <= ?");
    countQuery.addBindValue(selectedDate.toString("yyyy-MM-dd"));
    
    int deleteCount = 0;
    if (countQuery.exec() && countQuery.next()) {
        deleteCount = countQuery.value(0).toInt();
    }
    
    if (deleteCount == 0) {
        QMessageBox::information(this, "提示", QString("没有找到 %1 及之前的记录").arg(selectedDate.toString("yyyy-MM-dd")));
        return;
    }
    
    // 删除数据库记录
    QSqlQuery deleteQuery;
    deleteQuery.prepare("DELETE FROM data_records WHERE DATE(time) <= ?");
    deleteQuery.addBindValue(selectedDate.toString("yyyy-MM-dd"));
    
    if (!deleteQuery.exec()) {
        QMessageBox::critical(this, "错误", QString("删除记录失败: %1").arg(deleteQuery.lastError().text()));
        appendToLog(QString("删除记录失败: %1").arg(deleteQuery.lastError().text()), true);
        return;
    }
    
    // 刷新表格显示
    loadDataRecordsFromDb();
    
    // 显示成功消息
    QMessageBox::information(this, "删除成功", QString("已成功删除 %1 条记录").arg(deleteCount));
    appendToLog(QString("已删除 %1 条记录（%2 及之前）").arg(deleteCount).arg(selectedDate.toString("yyyy-MM-dd")));
}

/**
 * @brief 删除选中表格按钮点击处理
 */
void tcpClient::onDeleteTableClicked()
{
    // 检查是否需要密码验证
    if (m_isPasswordSet) {
        if (!showPasswordDialog("密码验证", "请输入密码以删除记录:")) {
            return;
        }
    }
    
    QList<QTableWidgetItem*> selectedItems = ui->tableWidget->selectedItems();
    if (selectedItems.isEmpty()) {
        appendToLog("请先选择要删除的记录", true);
        return;
    }

    // 获取选中的行
    QSet<int> selectedRows;
    for (QTableWidgetItem* item : selectedItems) {
        selectedRows.insert(item->row());
    }

    // 从后往前删除，避免索引变化
    QList<int> rowsToDelete = selectedRows.values();
    std::sort(rowsToDelete.begin(), rowsToDelete.end(), std::greater<int>());

    // 确认删除
    QMessageBox::StandardButton reply = QMessageBox::question(
        this, "确认删除",
        QString("确定要删除选中的 %1 条记录吗？").arg(rowsToDelete.size()),
        QMessageBox::Yes | QMessageBox::No
        );

    if (reply == QMessageBox::Yes) {
        QSqlDatabase db;
        if (!beginDatabaseTransaction(db, QStringLiteral("删除数据记录"))) {
            return;
        }
        bool deleted = true;
        for (int row : rowsToDelete) {
            // 获取要删除的记录信息用于数据库删除
            QString slotNo = ui->tableWidget->item(row, 0)->text();
            QString status = ui->tableWidget->item(row, 1)->text();
            QString modelCode = ui->tableWidget->item(row, 2)->text();
            QString modelName = ui->tableWidget->item(row, 3)->text();
            QString count = ui->tableWidget->item(row, 4)->text();
            QString time = ui->tableWidget->item(row, 5)->text();

            // 从数据库中删除对应记录
            if (!deleteDataRecord(slotNo.toInt(), status, modelName, modelCode, count.toInt(), time)) {
                deleted = false;
                break;
            }
        }
        if (!deleted || !commitDatabaseTransaction(db, QStringLiteral("删除数据记录"))) {
            db.rollback();
            loadDataRecordsFromDb();
            appendToLog(QStringLiteral("删除数据记录失败，表格已从数据库恢复"), true);
            return;
        }
        loadDataRecordsFromDb();
        appendToLog(QString("已删除 %1 条记录").arg(rowsToDelete.size()));
    }
}

/**
 * @brief 导出表格按钮点击处理
 */
void tcpClient::onExportTableClicked()
{
    // 创建日期选择对话框
    QDialog dialog(this);
    dialog.setWindowTitle("选择导出日期");
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    
    // 日期选择
    QLabel* dateLabel = new QLabel("选择日期：", &dialog);
    QDateEdit* dateEdit = new QDateEdit(&dialog);
    dateEdit->setDate(QDate::currentDate());
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat("yyyy-MM-dd");
    QHBoxLayout* dateLayout = new QHBoxLayout();
    dateLayout->addWidget(dateLabel);
    dateLayout->addWidget(dateEdit);
    layout->addLayout(dateLayout);
    
    // 确定和取消按钮
    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);
    
    if (dialog.exec() != QDialog::Accepted) {
        return; // 用户取消了日期选择
    }
    
    QDate selectedDate = dateEdit->date();
    
    // 生成默认文件名：数据表格_日期.csv
    QString defaultFileName = QString("数据表格_%1.csv").arg(selectedDate.toString("yyyy-MM-dd"));
    
    // 弹出文件保存对话框
    QString fileName = QFileDialog::getSaveFileName(this,
                                                    "导出数据表格",
                                                    defaultFileName,
                                                    "CSV文件 (*.csv)");
    
    if (fileName.isEmpty()) {
        return; // 用户取消了保存
    }
    
    // 创建CSV文件
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::critical(this, "错误", QString("无法创建文件: %1").arg(fileName));
        return;
    }
    
    // 手动写入UTF-8 BOM（0xEF, 0xBB, 0xBF），以便Excel正确识别UTF-8编码
    QByteArray bom;
    bom.append((char)0xEF);
    bom.append((char)0xBB);
    bom.append((char)0xBF);
    file.write(bom);
    
    QTextStream out(&file);
    // Qt 6: 使用setEncoding代替setCodec
    out.setEncoding(QStringConverter::Utf8);
    
    // 写入表头信息
    out << "数据表格\n";
    out << QString("日期：%1\n").arg(selectedDate.toString("yyyy-MM-dd"));
    out << QString("导出时间：%1\n\n").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    
    // 写入CSV表头
    out << "\"滑槽号\",\"送入送出状态\",\"车型代码\",\"车型名称\",\"数量（件）\",\"时间\"\n";
    
    // 从数据库查询指定日期的数据
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        QMessageBox::critical(this, "错误", "数据库未连接");
        file.close();
        return;
    }
    
    QSqlQuery query(db);
    // 查询指定日期的数据（time字段格式：yyyy-MM-dd HH:mm:ss）
    query.prepare("SELECT slot_no, status, model_code, model_name, count, time "
                  "FROM data_records "
                  "WHERE DATE(time) = ? "
                  "ORDER BY time ASC");
    query.addBindValue(selectedDate.toString("yyyy-MM-dd"));
    
    if (!query.exec()) {
        QMessageBox::critical(this, "错误", QString("查询数据失败: %1").arg(query.lastError().text()));
        file.close();
        return;
    }
    
    int recordCount = 0;
    while (query.next()) {
        int slotNo = query.value(0).toInt();
        QString status = query.value(1).toString();
        QString modelCode = query.value(2).toString();
        QString modelName = query.value(3).toString();
        int count = query.value(4).toInt();
        QString time = query.value(5).toString();
        
        // 写入CSV行（使用引号包裹，处理包含逗号的情况）
        out << "\"" << slotNo << "\","
            << "\"" << status << "\","
            << "\"" << modelCode << "\","
            << "\"" << modelName << "\","
            << "\"" << count << "\","
            << "\"" << time << "\"\n";
        
        recordCount++;
    }
    
    file.close();
    
    // 导出成功提示
    QMessageBox::information(this, "成功", QString("数据已成功导出到:\n%1\n\n共导出 %2 条记录").arg(fileName).arg(recordCount));
    appendToLog(QString("数据表格已导出到CSV: %1（日期：%2，共%3条记录）").arg(fileName).arg(selectedDate.toString("yyyy-MM-dd")).arg(recordCount), false);
}

/**
 * @brief 连接按钮点击处理
 */
void tcpClient::onConnectClicked()
{
    QString serverIP = ui->lineEditServerIP->text().trimmed();
    QString portStr = ui->lineEditPort->text().trimmed();

    qInfo() << "用户尝试连接服务器:" << serverIP << ":" << portStr;

    // 验证IP地址
    if (serverIP.isEmpty()) {
        QString errorMsg = "请输入服务器IP地址";
        QMessageBox::warning(this, "警告", errorMsg);
        qWarning() << errorMsg;
        return;
    }

    // 验证端口号
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QString errorMsg = "请输入有效的端口号(1-65535)";
        QMessageBox::warning(this, "警告", errorMsg);
        qWarning() << errorMsg << "输入值:" << portStr;
        return;
    }

    // 开始连接
    m_isAutoReconnecting = false; // 标记是手动连接
    m_plcManualDisconnect = false; // 用户主动连接，允许后续非手动断开时自动重连
    QString connectMsg = QString("正在连接到 %1:%2...").arg(serverIP).arg(port);
    appendToLog(connectMsg);
    qInfo() << connectMsg;

    m_socket->connectToHost(serverIP, port);
    m_connectionTimer->start();

    ui->pushButtonConnect->setEnabled(false);
}

/**
 * @brief 断开按钮点击处理
 */
void tcpClient::onDisconnectClicked()
{
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        // 用户手动断开连接，停止自动重连定时器，并标记为手动断开（不再自动重连）
        m_plcManualDisconnect = true;
        m_plcAutoReconnectTimer->stop();
        m_socket->disconnectFromHost();
        appendToLog("正在断开连接...");
    }
}

/**
 * @brief 发送按钮点击处理
 */
void tcpClient::onSendClicked()
{
    QString data = ui->textEditSend->toPlainText().trimmed();
    if (data.isEmpty()) {
        QMessageBox::warning(this, "警告", "请输入要发送的数据");
        return;
    }

    if (!m_isConnected) {
        QMessageBox::warning(this, "警告", "请先连接到服务器");
        return;
    }

    sendData(data.toUtf8());
}

/**
 * @brief 清空日志按钮点击处理
 */
void tcpClient::onClearClicked()
{
    ui->textEditLog->clear();
}

/**
 * @brief Socket连接成功处理
 */
void tcpClient::onSocketConnected()
{
    m_connectionTimer->stop();
    m_plcAutoReconnectTimer->stop(); // 连接成功，停止自动重连定时器
    m_isConnected = true;
    updateConnectionStatus(true);

    // 连接成功才写入日志（不管是手动连接还是自动重连）
    QString successMsg = "连接成功！";
    appendToLog(successMsg, false);
    qInfo() << successMsg << "服务器地址:" << m_socket->peerAddress().toString() << "端口:" << m_socket->peerPort();
    
    m_isAutoReconnecting = false; // 重置标志
}

/**
 * @brief Socket断开连接处理
 */
void tcpClient::onSocketDisconnected()
{
    m_connectionTimer->stop();
    m_isConnected = false;
    updateConnectionStatus(false);
    appendToLog("连接已断开", false);
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_plcManualDisconnect && !m_plcAutoReconnectTimer->isActive()) {
        m_plcAutoReconnectTimer->start();
    }
}

/**
 * @brief Socket错误处理
 * @param error 错误类型
 */
void tcpClient::onSocketError(QAbstractSocket::SocketError error)
{
    m_connectionTimer->stop();
    m_isConnected = false;
    updateConnectionStatus(false);

    // 如果是自动重连导致的错误，不写入日志；如果是手动连接导致的错误，写入日志
    if (!m_isAutoReconnecting) {
        QString errorMsg = m_socket->errorString();
        appendToLog(QString("连接错误: %1").arg(errorMsg), true);
    }
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_plcManualDisconnect && !m_plcAutoReconnectTimer->isActive()) {
        m_plcAutoReconnectTimer->start();
    }
    
    m_isAutoReconnecting = false; // 重置标志
}

/**
 * @brief Socket数据可读处理
 */
void tcpClient::onSocketReadyRead()
{
    QByteArray data = m_socket->readAll();
    // 测试弹窗记录 PLC 发来的全部原始数据，便于对照粘包/半包/内容异常。
    logPlcReceivedPayload(data);

    // 校验通过则立即应答 PLC，再串行投递业务处理，避免处理过慢导致对端超时
    bool ackAlreadySent = false;
    if (data.size() == 78) {
        const QByteArray header = data.left(4);
        const QByteArray expectedHeader = QByteArray::fromHex("60004A00");
        if (header == expectedHeader) {
            if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
                QByteArray ackImmediate;
                ackImmediate.append(static_cast<char>(0xE0));
                ackImmediate.append(static_cast<char>(0x00));
                m_socket->write(ackImmediate);
                m_socket->flush();
                appendPlcIoLog(QStringLiteral("发送 PLC 应答：E0 00"), false);
            }
            ackAlreadySent = true;
        }
    }

    if (m_dataProcessWorker) {
        QMetaObject::invokeMethod(m_dataProcessWorker, "submitPlcPacket", Qt::QueuedConnection,
                                  Q_ARG(QByteArray, data),
                                  Q_ARG(bool, ackAlreadySent));
    } else {
        processHexData(data, ackAlreadySent);
    }
}

/**
 * @brief 串行调度回调：在主线程执行一条 PLC 业务（与原先 processHexData 语义一致）
 */
void tcpClient::onApplyPlcPacket(const QByteArray &data, bool ackAlreadySent)
{
    processHexData(data, ackAlreadySent);
    if (m_dataProcessWorker) {
        QMetaObject::invokeMethod(m_dataProcessWorker, "plcApplyFinished", Qt::QueuedConnection);
    }
}

/**
 * @brief 串行调度回调：工作线程已完成 JSON 清洗/拆包，主线程跑原有业务
 */
void tcpClient::onApplyJsonObjects(const QStringList &jsonObjects, bool saveToTable)
{
    int successCount = 0;
    for (int i = 0; i < jsonObjects.size(); ++i) {
        if (processSingleJsonObject(jsonObjects[i], saveToTable)) {
            ++successCount;
        }
    }
    if (jsonObjects.size() > 1) {
        appendToLog(QString("处理了 %1 个JSON对象，成功 %2 个").arg(jsonObjects.size()).arg(successCount), false);
    }
    if (m_dataProcessWorker) {
        QMetaObject::invokeMethod(m_dataProcessWorker, "jsonApplyFinished", Qt::QueuedConnection);
    }
}

/**
 * @brief DbWorker 写库失败
 */
void tcpClient::onDbWriteFailed(const QString &error)
{
    appendToLog(QStringLiteral("插入数据记录失败: ") + error, true);
}

/**
 * @brief DbWorker 连接打开结果
 */
void tcpClient::onDbWorkerOpened(bool ok, const QString &error)
{
    m_dbWorkerReady = ok;
    if (ok) {
        appendToLog(QStringLiteral("DbWorker 写库线程已就绪"), false);
    } else {
        appendToLog(QStringLiteral("DbWorker 打开失败，将回退同步写库: %1").arg(error), true);
    }
}

/**
 * @brief DbWorker 插入成功：延迟刷新各车型搬运统计（等异步写库落库后再查）
 */
void tcpClient::onDbRecordInserted()
{
    if (!m_projectGroupStatsRefreshTimer) {
        return;
    }
    // 多条连续插入合并为一次刷新
    m_projectGroupStatsRefreshTimer->start();
}

/**
 * @brief 连接超时处理
 */
void tcpClient::onConnectionTimeout()
{
    m_socket->abort();
    
    // 如果是自动重连导致的超时，不写入日志；如果是手动连接导致的超时，写入日志
    if (!m_isAutoReconnecting) {
        appendToLog("连接超时", true);
    }
    
    updateConnectionStatus(false);
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_plcManualDisconnect && !m_plcAutoReconnectTimer->isActive()) {
        m_plcAutoReconnectTimer->start();
    }
    
    m_isAutoReconnecting = false; // 重置标志
}

/**
 * @brief PLC自动重连处理
 */
void tcpClient::onPlcAutoReconnect()
{
    // 如果已经连接，停止自动重连定时器
    if (m_isConnected || m_socket->state() == QAbstractSocket::ConnectedState) {
        m_plcAutoReconnectTimer->stop();
        return;
    }
    
    // 如果正在连接中，不重复连接
    if (m_socket->state() == QAbstractSocket::ConnectingState) {
        return;
    }
    
    // 获取保存的PLC连接配置
    QString serverIP = ui->lineEditServerIP->text().trimmed();
    QString portStr = ui->lineEditPort->text().trimmed();
    
    // 验证IP地址和端口
    if (serverIP.isEmpty()) {
        qDebug() << "PLC自动重连: IP地址为空，跳过重连";
        return;
    }
    
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        qDebug() << "PLC自动重连: 端口号无效，跳过重连";
        return;
    }
    
    // 尝试自动重连（不写入日志，连接成功时才写入日志）
    m_isAutoReconnecting = true; // 标记正在自动重连
    m_socket->connectToHost(serverIP, port);
    m_connectionTimer->start();
}

/**
 * @brief 启动时自动连接（加载数据库/连接配置后调用）
 */
void tcpClient::startAutoConnect()
{
    // 1. 自动连接 PLC
    if (!m_isConnected && m_socket->state() != QAbstractSocket::ConnectingState) {
        QString serverIP = ui->lineEditServerIP->text().trimmed();
        QString portStr = ui->lineEditPort->text().trimmed();
        bool ok = false;
        int port = portStr.toInt(&ok);
        if (!serverIP.isEmpty() && ok && port > 0 && port <= 65535) {
            m_plcManualDisconnect = false;
            m_isAutoReconnecting = true;
            m_socket->connectToHost(serverIP, port);
            m_connectionTimer->start();
            ui->pushButtonConnect->setEnabled(false);
            qDebug() << "自动连接PLC:" << serverIP << ":" << port;
        }
    }
    
    // 2. 自动连接服务端
    if (!m_isServerConnected && m_serverSocket->state() != QAbstractSocket::ConnectingState && lineEditServerIP && lineEditServerPort) {
        QString serverIP = lineEditServerIP->text().trimmed();
        QString portStr = lineEditServerPort->text().trimmed();
        bool ok = false;
        int port = portStr.toInt(&ok);
        if (!serverIP.isEmpty() && ok && port > 0 && port <= 65535) {
            m_serverManualDisconnect = false;
            m_serverSocket->connectToHost(serverIP, port);
            m_serverConnectionTimer->start();
            pushButtonServerConnect->setEnabled(false);
            qDebug() << "自动连接服务端:" << serverIP << ":" << port;
        }
    }
    
}

/**
 * @brief 更新连接状态显示
 * @param connected 连接状态
 */
void tcpClient::updateConnectionStatus(bool connected)
{
    if (connected) {
        labelConnectionStatus->setText("PLC: 已连接");
        labelConnectionStatus->setStyleSheet("QLabel { color: green; font-weight: bold; }");
        // 浣跨敤Qt榛樿鏍峰紡`r`n        labelConnectionStatus->setStyleSheet("");
        ui->pushButtonConnect->setEnabled(false);
        ui->pushButtonDisconnect->setEnabled(true);
        ui->lineEditServerIP->setEnabled(false);
        ui->lineEditPort->setEnabled(false);
    } else {
        labelConnectionStatus->setText("PLC: 未连接");
        labelConnectionStatus->setStyleSheet("QLabel { color: red; font-weight: bold; }");
        // 浣跨敤Qt榛樿鏍峰紡`r`n        labelConnectionStatus->setStyleSheet("");
        ui->pushButtonConnect->setEnabled(true);
        ui->pushButtonDisconnect->setEnabled(false);
        ui->lineEditServerIP->setEnabled(true);
        ui->lineEditPort->setEnabled(true);
    }
}

/**
 * @brief 添加日志信息（P2：界面批量刷新；文件日志仍即时输出）
 * @param message 日志消息
 * @param isError 是否为错误信息
 */
void tcpClient::appendToLog(const QString &message, bool isError)
{
    // 文件/控制台日志保持即时，便于排查
    if (isError) {
        qWarning() << message;
    } else {
        qInfo() << message;
    }

    if (!ui || !ui->textEditLog) {
        qDebug() << "UI not ready, skipping log:" << message;
        return;
    }

    const QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    PendingLogLine line;
    line.text = QString("[%1] %2").arg(timestamp, message);
    line.isError = isError;
    m_pendingLogLines.append(line);

    if (isError) {
        // 错误立即刷到界面
        if (m_logFlushTimer) {
            m_logFlushTimer->stop();
        }
        flushPendingLogs();
        return;
    }

    if (m_logFlushTimer && !m_logFlushTimer->isActive()) {
        m_logFlushTimer->start();
    }
}

/**
 * @brief 批量把待显示日志写入 textEditLog
 */
void tcpClient::flushPendingLogs()
{
    if (!ui || !ui->textEditLog || m_pendingLogLines.isEmpty()) {
        return;
    }

    ui->textEditLog->setUpdatesEnabled(false);
    QTextCursor cursor = ui->textEditLog->textCursor();
    cursor.movePosition(QTextCursor::End);
    ui->textEditLog->setTextCursor(cursor);

    for (const PendingLogLine &line : m_pendingLogLines) {
        ui->textEditLog->setTextColor(line.isError ? Qt::red : Qt::black);
        ui->textEditLog->insertPlainText(line.text + QLatin1Char('\n'));
    }
    m_pendingLogLines.clear();

    QTextCursor scrollCursor = ui->textEditLog->textCursor();
    scrollCursor.movePosition(QTextCursor::End);
    ui->textEditLog->setTextCursor(scrollCursor);
    ui->textEditLog->setUpdatesEnabled(true);

    trimLogDocumentIfNeeded();
}

/**
 * @brief 限制界面日志行数，避免长时间运行后 QTextEdit 越来越卡
 */
void tcpClient::trimLogDocumentIfNeeded()
{
    if (!ui || !ui->textEditLog) {
        return;
    }
    constexpr int kMaxLogLines = 2000;
    QTextDocument *doc = ui->textEditLog->document();
    if (!doc) {
        return;
    }
    const int blockCount = doc->blockCount();
    if (blockCount <= kMaxLogLines) {
        return;
    }

    QTextCursor cursor(doc);
    cursor.movePosition(QTextCursor::Start);
    cursor.beginEditBlock();
    for (int i = 0; i < blockCount - kMaxLogLines; ++i) {
        cursor.select(QTextCursor::BlockUnderCursor);
        cursor.removeSelectedText();
        cursor.deleteChar(); // 去掉换行
    }
    cursor.endEditBlock();
}

/**
 * @brief 发送数据到服务器
 * @param data 要发送的数据
 */
void tcpClient::sendData(const QByteArray &data)
{
    if (m_socket->write(data) == -1) {
        appendToLog("发送数据失败", true);
        appendPlcIoLog(QStringLiteral("发送 PLC 失败：%1").arg(m_socket->errorString()), true);
        return;
    }

    // 显示发送的数据
    QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    QString logMessage = QString("[%1] 发送: %2").arg(timestamp).arg(QString::fromUtf8(data));
    appendToLog(logMessage, false);
    appendPlcIoLog(QStringLiteral("发送 PLC：%1 字节，内容=%2 / HEX=%3")
                       .arg(data.size())
                       .arg(QString::fromUtf8(data))
                       .arg(QString::fromLatin1(data.toHex(' ').toUpper())),
                   false);

    ui->textEditSend->clear();
}

/**
 * @brief 处理16进制数据
 * @param data 接收到的原始数据
 */
void tcpClient::processHexData(const QByteArray &data, bool ackAlreadySent)
{
    qDebug() << "接收到数据，长度:" << data.size() << "字节";

    // 检查数据长度是否为78字节
    if (data.size() != 78) {
        QString errorMsg = QString("接收数据长度不正确: %1 字节，期望: 78 字节").arg(data.size());
        appendToLog(errorMsg, true);
        appendPlcIoLog(errorMsg, true);
        qWarning() << errorMsg;
        return;
    }

    // 检查前4个字节是否为固定的 60 00 4A 00
    QByteArray header = data.left(4);
    QByteArray expectedHeader = QByteArray::fromHex("60004A00");

    if (header != expectedHeader) {
        QString errorMsg = QString("接收数据头部不匹配，期望: 60 00 4A 00，实际: %1")
                               .arg(header.toHex(' ').toUpper());
        appendToLog(errorMsg, true);
        appendPlcIoLog(errorMsg, true);
        qWarning() << errorMsg;
        return;
    }

    qDebug() << "数据格式验证通过，开始解析数据";

    // 校验通过后立即应答 PLC，再执行解析/落库/界面更新，避免耗时过长导致对端超时断线
    // ackAlreadySent=true 表示已在 onSocketReadyRead 中发出应答
    if (!ackAlreadySent) {
        if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
            QByteArray ackImmediate;
            ackImmediate.append(static_cast<char>(0xE0));
            ackImmediate.append(static_cast<char>(0x00));
            m_socket->write(ackImmediate);
            m_socket->flush();
            appendPlcIoLog(QStringLiteral("发送 PLC 应答：E0 00"), false);
        }
    }
    appendToLog("已发送应答: E0 00", false);

    m_pendingExceptionMessages.clear(); // 一条指令只弹一次窗，先清空本指令的异常列表

    bool hadRealTrayOutInThisInstruction = false;

    // 定义托盘信息结构
    struct TrayInfo {
        int slotNo;           // 托盘号（1-6）
        unsigned char status; // 状态字节
        unsigned int modelCode; // 车型代码
        QString statusStr;    // 状态字符串
        bool isRealTray;      // 是否为实托盘
    };

    QList<TrayInfo> trayList;
    QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");

    // 解析实托盘状态（第5、6、7字节）
    for (int i = 0; i < 3; ++i) {
        unsigned char statusByte = static_cast<unsigned char>(data.at(4 + i)); // 第5、6、7字节
        TrayInfo tray;
        tray.slotNo = i + 1;
        tray.status = statusByte;
        tray.isRealTray = true;
        tray.modelCode = 0;

        if (statusByte == 0x00) {
            tray.statusStr = "空";
            appendToLog(QString("实托盘%1: 空 (0x%2)").arg(tray.slotNo).arg(statusByte, 2, 16, QChar('0')).toUpper(), false);
        } else if (statusByte == 0x01) {
            tray.statusStr = "实托盘搬入";
            // 解析车型代码：第15、16字节对应第5字节，第17、18字节对应第6字节，第19、20字节对应第7字节
            if (data.size() >= 20) {
                unsigned char byteLow = static_cast<unsigned char>(data.at(14 + i * 2));   // 第15、17、19字节
                unsigned char byteHigh = static_cast<unsigned char>(data.at(15 + i * 2));  // 第16、18、20字节
                tray.modelCode = (byteHigh << 8) | byteLow;  // 高低位颠倒组合
                appendToLog(QString("实托盘%1: 搬入，车型代码: 0x%2%3 (DEC: %4)")
                           .arg(tray.slotNo)
                           .arg(byteHigh, 2, 16, QChar('0'))
                           .arg(byteLow, 2, 16, QChar('0'))
                           .arg(tray.modelCode).toUpper(), false);
            }
        } else if (statusByte == 0x02) {
            tray.statusStr = "实托盘搬出";
            // 解析车型代码
            if (data.size() >= 20) {
                unsigned char byteLow = static_cast<unsigned char>(data.at(14 + i * 2));   // 第15、17、19字节
                unsigned char byteHigh = static_cast<unsigned char>(data.at(15 + i * 2));  // 第16、18、20字节
                tray.modelCode = (byteHigh << 8) | byteLow;  // 高低位颠倒组合
                appendToLog(QString("实托盘%1: 搬出，车型代码: 0x%2%3 (DEC: %4)")
                           .arg(tray.slotNo)
                           .arg(byteHigh, 2, 16, QChar('0'))
                           .arg(byteLow, 2, 16, QChar('0'))
                           .arg(tray.modelCode).toUpper(), false);
            }
        } else {
            tray.statusStr = QString("未知状态(0x%1)").arg(statusByte, 2, 16, QChar('0')).toUpper();
            appendToLog(QString("实托盘%1: 未知状态 (0x%2)").arg(tray.slotNo).arg(statusByte, 2, 16, QChar('0')).toUpper(), true);
        }

        if (statusByte != 0x00) {
            trayList.append(tray);
        }
    }

    // 解析空托盘状态（第8、9、10字节）
    for (int i = 0; i < 3; ++i) {
        unsigned char statusByte = static_cast<unsigned char>(data.at(7 + i)); // 第8、9、10字节
        TrayInfo tray;
        tray.slotNo = i + 4; // 空托盘编号为4、5、6
        tray.status = statusByte;
        tray.isRealTray = false;
        tray.modelCode = 0;

        if (statusByte == 0x00) {
            tray.statusStr = "空";
            appendToLog(QString("空托盘%1: 空 (0x%2)").arg(tray.slotNo).arg(statusByte, 2, 16, QChar('0')).toUpper(), false);
        } else if (statusByte == 0x01) {
            tray.statusStr = "空托盘搬入";
            // 解析车型代码：第21、22字节对应第8字节，第23、24字节对应第9字节，第25、26字节对应第10字节
            if (data.size() >= 26) {
                unsigned char byteLow = static_cast<unsigned char>(data.at(20 + i * 2));   // 第21、23、25字节
                unsigned char byteHigh = static_cast<unsigned char>(data.at(21 + i * 2)); // 第22、24、26字节
                tray.modelCode = (byteHigh << 8) | byteLow;  // 高低位颠倒组合
                appendToLog(QString("空托盘%1: 搬入，车型代码: 0x%2%3 (DEC: %4)")
                           .arg(tray.slotNo)
                           .arg(byteHigh, 2, 16, QChar('0'))
                           .arg(byteLow, 2, 16, QChar('0'))
                           .arg(tray.modelCode).toUpper(), false);
            }
        } else if (statusByte == 0x02) {
            tray.statusStr = "空托盘搬出";
            // 解析车型代码
            if (data.size() >= 26) {
                unsigned char byteLow = static_cast<unsigned char>(data.at(20 + i * 2));   // 第21、23、25字节
                unsigned char byteHigh = static_cast<unsigned char>(data.at(21 + i * 2)); // 第22、24、26字节
                tray.modelCode = (byteHigh << 8) | byteLow;  // 高低位颠倒组合
                appendToLog(QString("空托盘%1: 搬出，车型代码: 0x%2%3 (DEC: %4)")
                           .arg(tray.slotNo)
                           .arg(byteHigh, 2, 16, QChar('0'))
                           .arg(byteLow, 2, 16, QChar('0'))
                           .arg(tray.modelCode).toUpper(), false);
            }
        } else {
            tray.statusStr = QString("未知状态(0x%1)").arg(statusByte, 2, 16, QChar('0')).toUpper();
            appendToLog(QString("空托盘%1: 未知状态 (0x%2)").arg(tray.slotNo).arg(statusByte, 2, 16, QChar('0')).toUpper(), true);
        }

        if (statusByte != 0x00) {
            trayList.append(tray);
        }
    }

    // 空托盘搬入仅用于工作区车型对比，不再写入右侧「空托盘返回」。
    QStringList emptyTrayInBatchModels;
    bool allEmptyTrayMoveIn = true;
    emptyTrayInBatchModels.reserve(3);
    for (int i = 0; i < 3; ++i) {
        const unsigned char emptyStatus = static_cast<unsigned char>(data.at(7 + i));
        QString emptyName;
        if (emptyStatus != 0x01 || data.size() < 22 + i * 2) {
            allEmptyTrayMoveIn = false;
        } else {
            const unsigned char byteLow = static_cast<unsigned char>(data.at(20 + i * 2));
            const unsigned char byteHigh = static_cast<unsigned char>(data.at(21 + i * 2));
            const unsigned int modelCode = (static_cast<unsigned int>(byteHigh) << 8) | byteLow;
            emptyName = resolveVehicleNameByModelCode(modelCode);
            if (emptyName.isEmpty()) {
                allEmptyTrayMoveIn = false;
            }
        }
        emptyTrayInBatchModels.append(emptyName);
    }
    if (allEmptyTrayMoveIn && emptyTrayInBatchModels.size() == 3
        && !emptyTrayInBatchModels[0].isEmpty() && !emptyTrayInBatchModels[1].isEmpty()
        && !emptyTrayInBatchModels[2].isEmpty()) {
        compareProductionInstructionPlcWithEmptyTrayIn(emptyTrayInBatchModels);
    }

    // 防抖处理：检查5秒内是否已处理
    QDateTime now = QDateTime::currentDateTime();
    QList<TrayInfo> processedTrays;

    for (const TrayInfo& tray : trayList) {
        bool shouldProcess = false;
        QString timeKey = QString("%1_%2").arg(tray.isRealTray ? "real" : "empty").arg(tray.slotNo);
        
        // 检查该托盘是否在5秒内已处理
        if (!m_lastTrayTime.contains(timeKey) || 
            m_lastTrayTime[timeKey].secsTo(now) >= 5) {
            shouldProcess = true;
            m_lastTrayTime[timeKey] = now;
        } else {
            appendToLog(QString("托盘%1在5秒内已处理，忽略本次数据").arg(tray.slotNo), false);
        }

        if (shouldProcess) {
            processedTrays.append(tray);
        }
    }

    // 实托盘搬出在 5 秒防重复之后追加，避免 PLC 重发报文造成重复行。
    // 空托盘返回改由生产指示发送确认写入，不再跟随空托盘搬入指令。
    if (!processedTrays.isEmpty()) {
        QStringList deduplicatedRealTrayOutModels(3, QString());
        bool hasDeduplicatedRealTrayOut = false;
        for (const TrayInfo &tray : processedTrays) {
            if (tray.modelCode == 0) {
                continue;
            }
            const QString modelName = resolveVehicleNameByModelCode(tray.modelCode);
            if (modelName.isEmpty()) {
                continue;
            }
            if (tray.isRealTray && tray.statusStr == QStringLiteral("实托盘搬出")) {
                const int index = tray.slotNo - 1;
                if (index >= 0 && index < deduplicatedRealTrayOutModels.size()) {
                    deduplicatedRealTrayOutModels[index] = modelName;
                    hasDeduplicatedRealTrayOut = true;
                }
            }
        }
        if (hasDeduplicatedRealTrayOut) {
            appendRealTrayOutToInTransit(deduplicatedRealTrayOutModels);
        }
    }

    // 处理所有需要处理的托盘数据
    if (!processedTrays.isEmpty()) {
        for (const TrayInfo& tray : processedTrays) {
            // 查找车型信息：将16进制的车型代码转换为10进制字符串进行匹配
            // tray.modelCode 已经是10进制的unsigned int值，直接转换为10进制字符串
            QString modelCodeStr = QString::number(tray.modelCode);
            QString vehicleCode, vehicleName;
            int count = 0;

            for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
                // 绑定表中的车型代码是10进制格式，直接比较
                QTableWidgetItem* codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
                QTableWidgetItem* nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
                QTableWidgetItem* countItem = ui->tableWidgetVehicleBinding->item(row, 4);
                
                // 检查表格项是否存在
                if (!codeItem || !nameItem || !countItem) {
                    qDebug() << "Table items not found for row:" << row;
                    continue; // 跳过这一行，继续查找下一行
                }
                
                QString code = codeItem->text().trimmed();
                if (modelCodeStr == code) {
                    vehicleCode = code;
                    vehicleName = nameItem->text();
                    count = countItem->text().toInt();
                    break;
                }
            }

            // 如果找到车型信息，添加到表格
            if (!vehicleName.isEmpty()) {
                // 映射为实际滑槽号；空托盘数量为0
                int actualSlotNo = mapSlotNumberToActualSlot(tray.slotNo);
                int slotNoInt = actualSlotNo; // 使用映射后的实际滑槽号
                int saveCount = count;
                if (!tray.isRealTray && (tray.statusStr == "空托盘搬入" || tray.statusStr == "空托盘搬出")) {
                    saveCount = 0;
                }

                // 数据始终写库（筛选只影响数据表格展示）
                qDebug() << QString("processHexData: 准备保存数据 - slotNoStr=%1, slotNoInt=%2, tray.slotNo=%3, isRealTray=%4")
                            .arg(slotNoInt).arg(slotNoInt).arg(tray.slotNo).arg(tray.isRealTray);
                insertDataRecord(slotNoInt, tray.statusStr, vehicleName, vehicleCode, saveCount, currentTime);
                appendToLog(QString("托盘%1数据已添加到表格 - %2, 车型: %3").arg(slotNoInt).arg(tray.statusStr).arg(vehicleName), false);

                // 数据表格：命中当前筛选条件才插入（筛选时表格由 SQL 重建，实时行需手动校验）
                if (matchesActiveTableFilter(slotNoInt, tray.statusStr, vehicleCode, vehicleName, saveCount, currentTime)) {
                    // 插入到第一行（最新记录在上）
                    ui->tableWidget->insertRow(0);

                    // 滑槽号（实托盘1-3显示为1-3，空托盘1-3显示为4-6）
                    QString slotNoStr = QString::number(actualSlotNo);
                    QTableWidgetItem* item0 = new QTableWidgetItem(slotNoStr);
                    item0->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 0, item0);

                    // 状态
                    QTableWidgetItem* item1 = new QTableWidgetItem(tray.statusStr);
                    item1->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 1, item1);

                    // 车型代码
                    QTableWidgetItem* item2 = new QTableWidgetItem(vehicleCode);
                    item2->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 2, item2);

                    // 车型名称
                    QTableWidgetItem* item3 = new QTableWidgetItem(vehicleName);
                    item3->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 3, item3);

                    // 数量（空托盘为0）
                    QTableWidgetItem* item4 = new QTableWidgetItem(QString::number(saveCount));
                    item4->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 4, item4);

                    // 时间
                    QTableWidgetItem* item5 = new QTableWidgetItem(currentTime);
                    item5->setTextAlignment(Qt::AlignCenter);
                    ui->tableWidget->setItem(0, 5, item5);
                }
                
                // 如果是实托盘搬出：更新可视化；便次统计对本条PLC指令只计1次
                // 根据字节位置确定放置位置：第5个字节->位置0，第6个字节->位置1，第7个字节->位置2
                if (tray.isRealTray && tray.statusStr == "实托盘搬出" && !vehicleName.isEmpty()) {
                    // tray.slotNo是1-3，对应第5-7个字节，转换为位置索引0-2
                    int slotIndex = tray.slotNo - 1;
                    updateVisualization(vehicleName, true, slotIndex);
                    hadRealTrayOutInThisInstruction = true;
                }
                // 如果是空托盘搬入，处理空托盘搬入逻辑
                // 根据字节位置确定检查位置：第8个字节（slotNo=4）->2103，对应右边槽位（位置2），第9个字节（slotNo=5）->2102，对应中间槽位（位置1），第10个字节（slotNo=6）->2101，对应左边槽位（位置0）
                if (!tray.isRealTray && tray.statusStr == "空托盘搬入" && !vehicleName.isEmpty()) {
                    handleEmptyTrayIn(vehicleName, tray.slotNo);
                }
            } else if (tray.modelCode != 0) {
                appendToLog(QString("托盘%1的车型代码 %2 未在绑定表中找到").arg(tray.slotNo).arg(modelCodeStr), true);
            }
        }
    }

    // 本条 PLC 指令只要含实托盘搬出，实际便次只加 1（与同指令内车型数量无关）
    if (hadRealTrayOutInThisInstruction) {
        incrementStatisticsActualByOnePlcInstruction();
    }

    // 如果工程组页面可见且显示当前班次，更新工程组统计表格
    if (ui->stackedWidget->currentWidget() == projectGroupPage && m_projectGroupDisplayShift == "current") {
        updateProjectGroupStatistics();
    }

    // 一条指令只弹一次窗，包含本指令所有异常信息
    if (m_enableExceptionPopup && !m_pendingExceptionMessages.isEmpty()) {
        QMessageBox::warning(this, "异常提示", m_pendingExceptionMessages.join("\n\n"));
    }
}

/**
 * @brief 处理解析完成的数据
 */
void tcpClient::onDataParsed(int status1, unsigned int value1, unsigned int value2,
                             int status2, unsigned int value3, unsigned int value4,
                             const QString &currentTime)
{
    addDataToTable(status1, value1, value2, status2, value3, value4, currentTime);
}

/**
 * @brief 添加数据到表格
 */
void tcpClient::addDataToTable(int status1, unsigned int value1, unsigned int value2,
                               int status2, unsigned int value3, unsigned int value4,
                               const QString &currentTime)
{
    // 状态字符串定义
    QString statusStr1, statusStr2;
    switch (status1) {
    case 0x01: statusStr1 = "满托送入"; break;
    case 0x04: statusStr1 = "满托送出"; break;
    default: statusStr1 = "未知"; break;
    }
    switch (status2) {
    case 0x01: statusStr2 = "空托送入"; break;
    case 0x04: statusStr2 = "空托送出"; break;
    default: statusStr2 = "未知"; break;
    }
    // 车型代码用10进制字符串表示（绑定表中的车型代码是10进制格式）
    QString modelCode1 = QString::number(value1);
    QString modelCode2 = QString::number(value2);
    QString modelCode3 = QString::number(value3);
    QString modelCode4 = QString::number(value4);
    QString vehicleCode1, vehicleName1; int count1 = 0;
    QString vehicleCode2, vehicleName2; int count2 = 0;
    QString vehicleCode3, vehicleName3; int count3 = 0;
    QString vehicleCode4, vehicleName4; int count4 = 0;
    // 滑槽1/2车型查找（第5字节）- 在车型代码列（列1）中查找
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem* codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
        QTableWidgetItem* nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
        QTableWidgetItem* countItem = ui->tableWidgetVehicleBinding->item(row, 4);
        
        // 检查表格项是否存在
        if (!codeItem || !nameItem || !countItem) {
            qDebug() << "Table items not found for row:" << row;
            continue; // 跳过这一行，继续查找下一行
        }
        
        QString code = codeItem->text().trimmed(); // 车型代码列（10进制格式）
        if (modelCode1 == code) {
            vehicleCode1 = code; // 车型代码
            vehicleName1 = nameItem->text(); // 车型名称
            count1 = countItem->text().toInt();
        }
        if (modelCode2 == code) {
            vehicleCode2 = code; // 车型代码
            vehicleName2 = nameItem->text(); // 车型名称
            count2 = countItem->text().toInt();
        }
        if (modelCode3 == code) {
            vehicleCode3 = code; // 车型代码
            vehicleName3 = nameItem->text(); // 车型名称
            count3 = countItem->text().toInt();
        }
        if (modelCode4 == code) {
            vehicleCode4 = code; // 车型代码
            vehicleName4 = nameItem->text(); // 车型名称
            count4 = countItem->text().toInt();
        }
    }
    // 添加第5字节（满托/空托）数据
    if (status1 != 0x00 && !vehicleName1.isEmpty()) {
        // 插入到第一行（最新记录在上）
        ui->tableWidget->insertRow(0);
        QTableWidgetItem* t0 = new QTableWidgetItem("1");
        t0->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 0, t0);
        QTableWidgetItem* t1 = new QTableWidgetItem(statusStr1);
        t1->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 1, t1);
        QTableWidgetItem* t2 = new QTableWidgetItem(vehicleCode1);
        t2->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 2, t2);
        QTableWidgetItem* t3 = new QTableWidgetItem(vehicleName1);
        t3->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 3, t3);
        QTableWidgetItem* t4 = new QTableWidgetItem(QString::number(count1));
        t4->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 4, t4);
        QTableWidgetItem* t5 = new QTableWidgetItem(currentTime);
        t5->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 5, t5);
        insertDataRecord(1, statusStr1, vehicleName1, vehicleCode1, count1, currentTime);
    }
    if (status1 != 0x00 && !vehicleName2.isEmpty()) {
        // 插入到第一行（最新记录在上）
        ui->tableWidget->insertRow(0);
        QTableWidgetItem* t6 = new QTableWidgetItem("2");
        t6->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 0, t6);
        QTableWidgetItem* t7 = new QTableWidgetItem(statusStr1);
        t7->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 1, t7);
        QTableWidgetItem* t8 = new QTableWidgetItem(vehicleCode2);
        t8->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 2, t8);
        QTableWidgetItem* t9 = new QTableWidgetItem(vehicleName2);
        t9->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 3, t9);
        QTableWidgetItem* t10 = new QTableWidgetItem(QString::number(count2));
        t10->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 4, t10);
        QTableWidgetItem* t11 = new QTableWidgetItem(currentTime);
        t11->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 5, t11);
        insertDataRecord(2, statusStr1, vehicleName2, vehicleCode2, count2, currentTime);
    }
    // 添加第6字节（满托/空托）数据
    // 空托盘的数量应该为0
    if (status2 != 0x00 && !vehicleName3.isEmpty()) {
        // 插入到第一行（最新记录在上）
        ui->tableWidget->insertRow(0);
        QTableWidgetItem* t12 = new QTableWidgetItem("1");
        t12->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 0, t12);
        QTableWidgetItem* t13 = new QTableWidgetItem(statusStr2);
        t13->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 1, t13);
        QTableWidgetItem* t14 = new QTableWidgetItem(vehicleCode3);
        t14->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 2, t14);
        QTableWidgetItem* t15 = new QTableWidgetItem(vehicleName3);
        t15->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 3, t15);
        // 空托盘数量设置为0
        QTableWidgetItem* t16 = new QTableWidgetItem("0");
        t16->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 4, t16);
        QTableWidgetItem* t17 = new QTableWidgetItem(currentTime);
        t17->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 5, t17);
        insertDataRecord(1, statusStr2, vehicleName3, vehicleCode3, 0, currentTime);
    }
    if (status2 != 0x00 && !vehicleName4.isEmpty()) {
        // 插入到第一行（最新记录在上）
        ui->tableWidget->insertRow(0);
        QTableWidgetItem* t18 = new QTableWidgetItem("2");
        t18->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 0, t18);
        QTableWidgetItem* t19 = new QTableWidgetItem(statusStr2);
        t19->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 1, t19);
        QTableWidgetItem* t20 = new QTableWidgetItem(vehicleCode4);
        t20->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 2, t20);
        QTableWidgetItem* t21 = new QTableWidgetItem(vehicleName4);
        t21->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 3, t21);
        // 空托盘数量设置为0
        QTableWidgetItem* t22 = new QTableWidgetItem("0");
        t22->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 4, t22);
        QTableWidgetItem* t23 = new QTableWidgetItem(currentTime);
        t23->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(0, 5, t23);
        insertDataRecord(2, statusStr2, vehicleName4, vehicleCode4, 0, currentTime);
    }
    // 记录到日志
    if ((status1 != 0x00 && (!vehicleName1.isEmpty() || !vehicleName2.isEmpty())) ||
        (status2 != 0x00 && (!vehicleName3.isEmpty() || !vehicleName4.isEmpty()))) {
        appendToLog(QString("数据已添加到表格 - 时间: %1").arg(currentTime), false);
        
        // 如果工程组页面可见且显示当前班次，更新工程组统计表格
        if (ui->stackedWidget->currentWidget() == projectGroupPage && m_projectGroupDisplayShift == "current") {
            updateProjectGroupStatistics();
        }
    }
}

/**
 * @brief 添加车型按钮点击处理
 */
void tcpClient::onAddVehicleClicked()
{
    QString vehicleCode = ui->lineEditVehicleCode->text().trimmed();
    QString vehicleName = ui->lineEditVehicleName->text().trimmed();
    QString vehicleCount = ui->lineEditVehicleCount->text().trimmed();

    // 验证输入
    if (vehicleCode.isEmpty()) {
        appendToLog("错误: 车型代码不能为空", true);
        return;
    }

    if (vehicleName.isEmpty()) {
        appendToLog("错误: 车型名称不能为空", true);
        return;
    }

    if (vehicleCount.isEmpty()) {
        appendToLog("错误: 数量不能为空", true);
        return;
    }

    bool ok;
    int count = vehicleCount.toInt(&ok);
    if (!ok || count <= 0) {
        appendToLog("错误: 数量必须是正整数", true);
        return;
    }

    // 检查是否已存在相同的车型代码
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QString existingCode = ui->tableWidgetVehicleBinding->item(row, 2)->text();
        if (existingCode == vehicleCode) {
            appendToLog("错误: 车型代码已存在", true);
            return;
        }
    }

    // 添加到表格
    int row = ui->tableWidgetVehicleBinding->rowCount();
    ui->tableWidgetVehicleBinding->insertRow(row);
    QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(row + 1));
    item0->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 0, item0);
    QTableWidgetItem* itemAssembly = new QTableWidgetItem(QString());
    itemAssembly->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 1, itemAssembly);
    QTableWidgetItem* item1 = new QTableWidgetItem(vehicleCode);
    item1->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 2, item1);
    QTableWidgetItem* item2 = new QTableWidgetItem(vehicleName);
    item2->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 3, item2);
    QTableWidgetItem* item3 = new QTableWidgetItem(QString::number(count));
    item3->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 4, item3);
    QTableWidgetItem* itemPallet = new QTableWidgetItem(QStringLiteral("0"));
    itemPallet->setTextAlignment(Qt::AlignCenter);
    ui->tableWidgetVehicleBinding->setItem(row, 5, itemPallet);
    // 同步插入数据库
    insertModelBinding(vehicleCode, vehicleName, count);


    // 清空输入框
    ui->lineEditVehicleCode->clear();
    ui->lineEditVehicleName->clear();
    ui->lineEditVehicleCount->clear();

    appendToLog(QString("成功添加车型绑定: 代码=%1, 名称=%2, 数量=%3").arg(vehicleCode, vehicleName, QString::number(count)));
}

/**
 * @brief 删除选中车型按钮点击处理
 */
void tcpClient::onDeleteVehicleClicked()
{
    QList<QTableWidgetItem*> selectedItems = ui->tableWidgetVehicleBinding->selectedItems();
    if (selectedItems.isEmpty()) {
        appendToLog("请先选择要删除的车型", true);
        return;
    }

    // 获取选中的行
    QSet<int> selectedRows;
    for (QTableWidgetItem* item : selectedItems) {
        selectedRows.insert(item->row());
    }

    // 从后往前删除，避免索引变化
    QList<int> rowsToDelete = selectedRows.values();
    std::sort(rowsToDelete.begin(), rowsToDelete.end(), std::greater<int>());

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("删除车型绑定"))) {
        return;
    }
    bool deleted = true;
    for (int row : rowsToDelete) {
        QString vehicleName = ui->tableWidgetVehicleBinding->item(row, 3)->text();
        // 同步删除数据库
        if (!deleteModelBinding(vehicleName)) {
            deleted = false;
            break;
        }
    }

    if (!deleted || !commitDatabaseTransaction(db, QStringLiteral("删除车型绑定"))) {
        db.rollback();
        loadModelBindingsFromDb();
        appendToLog(QStringLiteral("删除车型绑定失败，表格已从数据库恢复"), true);
        return;
    }

    loadModelBindingsFromDb();
    appendToLog(QString("已删除 %1 条车型绑定").arg(rowsToDelete.size()));


    // 重新编号
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(row + 1));
        item0->setTextAlignment(Qt::AlignCenter);
        ui->tableWidgetVehicleBinding->setItem(row, 0, item0);
    }
}

/**
 * @brief 清空车型表格按钮点击处理
 */
void tcpClient::onClearVehicleTableClicked()
{
    if (ui->tableWidgetVehicleBinding->rowCount() == 0) {
        appendToLog("车型表格已经是空的");
        return;
    }

    QSqlDatabase db;
    if (!beginDatabaseTransaction(db, QStringLiteral("清空车型绑定"))) {
        return;
    }
    if (!clearModelBindings() || !commitDatabaseTransaction(db, QStringLiteral("清空车型绑定"))) {
        db.rollback();
        loadModelBindingsFromDb();
        appendToLog(QStringLiteral("清空车型绑定失败，表格已从数据库恢复"), true);
        return;
    }
    ui->tableWidgetVehicleBinding->setRowCount(0);
    appendToLog(QStringLiteral("已清空车型绑定表格，并同步清空数据库"));
    
}

/**
 * @brief 导出车型表格按钮点击处理
 */
void tcpClient::onExportVehicleTableClicked()
{
    if (ui->tableWidgetVehicleBinding->rowCount() == 0) {
        appendToLog("车型表格为空，无法导出", true);
        return;
    }

    QString fileName = QFileDialog::getSaveFileName(this, "导出车型绑定数据",
                                                    "车型绑定数据.csv", "CSV文件 (*.csv)");
    if (fileName.isEmpty()) {
        return;
    }

    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        appendToLog("无法创建文件: " + fileName, true);
        return;
    }

    QTextStream out(&file);

    // 写入表头
    out << "序号,装配编号,车型代码,车型名称,数量,当前托数\n";

    // 写入数据
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QStringList rowData;
        rowData << ui->tableWidgetVehicleBinding->item(row, 0)->text();
        for (int col = 1; col < ui->tableWidgetVehicleBinding->columnCount(); ++col) {
            rowData << ui->tableWidgetVehicleBinding->item(row, col)->text();
        }
        out << rowData.join(",") << "\n";
    }

    file.close();
    appendToLog("车型绑定数据已导出到: " + fileName);
}

/**
 * @brief 车型绑定表格数据变化处理
 * @param item 变化的表格项
 */
void tcpClient::onVehicleBindingItemChanged(QTableWidgetItem *item)
{
    if (!item) return;

    // 安全检查：确保UI组件已初始化
    if (!ui || !ui->tableWidgetVehicleBinding) {
        qDebug() << "UI not ready for onVehicleBindingItemChanged";
        return;
    }

    int row = item->row();
    int col = item->column();
    
    // 忽略序号列（列0）的变化，因为序号列不应该触发数据库更新
    if (col == 0) {
        return;
    }
    
    QString newValue = item->text();

    // 获取该行的完整信息，添加安全检查
    // 确保所有必需的列都已创建
    QTableWidgetItem* codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
    QTableWidgetItem* nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
    QTableWidgetItem* countItem = ui->tableWidgetVehicleBinding->item(row, 4);

    if (!codeItem || !nameItem || !countItem) {
        // 如果某些列还没有创建，说明可能正在加载数据，忽略此次变化
        qDebug() << "Table items not found for row:" << row << ", column:" << col << ". Skipping update (likely during data loading).";
        return;
    }

    QString vehicleCode = codeItem->text();
    QString vehicleName = nameItem->text();
    QString vehicleCount = countItem->text();

    // 验证输入
    if (col == 4) { // 数量列
        bool ok;
        int count = newValue.toInt(&ok);
        if (!ok || count <= 0) {
            appendToLog("错误: 数量必须是正整数", true);
            // 恢复原值
            item->setText(vehicleCount);
            return;
        }
    }

    if (col == 2 && newValue.isEmpty()) { // 车型代码列
        appendToLog("错误: 车型代码不能为空", true);
        item->setText(vehicleCode);
        return;
    }

    if (col == 3 && newValue.isEmpty()) { // 车型名称列
        appendToLog("错误: 车型名称不能为空", true);
        item->setText(vehicleName);
        return;
    }

    // 更新数据库中的对应记录
    updateModelBinding(vehicleCode, vehicleName, newValue.toInt(), row);

    appendToLog(QString("已更新车型绑定信息: 行%1, 列%2, 新值: %3").arg(row + 1).arg(col + 1).arg(newValue));
    
}

void tcpClient::initDatabase() {
    qInfo() << "初始化MySQL数据库连接";

    // 检查可用的数据库驱动
    QStringList drivers = QSqlDatabase::drivers();
    qDebug() << "可用的数据库驱动:" << drivers;
    appendToLog(QString("可用的数据库驱动: %1").arg(drivers.join(", ")));

    // 检查QMYSQL驱动是否可用
    if (!drivers.contains("QMYSQL")) {
        QString errorMsg = "错误: QMYSQL驱动不可用！请确保qsqlmysql.dll在plugins/sqldrivers目录或exe同目录下。";
        appendToLog(errorMsg, true);
        qCritical() << errorMsg;
        qCritical() << "当前可用的驱动:" << drivers;
        QMessageBox::critical(nullptr, "数据库驱动错误",
                              QString("QMYSQL驱动不可用！\n\n"
                                      "请确保:\n"
                                      "1. qsqlmysql.dll 在 plugins/sqldrivers 目录下\n"
                                      "2. libmysql.dll 在 exe 同目录下\n"
                                      "3. 重新编译项目\n\n"
                                      "当前可用驱动: %1").arg(drivers.join(", ")));
        return;
    }

    // 检查是否已存在连接，如果存在则移除
    if (QSqlDatabase::contains("qt_sql_default_connection")) {
        QSqlDatabase::removeDatabase("qt_sql_default_connection");
    }

    // 从配置加载数据库连接参数
    loadDatabaseConfig();
    
    QSqlDatabase db = QSqlDatabase::addDatabase("QMYSQL");
    db.setHostName(m_dbHost);        // MySQL服务器地址（从配置读取）
    db.setPort(m_dbPort);            // MySQL端口（从配置读取）
    db.setDatabaseName(m_dbName);    // 数据库名称（从配置读取）
    db.setUserName(m_dbUsername);    // 用户名（从配置读取）
    db.setPassword(m_dbPassword);    // 密码（从配置读取）

    appendToLog(QString("尝试连接MySQL: %1@%2:%3/%4").arg(db.userName()).arg(db.hostName()).arg(db.port()).arg(db.databaseName()));

    if (!db.open()) {
        QString errorMsg = "MySQL数据库连接失败: " + db.lastError().text();
        appendToLog(errorMsg, true);
        qCritical() << errorMsg;
        QMessageBox::critical(nullptr, "数据库连接失败",
                              QString("无法连接到MySQL数据库！\n\n"
                                      "错误信息: %1\n\n"
                                      "请检查:\n"
                                      "1. MySQL服务是否运行\n"
                                      "2. 数据库名称、用户名、密码是否正确\n"
                                      "3. 防火墙是否允许连接").arg(db.lastError().text()));
        return;
    }

    qInfo() << "MySQL数据库连接成功";
    m_dbLastConnected = true; // 供健康检查判断“断线-恢复”状态变化
    createDatabaseTables();
}

/**
 * @brief 创建/补齐数据库表结构（initDatabase 与断线自动重连后共用；CREATE TABLE IF NOT EXISTS 幂等，可安全重复执行）
 */
void tcpClient::createDatabaseTables()
{
    QSqlQuery query;
    // 数据记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS data_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "slot_no INT,"
                   "status VARCHAR(255),"
                   "model_name VARCHAR(255),"
                   "model_code VARCHAR(255),"
                   "count INT,"
                   "time VARCHAR(255),"
                   "record_source VARCHAR(16) NULL)")) {
        qDebug() << "数据记录表创建/检查成功";
    } else {
        qWarning() << "数据记录表创建失败:" << query.lastError().text();
    }
    // 旧库无 record_source 列时补充（MySQL 重复列错误码 1060）
    {
        QSqlQuery alterQuery;
        if (!alterQuery.exec("ALTER TABLE data_records ADD COLUMN record_source VARCHAR(16) NULL")) {
            const QSqlError e = alterQuery.lastError();
            if (e.nativeErrorCode() != QLatin1String("1060")) {
                qWarning() << "data_records 增加 record_source 列失败:" << e.text();
            }
        }
    }
    // 车型绑定表
    if (query.exec("CREATE TABLE IF NOT EXISTS model_bindings ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "assembly_number VARCHAR(255),"
                   "model_code VARCHAR(255),"
                   "model_name VARCHAR(255),"
                   "count INT,"
                   "current_pallet_count INT DEFAULT 0)")) {
        qDebug() << "车型绑定表创建/检查成功";
    } else {
        qWarning() << "车型绑定表创建失败:" << query.lastError().text();
    }

    // 服务端 assembly_plan 累计托数缓存。使用稳定的缓存键持久化，避免程序重启后丢失上次 plan_qty。
    if (query.exec("CREATE TABLE IF NOT EXISTS assembly_plan_counters ("
                   "plan_key VARCHAR(512) PRIMARY KEY,"
                   "vehicle_code VARCHAR(255) NULL,"
                   "vehicle_part_name VARCHAR(255) NOT NULL,"
                   "production_line VARCHAR(64) NOT NULL,"
                   "plan_qty INT NOT NULL DEFAULT 0,"
                   "update_time DATETIME NOT NULL DEFAULT CURRENT_TIMESTAMP"
                   ")")) {
        qDebug() << "assembly_plan累计托数表创建/检查成功";
    } else {
        qWarning() << "assembly_plan累计托数表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterAssembly;
        if (!alterAssembly.exec("ALTER TABLE model_bindings ADD COLUMN assembly_number VARCHAR(255) NULL")) {
            const QSqlError e = alterAssembly.lastError();
            if (e.nativeErrorCode() != QLatin1String("1060")) {
                qWarning() << "model_bindings 增加 assembly_number 列失败:" << e.text();
            }
        }
    }
    {
        QSqlQuery alterPalletCount;
        if (!alterPalletCount.exec("ALTER TABLE model_bindings ADD COLUMN current_pallet_count INT DEFAULT 0")) {
            const QSqlError e = alterPalletCount.lastError();
            if (e.nativeErrorCode() != QLatin1String("1060")) {
                qWarning() << "model_bindings 增加 current_pallet_count 列失败:" << e.text();
            }
        }
    }

    // 可视化记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS visualization_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "slot_position INT,"
                   "vehicle_name VARCHAR(255),"
                   "update_time VARCHAR(255))")) {
        qDebug() << "可视化记录表创建/检查成功";
    } else {
        qWarning() << "可视化记录表创建失败:" << query.lastError().text();
    }
    
    // 空托盘可视化记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS empty_tray_visualization_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "slot_position INT,"
                   "vehicle_name VARCHAR(255),"
                   "update_time VARCHAR(255))")) {
        qDebug() << "空托盘可视化记录表创建/检查成功";
    } else {
        qWarning() << "空托盘可视化记录表创建失败:" << query.lastError().text();
    }

    // 连接配置表
    if (query.exec("CREATE TABLE IF NOT EXISTS connection_configs ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "config_type VARCHAR(50),"
                   "ip_address VARCHAR(50),"
                   "port INT,"
                   "update_time VARCHAR(255))")) {
        qDebug() << "连接配置表创建/检查成功";
    } else {
        qWarning() << "连接配置表创建失败:" << query.lastError().text();
    }

    // 统计信息表
    if (query.exec("CREATE TABLE IF NOT EXISTS statistics_info ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "stat_type VARCHAR(50) UNIQUE,"
                   "count_value INT,"
                   "update_time VARCHAR(255))")) {
        qDebug() << "统计信息表创建/检查成功";
    } else {
        qWarning() << "统计信息表创建失败:" << query.lastError().text();
    }
    query.exec("CREATE TABLE IF NOT EXISTS project_group_manual_counts (shift_key VARCHAR(64), model_name VARCHAR(255), status VARCHAR(32), count_value INT NOT NULL, update_time VARCHAR(32), PRIMARY KEY(shift_key, model_name, status))");
    initActualStatisticsTimeConfig();
    
    // 初始化班次记录表
    initShiftTable();
    
    // 初始化班次设置表
    initShiftConfigTable();
    
    // 异常记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS exception_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "slot_no INT,"
                   "model_name VARCHAR(255),"
                   "status VARCHAR(255),"
                   "exception_info VARCHAR(500),"
                   "date VARCHAR(255))")) {
        qDebug() << "异常记录表创建/检查成功";
    } else {
        qWarning() << "异常记录表创建失败:" << query.lastError().text();
    }

    // 生产指示对比-服务端表格（固定500行）
    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_server ("
                   "seq_no INT PRIMARY KEY,"
                   "vehicle1 VARCHAR(255),"
                   "vehicle2 VARCHAR(255),"
                   "vehicle3 VARCHAR(255),"
                   "confirmed TINYINT DEFAULT 0)")) {
        qDebug() << "生产指示服务端表创建/检查成功";
    } else {
        qWarning() << "生产指示服务端表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterRecordTime;
        if (!alterRecordTime.exec(
                "ALTER TABLE production_instruction_server ADD COLUMN record_time VARCHAR(32) NULL")) {
            const QSqlError e = alterRecordTime.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_server 增加 record_time 列失败:" << e.text();
            }
        }
        QSqlQuery alterProductionLine;
        if (!alterProductionLine.exec(
                "ALTER TABLE production_instruction_server ADD COLUMN production_line VARCHAR(16) NULL")) {
            const QSqlError e = alterProductionLine.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_server 增加 production_line 列失败:" << e.text();
            }
        }
    }

    // 生产指示对比-PLC空托盘表格（固定500行）
    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_plc ("
                   "seq_no INT PRIMARY KEY,"
                   "input_source VARCHAR(16) NULL,"
                   "vehicle1 VARCHAR(255),"
                   "vehicle2 VARCHAR(255),"
                   "vehicle3 VARCHAR(255))")) {
        qDebug() << "生产指示PLC表创建/检查成功";
    } else {
        qWarning() << "生产指示PLC表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterPendingCompare;
        if (!alterPendingCompare.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN pending_compare TINYINT DEFAULT 0")) {
            const QSqlError e = alterPendingCompare.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 pending_compare 列失败:" << e.text();
            }
        }
    }
    {
        QSqlQuery alterPlcRecordTime;
        if (!alterPlcRecordTime.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN record_time VARCHAR(32) NULL")) {
            const QSqlError e = alterPlcRecordTime.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 record_time 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcCompareStatus;
        if (!alterPlcCompareStatus.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN compare_status TINYINT DEFAULT 0")) {
            const QSqlError e = alterPlcCompareStatus.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 compare_status 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcProductionLine;
        if (!alterPlcProductionLine.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN production_line VARCHAR(16) NULL")) {
            const QSqlError e = alterPlcProductionLine.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 production_line 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcMappedSeq;
        if (!alterPlcMappedSeq.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN mapped_seq INT NULL")) {
            const QSqlError e = alterPlcMappedSeq.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 mapped_seq 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcInputSource;
        if (!alterPlcInputSource.exec(
                "ALTER TABLE production_instruction_plc ADD COLUMN input_source VARCHAR(16) NULL")) {
            const QSqlError e = alterPlcInputSource.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc 增加 input_source 列失败:" << e.text();
            }
        }
    }

    // 生产指示对比-历史记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_server_history ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "archive_time VARCHAR(32),"
                   "seq_no INT,"
                   "vehicle1 VARCHAR(255),"
                   "vehicle2 VARCHAR(255),"
                   "vehicle3 VARCHAR(255),"
                   "confirmed TINYINT DEFAULT 0)")) {
        qDebug() << "生产指示服务端历史表创建/检查成功";
    } else {
        qWarning() << "生产指示服务端历史表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterServerHistoryRecordTime;
        if (!alterServerHistoryRecordTime.exec(
                "ALTER TABLE production_instruction_server_history ADD COLUMN record_time VARCHAR(32) NULL")) {
            const QSqlError e = alterServerHistoryRecordTime.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_server_history 增加 record_time 列失败:" << e.text();
            }
        }
        QSqlQuery alterServerHistoryProductionLine;
        if (!alterServerHistoryProductionLine.exec(
                "ALTER TABLE production_instruction_server_history ADD COLUMN production_line VARCHAR(16) "
                "NULL")) {
            const QSqlError e = alterServerHistoryProductionLine.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_server_history 增加 production_line 列失败:" << e.text();
            }
        }
    }

    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_plc_history ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "archive_time VARCHAR(32),"
                   "seq_no INT,"
                   "input_source VARCHAR(16) NULL,"
                   "vehicle1 VARCHAR(255),"
                   "vehicle2 VARCHAR(255),"
                   "vehicle3 VARCHAR(255),"
                   "pending_compare TINYINT DEFAULT 0)")) {
        qDebug() << "生产指示PLC历史表创建/检查成功";
    } else {
        qWarning() << "生产指示PLC历史表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterPlcHistoryRecordTime;
        if (!alterPlcHistoryRecordTime.exec(
                "ALTER TABLE production_instruction_plc_history ADD COLUMN record_time VARCHAR(32) NULL")) {
            const QSqlError e = alterPlcHistoryRecordTime.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc_history 增加 record_time 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcHistoryCompareStatus;
        if (!alterPlcHistoryCompareStatus.exec(
                "ALTER TABLE production_instruction_plc_history ADD COLUMN compare_status TINYINT DEFAULT 0")) {
            const QSqlError e = alterPlcHistoryCompareStatus.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc_history 增加 compare_status 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcHistoryProductionLine;
        if (!alterPlcHistoryProductionLine.exec(
                "ALTER TABLE production_instruction_plc_history ADD COLUMN production_line VARCHAR(16) NULL")) {
            const QSqlError e = alterPlcHistoryProductionLine.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc_history 增加 production_line 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcHistoryMappedSeq;
        if (!alterPlcHistoryMappedSeq.exec(
                "ALTER TABLE production_instruction_plc_history ADD COLUMN mapped_seq INT NULL")) {
            const QSqlError e = alterPlcHistoryMappedSeq.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc_history 增加 mapped_seq 列失败:" << e.text();
            }
        }
        QSqlQuery alterPlcHistoryInputSource;
        if (!alterPlcHistoryInputSource.exec(
                "ALTER TABLE production_instruction_plc_history ADD COLUMN input_source VARCHAR(16) NULL")) {
            const QSqlError e = alterPlcHistoryInputSource.lastError();
            if (e.type() != QSqlError::StatementError
                || !e.text().contains(QStringLiteral("Duplicate column"), Qt::CaseInsensitive)) {
                qWarning() << "production_instruction_plc_history 增加 input_source 列失败:" << e.text();
            }
        }
    }

    query.exec("CREATE TABLE IF NOT EXISTS production_instruction_plc_pending_reports ("
               "id INT PRIMARY KEY AUTO_INCREMENT, receive_time VARCHAR(32) NOT NULL,"
               "vehicle1 VARCHAR(255), vehicle2 VARCHAR(255), vehicle3 VARCHAR(255),"
               "report_status VARCHAR(16) DEFAULT 'queued', is_current_exception TINYINT DEFAULT 0,"
               "exception_row INT NULL)");

    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_errors_history ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "archive_time VARCHAR(32),"
                   "seq_no INT,"
                   "error_time VARCHAR(32),"
                   "error_message TEXT)")) {
        qDebug() << "生产指示报错历史表创建/检查成功";
    } else {
        qWarning() << "生产指示报错历史表创建失败:" << query.lastError().text();
    }

    // 生产指示对比-报错记录
    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_errors ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "seq_no INT,"
                   "error_time VARCHAR(32),"
                   "error_message TEXT)")) {
        qDebug() << "生产指示报错记录表创建/检查成功";
    } else {
        qWarning() << "生产指示报错记录表创建失败:" << query.lastError().text();
    }

    // 生产指示对比-实时记录
    if (query.exec("CREATE TABLE IF NOT EXISTS production_instruction_realtime ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "record_time VARCHAR(32),"
                   "vehicle_names TEXT,"
                   "shift_type VARCHAR(16))")) {
        qDebug() << "生产指示实时记录表创建/检查成功";
    } else {
        qWarning() << "生产指示实时记录表创建失败:" << query.lastError().text();
    }
    {
        QSqlQuery alterVehicleNames;
        if (!alterVehicleNames.exec("ALTER TABLE production_instruction_realtime ADD COLUMN vehicle_names TEXT NULL")) {
            const QSqlError e = alterVehicleNames.lastError();
            if (e.nativeErrorCode() != QLatin1String("1060")) {
                qWarning() << "production_instruction_realtime 增加 vehicle_names 列失败:" << e.text();
            }
        }
    }
    {
        QSqlQuery migrateLegacy;
        migrateLegacy.exec(
            "UPDATE production_instruction_realtime SET vehicle_names = "
            "CONCAT_WS(',', NULLIF(TRIM(vehicle1), ''), NULLIF(TRIM(vehicle2), ''), NULLIF(TRIM(vehicle3), '')) "
            "WHERE (vehicle_names IS NULL OR vehicle_names = '')");
    }

    // 总装指示表记录表（每个车型保存2条记录：计划行和实际行）- 当前班次数据表
    if (query.exec("CREATE TABLE IF NOT EXISTS assembly_indicator_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "vehicle_name VARCHAR(255),"
                   "capacity INT,"
                   "yield INT,"
                   "total_trays INT,"
                   "rhythm DECIMAL(10,2),"
                   "row_type VARCHAR(10),"
                   "time_data TEXT,"
                   "overtime_hours DECIMAL(4,1),"
                   "shift_type VARCHAR(20),"
                   "record_date DATE,"
                   "create_time DATETIME,"
                   "update_time DATETIME,"
                   "UNIQUE KEY uk_vehicle_date_shift_row (vehicle_name, record_date, shift_type, row_type))")) {
        qDebug() << "总装指示表记录表创建/检查成功";
    } else {
        qWarning() << "总装指示表记录表创建失败:" << query.lastError().text();
    }

    // 总装指示表参量设置表（固定参量：产量、节拍）
    if (query.exec("CREATE TABLE IF NOT EXISTS assembly_indicator_config ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "vehicle_name VARCHAR(255) NOT NULL UNIQUE,"
                   "capacity INT,"
                   "yield INT,"
                   "rhythm DECIMAL(10,2),"
                   "create_time DATETIME,"
                   "update_time DATETIME,"
                   "INDEX idx_vehicle_name (vehicle_name))")) {
        qDebug() << "总装指示表参量设置表创建/检查成功";
    } else {
        qWarning() << "总装指示表参量设置表创建失败:" << query.lastError().text();
    }

    // 总装指示表历史数据表（记录每个班次的数据，每次PLC更新时更新对应记录）
    if (query.exec("CREATE TABLE IF NOT EXISTS assembly_indicator_history ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "vehicle_name VARCHAR(255) NOT NULL,"
                   "capacity INT,"
                   "yield INT,"
                   "total_trays INT,"
                   "rhythm DECIMAL(10,2),"
                   "row_type VARCHAR(10),"
                   "time_data TEXT,"
                   "overtime_hours DECIMAL(4,1),"
                   "shift_type VARCHAR(20),"
                   "record_date DATE,"
                   "snapshot_time DATETIME,"
                   "create_time DATETIME,"
                   "update_time DATETIME,"
                   "UNIQUE KEY uk_vehicle_date_shift_row (vehicle_name, record_date, shift_type, row_type),"
                   "INDEX idx_date_shift (record_date, shift_type),"
                   "INDEX idx_vehicle_date (vehicle_name, record_date),"
                   "INDEX idx_snapshot_time (snapshot_time))")) {
        qDebug() << "总装指示表历史数据表创建/检查成功";
        
        // 检查并添加缺失的 update_time 列（兼容旧表结构）
        query.prepare("SELECT COUNT(*) FROM INFORMATION_SCHEMA.COLUMNS "
                     "WHERE TABLE_SCHEMA = DATABASE() "
                     "AND TABLE_NAME = 'assembly_indicator_history' "
                     "AND COLUMN_NAME = 'update_time'");
        if (query.exec() && query.next()) {
            int columnExists = query.value(0).toInt();
            if (columnExists == 0) {
                // 列不存在，添加它
                if (query.exec("ALTER TABLE assembly_indicator_history ADD COLUMN update_time DATETIME AFTER create_time")) {
                    qDebug() << "已为总装指示表历史数据表添加 update_time 列";
                } else {
                    qWarning() << "添加 update_time 列失败:" << query.lastError().text();
                }
            }
        }
        
        // 检查唯一键约束是否存在，如果不存在则添加（兼容旧表结构）
        query.prepare("SELECT COUNT(*) FROM INFORMATION_SCHEMA.TABLE_CONSTRAINTS "
                     "WHERE TABLE_SCHEMA = DATABASE() "
                     "AND TABLE_NAME = 'assembly_indicator_history' "
                     "AND CONSTRAINT_NAME = 'uk_vehicle_date_shift_row'");
        if (query.exec() && query.next()) {
            int constraintExists = query.value(0).toInt();
            if (constraintExists == 0) {
                // 唯一键不存在，先清理重复数据，然后添加唯一键约束
                qDebug() << "检测到唯一键约束不存在，开始清理重复数据...";
                
                // 删除重复记录，只保留每个车型、日期、班次、行类型的最新快照
                QString cleanupSql = "DELETE h1 FROM assembly_indicator_history h1 "
                                     "INNER JOIN ("
                                     "  SELECT vehicle_name, record_date, shift_type, row_type, MAX(snapshot_time) as max_snapshot_time "
                                     "  FROM assembly_indicator_history "
                                     "  GROUP BY vehicle_name, record_date, shift_type, row_type "
                                     "  HAVING COUNT(*) > 1"
                                     ") h2 ON h1.vehicle_name = h2.vehicle_name "
                                     "     AND h1.record_date = h2.record_date "
                                     "     AND h1.shift_type = h2.shift_type "
                                     "     AND h1.row_type = h2.row_type "
                                     "     AND h1.snapshot_time < h2.max_snapshot_time";
                
                if (query.exec(cleanupSql)) {
                    int deletedRows = query.numRowsAffected();
                    qDebug() << QString("已清理 %1 条重复的历史记录").arg(deletedRows);
                } else {
                    qWarning() << "清理重复数据失败:" << query.lastError().text();
                }
                
                // 添加唯一键约束
                if (query.exec("ALTER TABLE assembly_indicator_history "
                             "ADD UNIQUE KEY uk_vehicle_date_shift_row (vehicle_name, record_date, shift_type, row_type)")) {
                    qDebug() << "已为总装指示表历史数据表添加唯一键约束";
                } else {
                    qWarning() << "添加唯一键约束失败:" << query.lastError().text();
                    qWarning() << "如果失败是因为仍有重复数据，请手动清理数据库后重启程序";
                }
            }
        }
    } else {
        qWarning() << "总装指示表历史数据表创建失败:" << query.lastError().text();
    }

    qInfo() << "数据库初始化完成";
    startDbWorker();
    m_databaseTablesCreated = true;
}

/**
 * @brief 检查并修复主线程默认数据库连接（断线自动重连）
 * @return true 表示连接可用
 */
bool tcpClient::ensureDatabaseConnected()
{
    if (!QSqlDatabase::drivers().contains(QStringLiteral("QMYSQL"))) {
        return false;
    }

    // 连接不存在（如 initDatabase 未执行成功）时按当前配置建立
    if (!QSqlDatabase::contains(QSqlDatabase::defaultConnection)) {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QMYSQL"));
        db.setHostName(m_dbHost);
        db.setPort(m_dbPort);
        db.setDatabaseName(m_dbName);
        db.setUserName(m_dbUsername);
        db.setPassword(m_dbPassword);
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (db.isOpen()) {
        QSqlQuery ping(db);
        if (ping.exec(QStringLiteral("SELECT 1"))) {
            return true;
        }
        qWarning() << "数据库连接已失效，准备自动重连:" << ping.lastError().text();
    }

    // 复用同一连接名 close + open，避免 removeDatabase 与旧句柄冲突；
    // 设置短连接超时，防止 MySQL 不可达时阻塞主线程过久
    db.close();
    db.setConnectOptions(QStringLiteral("MYSQL_OPT_CONNECT_TIMEOUT=3"));
    if (!db.open()) {
        qWarning() << "数据库自动重连失败:" << db.lastError().text();
        return false;
    }
    qInfo() << "MySQL 自动重连成功";
    return true;
}

bool tcpClient::beginDatabaseTransaction(QSqlDatabase &db, const QString &operation)
{
    if (!ensureDatabaseConnected()) {
        appendToLog(QStringLiteral("%1失败：数据库连接不可用").arg(operation), true);
        return false;
    }

    db = QSqlDatabase::database();
    QSqlDriver *driver = db.driver();
    if (!driver || !driver->hasFeature(QSqlDriver::Transactions)) {
        // 当前 QMYSQL 驱动/服务端未提供事务能力。此时 SQL 本身采用
        // autocommit，不能把 transaction() 返回 false 当成数据库故障。
        qWarning() << operation << "数据库不支持事务，使用自动提交";
        return true;
    }
    if (db.transaction()) {
        return true;
    }

    // 同一默认连接此前有异常路径退出时，事务可能尚未结束。
    // 先回滚清理后重试，避免一次遗留事务导致后续所有写库功能失效。
    const QString firstError = db.lastError().text();
    db.rollback();
    if (db.transaction()) {
        appendToLog(QStringLiteral("%1：已清理遗留数据库事务并恢复写入").arg(operation), true);
        return true;
    }

    const QString retryError = db.lastError().text();
    // SELECT 1 成功并不代表连接的事务状态正常。回滚仍不能恢复时，必须
    // close/open 重建该连接，彻底清除驱动内部残留的事务状态。
    db.close();
    db.setConnectOptions(QStringLiteral("MYSQL_OPT_CONNECT_TIMEOUT=3"));
    const bool reopened = db.open();
    if (reopened && db.transaction()) {
        appendToLog(QStringLiteral("%1：数据库事务状态异常，已重连并恢复写入").arg(operation), true);
        return true;
    }

    const QString reconnectError = db.lastError().text();
    appendToLog(QStringLiteral("%1失败：无法开启数据库事务（首次：%2；回滚重试：%3；重连：%4）")
                    .arg(operation,
                         firstError.isEmpty() ? QStringLiteral("无详细错误") : firstError,
                         retryError.isEmpty() ? QStringLiteral("无详细错误") : retryError,
                         reconnectError.isEmpty() ? QStringLiteral("无详细错误") : reconnectError),
                true);
    return false;
}

bool tcpClient::commitDatabaseTransaction(QSqlDatabase &db, const QString &operation)
{
    QSqlDriver *driver = db.driver();
    if (!driver || !driver->hasFeature(QSqlDriver::Transactions)) {
        return true; // 无事务能力时，每条 SQL 已由数据库自动提交。
    }
    if (db.commit()) {
        return true;
    }
    appendToLog(QStringLiteral("%1失败：提交数据库事务失败：%2")
                    .arg(operation,
                         db.lastError().text().isEmpty()
                             ? QStringLiteral("无详细错误")
                             : db.lastError().text()),
                true);
    db.rollback();
    return false;
}

/**
 * @brief 数据库健康检查定时器槽：周期探测并自动重连
 */
void tcpClient::onDbHealthCheck()
{
    const bool ok = ensureDatabaseConnected();
    if (ok) {
        if (!m_dbLastConnected) {
            appendToLog(QStringLiteral("数据库连接已自动恢复"), false);
            // 启动时建表失败（DB 当时不可用）则补齐表结构，并确保写库线程运行
            if (!m_databaseTablesCreated) {
                createDatabaseTables();
            }
            startDbWorker(); // 已启动则无操作（幂等）
        }
        if (m_dbHealthTimer && m_dbHealthTimer->interval() != 5000) {
            m_dbHealthTimer->setInterval(5000);
        }
    } else {
        if (m_dbLastConnected) {
            appendToLog(QStringLiteral("数据库连接中断，正在自动重连..."), true);
        }
        // 失败时放慢重试频率，避免 MySQL 不可达时反复阻塞主线程
        if (m_dbHealthTimer && m_dbHealthTimer->interval() != 30000) {
            m_dbHealthTimer->setInterval(30000);
        }
    }
    m_dbLastConnected = ok;
}

/**
 * @brief 将指令滑槽号映射为实际滑槽号
 * @param slotNumber 指令中的滑槽号（1-6）
 * @return 实际滑槽号（2001, 2002, 2003, 2103, 2102, 2101），如果不在范围内则返回原值
 */
int tcpClient::mapSlotNumberToActualSlot(int slotNumber)
{
    switch (slotNumber) {
        case 1: return 2001;
        case 2: return 2002;
        case 3: return 2003;
        case 4: return 2103;
        case 5: return 2102;
        case 6: return 2101;
        default: return slotNumber; // 如果不在1-6范围内，返回原值
    }
}

/**
 * @brief 根据槽位索引获取滑槽号
 * @param slotIndex 槽位索引（0-20）
 * @param isRealTray 是否为实托盘
 * @return 滑槽号（实托盘：索引18、19、20对应2101、2102、2103；空托盘：索引18、19、20对应2003、2002、2001）
 */
int tcpClient::getSlotNoFromIndex(int slotIndex, bool isRealTray)
{
    // 对于最靠近出口的3个槽位（索引18、19、20），直接映射
    // 注意：空托盘索引18和20互换（因为出口PLC这2个位置是反过来的）
    if (slotIndex == 18) {
        return isRealTray ? 2101 : 2003;
    } else if (slotIndex == 19) {
        return isRealTray ? 2102 : 2002;
    } else if (slotIndex == 20) {
        return isRealTray ? 2103 : 2001;
    }
    
    // 对于其他槽位，根据行和列计算
    // 每行3个槽位，索引0-2是第一行，3-5是第二行，等等
    // 实托盘：列标签2101、2102、2103（第7行，索引18、19、20）
    // 空托盘：列标签2003、2002、2001（第7行，索引18、19、20）
    // 其他行的映射：行0对应1001/1101、1002/1102、1003/1103（实托盘）或2001、2002、2003（空托盘）
    // 这里简化处理，对于非18、19、20的索引，返回一个基于索引的计算值
    // 实际上，根据布局，索引i对应的列是 i % 3，行是 i / 3
    int row = slotIndex / 3;
    int col = slotIndex % 3;
    
    if (isRealTray) {
        // 实托盘：根据行和列计算滑槽号
        // 第7行（索引18、19、20）对应2101、2102、2103
        // 第0行（索引0、1、2）对应1001、1002、1003
        // 这里简化处理，只处理最靠近出口的情况
        if (row == 6) { // 第7行（索引18、19、20）
            return 2101 + col;
        } else if (row == 0) { // 第1行（索引0、1、2）
            return 1001 + col;
        } else {
            // 其他行，返回一个基于索引的计算值
            // 这里返回索引+1作为默认值，实际应该根据具体布局确定
            return slotIndex + 1;
        }
    } else {
        // 空托盘：根据行和列计算滑槽号
        // 第7行（索引18、19、20）对应2003、2002、2001（注意：索引18对应2003，索引20对应2001）
        if (row == 6) { // 第7行（索引18、19、20）
            // 注意：由于2001和2003互换，索引18对应2003，索引19对应2002，索引20对应2001
            return 2003 - col;
        } else if (row == 0) { // 第1行（索引0、1、2）对应2001、2002、2003
            return 2001 + col;
        } else {
            // 其他行，返回一个基于索引的计算值
            // 这里返回索引+1作为默认值，实际应该根据具体布局确定
            return slotIndex + 1;
        }
    }
}

void tcpClient::insertDataRecord(int slotNo, const QString &status, const QString &modelName, const QString &modelCode, int count, const QString &currentTime,
                                 const QString &recordSource) {
    const QString src = recordSource.isEmpty() ? QStringLiteral("plc") : recordSource;
    qDebug() << QString("insertDataRecord被调用: slotNo=%1, status=%2, modelName=%3, modelCode=%4, count=%5, time=%6, source=%7")
                .arg(slotNo).arg(status).arg(modelName).arg(modelCode).arg(count).arg(currentTime).arg(src);

    // P0：写库线程就绪时异步插入，避免堵主线程；未就绪则回退同步写（与改造前一致）
    if (m_dbWorkerReady && m_dbWorker) {
        const bool invoked = QMetaObject::invokeMethod(
            m_dbWorker, "insertDataRecord", Qt::QueuedConnection,
            Q_ARG(int, slotNo),
            Q_ARG(QString, status),
            Q_ARG(QString, modelName),
            Q_ARG(QString, modelCode),
            Q_ARG(int, count),
            Q_ARG(QString, currentTime),
            Q_ARG(QString, src));
        if (invoked) {
            return;
        }
        qWarning() << "insertDataRecord: 异步投递失败，回退同步写库";
    }

    QSqlQuery query;
    query.prepare("INSERT INTO data_records (slot_no, status, model_name, model_code, count, time, record_source) VALUES (?, ?, ?, ?, ?, ?, ?)");
    query.addBindValue(slotNo);
    query.addBindValue(status);
    query.addBindValue(modelName);
    query.addBindValue(modelCode);
    query.addBindValue(count);
    query.addBindValue(currentTime);
    query.addBindValue(src);
    if (!query.exec()) {
        appendToLog("插入数据记录失败: " + query.lastError().text(), true);
    }
}

void tcpClient::startDbWorker()
{
    if (m_dbThread || m_dbWorker) {
        return;
    }

    m_dbWorkerReady = false;
    m_dbThread = new QThread();
    m_dbWorker = new DbWorker();
    m_dbWorker->moveToThread(m_dbThread);

    connect(m_dbWorker, &DbWorker::databaseOpened, this, &tcpClient::onDbWorkerOpened, Qt::QueuedConnection);
    connect(m_dbWorker, &DbWorker::writeFailed, this, &tcpClient::onDbWriteFailed, Qt::QueuedConnection);
    connect(m_dbWorker, &DbWorker::insertCompleted, this, &tcpClient::onDbRecordInserted, Qt::QueuedConnection);

    m_dbThread->start();
    QMetaObject::invokeMethod(m_dbWorker, "openDatabase", Qt::QueuedConnection,
                              Q_ARG(QString, m_dbHost),
                              Q_ARG(int, m_dbPort),
                              Q_ARG(QString, m_dbName),
                              Q_ARG(QString, m_dbUsername),
                              Q_ARG(QString, m_dbPassword));
}

void tcpClient::startDataProcessWorker()
{
    if (m_dataProcessThread || m_dataProcessWorker) {
        return;
    }

    m_dataProcessThread = new QThread();
    m_dataProcessWorker = new DataProcessWorker();
    m_dataProcessWorker->moveToThread(m_dataProcessThread);

    connect(m_dataProcessWorker, &DataProcessWorker::applyPlcPacket,
            this, &tcpClient::onApplyPlcPacket, Qt::QueuedConnection);
    connect(m_dataProcessWorker, &DataProcessWorker::applyJsonObjects,
            this, &tcpClient::onApplyJsonObjects, Qt::QueuedConnection);

    m_dataProcessThread->start();
}

void tcpClient::stopWorkerThreads()
{
    m_dbWorkerReady = false;

    if (m_dataProcessWorker) {
        disconnect(m_dataProcessWorker, nullptr, this, nullptr);
    }
    if (m_dbWorker) {
        disconnect(m_dbWorker, nullptr, this, nullptr);
    }

    if (m_dataProcessThread) {
        m_dataProcessThread->quit();
        m_dataProcessThread->wait(5000);
        delete m_dataProcessWorker;
        m_dataProcessWorker = nullptr;
        delete m_dataProcessThread;
        m_dataProcessThread = nullptr;
    }

    if (m_dbThread) {
        if (m_dbWorker && m_dbThread->isRunning()) {
            // 在工作线程内关闭连接，避免跨线程销毁 QSqlDatabase
            QMetaObject::invokeMethod(m_dbWorker, "closeDatabase", Qt::BlockingQueuedConnection);
        }
        m_dbThread->quit();
        m_dbThread->wait(5000);
        delete m_dbWorker;
        m_dbWorker = nullptr;
        delete m_dbThread;
        m_dbThread = nullptr;
    }
}

/**
 * @brief P3：窗口显示后分阶段加载重数据，缩短构造阻塞时间
 */
void tcpClient::deferredHeavyUiLoad()
{
    // 统计便次在窗口显示后加载；数据表格仍在进入页面时按需加载。
    QTimer::singleShot(50, this, [this]() {
        loadStatisticsInfo();
        updateStatisticsTableDisplay();
        qDebug() << "deferredHeavyUiLoad: statistics loaded";
    });

    // 总成指示已停用；数据表格进入对应页面时再加载（ensure*）。
    qDebug() << "deferredHeavyUiLoad: assembly disabled; data-table lazy";
}

void tcpClient::ensureDataRecordsLoaded()
{
    if (m_dataRecordsLoaded) {
        return;
    }
    loadDataRecordsFromDb();
    m_dataRecordsLoaded = true;
}

void tcpClient::ensureAssemblyIndicatorLoaded()
{
    if (m_assemblyIndicatorLoaded || !assemblyIndicatorTable) {
        return;
    }
    loadAssemblyIndicatorFromDb(QDate::currentDate(), getCurrentShift());
    m_assemblyIndicatorLoaded = true;
}

bool tcpClient::deleteDataRecord(int slotNo, const QString &status, const QString &modelName, const QString &modelCode, int count, const QString &currentTime) {
    QSqlQuery query;
    query.prepare("DELETE FROM data_records WHERE slot_no = ? AND status = ? AND model_name = ? AND model_code = ? AND count = ? AND time = ?");
    query.addBindValue(slotNo);
    query.addBindValue(status);
    query.addBindValue(modelName);
    query.addBindValue(modelCode);
    query.addBindValue(count);
    query.addBindValue(currentTime);
    if (!query.exec()) {
        appendToLog("删除数据记录失败: " + query.lastError().text(), true);
        return false;
    }
    return true;
}

void tcpClient::insertModelBinding(const QString &modelCode, const QString &modelName, int count,
                                   const QString &assemblyNumber, int currentPalletCount) {
    QSqlQuery query;
    query.prepare("INSERT INTO model_bindings (assembly_number, model_code, model_name, count, current_pallet_count) "
                  "VALUES (?, ?, ?, ?, ?)");
    query.addBindValue(assemblyNumber);
    query.addBindValue(modelCode);
    query.addBindValue(modelName);
    query.addBindValue(count);
    query.addBindValue(currentPalletCount);
    if (!query.exec()) {
        appendToLog("插入车型绑定失败: " + query.lastError().text(), true);
    }
}

void tcpClient::updateModelBinding(const QString &oldModelCode, const QString &oldModelName, int oldCount, int row) {
    // 安全检查：确保表格项存在
    if (!ui || !ui->tableWidgetVehicleBinding) {
        qDebug() << "UI not ready for updateModelBinding";
        return;
    }

    QTableWidgetItem* itemCode = ui->tableWidgetVehicleBinding->item(row, 2);
    QTableWidgetItem* itemName = ui->tableWidgetVehicleBinding->item(row, 3);
    QTableWidgetItem* itemCount = ui->tableWidgetVehicleBinding->item(row, 4);
    QTableWidgetItem* itemPalletCount = ui->tableWidgetVehicleBinding->item(row, 5);

    if (!itemCode || !itemName || !itemCount) {
        qDebug() << "Table items not found for row:" << row;
        return;
    }

    QString newModelCode = itemCode->text();
    QString newModelName = itemName->text();
    int newCount = itemCount->text().toInt();
    int newPalletCount = itemPalletCount ? itemPalletCount->text().toInt() : 0;

    QSqlQuery query;
    query.prepare("UPDATE model_bindings SET model_code = ?, model_name = ?, count = ?, "
                  "current_pallet_count = ? "
                  "WHERE model_code = ? AND model_name = ? AND count = ?");
    query.addBindValue(newModelCode);
    query.addBindValue(newModelName);
    query.addBindValue(newCount);
    query.addBindValue(newPalletCount);
    query.addBindValue(oldModelCode);
    query.addBindValue(oldModelName);
    query.addBindValue(oldCount);

    if (!query.exec()) {
        appendToLog("更新车型绑定失败: " + query.lastError().text(), true);
    } else {
        appendToLog(QString("车型绑定更新成功: %1 -> %2").arg(oldModelCode).arg(newModelCode));
    }
}

void tcpClient::updateModelBindingCurrentPalletCount(const QString &modelName, int currentPalletCount,
                                                     bool updateProductionInstruction)
{
    if (modelName.isEmpty()) {
        return;
    }

    int oldCount = m_modelBindingLastPalletCount.value(modelName, -1);
    if (oldCount < 0 && ui && ui->tableWidgetVehicleBinding) {
        for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
            QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
            if (!nameItem || nameItem->text() != modelName) {
                continue;
            }
            QTableWidgetItem *palletItem = ui->tableWidgetVehicleBinding->item(row, 5);
            oldCount = palletItem ? palletItem->text().toInt() : 0;
            break;
        }
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog("数据库未打开，无法更新当前托数", true);
        return;
    }

    QSqlQuery query(db);
    query.prepare("UPDATE model_bindings SET current_pallet_count = ? WHERE model_name = ?");
    query.addBindValue(currentPalletCount);
    query.addBindValue(modelName);
    if (!query.exec()) {
        appendToLog(QString("更新当前托数失败（车型=%1）: %2")
                        .arg(modelName, query.lastError().text()),
                    true);
        return;
    }

    if (!ui || !ui->tableWidgetVehicleBinding) {
        return;
    }

    bool wasBlocked = ui->tableWidgetVehicleBinding->blockSignals(true);
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
        if (!nameItem || nameItem->text() != modelName) {
            continue;
        }

        QTableWidgetItem *palletItem = ui->tableWidgetVehicleBinding->item(row, 5);
        if (!palletItem) {
            palletItem = new QTableWidgetItem();
            palletItem->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 5, palletItem);
        }
        palletItem->setText(QString::number(currentPalletCount));
    }
    ui->tableWidgetVehicleBinding->blockSignals(wasBlocked);

    if (updateProductionInstruction && oldCount >= 0 && oldCount != currentPalletCount) {
        handleModelBindingPalletCountChange(modelName, oldCount, currentPalletCount);
    }
    m_modelBindingLastPalletCount[modelName] = currentPalletCount;
}

bool tcpClient::ensureCamryBindingRowExists(const QString &vehicleCode, const QString &modelName,
                                            const QString &targetAssembly)
{
    if (vehicleCode.isEmpty() || targetAssembly.isEmpty()) {
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return false;
    }

    QSqlQuery existsQuery(db);
    existsQuery.prepare(QStringLiteral(
        "SELECT id FROM model_bindings WHERE model_code = ? AND assembly_number = ? LIMIT 1"));
    existsQuery.addBindValue(vehicleCode);
    existsQuery.addBindValue(targetAssembly);
    if (existsQuery.exec() && existsQuery.next()) {
        return true;
    }

    QString templateName = modelName;
    int templateCount = 0;
    QSqlQuery templateQuery(db);
    templateQuery.prepare(QStringLiteral(
        "SELECT model_name, count FROM model_bindings WHERE model_code = ? AND assembly_number = ? "
        "ORDER BY id LIMIT 1"));
    templateQuery.addBindValue(vehicleCode);
    templateQuery.addBindValue(QStringLiteral("X7"));
    if (templateQuery.exec() && templateQuery.next()) {
        templateName = templateQuery.value(0).toString();
        templateCount = templateQuery.value(1).toInt();
    } else {
        QSqlQuery fallbackQuery(db);
        fallbackQuery.prepare(QStringLiteral(
            "SELECT model_name, count FROM model_bindings WHERE model_code = ? "
            "AND (assembly_number IS NULL OR assembly_number = '' OR assembly_number <> ?) "
            "ORDER BY id LIMIT 1"));
        fallbackQuery.addBindValue(vehicleCode);
        fallbackQuery.addBindValue(QStringLiteral("XF"));
        if (!fallbackQuery.exec() || !fallbackQuery.next()) {
            if (modelName.isEmpty()) {
                return false;
            }
            templateName = modelName;
            templateCount = 0;
        } else {
            templateName = fallbackQuery.value(0).toString();
            templateCount = fallbackQuery.value(1).toInt();
        }
    }

    insertModelBinding(vehicleCode, templateName, templateCount, targetAssembly, 0);
    loadModelBindingsFromDb();
    appendToLog(QStringLiteral("assembly_plan：已新增凯美瑞 %1 产线绑定行（代码=%2，装配编号=%3）")
                    .arg(targetAssembly == QStringLiteral("XF")
                             ? QStringLiteral("2L")
                             : QStringLiteral("1L"))
                    .arg(vehicleCode, targetAssembly),
                false);
    return true;
}

void tcpClient::updateModelBindingFromAssemblyPlan(const QString &vehicleCode, const QString &assemblyNumber,
                                                   const QString &modelName, int planQty,
                                                   const QString &productionLine)
{
    if (vehicleCode.isEmpty()) {
        return;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("数据库未打开，无法更新 assembly_plan 车型绑定"), true);
        return;
    }

    const bool isDualLineCamry = ModelBindingCamry::isDualLineCamryPart(modelName);
    QString targetAssembly = assemblyNumber;
    if (isDualLineCamry) {
        targetAssembly = ModelBindingCamry::assemblyNumberForLine(productionLine);
        if (targetAssembly.isEmpty()) {
            return;
        }
        if (productionLine == QStringLiteral("2L")) {
            ensureCamryBindingRowExists(vehicleCode, modelName, targetAssembly);
        }
    }

    if (isDualLineCamry && productionLine == QStringLiteral("1L")) {
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "UPDATE model_bindings SET assembly_number = ?, current_pallet_count = ? "
            "WHERE model_code = ? AND assembly_number = ?"));
        query.addBindValue(targetAssembly);
        query.addBindValue(planQty);
        query.addBindValue(vehicleCode);
        query.addBindValue(targetAssembly);
        if (!query.exec()) {
            appendToLog(QStringLiteral("更新 assembly_plan 车型绑定失败（代码=%1）: %2")
                            .arg(vehicleCode, query.lastError().text()),
                        true);
            return;
        }
        if (query.numRowsAffected() == 0) {
            QSqlQuery migrateQuery(db);
            migrateQuery.prepare(QStringLiteral(
                "UPDATE model_bindings SET assembly_number = ?, current_pallet_count = ? "
                "WHERE model_code = ? AND (assembly_number IS NULL OR assembly_number = '' "
                "OR (assembly_number <> ? AND assembly_number <> ?)) LIMIT 1"));
            migrateQuery.addBindValue(targetAssembly);
            migrateQuery.addBindValue(planQty);
            migrateQuery.addBindValue(vehicleCode);
            migrateQuery.addBindValue(QStringLiteral("X7"));
            migrateQuery.addBindValue(QStringLiteral("XF"));
            if (!migrateQuery.exec()) {
                appendToLog(QStringLiteral("迁移凯美瑞1L绑定失败（代码=%1）: %2")
                                .arg(vehicleCode, migrateQuery.lastError().text()),
                            true);
                return;
            }
        }
    } else if (isDualLineCamry) {
        QSqlQuery query(db);
        query.prepare(QStringLiteral(
            "UPDATE model_bindings SET assembly_number = ?, current_pallet_count = ? "
            "WHERE model_code = ? AND assembly_number = ?"));
        query.addBindValue(targetAssembly);
        query.addBindValue(planQty);
        query.addBindValue(vehicleCode);
        query.addBindValue(targetAssembly);
        if (!query.exec()) {
            appendToLog(QStringLiteral("更新 assembly_plan 车型绑定失败（代码=%1）: %2")
                            .arg(vehicleCode, query.lastError().text()),
                        true);
            return;
        }
    } else {
        QSqlQuery query(db);
        if (targetAssembly.isEmpty()) {
            query.prepare(QStringLiteral(
                "UPDATE model_bindings SET current_pallet_count = ? WHERE model_code = ?"));
            query.addBindValue(planQty);
            query.addBindValue(vehicleCode);
        } else {
            query.prepare(QStringLiteral(
                "UPDATE model_bindings SET assembly_number = ?, current_pallet_count = ? WHERE model_code = ?"));
            query.addBindValue(targetAssembly);
            query.addBindValue(planQty);
            query.addBindValue(vehicleCode);
        }
        if (!query.exec()) {
            appendToLog(QStringLiteral("更新 assembly_plan 车型绑定失败（代码=%1）: %2")
                            .arg(vehicleCode, query.lastError().text()),
                        true);
            return;
        }
    }

    if (!ui || !ui->tableWidgetVehicleBinding) {
        return;
    }

    auto rowMatchesBinding = [&](int row) -> bool {
        QTableWidgetItem *codeItem = ui->tableWidgetVehicleBinding->item(row, 2);
        if (!codeItem || codeItem->text().trimmed() != vehicleCode) {
            return false;
        }
        if (!isDualLineCamry) {
            return true;
        }
        QTableWidgetItem *assemblyItem = ui->tableWidgetVehicleBinding->item(row, 1);
        const QString rowAssembly = assemblyItem ? assemblyItem->text().trimmed() : QString();
        if (productionLine == QStringLiteral("1L")) {
            return rowAssembly == targetAssembly
                   || (rowAssembly != QStringLiteral("XF")
                       && rowAssembly != targetAssembly);
        }
        return rowAssembly == targetAssembly;
    };

    bool wasBlocked = ui->tableWidgetVehicleBinding->blockSignals(true);
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        if (!rowMatchesBinding(row)) {
            continue;
        }

        QTableWidgetItem *assemblyItem = ui->tableWidgetVehicleBinding->item(row, 1);
        if (!assemblyItem) {
            assemblyItem = new QTableWidgetItem();
            assemblyItem->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 1, assemblyItem);
        }
        if (!targetAssembly.isEmpty()) {
            assemblyItem->setText(targetAssembly);
        }

        if (!modelName.isEmpty()) {
            QTableWidgetItem *nameItem = ui->tableWidgetVehicleBinding->item(row, 3);
            if (!nameItem) {
                nameItem = new QTableWidgetItem();
                nameItem->setTextAlignment(Qt::AlignCenter);
                ui->tableWidgetVehicleBinding->setItem(row, 3, nameItem);
            }
            nameItem->setText(modelName);
        }

        QTableWidgetItem *palletItem = ui->tableWidgetVehicleBinding->item(row, 5);
        if (!palletItem) {
            palletItem = new QTableWidgetItem();
            palletItem->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 5, palletItem);
        }
        palletItem->setText(QString::number(planQty));
        break;
    }
    ui->tableWidgetVehicleBinding->blockSignals(wasBlocked);
}

bool tcpClient::deleteModelBinding(const QString &modelName) {
    QSqlQuery query;
    query.prepare("DELETE FROM model_bindings WHERE model_name = ?");
    query.addBindValue(modelName);
    if (!query.exec()) {
        appendToLog("删除车型绑定失败: " + query.lastError().text(), true);
        return false;
    }
    return true;
}

bool tcpClient::clearModelBindings() {
    QSqlQuery query;
    if (!query.exec("DELETE FROM model_bindings")) {
        appendToLog("清空车型绑定表失败: " + query.lastError().text(), true);
        return false;
    }
    return true;
}

void tcpClient::clearDataRecords() {
    QSqlQuery query;
    if (!query.exec("DELETE FROM data_records")) {
        appendToLog("清空数据记录表失败: " + query.lastError().text(), true);
    }
}

void tcpClient::loadModelBindingsFromDb() {
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载车型绑定";
        return;
    }
    // 暂时阻止信号，避免在加载数据时触发itemChanged信号
    bool wasBlocked = ui->tableWidgetVehicleBinding->blockSignals(true);
    
    try {
        ui->tableWidgetVehicleBinding->setRowCount(0);
        QSqlQuery query("SELECT assembly_number, model_code, model_name, count, current_pallet_count "
                        "FROM model_bindings ORDER BY id");
        int row = 0;
        while (query.next()) {
            ui->tableWidgetVehicleBinding->insertRow(row);
            QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(row + 1));
            item0->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 0, item0);
            QTableWidgetItem* itemAssembly = new QTableWidgetItem(query.value(0).toString());
            itemAssembly->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 1, itemAssembly);
            QTableWidgetItem* item1 = new QTableWidgetItem(query.value(1).toString());
            item1->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 2, item1);
            QTableWidgetItem* item2 = new QTableWidgetItem(query.value(2).toString());
            item2->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 3, item2);
            QTableWidgetItem* item3 = new QTableWidgetItem(query.value(3).toString());
            item3->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 4, item3);
            QTableWidgetItem* itemPallet = new QTableWidgetItem(query.value(4).toString());
            itemPallet->setTextAlignment(Qt::AlignCenter);
            ui->tableWidgetVehicleBinding->setItem(row, 5, itemPallet);
            ++row;
        }
    } catch (...) {
        // 确保即使出现异常也恢复信号
        ui->tableWidgetVehicleBinding->blockSignals(wasBlocked);
        throw;
    }
    
    // 恢复信号（恢复到之前的状态）
    ui->tableWidgetVehicleBinding->blockSignals(wasBlocked);

    syncModelBindingLastPalletCountsFromUi();
    
    // 加载车型到总成指示表（延迟加载，确保总成指示表已创建）
    QTimer::singleShot(100, this, &tcpClient::loadVehicleModelsToAssemblyIndicator);
}

/**
 * @brief 加载绑定车型到总成指示表
 */
void tcpClient::loadVehicleModelsToAssemblyIndicator()
{
    if (!assemblyIndicatorTable) {
        qDebug() << "总成指示表未初始化，跳过加载";
        return;
    }
    
    // 清空现有数据
    assemblyIndicatorTable->setRowCount(0);
    
    // 从车型绑定表格读取数据
    for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
        QTableWidgetItem* nameItem = ui->tableWidgetVehicleBinding->item(row, 3); // 车型名称
        QTableWidgetItem* countItem = ui->tableWidgetVehicleBinding->item(row, 4); // 数量（收容数）
        
        if (!nameItem || !countItem) {
            continue;
        }
        
        QString vehicleName = nameItem->text().trimmed();
        QString capacityStr = countItem->text().trimmed();
        
        if (vehicleName.isEmpty()) {
            continue;
        }
        
        // 插入3行记录（总装引取行、计划行、实际行）
        int assemblyRow = assemblyIndicatorTable->rowCount();
        int planRow = assemblyRow + 1;
        int actualRow = planRow + 1;
        assemblyIndicatorTable->insertRow(assemblyRow);
        assemblyIndicatorTable->insertRow(planRow);
        assemblyIndicatorTable->insertRow(actualRow);
        
        // 设置行高
        assemblyIndicatorTable->setRowHeight(assemblyRow, 30);
        assemblyIndicatorTable->setRowHeight(planRow, 30);
        assemblyIndicatorTable->setRowHeight(actualRow, 30);
        
        // 设置各列数据
        // 前5列（列0-4）：合并为单行，不分为3行
        // 列0: 车型名称
        QTableWidgetItem* item0 = new QTableWidgetItem(vehicleName);
        item0->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item0->setFlags(item0->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 0, item0);
        assemblyIndicatorTable->setSpan(assemblyRow, 0, 3, 1); // 合并3行1列
        
        // 列1: 收容数
        QTableWidgetItem* item1 = new QTableWidgetItem(capacityStr);
        item1->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item1->setFlags(item1->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 1, item1);
        assemblyIndicatorTable->setSpan(assemblyRow, 1, 3, 1); // 合并3行1列
        
        // 列2: 产量（初始为空，可编辑）
        QTableWidgetItem* item2 = new QTableWidgetItem("");
        item2->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item2->setFlags(item2->flags() | Qt::ItemIsEditable); // 设置为可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 2, item2);
        assemblyIndicatorTable->setSpan(assemblyRow, 2, 3, 1); // 合并3行1列
        
        // 列3: 生产总托数（初始为空）
        QTableWidgetItem* item3 = new QTableWidgetItem("");
        item3->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item3->setFlags(item3->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 3, item3);
        assemblyIndicatorTable->setSpan(assemblyRow, 3, 3, 1); // 合并3行1列
        
        // 列4: 节拍（初始为空，可编辑）
        QTableWidgetItem* item4 = new QTableWidgetItem("");
        item4->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item4->setFlags(item4->flags() | Qt::ItemIsEditable); // 设置为可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 4, item4);
        assemblyIndicatorTable->setSpan(assemblyRow, 4, 3, 1); // 合并3行1列
        
        // 列5: 托盘搬运 - 第一行显示"总装引取"，第二行显示"计划"，第三行显示"实际"
        QTableWidgetItem* item5_assembly = new QTableWidgetItem("总装引取");
        item5_assembly->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item5_assembly->setFlags(item5_assembly->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(assemblyRow, 5, item5_assembly);
        QTableWidgetItem* item5_plan = new QTableWidgetItem("计划");
        item5_plan->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item5_plan->setFlags(item5_plan->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(planRow, 5, item5_plan);
        QTableWidgetItem* item5_actual = new QTableWidgetItem("实际");
        item5_actual->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        item5_actual->setFlags(item5_actual->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(actualRow, 5, item5_actual);
        
        // 列6 至「合计」前一列：时间数据；最后一列为总装引取合计
        int totalCols = assemblyIndicatorTable->columnCount();
        const int totalIdx = totalCols - 1;
        for (int col = 6; col < totalIdx; ++col) {
            if (col == 22) {
                continue;
            }
            
            QTableWidgetItem* timeItem_assembly = new QTableWidgetItem("");
            timeItem_assembly->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
            timeItem_assembly->setFlags(timeItem_assembly->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
            assemblyIndicatorTable->setItem(assemblyRow, col, timeItem_assembly);
            
            QTableWidgetItem* timeItem_plan = new QTableWidgetItem("");
            timeItem_plan->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
            timeItem_plan->setFlags(timeItem_plan->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
            assemblyIndicatorTable->setItem(planRow, col, timeItem_plan);
            
            QTableWidgetItem* timeItem_actual = new QTableWidgetItem("");
            timeItem_actual->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
            timeItem_actual->setFlags(timeItem_actual->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
            assemblyIndicatorTable->setItem(actualRow, col, timeItem_actual);
        }
        QTableWidgetItem* totalAsm = new QTableWidgetItem("");
        totalAsm->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        totalAsm->setFlags(totalAsm->flags() & ~Qt::ItemIsEditable);
        assemblyIndicatorTable->setItem(assemblyRow, totalIdx, totalAsm);
        QTableWidgetItem* totalPl = new QTableWidgetItem("");
        totalPl->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        totalPl->setFlags(totalPl->flags() & ~Qt::ItemIsEditable);
        assemblyIndicatorTable->setItem(planRow, totalIdx, totalPl);
        QTableWidgetItem* totalAc = new QTableWidgetItem("");
        totalAc->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        totalAc->setFlags(totalAc->flags() & ~Qt::ItemIsEditable);
        assemblyIndicatorTable->setItem(actualRow, totalIdx, totalAc);
        updateAssemblyPickupTotalForRow(assemblyRow);
    }
    
    // 休息列（列22）统一处理：合并所有行，显示一个"45分钟"
    int totalRows = assemblyIndicatorTable->rowCount();
    if (totalRows > 0) {
        QTableWidgetItem* restItem = new QTableWidgetItem("45分钟");
        restItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        restItem->setFlags(restItem->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
        assemblyIndicatorTable->setItem(0, 22, restItem);
        assemblyIndicatorTable->setSpan(0, 22, totalRows, 1); // 合并所有行（从第0行开始，合并totalRows行）
    }
    
    qDebug() << "已加载" << assemblyIndicatorTable->rowCount() << "个车型到总成指示表";
}

/**
 * @brief 总装指示表数据变化处理
 */
void tcpClient::onAssemblyIndicatorItemChanged(QTableWidgetItem *item)
{
    if (!item || !assemblyIndicatorTable) {
        return;
    }

    int row = item->row();
    int col = item->column();

    // 计划行（row % 3 == 1）时间列（col>=6 且 col!=22，含加班列）编辑后刷新统计表
    if (row % 3 == 1 && col >= 6 && col != 22) {
        updateStatisticsTableDisplay();
    }

    // 总装引取行时间列编辑后刷新该行「合计」列
    if (row % 3 == 0 && col >= 6 && col != 22) {
        const int tc = assemblyIndicatorTotalColumnIndex();
        if (tc >= 0 && col < tc) {
            updateAssemblyPickupTotalForRow(row);
        }
    }

    // 只处理产量（列2）和节拍（列4）的变化
    if (col != 2 && col != 4) {
        return;
    }

    // 现在是每3行一组：总装引取行、计划行、实际行
    // 列0-4是合并的，item在assemblyRow上
    int assemblyRow = (row / 3) * 3;
    int planRow = assemblyRow + 1;
    int actualRow = assemblyRow + 2;

    // 获取产量（列2）、节拍（列4）、收容数（列1）
    // 注意：这些列是合并的，item在assemblyRow上
    QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
    QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);
    QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);

    if (!yieldItem || !rhythmItem || !capacityItem) {
        return;
    }

    QString yieldStr = yieldItem->text().trimmed();
    QString rhythmStr = rhythmItem->text().trimmed();
    QString capacityStr = capacityItem->text().trimmed();

    // 如果产量和节拍都设置了，才进行计算
    bool yieldOk = false, rhythmOk = false, capacityOk = false;
    double yield = yieldStr.toDouble(&yieldOk);
    double rhythm = rhythmStr.toDouble(&rhythmOk);
    double capacity = capacityStr.toDouble(&capacityOk);

    // 计算生产总托数 = 产量 / 收容数
    if (yieldOk && capacityOk && capacity > 0) {
        double totalTrays = yield / capacity;
        // 注意：列3也是合并的，item在assemblyRow上
        QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
        if (totalTraysItem) {
            // 保留整数，向上取整
            int totalTraysInt = static_cast<int>(std::ceil(totalTrays));
            totalTraysItem->setText(QString::number(totalTraysInt));
        }
    } else {
        // 如果数据不完整，清空生产总托数
        QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
        if (totalTraysItem) {
            totalTraysItem->setText("");
        }
    }

    // 计算计划行的值 = 二级表头值 * 60 / 节拍 / 收容数，取整数部分（向下取整）
    if (rhythmOk && capacityOk && rhythm > 0 && capacity > 0) {
        // 获取表头（我们知道表头一定是TwoLevelHeaderView类型）
        QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
        TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
        if (header) {
            // 遍历时间列（列6-38，跳过休息列22）
            for (int timeCol = 6; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
                if (timeCol == 22) {
                    continue; // 跳过休息列
                }

                // 获取二级表头值
                QString secondLevelValueStr = header->getSecondLevelHeader(timeCol);
                if (secondLevelValueStr.isEmpty()) {
                    continue;
                }

                bool secondLevelOk = false;
                double secondLevelValue = secondLevelValueStr.toDouble(&secondLevelOk);
                if (!secondLevelOk) {
                    continue;
                }

                // 计算：二级表头值 * 60 / 节拍 / 收容数
                double planValue = (secondLevelValue * 60.0) / rhythm / capacity;
                
                // 直接取整数部分（向下取整，不四舍五入）
                QString planValueStr = QString::number(static_cast<int>(planValue));

                // 设置计划行的值
                QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
                if (planItem) {
                    planItem->setText(planValueStr);
                }
            }
        }
    } else {
        // 如果数据不完整，清空计划行的所有时间列
        for (int timeCol = 6; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
            if (timeCol == 22) {
                continue; // 跳过休息列
            }
            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
            if (planItem) {
                planItem->setText("");
            }
        }
    }
    // 计划行或时间列变化后刷新统计表（计划便次来自总成指示表120/230/350/460及加班最后一列）
    updateStatisticsTableDisplay();
}

/**
 * @brief 加班时间选择按钮点击处理
 */
void tcpClient::onOvertimeTimeButtonClicked()
{
    // 创建选项列表：不加班 + 0.25小时（15分钟）到3小时，以0.25小时（15分钟）递增
    // 使用整数循环避免浮点数累加误差
    QStringList options;
    options << "不加班";
    for (int i = 1; i <= 12; ++i) { // 1到12对应0.25到3.0小时
        double h = i * 0.25;
        // 显示格式：15分钟显示为"0.25小时"，30分钟显示为"0.5小时"，等等
        // 使用 %.2f 格式保证精度
        options << QString::number(h, 'f', 2) + "小时";
    }
    
    // 计算当前选择的索引（0=不加班，1=0.25小时，2=0.5小时，...）
    int currentIndex = 0;
    if (m_overtimeHours > 0) {
        // 使用四舍五入避免精度问题
        currentIndex = qRound(m_overtimeHours / 0.25);
        if (currentIndex < 0) currentIndex = 0;
        if (currentIndex > 12) currentIndex = 12;
    }
    
    // 显示选择对话框
    bool ok;
    QString selected = QInputDialog::getItem(this, "选择加班时间", 
                                             "请选择加班时间:", 
                                             options, 
                                             currentIndex, 
                                             false, &ok);
    
    if (ok && !selected.isEmpty()) {
        double hours = 0.0;
        
        if (selected == "不加班") {
            hours = 0.0;
        } else {
            // 提取小时数（移除"小时"后缀）
            QString hoursStr = selected;
            hoursStr.replace("小时", "");
            hours = hoursStr.toDouble();
            
            // 四舍五入到0.25的倍数，避免精度问题
            hours = qRound(hours / 0.25) * 0.25;
            
            qDebug() << QString("选择的加班时间：原始字符串='%1'，解析后hours=%2").arg(selected).arg(hours);
        }
        
        // 如果选择的时间与当前不同，则更新
        if (hours != m_overtimeHours) {
            // 如果之前有加班时间列，先移除
            if (m_overtimeHours > 0) {
                int colsToRemove = static_cast<int>(m_overtimeHours * 4);
                removeAssemblyIndicatorOvertimeColumns(colsToRemove);
            }
            
            // 添加新的加班时间列
            if (hours > 0) {
                int colCountBeforeAdd = assemblyIndicatorTable->columnCount();
                addOvertimeColumns(hours);
                
                // 添加加班列后，更新所有计划行在新列中的值
                updatePlanRowsForOvertimeColumns(colCountBeforeAdd);
            }
            
            m_overtimeHours = hours;
            
            // 更新按钮文本
            if (hours == 0.0) {
                pushButtonOvertimeTime->setText("选择加班时间");
            } else {
                // 显示格式：0.25小时=15分钟，0.5小时=30分钟，等等
                int minutes = static_cast<int>(hours * 60);
                pushButtonOvertimeTime->setText(QString("加班时间: %1分钟").arg(minutes));
            }
            
            if (hours == 0.0) {
                appendToLog("已取消加班时间", false);
            } else {
                int minutes = static_cast<int>(hours * 60);
                appendToLog(QString("已设置加班时间: %1分钟（%2小时）").arg(minutes).arg(hours), false);
            }
            
            // 自动保存加班时间和时间列数据到数据库
            saveAssemblyIndicatorToDb(false); // 保存参量设置
            saveAssemblyIndicatorCurrentShift(); // 保存到当前班次表（含加班时间）
            saveAssemblyIndicatorHistory(); // 保存到历史表
            appendToLog("加班时间已自动保存到数据库", false);
            
            // 刷新统计表（加班改为不加班时需清空加班行计划便次/实际便次）
            updateStatisticsTableDisplay();
        }
    }
}

/**
 * @brief 添加加班时间列到总成指示表
 * @param hours 加班时间（小时）
 */
void tcpClient::addOvertimeColumns(double hours)
{
    if (!assemblyIndicatorTable) {
        return;
    }
    
    // 使用dynamic_cast代替qobject_cast，因为TwoLevelHeaderView没有Q_OBJECT宏
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) {
        return;
    }
    
    // 四舍五入到0.25的倍数，避免浮点数精度问题
    hours = qRound(hours / 0.25) * 0.25;
    
    // 计算完整的小时数和剩余时间
    int fullHours = static_cast<int>(hours);  // 完整的小时数
    double remainingHours = hours - fullHours;  // 剩余的小时数（0, 0.25, 0.5, 0.75）
    
    // 再次四舍五入 remainingHours 到0.25的倍数，确保精度
    remainingHours = qRound(remainingHours / 0.25) * 0.25;
    
    // 计算需要添加的列数（每15分钟一列，所以0.25小时=1列，0.5小时=2列，1小时=4列）
    int colsToAdd = static_cast<int>(hours * 4);
    
    int currentColCount = assemblyIndicatorTable->columnCount();
    // 在「合计」列（原列39）之前插入加班列，并保持合计始终在最后一列
    for (int k = 0; k < colsToAdd; ++k) {
        header->shiftSectionMapsBeforeInsert(39);
        assemblyIndicatorTable->insertColumn(39);
    }
    
    // 动态获取最后一个正常时间列的二级表头值
    // 正常时间列的最后一列是列38（"15:25-16:15"的最后一列，二级表头值为460）
    // 如果列38不存在（可能之前已经添加了加班列），则从列38往前找
    int lastSecondLevelValue = 0;
    int lastNormalTimeCol = 38; // 最后一个正常时间列应该是列38
    
    // 如果列38存在，直接获取它的值
    if (lastNormalTimeCol < currentColCount) {
        QString secondLevelValueStr = header->getSecondLevelHeader(lastNormalTimeCol);
        if (!secondLevelValueStr.isEmpty()) {
            bool ok = false;
            int value = secondLevelValueStr.toInt(&ok);
            if (ok) {
                lastSecondLevelValue = value;
            }
        }
    }
    
    // 如果列38不存在或没有值，从列38往前找
    if (lastSecondLevelValue == 0) {
        for (int col = qMin(lastNormalTimeCol, currentColCount - 1); col >= 6; --col) {
            if (col == 22) {
                continue; // 跳过休息列
            }
            QString secondLevelValueStr = header->getSecondLevelHeader(col);
            if (!secondLevelValueStr.isEmpty()) {
                bool ok = false;
                int value = secondLevelValueStr.toInt(&ok);
                if (ok) {
                    lastSecondLevelValue = value;
                    break;
                }
            }
        }
    }
    
    // 如果还是没找到，使用默认值460（最后一个正常时间列的最后一个二级表头值）
    if (lastSecondLevelValue == 0) {
        lastSecondLevelValue = 460;
    }
    
    // 计算一级表头索引（当前有9个一级表头，索引0-8，加班时间从索引9开始）
    int firstLevelIndex = 9;
    
    // 起始时间：最后一个时间段是"15:25-16:15\n01:15-02:05"
    // 白班：从16:15开始，夜班：从02:05开始
    QTime dayShiftCurrent(16, 15);  // 白班当前时间
    QTime nightShiftCurrent(2, 5);  // 夜班当前时间
    
    int currentCol = 39;
    int secondLevelValue = lastSecondLevelValue + 15; // 从最后一个值+15开始
    
    // 先添加完整的小时时间段（每个1小时）
    for (int h = 0; h < fullHours; ++h) {
        // 计算这个时间段的结束时间（1小时后）
        QTime dayShiftEnd = dayShiftCurrent.addSecs(3600);  // 加1小时
        QTime nightShiftEnd = nightShiftCurrent.addSecs(3600);
        
        // 格式化时间范围字符串
        QString timeRange = QString("%1-%2\n%3-%4")
                            .arg(dayShiftCurrent.toString("hh:mm"))
                            .arg(dayShiftEnd.toString("hh:mm"))
                            .arg(nightShiftCurrent.toString("hh:mm"))
                            .arg(nightShiftEnd.toString("hh:mm"));
        
        // 设置一级表头：第一行显示"加班"，第二行显示时间范围
        QString firstLevelText = QString("加班\n%1").arg(timeRange);
        header->setFirstLevelHeader(firstLevelIndex, firstLevelText);
        
        // 为这个时间段添加4列（1小时=4列）
        for (int i = 0; i < 4; ++i) {
            int colIndex = currentCol + i;
            
            // 设置二级表头
            header->setSecondLevelHeader(colIndex, QString::number(secondLevelValue));
            
            // 建立映射：列索引 -> 一级表头索引
            header->setSectionToFirstLevel(colIndex, firstLevelIndex);
            
            // 设置列宽模式为自适应
            header->setSectionResizeMode(colIndex, QHeaderView::Stretch);
            
            // 为所有现有行添加单元格
            int rowCount = assemblyIndicatorTable->rowCount();
            for (int row = 0; row < rowCount; ++row) {
                QTableWidgetItem* item = new QTableWidgetItem("");
                item->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
                assemblyIndicatorTable->setItem(row, colIndex, item);
            }
            
            // 下一个值+15
            secondLevelValue += 15;
        }
        
        // 更新当前时间，为下一个时间段做准备
        dayShiftCurrent = dayShiftEnd;
        nightShiftCurrent = nightShiftEnd;
        currentCol += 4;
        firstLevelIndex++;  // 下一个一级表头索引
    }
    
    // 如果有剩余时间（不满1小时的部分：0.25小时、0.5小时或0.75小时），添加最后一个时间段
    if (remainingHours > 0) {
        // 计算剩余时间的结束时间
        int secondsToAdd = static_cast<int>(remainingHours * 3600);
        qDebug() << QString("加班列：remainingHours=%1，秒数=%2").arg(remainingHours).arg(secondsToAdd);
        QTime dayShiftEnd = dayShiftCurrent.addSecs(secondsToAdd);
        QTime nightShiftEnd = nightShiftCurrent.addSecs(secondsToAdd);
        
        // 格式化时间范围字符串
        QString timeRange = QString("%1-%2\n%3-%4")
                            .arg(dayShiftCurrent.toString("hh:mm"))
                            .arg(dayShiftEnd.toString("hh:mm"))
                            .arg(nightShiftCurrent.toString("hh:mm"))
                            .arg(nightShiftEnd.toString("hh:mm"));
        
        // 设置一级表头：第一行显示"加班"，第二行显示时间范围
        QString firstLevelText = QString("加班\n%1").arg(timeRange);
        header->setFirstLevelHeader(firstLevelIndex, firstLevelText);
        
        // 为这个时间段添加相应列数（0.25小时=1列，0.5小时=2列，0.75小时=3列）
        int colsForRemaining = static_cast<int>(remainingHours * 4);
        for (int i = 0; i < colsForRemaining; ++i) {
            int colIndex = currentCol + i;
            
            // 设置二级表头
            header->setSecondLevelHeader(colIndex, QString::number(secondLevelValue));
            
            // 建立映射：列索引 -> 一级表头索引
            header->setSectionToFirstLevel(colIndex, firstLevelIndex);
            
            // 设置列宽模式为自适应
            header->setSectionResizeMode(colIndex, QHeaderView::Stretch);
            
            // 为所有现有行添加单元格
            int rowCount = assemblyIndicatorTable->rowCount();
            for (int row = 0; row < rowCount; ++row) {
                QTableWidgetItem* item = new QTableWidgetItem("");
                item->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
                item->setFlags(item->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
                assemblyIndicatorTable->setItem(row, colIndex, item);
            }
            
            // 下一个值+15
            secondLevelValue += 15;
        }
    }
    
    header->setSecondLevelHeader(assemblyIndicatorTable->columnCount() - 1, QStringLiteral("合计"));
    // 刷新表头
    header->update();
    header->updateGeometry();
    header->repaint();
    const int rowEnd = assemblyIndicatorTable->rowCount();
    for (int r = 0; r < rowEnd; r += 3) {
        updateAssemblyPickupTotalForRow(r);
    }
}

int tcpClient::assemblyIndicatorTotalColumnIndex() const
{
    return assemblyIndicatorTable ? (assemblyIndicatorTable->columnCount() - 1) : -1;
}

void tcpClient::updateAssemblyPickupTotalForRow(int assemblyRow)
{
    if (!assemblyIndicatorTable || assemblyRow < 0) {
        return;
    }
    const int tc = assemblyIndicatorTotalColumnIndex();
    if (tc < 6) {
        return;
    }
    QTableWidgetItem *totalItem = assemblyIndicatorTable->item(assemblyRow, tc);
    if (!totalItem) {
        totalItem = new QTableWidgetItem("");
        totalItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
        totalItem->setFlags(totalItem->flags() & ~Qt::ItemIsEditable);
        assemblyIndicatorTable->setItem(assemblyRow, tc, totalItem);
    }
    long long sum = 0;
    for (int col = 6; col < tc; ++col) {
        if (col == 22) {
            continue;
        }
        QTableWidgetItem *it = assemblyIndicatorTable->item(assemblyRow, col);
        if (!it) {
            continue;
        }
        bool ok = false;
        const int v = it->text().trimmed().toInt(&ok);
        if (ok) {
            sum += v;
        }
    }
    totalItem->setText(sum > 0 ? QString::number(sum) : QString());
}

void tcpClient::removeAssemblyIndicatorOvertimeColumns(int columns)
{
    if (!assemblyIndicatorTable || columns <= 0) {
        return;
    }
    TwoLevelHeaderView *header = dynamic_cast<TwoLevelHeaderView *>(assemblyIndicatorTable->horizontalHeader());
    for (int k = 0; k < columns; ++k) {
        if (assemblyIndicatorTable->columnCount() <= 40) {
            break;
        }
        if (header) {
            header->shiftSectionMapsAfterRemove(39);
        }
        assemblyIndicatorTable->removeColumn(39);
    }
    if (header) {
        const int last = assemblyIndicatorTable->columnCount() - 1;
        if (last >= 0) {
            header->setSecondLevelHeader(last, QStringLiteral("合计"));
        }
    }
    const int rowEnd = assemblyIndicatorTable->rowCount();
    for (int r = 0; r < rowEnd; r += 3) {
        updateAssemblyPickupTotalForRow(r);
    }
}

/**
 * @brief 更新所有计划行在加班列中的值
 * @param startCol 新添加的加班列的起始列索引
 */
void tcpClient::updatePlanRowsForOvertimeColumns(int startCol)
{
    if (!assemblyIndicatorTable) {
        return;
    }

    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
    if (!header) {
        return;
    }

    // 遍历所有计划行（每3行为一组：总装引取行、计划行、实际行）
    int totalRows = assemblyIndicatorTable->rowCount();
    for (int row = 0; row < totalRows; row += 3) {
        int assemblyRow = row;
        int planRow = row + 1;

        // 获取节拍（列4）和收容数（列1）
        // 注意：列0-4是合并的3行，item在assemblyRow上
        QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);
        QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);

        if (!rhythmItem || !capacityItem) {
            continue;
        }

        QString rhythmStr = rhythmItem->text().trimmed();
        QString capacityStr = capacityItem->text().trimmed();

        bool rhythmOk = false, capacityOk = false;
        double rhythm = rhythmStr.toDouble(&rhythmOk);
        double capacity = capacityStr.toDouble(&capacityOk);

        // 如果节拍和收容数都有效，则计算计划行的值
        if (rhythmOk && capacityOk && rhythm > 0 && capacity > 0) {
            // 遍历新添加的加班列（从startCol开始到当前列数）
            for (int timeCol = startCol; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
                if (timeCol == 22) {
                    continue; // 跳过休息列
                }

                // 获取二级表头值
                QString secondLevelValueStr = header->getSecondLevelHeader(timeCol);
                if (secondLevelValueStr.isEmpty()) {
                    continue;
                }

                bool secondLevelOk = false;
                double secondLevelValue = secondLevelValueStr.toDouble(&secondLevelOk);
                if (!secondLevelOk) {
                    continue;
                }

                // 计算：二级表头值 * 60 / 节拍 / 收容数
                double planValue = (secondLevelValue * 60.0) / rhythm / capacity;

                // 直接取整数部分（向下取整，不四舍五入）
                QString planValueStr = QString::number(static_cast<int>(planValue));

                // 设置计划行的值
                QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
                if (planItem) {
                    planItem->setText(planValueStr);
                } else {
                    // 如果单元格不存在，创建一个新的
                    planItem = new QTableWidgetItem(planValueStr);
                    planItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
                    planItem->setFlags(planItem->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
                    assemblyIndicatorTable->setItem(planRow, timeCol, planItem);
                }
            }
        }
    }
}

void tcpClient::loadDataRecordsFromDb() {
    // 清除筛选条件，加载所有数据
    m_tableFilters.clear();
    applyTableFilter();
    m_dataRecordsLoaded = true;
}

/**
 * @brief 判断一条新记录是否命中当前数据表格的筛选条件
 * @note 数据表格筛选在应用筛选时由 SQL 重建；实时到达的 PLC/ED 数据直接插入表格时，
 *       需要按同一套规则手动校验，避免不符合筛选条件的记录出现在界面里（数据仍正常写库）。
 */
bool tcpClient::matchesActiveTableFilter(int slotNo, const QString &status, const QString &modelCode,
                                         const QString &modelName, int count, const QString &time) const
{
    if (m_tableFilters.isEmpty()) {
        return true;
    }
    if (m_tableFilters.contains(0) && QString::number(slotNo) != m_tableFilters.value(0)) {
        return false;
    }
    if (m_tableFilters.contains(1) && status != m_tableFilters.value(1)) {
        return false;
    }
    if (m_tableFilters.contains(2) && modelCode != m_tableFilters.value(2)) {
        return false;
    }
    if (m_tableFilters.contains(3) && modelName != m_tableFilters.value(3)) {
        return false;
    }
    if (m_tableFilters.contains(4) && QString::number(count) != m_tableFilters.value(4)) {
        return false;
    }
    if (m_tableFilters.contains(5) && !time.startsWith(m_tableFilters.value(5))) {
        return false;
    }
    return true;
}


/**
 * @brief 表格表头点击处理（筛选功能）
 * @param logicalIndex 列索引
 */
void tcpClient::onTableHeaderClicked(int logicalIndex)
{
    QString columnName;
    QString currentFilter = m_tableFilters.value(logicalIndex, "");
    
    // 根据列索引确定列名
    switch (logicalIndex) {
    case 0:
        columnName = "滑槽号";
        break;
    case 1:
        columnName = "送入送出状态";
        break;
    case 2:
        columnName = "车型代码";
        break;
    case 3:
        columnName = "车型名称";
        break;
    case 4:
        columnName = "数量（件）";
        break;
    case 5:
        columnName = "时间";
        break;
    default:
        return;
    }
    
    // 如果是时间列，使用日期选择
    if (logicalIndex == 5) {
        QDate currentDate = QDate::currentDate();
        if (!currentFilter.isEmpty()) {
            // 尝试解析已有的筛选日期
            QDate filterDate = QDate::fromString(currentFilter, "yyyy-MM-dd");
            if (filterDate.isValid()) {
                currentDate = filterDate;
            }
        }
        
        // 使用输入对话框选择日期
        bool ok;
        QString dateStr = QInputDialog::getText(this, QString("筛选%1").arg(columnName),
                                                QString("请输入日期（格式：yyyy-MM-dd，留空清除筛选）：\n例如：2025-12-31"),
                                                QLineEdit::Normal, 
                                                currentFilter.isEmpty() ? currentDate.toString("yyyy-MM-dd") : currentFilter,
                                                &ok);
        if (ok) {
            if (dateStr.isEmpty()) {
                // 清除筛选
                m_tableFilters.remove(logicalIndex);
                appendToLog(QString("已清除%1筛选").arg(columnName), false);
            } else {
                // 验证日期格式
                QDate selectedDate = QDate::fromString(dateStr, "yyyy-MM-dd");
                if (selectedDate.isValid()) {
                    m_tableFilters[logicalIndex] = selectedDate.toString("yyyy-MM-dd");
                    appendToLog(QString("已设置%1筛选：%2").arg(columnName).arg(selectedDate.toString("yyyy-MM-dd")), false);
                } else {
                    QMessageBox::warning(this, "日期格式错误", "请输入正确的日期格式：yyyy-MM-dd\n例如：2025-12-31");
                    return;
                }
            }
            applyTableFilter();
        }
    } else {
        // 其他列使用文本输入或下拉选择
        // 先获取该列的所有唯一值
        QSet<QString> uniqueValues;
        for (int row = 0; row < ui->tableWidget->rowCount(); ++row) {
            QTableWidgetItem* item = ui->tableWidget->item(row, logicalIndex);
            if (item && !item->text().isEmpty()) {
                uniqueValues.insert(item->text());
            }
        }
        
        // 用明确的“（清除筛选）”选项替代空白项，避免与“空托盘搬入/搬出”等以“空”开头的状态混淆
        const QString clearOption = QStringLiteral("（清除筛选）");
        QStringList valueList = uniqueValues.values();
        valueList.sort();
        valueList.prepend(clearOption);
        
        bool ok;
        QString selectedValue;
        // 高亮当前已有的筛选值，避免直接按确定误清除筛选
        int currentIdx = valueList.indexOf(currentFilter);
        if (currentIdx < 0) {
            currentIdx = 0;
        }
        if (valueList.size() > 1 && valueList.size() <= 20) {
            // 如果唯一值数量较少，使用下拉选择
            selectedValue = QInputDialog::getItem(this, QString("筛选%1").arg(columnName),
                                                  QString("请选择%1（选择【清除筛选】可取消筛选）：").arg(columnName),
                                                  valueList, currentIdx, false, &ok);
        } else {
            // 如果唯一值数量较多，使用文本输入
            selectedValue = QInputDialog::getText(this, QString("筛选%1").arg(columnName),
                                                  QString("请输入%1（留空清除筛选）：").arg(columnName),
                                                  QLineEdit::Normal, currentFilter, &ok);
        }
        
        if (ok) {
            if (selectedValue.isEmpty() || selectedValue == clearOption) {
                m_tableFilters.remove(logicalIndex);
                appendToLog(QString("已清除%1筛选").arg(columnName), false);
            } else {
                m_tableFilters[logicalIndex] = selectedValue;
                appendToLog(QString("已设置%1筛选：%2").arg(columnName).arg(selectedValue), false);
            }
            applyTableFilter();
        }
    }
}

/**
 * @brief 应用表格筛选（筛选条件下推到 SQL；无筛选时默认加载近 30 天，避免全表进 UI）
 */
void tcpClient::applyTableFilter()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载表格数据";
        if (ui && ui->tableWidget) ui->tableWidget->setRowCount(0);
        return;
    }
    if (!ui || !ui->tableWidget) {
        return;
    }

    QString sql = QStringLiteral(
        "SELECT slot_no, status, model_code, model_name, count, time FROM data_records WHERE 1=1");
    QVariantList binds;

    if (m_tableFilters.contains(0)) {
        sql += QStringLiteral(" AND slot_no = ?");
        binds << m_tableFilters.value(0).toInt();
    }
    if (m_tableFilters.contains(1)) {
        sql += QStringLiteral(" AND status = ?");
        binds << m_tableFilters.value(1);
    }
    if (m_tableFilters.contains(2)) {
        sql += QStringLiteral(" AND model_code = ?");
        binds << m_tableFilters.value(2);
    }
    if (m_tableFilters.contains(3)) {
        sql += QStringLiteral(" AND model_name = ?");
        binds << m_tableFilters.value(3);
    }
    if (m_tableFilters.contains(4)) {
        sql += QStringLiteral(" AND count = ?");
        binds << m_tableFilters.value(4).toInt();
    }
    if (m_tableFilters.contains(5)) {
        // 时间列存 VARCHAR，用前缀匹配日期（与原先 split 取日期一致）
        sql += QStringLiteral(" AND time LIKE ?");
        binds << (m_tableFilters.value(5) + QStringLiteral("%"));
    }
    // 数据表格默认显示全部记录（不限制近 30 天）；时间列筛选用于查具体日期

    sql += QStringLiteral(" ORDER BY time DESC");

    QSqlQuery query(db);
    query.prepare(sql);
    for (const QVariant &v : binds) {
        query.addBindValue(v);
    }

    ui->tableWidget->setUpdatesEnabled(false);
    ui->tableWidget->setRowCount(0);

    if (!query.exec()) {
        ui->tableWidget->setUpdatesEnabled(true);
        appendToLog(QStringLiteral("加载数据表格失败: %1").arg(query.lastError().text()), true);
        updateTableHeaderFilterIndicator();
        return;
    }

    int row = 0;
    while (query.next()) {
        ui->tableWidget->insertRow(row);
        auto *t0 = new QTableWidgetItem(QString::number(query.value(0).toInt()));
        t0->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 0, t0);
        auto *t1 = new QTableWidgetItem(query.value(1).toString());
        t1->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 1, t1);
        auto *t2 = new QTableWidgetItem(query.value(2).toString());
        t2->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 2, t2);
        auto *t3 = new QTableWidgetItem(query.value(3).toString());
        t3->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 3, t3);
        auto *t4 = new QTableWidgetItem(query.value(4).toString());
        t4->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 4, t4);
        auto *t5 = new QTableWidgetItem(query.value(5).toString());
        t5->setTextAlignment(Qt::AlignCenter);
        ui->tableWidget->setItem(row, 5, t5);
        ++row;
    }

    ui->tableWidget->setUpdatesEnabled(true);
    updateTableHeaderFilterIndicator();
}

/**
 * @brief 更新表头筛选指示器
 */
void tcpClient::updateTableHeaderFilterIndicator()
{
    QStringList originalHeaders;
    originalHeaders << "滑槽号" << "送入送出状态" << "车型代码" << "车型名称" << "数量（件）" << "时间";
    
    for (int i = 0; i < ui->tableWidget->columnCount() && i < originalHeaders.size(); ++i) {
        QString headerText = originalHeaders[i];
        
        if (m_tableFilters.contains(i)) {
            // 如果有筛选条件，在表头添加标记
            headerText += " [筛选]";
        }
        
        // 设置表头文本
        if (ui->tableWidget->horizontalHeaderItem(i)) {
            ui->tableWidget->horizontalHeaderItem(i)->setText(headerText);
        } else {
            ui->tableWidget->setHorizontalHeaderItem(i, new QTableWidgetItem(headerText));
        }
    }
}

/**
 * @brief 清除表格筛选
 */
void tcpClient::clearTableFilter()
{
    m_tableFilters.clear();
    applyTableFilter();
    appendToLog("已清除所有筛选条件", false);
}

// 密码管理函数实现

/**
 * @brief 初始化密码表
 */
void tcpClient::initPasswordTable()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过初始化密码表";
        return;
    }
    QSqlQuery query;
    query.exec("CREATE TABLE IF NOT EXISTS system_password ("
               "id INT PRIMARY KEY AUTO_INCREMENT,"
               "password VARCHAR(255),"
               "created_time VARCHAR(255))");
}

/**
 * @brief 保存密码到数据库
 * @param password 要保存的密码
 */
void tcpClient::savePassword(const QString &password)
{
    QSqlQuery query;
    // 先清空旧密码
    query.exec("DELETE FROM system_password");

    // 插入新密码
    query.prepare("INSERT INTO system_password (password, created_time) VALUES (?, ?)");
    query.addBindValue(password);
    query.addBindValue(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));

    if (!query.exec()) {
        appendToLog("保存密码失败: " + query.lastError().text(), true);
    } else {
        m_password = password;
        m_isPasswordSet = true;
        updatePasswordDisplay();
        appendToLog("密码设置成功");
    }
}

/**
 * @brief 从数据库加载密码
 * @return 存储的密码
 */
QString tcpClient::loadPassword()
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载密码";
        m_password = QString();
        m_isPasswordSet = false;
        updatePasswordDisplay();
        return m_password;
    }
    QSqlQuery query("SELECT password FROM system_password LIMIT 1");
    if (query.next()) {
        m_password = query.value(0).toString();
        m_isPasswordSet = !m_password.isEmpty();
        if (m_isPasswordSet) {
            appendToLog("密码已加载");
        }
    } else {
        m_password = "";
        m_isPasswordSet = false;
        appendToLog("未设置密码");
    }
    updatePasswordDisplay();
    return m_password;
}

/**
 * @brief 验证密码
 * @param inputPassword 输入的密码
 * @return 验证是否成功
 */
bool tcpClient::verifyPassword(const QString &inputPassword)
{
    if (!m_isPasswordSet) {
        return true; // 如果未设置密码，则允许访问
    }
    return inputPassword == m_password;
}

/**
 * @brief 显示密码输入对话框
 * @param title 对话框标题
 * @param message 提示消息
 * @return 密码验证是否成功
 */
bool tcpClient::showPasswordDialog(const QString &title, const QString &message)
{
    if (!m_isPasswordSet) {
        return true; // 如果未设置密码，则允许访问
    }

    bool ok;
    QString password = QInputDialog::getText(this, title, message,
                                             QLineEdit::Password, "", &ok);
    if (ok && !password.isEmpty()) {
        if (verifyPassword(password)) {
            return true;
        } else {
            QMessageBox::warning(this, "密码错误", "密码不正确，请重试！");
        }
    }
    return false;
}

/**
 * @brief 更新密码显示
 */
void tcpClient::updatePasswordDisplay()
{
    if (m_isPasswordSet && !m_password.isEmpty()) {
        // 显示密码的前3位和后1位，中间用*代替
        QString displayPassword = m_password.left(3) + QString("*").repeated(m_password.length() - 4) + m_password.right(1);
        ui->labelPassword->setText(QString("密码: %1").arg(displayPassword));
        // 浣跨敤Qt榛樿鏍峰紡`r`n        ui->labelPassword->setStyleSheet("");
    } else {
        ui->labelPassword->setText("密码: 未设置");
        // 浣跨敤Qt榛樿鏍峰紡`r`n        ui->labelPassword->setStyleSheet("");
    }
}

/**
 * @brief 设置密码按钮点击处理
 */
void tcpClient::onSetPasswordClicked()
{
    bool ok;
    QString newPassword = QInputDialog::getText(this, "设置密码",
                                                "请输入新的系统密码:",
                                                QLineEdit::Password, "", &ok);
    if (ok && !newPassword.isEmpty()) {
        // 如果已经设置了密码，需要先验证旧密码
        if (m_isPasswordSet) {
            QString oldPassword = QInputDialog::getText(this, "验证旧密码",
                                                        "请输入当前密码:",
                                                        QLineEdit::Password, "", &ok);
            if (!ok || !verifyPassword(oldPassword)) {
                QMessageBox::warning(this, "密码错误", "当前密码不正确！");
                return;
            }
        }

        // 确认新密码
        QString confirmPassword = QInputDialog::getText(this, "确认密码",
                                                        "请再次输入新密码:",
                                                        QLineEdit::Password, "", &ok);
        if (ok && newPassword == confirmPassword) {
            savePassword(newPassword);
            QMessageBox::information(this, "成功", "密码设置成功！");
        } else {
            QMessageBox::warning(this, "错误", "两次输入的密码不一致！");
        }
    }
}

/**
 * @brief 重写关闭事件，添加密码验证
 */
void tcpClient::closeEvent(QCloseEvent *event)
{
    if (m_isPasswordSet) {
        if (!showPasswordDialog("退出验证", "请输入密码以退出程序:")) {
            event->ignore();
            return;
        }
    }
    event->accept();
}

/**
 * @brief 事件过滤器，用于处理标签双击事件
 */
bool tcpClient::eventFilter(QObject *obj, QEvent *event)
{
    // 实滑槽「三车间滑槽出口」/ 空滑槽「三车间滑槽入口」：按住左键3秒后触发清空确认（松手或移出则取消）
    if (m_realTrayLabels.size() > 0 && obj == m_realTrayLabels[0]) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton && m_realEntranceLongPressTimer) {
                m_realEntranceLongPressTimer->start(3000);
            }
        } else if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::Leave) {
            if (m_realEntranceLongPressTimer) {
                m_realEntranceLongPressTimer->stop();
            }
        }
    }
    if (m_emptyTrayLabels.size() > 0 && obj == m_emptyTrayLabels[0]) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton && m_emptyEntranceLongPressTimer) {
                m_emptyEntranceLongPressTimer->start(3000);
            }
        } else if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::Leave) {
            if (m_emptyEntranceLongPressTimer) {
                m_emptyEntranceLongPressTimer->stop();
            }
        }
    }

    if (event->type() == QEvent::MouseButtonDblClick) {
        QMouseEvent *mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::LeftButton) {
            if (QLabel *card = qobject_cast<QLabel *>(obj)) {
                if (card->property("projectGroupStatus").isValid()) {
                    onProjectGroupCardDoubleClicked(card);
                    return true;
                }
            }
            if (obj == statisticsTableWidget || (statisticsTableWidget && obj == statisticsTableWidget->viewport())) {
                QPoint pos = (obj == statisticsTableWidget) ? mouseEvent->pos() : statisticsTableWidget->viewport()->mapTo(statisticsTableWidget, mouseEvent->pos());
                QTableWidgetItem* item = statisticsTableWidget->itemAt(pos);
                if (item) {
                    int row = item->row();
                    if (item->column() == 1) {
                        onStatisticsPlanCellDoubleClicked(row);
                        return true;
                    }
                }
            }
            
            // 检查是否是实滑槽标签（索引1-21，跳过入口0和出口22）
            for (int i = 1; i <= 21 && i < m_realTrayLabels.size(); ++i) {
                if (obj == m_realTrayLabels[i]) {
                    onTraySlotLabelDoubleClicked(m_realTrayLabels[i], true, i - 1); // slotIndex是数组索引0-20
                    return true;
                }
            }
            
            // 检查是否是空滑槽标签（索引1-21，跳过入口0和出口22）
            for (int i = 1; i <= 21 && i < m_emptyTrayLabels.size(); ++i) {
                if (obj == m_emptyTrayLabels[i]) {
                    onTraySlotLabelDoubleClicked(m_emptyTrayLabels[i], false, i - 1); // slotIndex是数组索引0-20
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(obj, event);
}

void tcpClient::onRealEntranceLongPressTimeout()
{
    QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        QStringLiteral("确认清空"),
        QStringLiteral("是否清空实滑槽记录中的所有车型？\n此操作将同步清空数据库中的可视化记录。"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply == QMessageBox::Yes) {
        clearAllRealTrayVisualizationSlots();
    }
}

void tcpClient::onEmptyEntranceLongPressTimeout()
{
    QMessageBox::StandardButton reply = QMessageBox::question(
        this,
        QStringLiteral("确认清空"),
        QStringLiteral("是否清空空滑槽记录中的所有车型？\n此操作将同步清空数据库中的空托盘可视化记录。"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (reply == QMessageBox::Yes) {
        clearAllEmptyTrayVisualizationSlots();
    }
}

void tcpClient::clearAllRealTrayVisualizationSlots()
{
    return; // 路线部品界面已移除

    for (int i = 0; i < 21 && i < m_realTraySlots.size(); ++i) {
        m_realTraySlots[i] = QString();
    }
    for (int i = 1; i <= 21 && i < m_realTrayLabels.size(); ++i) {
        if (m_realTrayLabels[i]) {
            m_realTrayLabels[i]->clear();
        }
    }
    if (m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
        m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
    }
    m_realTrayBatchCount = 0;
    QSqlDatabase db = QSqlDatabase::database();
    if (db.isOpen()) {
        QSqlQuery q;
        if (!q.exec(QStringLiteral("DELETE FROM visualization_records"))) {
            appendToLog(QStringLiteral("清空可视化记录表失败: %1").arg(q.lastError().text()), true);
            return;
        }
    } else {
        appendToLog(QStringLiteral("数据库未打开，无法同步清空可视化记录表"), true);
    }
    appendToLog(QStringLiteral("已清空实滑槽所有车型记录（含数据库）"), false);
}

void tcpClient::clearAllEmptyTrayVisualizationSlots()
{
    return; // 路线部品界面已移除
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        m_emptyTraySlots[i] = QString();
    }
    for (int i = 1; i <= 21 && i < m_emptyTrayLabels.size(); ++i) {
        if (m_emptyTrayLabels[i]) {
            m_emptyTrayLabels[i]->clear();
        }
    }
    if (m_emptyTrayLabels.size() > 22 && m_emptyTrayLabels[22]) {
        m_emptyTrayLabels[22]->setText(m_emptyTrayExitLabelText);
    }
    m_emptyTrayBatchCount = 0;
    QSqlDatabase db = QSqlDatabase::database();
    if (db.isOpen()) {
        QSqlQuery q;
        if (!q.exec(QStringLiteral("DELETE FROM empty_tray_visualization_records"))) {
            appendToLog(QStringLiteral("清空空托盘可视化记录表失败: %1").arg(q.lastError().text()), true);
            return;
        }
    } else {
        appendToLog(QStringLiteral("数据库未打开，无法同步清空空托盘可视化记录表"), true);
    }
    appendToLog(QStringLiteral("已清空空滑槽所有车型记录（含数据库）"), false);
}

/**
 * @brief 第一节便次标签双击处理
 */
void tcpClient::onStatisticsPlanCellDoubleClicked(int row)
{
    if (row < 0 || row > 5) return;
    if (!showPasswordDialog(QStringLiteral("密码验证"), QStringLiteral("请输入密码以编辑计划便次:"))) return;
    int current = 0;
    QString title;
    switch (row) {
    case 0: current = m_plannedCount; title = QStringLiteral("第一节便次"); break;
    case 1: current = m_plannedSection2Count; title = QStringLiteral("第二节便次"); break;
    case 2: current = m_plannedMealCount; title = QStringLiteral("吃饭时间"); break;
    case 3: current = m_delayedCount; title = QStringLiteral("第三节便次"); break;
    case 4: current = m_section4Count; title = QStringLiteral("第四节便次"); break;
    case 5: current = m_plannedOvertimeCount; title = QStringLiteral("加班便次"); break;
    default: return;
    }
    bool ok = false;
    const int value = QInputDialog::getInt(this, QStringLiteral("编辑计划便次"),
                                           QStringLiteral("请输入%1计划便次:").arg(title),
                                           current, 0, 999999, 1, &ok);
    if (!ok) return;
    switch (row) {
    case 0: m_plannedCount = value; m_planTotal = value; break;
    case 1: m_plannedSection2Count = value; break;
    case 2: m_plannedMealCount = value; break;
    case 3: m_delayedCount = value; break;
    case 4: m_section4Count = value; break;
    case 5: m_plannedOvertimeCount = value; break;
    default: break;
    }
    updateStatisticsTableDisplay();
    saveStatisticsInfo();
    appendToLog(QStringLiteral("%1计划便次已更新为：%2便").arg(title).arg(value), false);
}

void tcpClient::onPlannedCountLabelDoubleClicked()
{
    if (!showPasswordDialog("密码验证", "请输入密码以编辑第一节便次:")) {
        return;
    }
    bool ok;
    int newValue = QInputDialog::getInt(this, "编辑第一节便次", "请输入第一节便次:", m_plannedCount, 0, 999999, 1, &ok);
    if (ok) {
        m_plannedCount = newValue;
        m_planTotal = m_plannedCount;
        if (plannedCountLabel) plannedCountLabel->setText(QString("第一节便次：%1便").arg(m_plannedCount));
        updateTotalCountDisplay();
        appendToLog(QString("第一节便次已更新为：%1便").arg(m_plannedCount), false);
        saveStatisticsInfo();
    }
}

/**
 * @brief 第二节便次标签双击处理
 */
void tcpClient::onActualCountLabelDoubleClicked()
{
    if (!showPasswordDialog("密码验证", "请输入密码以编辑第二节便次:")) {
        return;
    }
    bool ok;
    int newValue = QInputDialog::getInt(this, "编辑第二节便次", "请输入第二节便次:", m_actualCount, 0, 999999, 1, &ok);
    if (ok) {
        m_actualCount = newValue;
        if (m_currentDisplayShift == "current" && actualCountLabel) {
            actualCountLabel->setText(QString("第二节便次：%1便").arg(m_actualCount));
        }
        m_displayedActualCount = m_actualCount;
        updateTotalCountDisplay();
        appendToLog(QString("第二节便次已更新为：%1便").arg(m_actualCount), false);
        saveStatisticsInfo();
    }
}

/**
 * @brief 第三节便次标签双击处理
 */
void tcpClient::onDelayedCountLabelDoubleClicked()
{
    if (!showPasswordDialog("密码验证", "请输入密码以编辑第三节便次:")) {
        return;
    }
    bool ok;
    int newValue = QInputDialog::getInt(this, "编辑第三节便次", "请输入第三节便次:", m_delayedCount, 0, 999999, 1, &ok);
    if (ok) {
        m_delayedCount = newValue;
        if (delayedCountLabel) delayedCountLabel->setText(QString("第三节便次：%1便").arg(m_delayedCount));
        updateTotalCountDisplay();
        appendToLog(QString("第三节便次已更新为：%1便").arg(m_delayedCount), false);
        saveStatisticsInfo();
    }
}

/**
 * @brief 第四节便次标签双击处理
 */
void tcpClient::onSection4CountLabelDoubleClicked()
{
    if (!showPasswordDialog("密码验证", "请输入密码以编辑第四节便次:")) {
        return;
    }
    bool ok;
    int newValue = QInputDialog::getInt(this, "编辑第四节便次", "请输入第四节便次:", m_section4Count, 0, 999999, 1, &ok);
    if (ok) {
        m_section4Count = newValue;
        m_displayedSection4Count = m_section4Count;
        if (section4CountLabel) section4CountLabel->setText(QString("第四节便次：%1便").arg(m_section4Count));
        updateTotalCountDisplay();
        appendToLog(QString("第四节便次已更新为：%1便").arg(m_section4Count), false);
        saveStatisticsInfo();
    }
}

/**
 * @brief 总数便次标签双击处理
 */
void tcpClient::onTotalCountLabelDoubleClicked()
{
    if (!showPasswordDialog("密码验证", "请输入密码以编辑总数便次:")) {
        return;
    }
    bool ok;
    int newValue = QInputDialog::getInt(this, "编辑总数便次", "请输入总数便次:", m_totalCount, 0, 999999, 1, &ok);
    if (ok) {
        m_totalCount = newValue;
        m_displayedTotalCount = m_totalCount;
        if (totalCountLabel) totalCountLabel->setText(QString("总数便次：%1便").arg(m_totalCount));
        appendToLog(QString("总数便次已更新为：%1便").arg(m_totalCount), false);
        saveStatisticsInfo();
    }
}

/**
 * @brief 更新总数便次显示（总数 = 四节实际便次之和，与统计表一致）
 */
void tcpClient::updateTotalCountDisplay()
{
    m_actualCount = m_section1ActualCount + m_section2ActualCount + m_section3ActualCount + m_section4ActualCount;
    m_totalCount = m_actualCount;
    m_displayedTotalCount = m_totalCount;
    if (totalCountLabel) totalCountLabel->setText(QString("总数便次：%1便").arg(m_totalCount));
    updateStatisticsTableDisplay();
}

/**
 * @brief 根据总成指示表时间列返回统计表某行对应的时间范围
 * 第一节=前2时间段+休息，第二节=休息列前2时间段，吃饭=休息列，第三节=休息列后2段+休息，第四节=后2段，加班=所有加班列
 */
QString tcpClient::getStatisticsRowTimeRange(int rowIndex)
{
    if (rowIndex < 0 || rowIndex > 5) return QString();
    const auto range = actualTimeRange(rowIndex, getCurrentShift());
    if (range.first.isValid() && range.second.isValid())
        return range.first.toString("HH:mm") + "-" + range.second.toString("HH:mm");
    if (!assemblyIndicatorTable) return QString();
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) return QString();
    auto firstLine = [header](int col) -> QString {
        QString full = header->getFirstLevelHeader(col);
        int idx = full.indexOf('\n');
        return idx >= 0 ? full.left(idx).trimmed() : full.trimmed();
    };
    QStringList parts;
    switch (rowIndex) {
    case 0: // 第一节便次：前2个时间段 + 休息10分钟
        parts << firstLine(6) << firstLine(10) << firstLine(22);
        break;
    case 1: // 第二节便次：休息列前2个时间段
        parts << firstLine(14) << firstLine(18);
        break;
    case 2: // 吃饭时间：休息列
        parts << firstLine(22);
        break;
    case 3: // 第三节便次：休息列后2个时间段 + 休息10分钟
        parts << firstLine(23) << firstLine(27) << firstLine(22);
        break;
    case 4: // 第四节便次：后2个时间段
        parts << firstLine(31) << firstLine(35);
        break;
    case 5: { // 加班时间：所有加班列（first level index >= 9），显示每段加班时间范围
        int colCount = assemblyIndicatorTable->columnCount();
        QSet<int> seenFirstLevel;
        for (int c = 39; c < colCount - 1; ++c) {
            int fl = header->getFirstLevelIndex(c);
            if (fl >= 9 && !seenFirstLevel.contains(fl)) {
                seenFirstLevel.insert(fl);
                QString full = header->getFirstLevelHeader(c);
                full = full.replace('\n', ' ').trimmed();
                if (!full.isEmpty()) parts << full;
            }
        }
        break;
    }
    default:
        return QString();
    }
    return parts.join(" ");
}

/**
 * @brief 解析时间段分钟数（支持 H:MM-H:MM / HH:MM-HH:MM，含跨天）
 */
static int parseTimeRangeMinutes(const QString &rangeText)
{
    const QString cleaned = rangeText.trimmed();
    if (cleaned.isEmpty() || cleaned.contains(QStringLiteral("休息"))) {
        return 0;
    }

    // 加班表头可能为「加班 7:30-8:00」这类，取最后一段含 '-' 的部分
    QString range = cleaned;
    const QStringList tokens = cleaned.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    for (int i = tokens.size() - 1; i >= 0; --i) {
        if (tokens.at(i).contains(QLatin1Char('-'))) {
            range = tokens.at(i);
            break;
        }
    }

    const QStringList parts = range.split(QLatin1Char('-'));
    if (parts.size() != 2) {
        return 0;
    }

    QTime start = QTime::fromString(parts.at(0).trimmed(), QStringLiteral("H:mm"));
    if (!start.isValid()) {
        start = QTime::fromString(parts.at(0).trimmed(), QStringLiteral("HH:mm"));
    }
    QTime end = QTime::fromString(parts.at(1).trimmed(), QStringLiteral("H:mm"));
    if (!end.isValid()) {
        end = QTime::fromString(parts.at(1).trimmed(), QStringLiteral("HH:mm"));
    }
    if (!start.isValid() || !end.isValid()) {
        return 0;
    }

    int secs = start.secsTo(end);
    if (secs < 0) {
        secs += 24 * 3600;
    }
    return secs / 60;
}

/**
 * @brief 统计表某行对应的计划用时（分钟）
 * 第一节/第三节：工作时段 + 段间休息10分钟（休息算到前一节）
 * 第二节/第四节：仅工作时段
 * 吃饭：不计计划
 * 加班：取选择的加班小时数换算分钟
 */
int tcpClient::getStatisticsRowPlanMinutes(int rowIndex) const
{
    if (rowIndex == 2) {
        return 0; // 吃饭时间不计计划便次
    }
    if (rowIndex == 5) {
        if (m_overtimeHours <= 0) {
            return 0;
        }
        return qRound(m_overtimeHours * 60.0);
    }

    if (!assemblyIndicatorTable || rowIndex < 0 || rowIndex > 4) {
        return 0;
    }
    TwoLevelHeaderView *header =
        dynamic_cast<TwoLevelHeaderView *>(assemblyIndicatorTable->horizontalHeader());
    if (!header) {
        return 0;
    }

    auto firstLine = [header](int col) -> QString {
        QString full = header->getFirstLevelHeader(col);
        const int idx = full.indexOf(QLatin1Char('\n'));
        return idx >= 0 ? full.left(idx).trimmed() : full.trimmed();
    };

    QVector<int> cols;
    switch (rowIndex) {
    case 0: // 第一节：7:30-8:30 + 8:30-9:30 + 休息10分钟（算进前一节）
        cols << 6 << 10;
        break;
    case 1: // 第二节：9:40-10:40 + 10:40-11:30
        cols << 14 << 18;
        break;
    case 3: // 第三节：12:15-13:15 + 13:15-14:15 + 休息10分钟（算进前一节）
        cols << 23 << 27;
        break;
    case 4: // 第四节：14:25-15:25 + 15:25-16:15
        cols << 31 << 35;
        break;
    default:
        return 0;
    }

    int minutes = 0;
    for (int col : cols) {
        minutes += parseTimeRangeMinutes(firstLine(col));
    }
    // 段间休息10分钟计入前一节（第一节、第三节）
    if (rowIndex == 0 || rowIndex == 3) {
        minutes += 10;
    }
    return minutes;
}

/**
 * @brief 计划便次 = 该节分钟数 / 12，四舍五入
 */
int tcpClient::getPlanCountBySectionMinutes(int rowIndex) const
{
    const int minutes = getStatisticsRowPlanMinutes(rowIndex);
    if (minutes <= 0) {
        return 0;
    }
    return qRound(minutes / 12.0);
}

/**
 * @brief 总成指示表时间列（二级表头值120/230/350/460）所有计划行的和
 * 计划行：每3行一组中的第2行（row % 3 == 1）
 */
int tcpClient::getPlanSumForSecondLevelValue(int secondLevelValue) const
{
    if (!assemblyIndicatorTable) return 0;
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) return 0;
    QString target = QString::number(secondLevelValue);
    int colCount = assemblyIndicatorTable->columnCount();
    int targetCol = -1;
    for (int c = 6; c < colCount - 1; ++c) {
        if (c == 22) continue;
        if (header->getSecondLevelHeader(c).trimmed() == target) {
            targetCol = c;
            break;
        }
    }
    if (targetCol < 0) return 0;
    int sum = 0;
    int rowCount = assemblyIndicatorTable->rowCount();
    for (int row = 1; row < rowCount; row += 3) {
        QTableWidgetItem* item = assemblyIndicatorTable->item(row, targetCol);
        if (item) {
            bool ok = false;
            int v = item->text().trimmed().toInt(&ok);
            if (ok) sum += v;
        }
    }
    return sum;
}

/**
 * @brief 总成指示表时间列（二级表头值120/230/350/460）所有实际行的和
 * 实际行：每3行一组中的第3行（row % 3 == 2）
 */
int tcpClient::getActualSumForSecondLevelValue(int secondLevelValue) const
{
    if (!assemblyIndicatorTable) return 0;
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) return 0;
    QString target = QString::number(secondLevelValue);
    int colCount = assemblyIndicatorTable->columnCount();
    int targetCol = -1;
    for (int c = 6; c < colCount - 1; ++c) {
        if (c == 22) continue;
        if (header->getSecondLevelHeader(c).trimmed() == target) {
            targetCol = c;
            break;
        }
    }
    if (targetCol < 0) return 0;
    int sum = 0;
    int rowCount = assemblyIndicatorTable->rowCount();
    for (int row = 2; row < rowCount; row += 3) {
        QTableWidgetItem* item = assemblyIndicatorTable->item(row, targetCol);
        if (item) {
            bool ok = false;
            int v = item->text().trimmed().toInt(&ok);
            if (ok) sum += v;
        }
    }
    return sum;
}

/**
 * @brief 实际行在指定列或往前第一个有数据列的和（列无数据时往前找）
 */
int tcpClient::getActualSumAtOrBeforeColumn(int col) const
{
    if (!assemblyIndicatorTable || col < 6) return 0;
    const int n = assemblyIndicatorTable->columnCount();
    if (n < 8) return 0;
    const int lastTimeIdx = n - 2;
    const int walkFrom = qMin(col, lastTimeIdx);
    int sum = 0;
    int rowCount = assemblyIndicatorTable->rowCount();
    for (int row = 2; row < rowCount; row += 3) {
        int val = 0;
        for (int c = walkFrom; c >= 6; --c) {
            if (c == 22) continue;
            QTableWidgetItem* item = assemblyIndicatorTable->item(row, c);
            if (item) {
                QString txt = item->text().trimmed();
                if (!txt.isEmpty()) {
                    bool ok = false;
                    int v = txt.toInt(&ok);
                    if (ok) { val = v; break; }
                }
            }
        }
        sum += val;
    }
    return sum;
}

/**
 * @brief 根据当前时间返回对应时间列索引（含fallback到前一时段最后一列）
 */
int tcpClient::getColumnForCurrentTime()
{
    if (!assemblyIndicatorTable) return -1;
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) return -1;
    QTime currentTime = QTime::currentTime();
    QString currentShift = getCurrentShift();
    int totalCols = assemblyIndicatorTable->columnCount();
    const int timeEndEx = totalCols - 1;
    int bestCol = -1;
    for (int col = 6; col < timeEndEx; ++col) {
        if (col == 22) continue;
        QString firstLevelText = header->getFirstLevelHeader(col);
        if (firstLevelText.isEmpty()) continue;
        QStringList timeRanges = firstLevelText.split("\n");
        if (timeRanges.size() < 2) continue;
        QString dayShiftRange, nightShiftRange;
        if (timeRanges.size() >= 3 && timeRanges[0].contains("加班")) {
            dayShiftRange = timeRanges[1];
            nightShiftRange = timeRanges[2];
        } else {
            dayShiftRange = timeRanges[0];
            nightShiftRange = timeRanges[1];
        }
        QString timeRange = (currentShift == "白班") ? dayShiftRange : nightShiftRange;
        QStringList times = timeRange.split("-");
        if (times.size() < 2) continue;
        QTime startTime = QTime::fromString(times[0].trimmed(), "H:mm");
        QTime endTime = QTime::fromString(times[1].trimmed(), "H:mm");
        if (!startTime.isValid() || !endTime.isValid()) continue;
        bool crossesMidnight = (currentShift == "夜班" && startTime > endTime);
        bool inRange = crossesMidnight ? (currentTime >= startTime || currentTime <= endTime)
                                      : (currentTime >= startTime && currentTime <= endTime);
        if (inRange) {
            int currentMinutes = 0;
            if (crossesMidnight && currentTime <= endTime) {
                int minutesToMidnight = startTime.secsTo(QTime(23, 59, 59)) / 60 + 1;
                int minutesFromMidnight = QTime(0, 0).secsTo(currentTime) / 60;
                currentMinutes = minutesToMidnight + minutesFromMidnight;
            } else {
                currentMinutes = startTime.secsTo(currentTime) / 60;
            }
            int targetColumnIndex = (currentMinutes >= 45) ? 3 : (currentMinutes >= 30) ? 2 : (currentMinutes >= 15) ? 1 : 0;
            int firstLevelIndex = header->getFirstLevelIndex(col);
            if (firstLevelIndex >= 0) {
                QList<int> timeSlotColumns;
                for (int c = 6; c < timeEndEx; ++c) {
                    if (c == 22) continue;
                    if (header->getFirstLevelIndex(c) == firstLevelIndex) timeSlotColumns.append(c);
                }
                if (targetColumnIndex < timeSlotColumns.size()) {
                    bestCol = timeSlotColumns[targetColumnIndex];
                    break;
                }
            }
        }
    }
    if (bestCol < 0) {
        QTime bestEndTime;
        int bestFallbackCol = -1;
        for (int fl = 0; fl < 32; ++fl) {
            if (fl == 4) continue;
            int anyCol = -1;
            for (int c = 6; c < timeEndEx; ++c) {
                if (c == 22) continue;
                if (header->getFirstLevelIndex(c) == fl) { anyCol = c; break; }
            }
            if (anyCol < 0) continue;
            QString firstLevelText = header->getFirstLevelHeader(anyCol);
            if (firstLevelText.isEmpty()) continue;
            QStringList timeRanges = firstLevelText.split("\n");
            if (timeRanges.size() < 2) continue;
            QString dayShiftRange, nightShiftRange;
            if (timeRanges.size() >= 3 && timeRanges[0].contains("加班")) {
                dayShiftRange = timeRanges[1];
                nightShiftRange = timeRanges[2];
            } else {
                dayShiftRange = timeRanges[0];
                nightShiftRange = timeRanges[1];
            }
            QString timeRange = (currentShift == "白班") ? dayShiftRange : nightShiftRange;
            QStringList times = timeRange.split("-");
            if (times.size() < 2) continue;
            QTime startTime = QTime::fromString(times[0].trimmed(), "H:mm");
            QTime endTime = QTime::fromString(times[1].trimmed(), "H:mm");
            if (!startTime.isValid() || !endTime.isValid()) continue;
            if (endTime > currentTime) continue;
            int lastCol = -1;
            for (int c = 6; c < timeEndEx; ++c) {
                if (c == 22) continue;
                if (header->getFirstLevelIndex(c) == fl && c > lastCol) lastCol = c;
            }
            if (lastCol < 0) continue;
            if (!bestEndTime.isValid() || endTime > bestEndTime) {
                bestEndTime = endTime;
                bestFallbackCol = lastCol;
            }
        }
        bestCol = bestFallbackCol;
    }
    return bestCol;
}

/**
 * @brief 从总成指示表实际行同步四节实际便次到统计表（启动时调用）
 * 加载到当前时间：先确定当前时间对应列，各节便次用该列或往前有数据的列；便次为累计值（第二节=230列和，不减去第一节）
 */
void tcpClient::syncStatisticsFromAssemblyIndicator()
{
    // 实际便次按「一条 PLC 搬运指令 +1」累计，并写入 statistics_info。
    // 不再从总成指示表实际行汇总覆盖，否则会冲掉数据库中的真实分节统计。
    updateStatisticsTableDisplay();
}

/**
 * @brief 加班时间列最后一列所有计划行的和（无加班列返回0）
 */
int tcpClient::getPlanSumForOvertimeLastColumn() const
{
    if (!assemblyIndicatorTable) return 0;
    int colCount = assemblyIndicatorTable->columnCount();
    if (colCount <= 40) return 0;
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
    if (!header) return 0;
    const int totalIdx = colCount - 1;
    int lastOtCol = -1;
    for (int c = 39; c < totalIdx; ++c) {
        if (header->getFirstLevelIndex(c) >= 9) {
            lastOtCol = c;
        }
    }
    if (lastOtCol < 0) return 0;
    int sum = 0;
    int rowCount = assemblyIndicatorTable->rowCount();
    for (int row = 1; row < rowCount; row += 3) {
        QTableWidgetItem* item = assemblyIndicatorTable->item(row, lastOtCol);
        if (item) {
            bool ok = false;
            int v = item->text().trimmed().toInt(&ok);
            if (ok) sum += v;
        }
    }
    return sum;
}

/**
 * @brief 根据总成指示表时间列索引返回便次节
 * 列布局：6-13=第一节，14-21=第二节，22=吃饭/休息列，23-30=第三节，31-38=第四节，39+且一级表头>=9=加班
 * 段间休息时段：getColumnForCurrentTime 会回退到前一时段最后一列，从而计入前一节
 * @return 1=第一节, 2=第二节, 3=第三节, 4=第四节, 0=吃饭, 5=加班, -1=无效列
 */
int tcpClient::getSectionFromTimeColumn(int colIndex) const
{
    if (!assemblyIndicatorTable || colIndex < 6) return -1;
    if (colIndex == 22) return 0; // 吃饭列
    if (colIndex >= 6 && colIndex <= 13) return 1;   // 第一节（对应120列所在时间段）
    if (colIndex >= 14 && colIndex <= 21) return 2;  // 第二节（对应230列）
    if (colIndex >= 23 && colIndex <= 30) return 3;  // 第三节（对应350列）
    if (colIndex >= 31 && colIndex <= 38) return 4;   // 第四节（对应460列）
    if (colIndex >= 39) {
        const int totalIdx = assemblyIndicatorTable->columnCount() - 1;
        if (colIndex >= totalIdx) {
            return -1;
        }
        TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(assemblyIndicatorTable->horizontalHeader());
        if (header && header->getFirstLevelIndex(colIndex) >= 9) {
            return 5;
        }
    }
    return -1;
}

/**
 * @brief 当前时间是否已到达统计表某行对应时段（未到则显示空）
 * 行0=第一节(7:30起), 1=第二节(9:40起), 2=吃饭(始终显示), 3=第三节(12:15起), 4=第四节(14:25/00:15起), 5=加班(有加班列时显示)
 */
bool tcpClient::hasReachedStatisticsRow(int rowIndex)
{
    if (m_currentDisplayShift == "previous") return true; // 查看前班次时显示全部（班次已结束）
    QTime t = QTime::currentTime();
    QString shift = getCurrentShift();
    const auto range = actualTimeRange(rowIndex, shift);
    if (range.first.isValid() && range.second.isValid()) {
        if (isTimeInRange(t, range.first, range.second)) return true;
        return range.first < range.second ? t >= range.second : (t >= range.second && t < range.first);
    }
    switch (rowIndex) {
    case 0: // 第一节：7:30(白) / 17:15(夜)
        return (shift == "白班" && t >= QTime(7, 30)) || (shift == "夜班" && (t >= QTime(17, 15) || t < QTime(3, 0)));
    case 1: // 第二节：9:40(白) / 19:25(夜)
        return (shift == "白班" && t >= QTime(9, 40)) || (shift == "夜班" && (t >= QTime(19, 25) || t < QTime(3, 0)));
    case 2: // 吃饭：始终显示
        return true;
    case 3: // 第三节：12:15(白) / 22:00(夜)
        return (shift == "白班" && t >= QTime(12, 15)) || (shift == "夜班" && (t >= QTime(22, 0) || t <= QTime(0, 0)));
    case 4: // 第四节：14:25(白) / 00:15(夜)
        return (shift == "白班" && t >= QTime(14, 25)) || (shift == "夜班" && t >= QTime(0, 15) && t < QTime(3, 0));
    case 5: // 加班：已选择加班时间时显示
        return m_overtimeHours > 0;
    default:
        return false;
    }
}

/**
 * @brief 刷新统计表格所有单元格（第一列为便次名 | 计划便次 | 实际便次 | 差异）
 * 计划便次按各节时间分钟数/12四舍五入；实际仍按各便次独立值显示。
 */
void tcpClient::updateStatisticsTableDisplay()
{
    if (!statisticsTableWidget || statisticsTableWidget->rowCount() < 6) return;
    // 第一列只显示便次名称（无总数便次行）
    const QStringList rowNames = QStringList() << "第一节便次" << "第二节便次" << "吃饭时间" << "第三节便次" << "第四节便次" << "加班时间";
    for (int r = 0; r < 6; ++r) {
        if (QTableWidgetItem* item = statisticsTableWidget->item(r, 0))
            item->setText(rowNames[r]);
    }
    // 计划便次列直接使用可编辑、持久化的统计值，不再从总成指示表时间计算。
    const int planSeg1 = m_plannedCount;
    const int planSeg2 = m_plannedSection2Count;
    const int planSeg3 = m_delayedCount;
    const int planSeg4 = m_section4Count;
    const int planOvertime = m_plannedOvertimeCount;
    int mealActual = (m_currentDisplayShift == "current") ? m_mealActualCount : m_displayedMealActualCount;
    int overtimeActual = (m_currentDisplayShift == "current") ? m_overtimeActualCount : m_displayedOvertimeActualCount;
    int s1 = (m_currentDisplayShift == "current") ? m_section1ActualCount : m_displayedSection1ActualCount;
    int s2 = (m_currentDisplayShift == "current") ? m_section2ActualCount : m_displayedSection2ActualCount;
    int s3 = (m_currentDisplayShift == "current") ? m_section3ActualCount : m_displayedSection3ActualCount;
    int s4 = (m_currentDisplayShift == "current") ? m_section4ActualCount : m_displayedSection4ActualCount;
    auto setPlan = [this](int row, const QString& text) {
        if (statisticsTableWidget->item(row, 1)) statisticsTableWidget->item(row, 1)->setText(text);
    };
    auto setActualIfReached = [this](int row, const QString& text) {
        if (statisticsTableWidget->item(row, 2))
            statisticsTableWidget->item(row, 2)->setText(hasReachedStatisticsRow(row) ? text : "");
    };
    auto setDiffIfReached = [this](int row, const QString& text) {
        if (statisticsTableWidget->item(row, 3))
            statisticsTableWidget->item(row, 3)->setText(hasReachedStatisticsRow(row) ? text : "");
    };
    auto planText = [](int value) { return value == 0 ? QString() : QString::number(value); };
    setPlan(0, planText(planSeg1));
    setPlan(1, planText(planSeg2));
    setPlan(2, planText(m_plannedMealCount));
    setPlan(3, planText(planSeg3));
    setPlan(4, planText(planSeg4));
    setPlan(5, planText(planOvertime));
    m_planTotal = planSeg1;
    // 实际便次列（第2列）：未到时间不显示；按各便次独立值显示
    setActualIfReached(0, QString::number(s1));
    setActualIfReached(1, QString::number(s2));
    setActualIfReached(2, QString::number(mealActual));
    setActualIfReached(3, QString::number(s3));
    setActualIfReached(4, QString::number(s4));
    setActualIfReached(5, planOvertime > 0 ? QString::number(overtimeActual) : "");
    // 差异列（第3列）：未到时间不显示
    setDiffIfReached(0, QString::number(s1 - planSeg1));
    setDiffIfReached(1, QString::number(s2 - planSeg2));
    setDiffIfReached(2, m_plannedMealCount == 0 ? QString() : QString::number(mealActual - m_plannedMealCount));
    setDiffIfReached(3, QString::number(s3 - planSeg3));
    setDiffIfReached(4, QString::number(s4 - planSeg4));
    setDiffIfReached(5, planOvertime == 0 ? QString() : QString::number(overtimeActual - planOvertime));
}

/**
 * @brief 获取所有绑定的车型名称列表
 */
QStringList tcpClient::getVehicleModelList()
{
    QStringList modelList;
    
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，无法获取车型列表";
        return modelList;
    }
    
    QSqlQuery query("SELECT DISTINCT model_name FROM model_bindings ORDER BY model_name");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询车型列表失败:" << query.lastError().text();
        return modelList;
    }
    
    while (query.next()) {
        QString modelName = query.value(0).toString().trimmed();
        if (!modelName.isEmpty()) {
            modelList.append(modelName);
        }
    }
    
    return modelList;
}

/**
 * @brief 滑槽标签双击处理
 * @param label 被双击的标签
 * @param isRealTray 是否为实滑槽
 * @param slotIndex 槽位索引（0-20）
 */
void tcpClient::onTraySlotLabelDoubleClicked(QLabel* label, bool isRealTray, int slotIndex)
{
    if (!label || slotIndex < 0 || slotIndex >= 21) {
        return;
    }
    
    // 获取当前显示的车型名称
    QString currentModel = label->text().trimmed();
    
    // 获取所有绑定的车型列表
    QStringList modelList = getVehicleModelList();
    
    // 创建对话框
    QDialog dialog(this);
    dialog.setWindowTitle(isRealTray ? QString("编辑实滑槽槽位%1").arg(slotIndex + 1) : QString("编辑空滑槽槽位%1").arg(slotIndex + 1));
    dialog.setMinimumWidth(300);
    
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    
    // 添加说明标签
    QLabel* infoLabel = new QLabel("请选择车型或清空:", &dialog);
    layout->addWidget(infoLabel);
    
    // 创建下拉框
    QComboBox* comboBox = new QComboBox(&dialog);
    comboBox->setEditable(false);
    
    // 添加"清空"选项
    comboBox->addItem("（清空）", "");
    
    // 添加所有车型
    for (const QString& model : modelList) {
        comboBox->addItem(model, model);
    }
    
    // 设置当前选中的车型
    int currentIndex = 0; // 默认选中"清空"
    if (!currentModel.isEmpty()) {
        int foundIndex = comboBox->findData(currentModel);
        if (foundIndex >= 0) {
            currentIndex = foundIndex;
        } else {
            // 如果当前车型不在列表中，也添加到下拉框
            comboBox->addItem(currentModel, currentModel);
            currentIndex = comboBox->count() - 1;
        }
    }
    comboBox->setCurrentIndex(currentIndex);
    
    layout->addWidget(comboBox);
    
    // 添加按钮
    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);
    
    // 显示对话框
    if (dialog.exec() == QDialog::Accepted) {
        QString selectedModel = comboBox->currentData().toString();
        
        // 更新标签显示
        label->setText(selectedModel);
        
        // 更新数组
        if (isRealTray) {
            if (slotIndex < m_realTraySlots.size()) {
                m_realTraySlots[slotIndex] = selectedModel;
            }
            // 保存到数据库
            saveVisualizationRecords();
            appendToLog(QString("实滑槽槽位%1已更新为：%2").arg(slotIndex + 1).arg(selectedModel.isEmpty() ? "（清空）" : selectedModel), false);
        } else {
            if (slotIndex < m_emptyTraySlots.size()) {
                m_emptyTraySlots[slotIndex] = selectedModel;
            }
            // 保存到数据库
            saveEmptyTrayVisualizationRecords();
            appendToLog(QString("空滑槽槽位%1已更新为：%2").arg(slotIndex + 1).arg(selectedModel.isEmpty() ? "（清空）" : selectedModel), false);
        }
    }
}

// 静态成员变量定义
tcpClient* tcpClient::s_instance = nullptr;

// 日志系统实现

/**
 * @brief 初始化日志系统
 */
void tcpClient::initLogSystem()
{
    // 设置日志目录
    setupLogDirectory();

    // 设置日志文件
    setupLogFile();

    // 清理旧日志文件
    cleanupLogFiles();

    // 安装自定义日志消息处理器
    qInstallMessageHandler(logMessageHandler);

    qDebug() << "日志系统初始化完成，日志目录:" << m_logDirectory;
}

/**
 * @brief 设置日志目录
 */
void tcpClient::setupLogDirectory()
{
    // 获取应用程序目录
    QString appDir = QCoreApplication::applicationDirPath();
    m_logDirectory = appDir + "/log";

    // 创建日志目录（如果不存在）
    QDir dir;
    if (!dir.exists(m_logDirectory)) {
        if (dir.mkpath(m_logDirectory)) {
            qDebug() << "创建日志目录成功:" << m_logDirectory;
        } else {
            qWarning() << "创建日志目录失败:" << m_logDirectory;
            // 如果创建失败，使用临时目录
            m_logDirectory = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/agt_logs";
            if (!dir.exists(m_logDirectory)) {
                dir.mkpath(m_logDirectory);
            }
        }
    }
}

/**
 * @brief 按指定日期打开日志文件（关闭并替换已有文件句柄）
 * @note 不得在此函数内调用 qDebug/qWarning/qInfo，否则从 logMessageHandler 持锁重入会死锁。
 */
void tcpClient::reopenLogFileForDate(const QDate& date)
{
    if (!date.isValid()) {
        return;
    }
    if (m_logFileDate == date && m_logStream && m_logFile && m_logFile->isOpen()) {
        return;
    }

    delete m_logStream;
    m_logStream = nullptr;
    if (m_logFile) {
        m_logFile->close();
        delete m_logFile;
        m_logFile = nullptr;
    }
    m_logFileDate = QDate();

    const QString dateStr = date.toString("yyyy-MM-dd");
    m_logFileName = QString("agt_client_%1.log").arg(dateStr);
    const QString fullLogPath = m_logDirectory + "/" + m_logFileName;

    m_logFile = new QFile(fullLogPath);
    if (m_logFile->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        m_logStream = new QTextStream(m_logFile);
        const QString header = QString("\n=== AGT滑槽记录表客户端日志 - %1 ===\n")
                                   .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
        *m_logStream << header << Qt::endl;
        m_logStream->flush();
        m_logFileDate = date;
    } else {
        delete m_logFile;
        m_logFile = nullptr;
        // 标记已处理该日期，避免打开失败时每条日志都重复尝试 reopen
        m_logFileDate = date;
    }
}

/**
 * @brief 若系统日期与当前日志文件日期不一致，则切换到新日期的日志文件
 */
void tcpClient::ensureLogFileForCurrentDate()
{
    const QDate today = QDate::currentDate();
    if (m_logFileDate == today) {
        if (m_logStream && m_logFile && m_logFile->isOpen()) {
            return;
        }
        // 当日已尝试过打开（含失败），不再每条日志重试
        return;
    }
    reopenLogFileForDate(today);
}

/**
 * @brief 设置日志文件
 */
void tcpClient::setupLogFile()
{
    reopenLogFileForDate(QDate::currentDate());
    const QString fullLogPath = m_logDirectory + "/" + m_logFileName;
    if (m_logStream) {
        qDebug() << "日志文件创建成功:" << fullLogPath;
    } else {
        qWarning() << "无法创建日志文件:" << fullLogPath;
    }
}

/**
 * @brief 清理旧日志文件
 */
void tcpClient::cleanupLogFiles()
{
    QDir logDir(m_logDirectory);
    if (!logDir.exists()) {
        return;
    }

    // 获取所有日志文件
    QStringList filters;
    filters << "agt_client_*.log";
    QFileInfoList fileList = logDir.entryInfoList(filters, QDir::Files, QDir::Time);

    // 删除7天前的日志文件
    QDateTime cutoffDate = QDateTime::currentDateTime().addDays(-7);
    int deletedCount = 0;

    for (const QFileInfo& fileInfo : fileList) {
        if (fileInfo.lastModified() < cutoffDate) {
            if (QFile::remove(fileInfo.absoluteFilePath())) {
                deletedCount++;
                qDebug() << "删除旧日志文件:" << fileInfo.fileName();
            }
        }
    }

    if (deletedCount > 0) {
        qDebug() << QString("清理完成，删除了 %1 个旧日志文件").arg(deletedCount);
    }
}

/**
 * @brief 日志消息处理器（静态函数）
 */
void tcpClient::logMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    if (!s_instance) {
        return;
    }

    QMutexLocker locker(&s_instance->m_logMutex);

    s_instance->ensureLogFileForCurrentDate();
    if (!s_instance->m_logStream) {
        return;
    }

    // 格式化日志消息
    QString timestamp = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz");
    QString levelStr;
    QString colorCode;

    switch (type) {
    case QtDebugMsg:
        levelStr = "DEBUG";
        colorCode = "";
        break;
    case QtInfoMsg:
        levelStr = "INFO";
        colorCode = "";
        break;
    case QtWarningMsg:
        levelStr = "WARN";
        colorCode = "";
        break;
    case QtCriticalMsg:
        levelStr = "ERROR";
        colorCode = "";
        break;
    case QtFatalMsg:
        levelStr = "FATAL";
        colorCode = "";
        break;
    }

    // 构建完整的日志消息
    QString logMessage = QString("[%1] [%2] %3")
                             .arg(timestamp)
                             .arg(levelStr)
                             .arg(msg);

    // 如果有文件和行号信息，添加到日志中
    if (context.file && context.line > 0) {
        QString fileName = QFileInfo(context.file).fileName();
        logMessage += QString(" (%1:%2)").arg(fileName).arg(context.line);
    }

    // 写入日志文件
    *s_instance->m_logStream << logMessage << Qt::endl;
    s_instance->m_logStream->flush();

// 同时输出到控制台（用于调试）
#ifdef QT_DEBUG
    QTextStream consoleStream(stdout);
    consoleStream << logMessage << Qt::endl;
    #endif
}

// 数据库配置管理函数实现

/**
 * @brief 从配置文件加载数据库配置
 */
void tcpClient::loadDatabaseConfig()
{
    QSettings settings(QCoreApplication::applicationDirPath() + "/config.ini", QSettings::IniFormat);
    
    // 从配置文件读取，如果没有则使用默认值
    m_dbHost = settings.value("Database/Host", "localhost").toString();
    m_dbPort = settings.value("Database/Port", 3306).toInt();
    m_dbName = settings.value("Database/Name", "agt_database").toString();
    m_dbUsername = settings.value("Database/Username", "agt_user1").toString();
    m_dbPassword = settings.value("Database/Password", "root123").toString();
    
    // 更新UI界面显示
    if (ui) {
        ui->lineEditDbHost->setText(m_dbHost);
        ui->lineEditDbPort->setText(QString::number(m_dbPort));
        ui->lineEditDbName->setText(m_dbName);
        ui->lineEditDbUsername->setText(m_dbUsername);
        ui->lineEditDbPassword->setText(m_dbPassword);
    }
    
    qDebug() << "数据库配置已加载:" << m_dbHost << m_dbPort << m_dbName << m_dbUsername;
}

/**
 * @brief 保存数据库配置到配置文件
 */
void tcpClient::saveDatabaseConfig()
{
    // 从UI获取配置
    QString host = ui->lineEditDbHost->text().trimmed();
    QString portStr = ui->lineEditDbPort->text().trimmed();
    QString database = ui->lineEditDbName->text().trimmed();
    QString username = ui->lineEditDbUsername->text().trimmed();
    QString password = ui->lineEditDbPassword->text();
    
    // 验证输入
    if (host.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "主机地址不能为空！");
        return;
    }
    
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QMessageBox::warning(this, "配置错误", "端口号必须是1-65535之间的数字！");
        return;
    }
    
    if (database.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "数据库名称不能为空！");
        return;
    }
    
    if (username.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "用户名不能为空！");
        return;
    }
    
    // 保存到配置文件
    QSettings settings(QCoreApplication::applicationDirPath() + "/config.ini", QSettings::IniFormat);
    settings.setValue("Database/Host", host);
    settings.setValue("Database/Port", port);
    settings.setValue("Database/Name", database);
    settings.setValue("Database/Username", username);
    settings.setValue("Database/Password", password);
    settings.sync();
    
    // 更新成员变量
    m_dbHost = host;
    m_dbPort = port;
    m_dbName = database;
    m_dbUsername = username;
    m_dbPassword = password;
    
    appendToLog(QString("数据库配置已保存: %1@%2:%3/%4").arg(username).arg(host).arg(port).arg(database));
    QMessageBox::information(this, "保存成功", 
                            QString("数据库配置已保存！\n\n"
                                   "配置将在下次启动程序时生效。\n"
                                   "如需立即生效，请重启程序。"));
}

/**
 * @brief 测试数据库连接
 */
bool tcpClient::testDatabaseConnection(const QString &host, int port, const QString &database, 
                                       const QString &username, const QString &password)
{
    // 检查可用的数据库驱动
    QStringList drivers = QSqlDatabase::drivers();
    if (!drivers.contains("QMYSQL")) {
        QMessageBox::critical(this, "驱动错误", "QMYSQL驱动不可用！");
        return false;
    }
    
    // 创建临时连接进行测试
    QString testConnectionName = "test_connection_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    QSqlDatabase testDb = QSqlDatabase::addDatabase("QMYSQL", testConnectionName);
    testDb.setHostName(host);
    testDb.setPort(port);
    testDb.setDatabaseName(database);
    testDb.setUserName(username);
    testDb.setPassword(password);
    
    bool success = testDb.open();
    QString errorMsg = testDb.lastError().text();
    
    // 关闭测试连接
    testDb.close();
    QSqlDatabase::removeDatabase(testConnectionName);
    
    return success;
}

/**
 * @brief 保存数据库配置按钮点击处理
 */
void tcpClient::onSaveDatabaseConfigClicked()
{
    saveDatabaseConfig();
}

/**
 * @brief 测试数据库连接按钮点击处理
 */
void tcpClient::onTestDatabaseConnectionClicked()
{
    // 从UI获取配置
    QString host = ui->lineEditDbHost->text().trimmed();
    QString portStr = ui->lineEditDbPort->text().trimmed();
    QString database = ui->lineEditDbName->text().trimmed();
    QString username = ui->lineEditDbUsername->text().trimmed();
    QString password = ui->lineEditDbPassword->text();
    
    // 验证输入
    if (host.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "主机地址不能为空！");
        return;
    }
    
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QMessageBox::warning(this, "配置错误", "端口号必须是1-65535之间的数字！");
        return;
    }
    
    if (database.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "数据库名称不能为空！");
        return;
    }
    
    if (username.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "用户名不能为空！");
        return;
    }
    
    // 显示测试中提示
    appendToLog(QString("正在测试数据库连接: %1@%2:%3/%4...").arg(username).arg(host).arg(port).arg(database));
    ui->pushButtonTestDbConnection->setEnabled(false);
    ui->pushButtonTestDbConnection->setText("测试中...");
    
    // 测试连接
    bool success = testDatabaseConnection(host, port, database, username, password);
    
    // 恢复按钮状态
    ui->pushButtonTestDbConnection->setEnabled(true);
    ui->pushButtonTestDbConnection->setText("测试连接");
    
    if (success) {
        appendToLog("数据库连接测试成功！", false);
        QMessageBox::information(this, "连接成功", 
                                QString("数据库连接测试成功！\n\n"
                                       "主机: %1\n"
                                       "端口: %2\n"
                                       "数据库: %3\n"
                                       "用户名: %4").arg(host).arg(port).arg(database).arg(username));
    } else {
        appendToLog("数据库连接测试失败！", true);
        QMessageBox::critical(this, "连接失败", 
                             QString("数据库连接测试失败！\n\n"
                                    "请检查:\n"
                                    "1. MySQL服务是否运行\n"
                                    "2. 主机地址、端口是否正确\n"
                                    "3. 数据库名称、用户名、密码是否正确\n"
                                    "4. 防火墙是否允许连接\n"
                                    "5. 用户是否有访问权限"));
    }
}

/**
 * @brief 更新可视化界面
 * @param vehicleName 车型名称
 * @param isRealTray 是否为实托盘
 */
void tcpClient::updateVisualization(const QString &vehicleName, bool isRealTray, int slotIndex)
{
    Q_UNUSED(vehicleName);
    Q_UNUSED(isRealTray);
    Q_UNUSED(slotIndex);
    return; // 路线部品界面已移除，暂不上报/维护滑槽车型

    if (!isRealTray) {
        return; // 目前只处理实托盘
    }
    
    // 如果指定了位置（slotIndex >= 0），直接使用该位置
    if (slotIndex >= 0 && slotIndex <= 2) {
        // 如果是第一次（批次计数为0），先推进3个位置
        if (m_realTrayBatchCount == 0) {
            advanceVisualizationBy3();
        }
        
        // 根据位置索引写入对应的槽位
        if (m_realTraySlots.size() > slotIndex) {
            m_realTraySlots[slotIndex] = vehicleName;
            
            // 更新对应槽的标签显示（标签索引slotIndex+1，跳过入口标签0）
            if (m_realTrayLabels.size() > (slotIndex + 1) && m_realTrayLabels[slotIndex + 1]) {
                m_realTrayLabels[slotIndex + 1]->setText(vehicleName);
            }
            
            // 更新批次计数
            m_realTrayBatchCount = (m_realTrayBatchCount + 1) % 3;
            
            // 保存到数据库
            saveVisualizationRecords();
            
            appendToLog(QString("可视化界面：实滑槽第%1个槽添加车型 %2（来自第%3个字节）")
                       .arg(slotIndex + 1)
                       .arg(vehicleName)
                       .arg(5 + slotIndex), false);
        } else {
            appendToLog(QString("可视化界面：无法添加车型到第%1个槽: %2").arg(slotIndex + 1).arg(vehicleName), true);
        }
        return;
    }
    
    // 如果没有指定位置，使用原来的批次计数逻辑
    // 判断是否是第一次搬入（批次计数为0）
    if (m_realTrayBatchCount == 0) {
        // 第一次搬入：推进3个位置，然后写入位置0
        advanceVisualizationBy3();
        
        // 写入位置0（第一个槽）
        if (m_realTraySlots.size() > 0) {
            m_realTraySlots[0] = vehicleName;
            
            // 更新第一个槽的标签显示（标签索引1，跳过入口标签0）
            if (m_realTrayLabels.size() > 1 && m_realTrayLabels[1]) {
                m_realTrayLabels[1]->setText(vehicleName);
            }
            
            // 批次计数+1
            m_realTrayBatchCount = 1;
            
            // 保存到数据库
            saveVisualizationRecords();
            
            appendToLog(QString("可视化界面：实滑槽第一个槽添加车型 %1（批次第1个）").arg(vehicleName), false);
        } else {
            appendToLog(QString("可视化界面：所有槽位已满，无法添加车型: %1").arg(vehicleName), true);
        }
    } else if (m_realTrayBatchCount == 1) {
        // 第二次搬入：不移动，直接写入位置1
        if (m_realTraySlots.size() > 1) {
            m_realTraySlots[1] = vehicleName;
            
            // 更新第二个槽的标签显示（标签索引2）
            if (m_realTrayLabels.size() > 2 && m_realTrayLabels[2]) {
                m_realTrayLabels[2]->setText(vehicleName);
            }
            
            // 批次计数+1
            m_realTrayBatchCount = 2;
            
            // 保存到数据库
            saveVisualizationRecords();
            
            appendToLog(QString("可视化界面：实滑槽第二个槽添加车型 %1（批次第2个）").arg(vehicleName), false);
        } else {
            appendToLog(QString("可视化界面：无法添加车型到第二个槽: %1").arg(vehicleName), true);
        }
    } else if (m_realTrayBatchCount == 2) {
        // 第三次搬入：不移动，直接写入位置2，然后重置批次计数
        if (m_realTraySlots.size() > 2) {
            m_realTraySlots[2] = vehicleName;
            
            // 更新第三个槽的标签显示（标签索引3）
            if (m_realTrayLabels.size() > 3 && m_realTrayLabels[3]) {
                m_realTrayLabels[3]->setText(vehicleName);
            }
            
            // 批次计数重置为0，准备下一批次
            m_realTrayBatchCount = 0;
            
            // 保存到数据库
            saveVisualizationRecords();
            
            appendToLog(QString("可视化界面：实滑槽第三个槽添加车型 %1（批次第3个，批次完成）").arg(vehicleName), false);
        } else {
            appendToLog(QString("可视化界面：无法添加车型到第三个槽: %1").arg(vehicleName), true);
        }
    }
}

/**
 * @brief 推进可视化显示3个位置
 */
void tcpClient::advanceVisualizationBy3()
{
    return; // 路线部品界面已移除

    // 从右向左推进3个位置，避免覆盖
    // 数组索引0-20对应21个槽位
    
    // 先检查21个槽位是否都满了
    bool allSlotsFull = true;
    for (int i = 0; i < 21 && i < m_realTraySlots.size(); ++i) {
        if (m_realTraySlots[i].isEmpty()) {
            allSlotsFull = false;
            break;
        }
    }
    
    // 先保存当前状态到临时数组，避免覆盖
    QVector<QString> tempSlots = m_realTraySlots;
    
    // 如果21个槽位都满了，先清空最外面3个槽位（索引18、19、20），不写入到出口标签
    if (allSlotsFull) {
        // 记录异常信息：最外面3个槽位（索引18、19、20）对应的列标签是2101、2102、2103
        QStringList columnLabels = {"2101", "2102", "2103"};
        QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
        
        // 记录索引18的异常（列标签2101）
        if (tempSlots.size() > 18 && !tempSlots[18].isEmpty()) {
            insertExceptionRecord(2101, tempSlots[18], "实托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 记录索引19的异常（列标签2102）
        if (tempSlots.size() > 19 && !tempSlots[19].isEmpty()) {
            insertExceptionRecord(2102, tempSlots[19], "实托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 记录索引20的异常（列标签2103）
        if (tempSlots.size() > 20 && !tempSlots[20].isEmpty()) {
            insertExceptionRecord(2103, tempSlots[20], "实托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 清空最外面3个槽位（索引18、19、20），不写入到出口标签
        m_realTraySlots[18] = "";
        m_realTraySlots[19] = "";
        m_realTraySlots[20] = "";
        
        // 确保出口标签保持初始文本，不写入内容
        if (m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
            m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
        }
        
        appendToLog("21个槽位已满，已清空最外面3个槽位（索引18、19、20），开始推进所有槽位，已记录异常信息", false);
    } else {
        // 如果没满，使用原来的逻辑处理最后3个槽位
        // 如果索引20有内容，直接清空，不写入到出口标签
        if (tempSlots.size() > 20 && !tempSlots[20].isEmpty()) {
            // 不写入到出口标签，直接清空
            m_realTraySlots[20] = "";
        }
        
        // 如果索引19有内容，移动到索引20
        if (tempSlots.size() > 19 && !tempSlots[19].isEmpty()) {
            if (m_realTraySlots.size() > 20) {
                m_realTraySlots[20] = tempSlots[19];
                m_realTraySlots[19] = "";
            }
        }
        
        // 如果索引18有内容，移动到索引19
        if (tempSlots.size() > 18 && !tempSlots[18].isEmpty()) {
            if (m_realTraySlots.size() > 19) {
                m_realTraySlots[19] = tempSlots[18];
                m_realTraySlots[18] = "";
            }
        }
    }
    
    // 从右向左推进3个位置（从索引17到索引0）
    // 这样所有槽位都会向下移动3个位置，为新的数据腾出空间
    for (int i = 17; i >= 0; --i) {
        if (i < tempSlots.size() && !tempSlots[i].isEmpty()) {
            // 向右移动3格
            int targetIndex = i + 3;
            if (targetIndex < m_realTraySlots.size()) {
                m_realTraySlots[targetIndex] = tempSlots[i];
                m_realTraySlots[i] = "";
            }
        }
    }
    
    // 更新所有滑槽标签显示（标签索引1-21对应数组索引0-20）
    for (int i = 0; i < 21 && i < m_realTraySlots.size(); ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
            m_realTrayLabels[labelIndex]->setText(m_realTraySlots[i]);
        }
    }
    
    // 清除出口标签（如果索引20为空，确保出口标签保持初始文本）
    if (m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
        if (m_realTraySlots.size() <= 20 || m_realTraySlots[20].isEmpty()) {
            // 索引20为空，确保出口标签保持初始文本
            m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
        } else {
            // 如果满槽清空后，索引20可能被移动过来的数据填充，但不应该写入到出口标签
            // 只有在非满槽情况下，索引20的内容才会写入到出口标签（已在上面处理）
        }
    }
    
    // 保存可视化记录到数据库
    saveVisualizationRecords();
}

/**
 * @brief 推进可视化显示
 */
void tcpClient::advanceVisualization()
{
    return; // 路线部品界面已移除

    // 从右向左推进，避免覆盖
    // 数组索引0是入口，索引1-19是滑槽位置，索引20是出口
    // 从最后一个槽（索引19）开始，依次向右移动到出口（索引20）
    
    // 如果最后一个槽（索引20）有内容，直接清空，不写入到出口标签
    if (m_realTraySlots.size() > 20 && !m_realTraySlots[20].isEmpty()) {
        // 不写入到出口标签，直接清空
        m_realTraySlots[20] = "";
    }
    
    // 从右向左推进（从索引19到索引0）
    for (int i = 19; i >= 0; --i) {
        if (i < m_realTraySlots.size() && !m_realTraySlots[i].isEmpty()) {
            // 向右移动一格
            if (i + 1 < m_realTraySlots.size()) {
                m_realTraySlots[i + 1] = m_realTraySlots[i];
                m_realTraySlots[i] = "";
            }
        }
    }
    
    // 更新所有滑槽标签显示（标签索引1-21对应数组索引0-20）
    for (int i = 0; i < 21 && i < m_realTraySlots.size(); ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
            m_realTrayLabels[labelIndex]->setText(m_realTraySlots[i]);
        }
    }
    
    // 清除出口标签（如果之前有显示）
    if ((m_realTraySlots.size() <= 20 || m_realTraySlots[20].isEmpty()) && 
        m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
        m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
    }
    
    // 保存可视化记录到数据库
    saveVisualizationRecords();
}

/**
 * @brief 保存可视化记录到数据库
 */
void tcpClient::saveVisualizationRecords()
{
    return; // 路线部品界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过保存可视化记录";
        return;
    }
    
    // 检查是否有数据需要保存（先从数组检查，因为数组可能比标签更新得更早）
    // 检查位置0-20（21个槽位）
    bool hasData = false;
    for (int i = 0; i < m_realTraySlots.size() && i < 21; ++i) {
        if (!m_realTraySlots[i].isEmpty()) {
            hasData = true;
            break;
        }
    }
    
    // 如果数组没有数据，再从标签检查（标签索引1-21对应数组索引0-20）
    if (!hasData) {
        for (int i = 1; i <= 21 && i < m_realTrayLabels.size(); ++i) {
            if (m_realTrayLabels[i]) {
                QString labelText = m_realTrayLabels[i]->text().trimmed();
                if (!labelText.isEmpty()) {
                    hasData = true;
                    break;
                }
            }
        }
    }
    
    // 也检查出口标签（标签索引22）
    if (!hasData && m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
        QString exitText = m_realTrayLabels[22]->text().trimmed();
        if (!exitText.isEmpty() && exitText != m_realTrayExitLabelText) {
            hasData = true;
        }
    }
    
    // 如果没有数据，不执行保存操作，避免清空数据库
    if (!hasData) {
        qDebug() << "没有可视化记录需要保存，跳过保存操作";
        return;
    }
    
    QSqlQuery query;
    
    // 尝试开始事务（如果失败，继续执行，不使用事务）
    bool useTransaction = db.transaction();
    if (!useTransaction) {
        QSqlError error = db.lastError();
        QString errorText = error.text();
        if (errorText.isEmpty()) {
            errorText = "未知错误（可能是数据库驱动不支持事务）";
        }
        qDebug() << "开始事务失败，将不使用事务保存: " << errorText << " (类型: " << error.type() << ")";
    }
    
    // 先清空旧记录
    if (!query.exec("DELETE FROM visualization_records")) {
        if (useTransaction) {
            db.rollback();
        }
        appendToLog("清空可视化记录表失败: " + query.lastError().text(), true);
        return;
    }
    
    // 插入当前所有槽位的记录（从标签读取，确保与显示一致）
    // 保存位置1-21（21个槽位，标签索引1-21对应数组索引0-20）
    QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");
    query.prepare("INSERT INTO visualization_records (slot_position, vehicle_name, update_time) VALUES (?, ?, ?)");
    
    int savedCount = 0;
    for (int i = 0; i < 21; ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        QString vehicleName = "";
        
        // 从标签读取数据
        if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
            vehicleName = m_realTrayLabels[labelIndex]->text().trimmed();
        }
        
        // 如果标签为空，也从数组读取（作为备份）
        if (vehicleName.isEmpty() && i < m_realTraySlots.size()) {
            vehicleName = m_realTraySlots[i].trimmed();
        }
        
        if (!vehicleName.isEmpty()) {
            query.addBindValue(i + 1); // 槽位位置（1-21）
            query.addBindValue(vehicleName);
            query.addBindValue(currentTime);
            if (!query.exec()) {
                if (useTransaction) {
                    db.rollback();
                }
                appendToLog(QString("保存可视化记录失败（槽位%1）: %2").arg(i + 1).arg(query.lastError().text()), true);
                return;
            }
            savedCount++;
            // 同步到数组
            if (i < m_realTraySlots.size()) {
                m_realTraySlots[i] = vehicleName;
            }
        }
    }
    
    // 提交事务（如果使用了事务）
    if (useTransaction) {
        if (!db.commit()) {
            appendToLog("提交事务失败: " + db.lastError().text(), true);
            db.rollback();
            return;
        }
    }
    
    qDebug() << "可视化记录已保存到数据库，共保存" << savedCount << "条记录";
    appendToLog(QString("可视化记录已保存到数据库，共保存%1条记录").arg(savedCount), false);
}

/**
 * @brief 从数据库加载可视化记录
 */
void tcpClient::loadVisualizationRecords()
{
    return; // 路线部品界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载可视化记录";
        return;
    }
    
    // 确保数组已初始化
    if (m_realTraySlots.size() != 21) {
        m_realTraySlots.resize(21);
        for (int i = 0; i < 21; ++i) {
            m_realTraySlots[i] = "";
        }
    }
    
    // 先清空当前数组
    for (int i = 0; i < m_realTraySlots.size(); ++i) {
        m_realTraySlots[i] = "";
    }
    
    QSqlQuery query("SELECT slot_position, vehicle_name FROM visualization_records ORDER BY slot_position");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询可视化记录失败:" << query.lastError().text();
        appendToLog(QString("查询可视化记录失败: %1").arg(query.lastError().text()), true);
        return;
    }
    
    int loadedCount = 0;
    while (query.next()) {
        int slotPosition = query.value(0).toInt();
        QString vehicleName = query.value(1).toString();
        
        // 槽位位置是1-21，数组索引是0-20（槽位位置 = 数组索引 + 1）
        if (slotPosition >= 1 && slotPosition <= 21) {
            int arrayIndex = slotPosition - 1;
            if (arrayIndex < m_realTraySlots.size()) {
                m_realTraySlots[arrayIndex] = vehicleName;
                loadedCount++;
                qDebug() << "加载可视化记录: 槽位" << slotPosition << "=" << vehicleName;
            }
        }
    }
    
    qDebug() << "从数据库加载了" << loadedCount << "条可视化记录";
    appendToLog(QString("从数据库加载了%1条可视化记录").arg(loadedCount), false);
    
    // 更新标签显示（确保标签数组已创建）
    qDebug() << "标签数组大小:" << m_realTrayLabels.size();
    if (m_realTrayLabels.size() >= 23) {
        // 更新位置0-20的标签（标签索引1-21对应数组索引0-20）
        for (int i = 0; i < 21 && i < m_realTraySlots.size(); ++i) {
            int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
            if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
                m_realTrayLabels[labelIndex]->setText(m_realTraySlots[i]);
                if (!m_realTraySlots[i].isEmpty()) {
                    qDebug() << "更新标签" << labelIndex << "(槽位" << (i + 1) << ")=" << m_realTraySlots[i];
                }
            }
        }
        
        // 确保出口标签显示初始文本（清空车型），不写入索引20的内容
        if (m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
            m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
        }
    } else {
        qWarning() << "标签数组未完全初始化，大小=" << m_realTrayLabels.size() << "，期望>=23";
        appendToLog(QString("标签数组未完全初始化，大小=%1，期望>=23").arg(m_realTrayLabels.size()), true);
    }
    
    qDebug() << "可视化记录已从数据库加载";
}

/**
 * @brief 保存连接配置到数据库
 * @param configType 配置类型（"plc" 或 "server"）
 * @param ip IP地址
 * @param port 端口号
 */
void tcpClient::saveConnectionConfig(const QString &configType, const QString &ip, int port)
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过保存连接配置";
        return;
    }
    
    QSqlQuery query;
    
    // 先删除该类型的旧配置
    query.prepare("DELETE FROM connection_configs WHERE config_type = ?");
    query.addBindValue(configType);
    if (!query.exec()) {
        appendToLog(QString("删除旧连接配置失败: %1").arg(query.lastError().text()), true);
        return;
    }
    
    // 插入新配置
    QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");
    query.prepare("INSERT INTO connection_configs (config_type, ip_address, port, update_time) VALUES (?, ?, ?, ?)");
    query.addBindValue(configType);
    query.addBindValue(ip);
    query.addBindValue(port);
    query.addBindValue(currentTime);
    
    if (!query.exec()) {
        appendToLog(QString("保存连接配置失败: %1").arg(query.lastError().text()), true);
    } else {
        appendToLog(QString("连接配置已保存: %1 - %2:%3").arg(configType).arg(ip).arg(port), false);
    }
}

/**
 * @brief 从数据库加载连接配置
 */
void tcpClient::loadConnectionConfig()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载连接配置";
        return;
    }
    
    QSqlQuery query("SELECT config_type, ip_address, port FROM connection_configs");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询连接配置失败:" << query.lastError().text();
        return;
    }
    
    while (query.next()) {
        QString configType = query.value(0).toString();
        QString ip = query.value(1).toString();
        int port = query.value(2).toInt();
        
        if (configType == "plc") {
            // 加载PLC连接配置
            if (!ip.isEmpty()) {
                ui->lineEditServerIP->setText(ip);
            }
            if (port > 0) {
                ui->lineEditPort->setText(QString::number(port));
            }
        } else if (configType == "server") {
            // 加载服务端连接配置
            if (!ip.isEmpty() && lineEditServerIP) {
                lineEditServerIP->setText(ip);
            }
            if (port > 0 && lineEditServerPort) {
                lineEditServerPort->setText(QString::number(port));
            }
        } else if (configType == "exception_popup") {
            m_enableExceptionPopup = (port != 0);
            if (checkBoxExceptionPopup) {
                checkBoxExceptionPopup->setChecked(m_enableExceptionPopup);
            }
        } else if (configType == "production_instruction_double_click_edit") {
            m_allowProductionInstructionDoubleClickEdit = (port != 0);
            if (checkBoxProductionInstructionDoubleClickEdit) {
                checkBoxProductionInstructionDoubleClickEdit->setChecked(
                    m_allowProductionInstructionDoubleClickEdit);
            }
        } else if (configType.startsWith(QStringLiteral("area_name_"))) {
            // 生产指示对比页区域名称：area_name_0..3，名称存放在 ip_address 列
            bool idxOk = false;
            const int idx = configType.mid(10).toInt(&idxOk);
            if (idxOk && idx >= 0 && idx < 4 && !ip.trimmed().isEmpty()) {
                m_areaNames[idx] = ip.trimmed();
            }
        }
    }
    applyAreaNamesToUi();    
    qDebug() << "连接配置已从数据库加载";
}

void tcpClient::onExceptionPopupSwitchToggled(bool checked)
{
    m_enableExceptionPopup = checked;
    saveConnectionConfig("exception_popup", checked ? "enabled" : "disabled", checked ? 1 : 0);
    appendToLog(QString("异常弹窗提示已%1").arg(checked ? "开启" : "关闭"), false);
}

void tcpClient::onProductionInstructionDoubleClickEditToggled(bool checked)
{
    m_allowProductionInstructionDoubleClickEdit = checked;
    saveConnectionConfig("production_instruction_double_click_edit",
                         checked ? "enabled" : "disabled",
                         checked ? 1 : 0);
    appendToLog(QStringLiteral("生产指示双击修改车型已%1").arg(checked ? QStringLiteral("开启")
                                                                     : QStringLiteral("关闭")),
                false);
}

/**
 * @brief 把区域名称应用到生产指示对比页标题，并同步设置页输入框
 */
void tcpClient::applyAreaNamesToUi()
{
    for (int i = 0; i < 4; ++i) {
        if (m_areaNameLabels[i]) {
            m_areaNameLabels[i]->setText(m_areaNames[i]);
        }
        if (m_areaNameEdits[i]) {
            m_areaNameEdits[i]->setText(m_areaNames[i]);
        }
    }
}

/**
 * @brief 保存四个区域名称到数据库并立即生效
 */
void tcpClient::onSaveAreaNamesClicked()
{
    QString names[4];
    for (int i = 0; i < 4; ++i) {
        names[i] = m_areaNameEdits[i] ? m_areaNameEdits[i]->text().trimmed() : m_areaNames[i];
        if (names[i].isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("配置错误"), QStringLiteral("区域名称不能为空！"));
            return;
        }
    }
    for (int i = 0; i < 4; ++i) {
        m_areaNames[i] = names[i];
        saveConnectionConfig(QStringLiteral("area_name_%1").arg(i), names[i], 0);
    }
    applyAreaNamesToUi();
    QMessageBox::information(this, QStringLiteral("保存成功"), QStringLiteral("区域名称已保存并生效。"));
}

/**
 * @brief 把输入框恢复为默认名称（需点击“保存名称”后才写入数据库）
 */
void tcpClient::onResetAreaNamesClicked()
{
    const QString defaults[4] = {QStringLiteral("实托盘搬出"), QStringLiteral("空托盘返回"),
                                 QStringLiteral("生产指示发送"), QStringLiteral("车型对比")};
    for (int i = 0; i < 4; ++i) {
        if (m_areaNameEdits[i]) {
            m_areaNameEdits[i]->setText(defaults[i]);
        }
    }
}

/**
 * @brief 保存PLC连接配置按钮点击处理
 */
void tcpClient::onSavePlcConnectionConfigClicked()
{
    QString ip = ui->lineEditServerIP->text().trimmed();
    QString portStr = ui->lineEditPort->text().trimmed();
    
    // 验证输入
    if (ip.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "PLC服务器IP地址不能为空！");
        return;
    }
    
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QMessageBox::warning(this, "配置错误", "端口号必须是1-65535之间的数字！");
        return;
    }
    
    // 保存到数据库
    saveConnectionConfig("plc", ip, port);
    QMessageBox::information(this, "保存成功", QString("PLC连接配置已保存！\n\nIP: %1\n端口: %2").arg(ip).arg(port));
}

/**
 * @brief 保存服务端连接配置按钮点击处理
 */
void tcpClient::onSaveServerConnectionConfigClicked()
{
    if (!lineEditServerIP || !lineEditServerPort) {
        QMessageBox::warning(this, "错误", "服务端连接设置未初始化！");
        return;
    }
    
    QString ip = lineEditServerIP->text().trimmed();
    QString portStr = lineEditServerPort->text().trimmed();
    
    // 验证输入
    if (ip.isEmpty()) {
        QMessageBox::warning(this, "配置错误", "服务端IP地址不能为空！");
        return;
    }
    
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QMessageBox::warning(this, "配置错误", "端口号必须是1-65535之间的数字！");
        return;
    }
    
    // 保存到数据库
    saveConnectionConfig("server", ip, port);
    QMessageBox::information(this, "保存成功", QString("服务端连接配置已保存！\n\nIP: %1\n端口: %2").arg(ip).arg(port));
}

/**
 * @brief 服务端连接按钮点击处理
 */
void tcpClient::onServerConnectClicked()
{
    if (!lineEditServerIP || !lineEditServerPort) {
        QMessageBox::warning(this, "错误", "服务端连接设置未初始化！");
        return;
    }
    
    QString serverIP = lineEditServerIP->text().trimmed();
    QString portStr = lineEditServerPort->text().trimmed();

    qInfo() << "用户尝试连接服务端:" << serverIP << ":" << portStr;

    // 验证IP地址
    if (serverIP.isEmpty()) {
        QString errorMsg = "请输入服务端IP地址";
        QMessageBox::warning(this, "警告", errorMsg);
        qWarning() << errorMsg;
        return;
    }

    // 验证端口号
    bool ok;
    int port = portStr.toInt(&ok);
    if (!ok || port <= 0 || port > 65535) {
        QString errorMsg = "请输入有效的端口号(1-65535)";
        QMessageBox::warning(this, "警告", errorMsg);
        qWarning() << errorMsg << "输入值:" << portStr;
        return;
    }

    // 开始连接
    m_serverManualDisconnect = false; // 用户主动连接，允许后续非手动断开时自动重连
    QString connectMsg = QString("正在连接到服务端 %1:%2...").arg(serverIP).arg(port);
    appendToLog(connectMsg);
    qInfo() << connectMsg;

    m_serverSocket->connectToHost(serverIP, port);
    m_serverConnectionTimer->start();

    pushButtonServerConnect->setEnabled(false);
}

/**
 * @brief 服务端断开按钮点击处理
 */
void tcpClient::onServerDisconnectClicked()
{
    if (m_serverSocket->state() == QAbstractSocket::ConnectedState) {
        m_serverManualDisconnect = true; // 用户手动断开，不再自动重连
        m_serverAutoReconnectTimer->stop();
        m_serverSocket->disconnectFromHost();
        appendToLog("正在断开服务端连接...");
    }
}

/**
 * @brief 服务端Socket连接成功处理
 */
void tcpClient::onServerSocketConnected()
{
    m_serverConnectionTimer->stop();
    m_serverAutoReconnectTimer->stop(); // 连接成功，停止自动重连定时器
    m_isServerConnected = true;
    updateServerConnectionStatus(true);
    recordServerLinkUp();
    loadVisualizationJsonFormat(); // 每次重连重新读取格式开关，改配置后下次重连生效
    loadReportMode();              // 每次重连重新读取上报模式开关

    // 已恢复连接：关闭上一轮通讯异常提示，允许下次独立故障重新提示。
    if (m_serverCommunicationWarningDialog) {
        m_serverCommunicationWarningDialog->close();
        m_serverCommunicationWarningDialog = nullptr;
    }
    
    // 启动心跳定时器并立即发送第一次ping
    m_serverHeartbeatTimer->start();
    onServerHeartbeat();
    
    // 启动可视化数据发送定时器
    // 新连接：清空上次上报内容，保证连上后便次统计与工程组都全量上报一次
    m_lastVisualizationPayload.clear();
    m_lastProjectGroupPayload.clear();
    m_lastVisualizationSentMs = -1;
    m_lastProjectGroupSentMs = -1;
    m_reportClock.restart();
    m_visualizationDataTimer->start();
    if (m_reportOnChange) {
        appendToLog(QStringLiteral("数据上报已启动（本机每5秒检查一次，连上即全量上报，之后仅数据变化时上报，每%1秒兜底全量上报一次）").arg(m_reportRefreshSecs), false);
    } else {
        appendToLog("数据发送定时器已启动（每5秒触发一次，上报便次统计与工程组数据）", false);
    }

    // 立即发送一次便次统计数据
    sendVisualizationDataToServer();
    
    QString successMsg = "服务端连接成功！";
    appendToLog(successMsg, false);
    qInfo() << successMsg << "服务端地址:" << m_serverSocket->peerAddress().toString() << "端口:" << m_serverSocket->peerPort();
}

/**
 * @brief 服务端Socket断开连接处理
 */
void tcpClient::onServerSocketDisconnected()
{
    m_serverConnectionTimer->stop();
    m_isServerConnected = false;
    updateServerConnectionStatus(false);
    
    // 停止心跳定时器
    m_serverHeartbeatTimer->stop();
    m_serverHeartbeatPongTimer->stop();
    m_serverHeartbeatRetryCount = 0;
    
    // 停止数据发送定时器
    m_visualizationDataTimer->stop();
    m_projectGroupDataTimer->stop();
    
    // 清空数据缓冲区
    m_serverDataBuffer.clear();
    
    appendToLog("服务端连接已断开", false);
    // 只统计“曾经连上后又断开”；若 errorOccurred 已先记录同一次断联，这里会自动去重
    recordServerLinkLost(QStringLiteral("对端关闭/连接断开"));
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_serverManualDisconnect && !m_serverAutoReconnectTimer->isActive()) {
        m_serverAutoReconnectTimer->start();
    }
}

/**
 * @brief 服务端Socket错误处理
 * @param error 错误类型
 */
void tcpClient::onServerSocketError(QAbstractSocket::SocketError error)
{
    m_serverConnectionTimer->stop();
    m_isServerConnected = false;
    updateServerConnectionStatus(false);
    
    // 清空数据缓冲区
    m_serverDataBuffer.clear();
    
    QString errorMsg = m_serverSocket->errorString();
    appendToLog(QString("服务端连接错误: %1").arg(errorMsg), true);
    // 已连上后出错 => 断联（带真实原因）；未连上就出错（拒绝/不可达）=> 重连失败
    if (m_serverLinkUp) {
        recordServerLinkLost(errorMsg);
    } else {
        recordServerConnectFail(errorMsg);
    }
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_serverManualDisconnect && !m_serverAutoReconnectTimer->isActive()) {
        m_serverAutoReconnectTimer->start();
    }
}

/**
 * @brief 服务端自动重连处理
 */
void tcpClient::onServerAutoReconnect()
{
    if (m_isServerConnected || m_serverSocket->state() == QAbstractSocket::ConnectedState) {
        m_serverAutoReconnectTimer->stop();
        return;
    }
    if (m_serverSocket->state() == QAbstractSocket::ConnectingState) {
        return;
    }
    if (!lineEditServerIP || !lineEditServerPort) {
        return;
    }
    QString serverIP = lineEditServerIP->text().trimmed();
    QString portStr = lineEditServerPort->text().trimmed();
    bool ok = false;
    int port = portStr.toInt(&ok);
    if (serverIP.isEmpty() || !ok || port <= 0 || port > 65535) {
        return;
    }
    m_serverSocket->connectToHost(serverIP, port);
    m_serverConnectionTimer->start();
    pushButtonServerConnect->setEnabled(false);
}

/**
 * @brief 服务端心跳发送处理（发送ping）
 */
void tcpClient::onServerHeartbeat()
{
    if (!m_serverSocket || m_serverSocket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    QJsonObject pingObj;
    pingObj["action"] = "ping";
    QJsonDocument doc(pingObj);
    QByteArray jsonBytes = doc.toJson(QJsonDocument::Compact);
    qint64 bytesWritten = m_serverSocket->write(jsonBytes);
    if (bytesWritten > 0) {
        qDebug() << "已发送心跳ping到服务端";
        m_serverHeartbeatPongTimer->start(); // 启动pong超时检测
    }
}

/**
 * @brief 服务端心跳应答超时处理（重发3次无应答则弹窗提示）
 */
void tcpClient::onServerHeartbeatPongTimeout()
{
    m_serverHeartbeatRetryCount++;
    appendToLog(QString("服务端心跳超时，第%1次重发").arg(m_serverHeartbeatRetryCount), true);

    if (m_serverHeartbeatRetryCount >= 3) {
        // 重发3次后仍无应答：同一次异常只保留一个非模态提示框，不阻塞主界面也不重复堆叠。
        m_serverHeartbeatRetryCount = 0;
        recordServerHeartbeatTimeout();
        if (!m_serverCommunicationWarningDialog) {
            QMessageBox *warningDialog = new QMessageBox(
                QMessageBox::Warning,
                QStringLiteral("通讯超时"),
                QStringLiteral("与服务端通讯超时，请检查网络连接。\n恢复通讯后此提示将自动关闭。"),
                QMessageBox::Ok,
                this);
            warningDialog->setAttribute(Qt::WA_DeleteOnClose);
            warningDialog->setModal(false);
            m_serverCommunicationWarningDialog = warningDialog;
            warningDialog->show();
        } else {
            appendToLog(QStringLiteral("服务端通讯超时提示已显示，本次不重复弹窗"), false);
        }
        return;
    }

    // 立即重发ping
    if (m_serverSocket && m_serverSocket->state() == QAbstractSocket::ConnectedState) {
        QJsonObject pingObj;
        pingObj["action"] = "ping";
        QJsonDocument doc(pingObj);
        QByteArray jsonBytes = doc.toJson(QJsonDocument::Compact);
        if (m_serverSocket->write(jsonBytes) > 0) {
            m_serverHeartbeatPongTimer->start();
        }
    }
}

/**
 * @brief 服务端Socket数据可读处理
 */
void tcpClient::onServerSocketReadyRead()
{
    // 读取新数据并追加到缓冲区
    QByteArray newData = m_serverSocket->readAll();
    m_serverDataBuffer.append(newData);
    
    appendToLog(QString("收到服务端数据: %1 字节（缓冲区总大小: %2 字节）").arg(newData.size()).arg(m_serverDataBuffer.size()), false);
    qDebug() << "服务端新数据:" << newData.size() << "字节";
    
    // 尝试从缓冲区中提取完整的JSON对象并处理
    while (true) {
        // 如果缓冲区为空，退出循环
        if (m_serverDataBuffer.isEmpty()) {
            break;
        }
        
        // 查找第一个完整的JSON对象（通过大括号匹配）
        int jsonEndPos = findCompleteJsonObject(m_serverDataBuffer);
        
        if (jsonEndPos > 0) {
            // 找到了完整的JSON对象
            QByteArray completeJson = m_serverDataBuffer.left(jsonEndPos);
            m_serverDataBuffer.remove(0, jsonEndPos);
            
            qDebug() << "提取到完整JSON对象，大小:" << completeJson.size() << "字节，剩余缓冲区:" << m_serverDataBuffer.size() << "字节";

            // P1：投递工作线程清洗/拆包，主线程串行执行业务
            if (m_dataProcessWorker) {
                QMetaObject::invokeMethod(m_dataProcessWorker, "submitJsonPacket", Qt::QueuedConnection,
                                          Q_ARG(QByteArray, completeJson),
                                          Q_ARG(bool, true));
            } else {
                processServerJsonData(completeJson);
            }
        } else {
            // 没有找到完整的JSON对象，等待更多数据
            // 只有当缓冲区不为空时才输出日志（避免处理完所有数据后输出误导性日志）
            if (!m_serverDataBuffer.isEmpty()) {
                qDebug() << "JSON数据不完整，等待更多数据。当前缓冲区大小:" << m_serverDataBuffer.size() << "字节";
            }
            break;
        }
    }
}

/**
 * @brief 服务端连接超时处理
 */
void tcpClient::onServerConnectionTimeout()
{
    m_serverSocket->abort();
    appendToLog("服务端连接超时", true);
    updateServerConnectionStatus(false);
    recordServerConnectFail(QStringLiteral("连接超时"));
    
    // 仅当非用户手动断开时启动自动重连定时器
    if (!m_serverManualDisconnect && !m_serverAutoReconnectTimer->isActive()) {
        m_serverAutoReconnectTimer->start();
    }
}

/**
 * @brief 更新服务端连接状态显示
 * @param connected 连接状态
 */
void tcpClient::updateServerConnectionStatus(bool connected)
{
    if (!labelServerConnectionStatus || !pushButtonServerConnect || !pushButtonServerDisconnect) {
        return;
    }
    
    if (connected) {
        labelServerConnectionStatus->setText("已连接");
        pushButtonServerConnect->setEnabled(false);
        pushButtonServerDisconnect->setEnabled(true);
        if (lineEditServerIP) lineEditServerIP->setEnabled(false);
        if (lineEditServerPort) lineEditServerPort->setEnabled(false);
    } else {
        labelServerConnectionStatus->setText("未连接");
        pushButtonServerConnect->setEnabled(true);
        pushButtonServerDisconnect->setEnabled(false);
        if (lineEditServerIP) lineEditServerIP->setEnabled(true);
        if (lineEditServerPort) lineEditServerPort->setEnabled(true);
    }
    
    // 更新右下角状态标签
    if (m_labelServerStatus) {
        if (connected) {
            m_labelServerStatus->setText("服务端: 已连接");
            m_labelServerStatus->setStyleSheet("QLabel { color: green; font-weight: bold; }");
        } else {
            m_labelServerStatus->setText("服务端: 未连接");
            m_labelServerStatus->setStyleSheet("QLabel { color: red; font-weight: bold; }");
        }
    }
}

/**
 * @brief 处理单个JSON对象
 * @param jsonString JSON字符串
 * @param saveToTable 是否保存并显示到数据表格（默认true）
 * @return 是否处理成功
 */
bool tcpClient::processSingleJsonObject(const QString &jsonString, bool saveToTable)
{
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(jsonString.toUtf8(), &error);
    
    if (error.error != QJsonParseError::NoError) {
        appendToLog(QString("JSON解析错误: %1, 错误位置: %2").arg(error.errorString()).arg(error.offset), true);
        return false;
    }
    
    if (!doc.isObject()) {
        appendToLog("JSON数据格式错误: 不是对象", true);
        return false;
    }
    
    QJsonObject obj = doc.object();
    
    // 检查是否是心跳应答（pong）
    QString message = obj.value("message").toString();
    bool success = obj.value("success").toBool(false);
    if (message == "pong" && success) {
        markServerHeartbeatAlive();
        qDebug() << "收到服务端心跳pong应答";
        return true;
    }

    // 服务端对ping的应答有三种：pong、总装计划(assembly_plan)、零件数据(vehicle_parts)。
    // 有待下发的计划/零件数据时服务端会用它们代替pong，因此收到这两类数据同样视为一次心跳完成，随后继续按原逻辑处理数据。
    {
        const QString replyAction = obj.value("action").toString();
        const QString replyType = obj.value("type").toString();
        const QString replyTable = obj.value("table").toString();
        const bool isPlanReply = (replyAction == "show" && replyType == "assembly_plan");
        const bool isPartsReply = (replyAction == "insert" && replyTable == "vehicle_parts" && replyType == "vehicleparts");
        if (isPlanReply || isPartsReply) {
            markServerHeartbeatAlive();
            qDebug() << "收到服务端" << (isPlanReply ? "总装计划" : "零件数据") << "应答，视为心跳完成";
        }
    }
    
    // 检查是否是生产数据上报（production_data类型）
    QString action = obj.value("action").toString();
    QString table = obj.value("table").toString();
    QString type = obj.value("type").toString();
    
    if (action == "insert" && table == "production_data" && type == "productionplan") {
        // 处理生产数据上报
        return processProductionDataJson(obj, saveToTable);
    }

    if (action == "insert" && table == "vehicle_parts" && type == "vehicleparts") {
        return processVehiclePartsJson(obj);
    }

    if (action == "show" && type == "assembly_plan") {
        return processAssemblyPlanJson(obj);
    }
    
    QString instructionType = obj.value("instructionType").toString();
    
    // 只处理"AGT滑槽指令"
    if (instructionType != "AGT滑槽指令") {
        appendToLog(QString("忽略非AGT滑槽指令: %1").arg(instructionType), false);
        return false;
    }
    
    QString status = obj.value("status").toString();
    QString modelName = obj.value("modelName").toString();
    QString modelCode = obj.value("modelCode").toString();
    int slotNumber = obj.value("slotNumber").toInt();
    QString timestamp = obj.value("timestamp").toString();
    
    // 映射为实际滑槽号：1->2001, 2->2002, 3->2003, 4->2103, 5->2102, 6->2101
    int actualSlotNumber = mapSlotNumberToActualSlot(slotNumber);
    
    appendToLog(QString("收到AGT滑槽指令: 状态=%1, 车型=%2, 车型代码=%3, 槽位=%4 (实际滑槽号=%5)")
                .arg(status).arg(modelName).arg(modelCode).arg(slotNumber).arg(actualSlotNumber), false);
    
    // 获取当前时间（如果timestamp为空，使用当前时间）
    QString currentTime = timestamp;
    if (currentTime.isEmpty()) {
        currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
    }
    
    // 确定数量（空托盘的数量为0）
    int count = 0;
    if (status == "实托盘搬入" || status == "实托盘搬出") {
        // 实托盘需要从车型绑定表中获取数量
        for (int row = 0; row < ui->tableWidgetVehicleBinding->rowCount(); ++row) {
            QTableWidgetItem* codeItem = ui->tableWidgetVehicleBinding->item(row, 2); // 车型代码列
            if (codeItem && codeItem->text() == modelCode) {
                QTableWidgetItem* countItem = ui->tableWidgetVehicleBinding->item(row, 4); // 数量列
                if (countItem) {
                    count = countItem->text().toInt();
                    break;
                }
            }
        }
    }
    
    // 给数据表格添加记录（只有当saveToTable为true时才添加）
    if (saveToTable && !modelName.isEmpty() && !modelCode.isEmpty()) {
        // 数据始终写库（筛选只影响数据表格展示）
        insertDataRecord(actualSlotNumber, status, modelName, modelCode, count, currentTime);

        // 数据表格：命中当前筛选条件才插入（筛选时表格由 SQL 重建，实时行需手动校验）
        if (matchesActiveTableFilter(actualSlotNumber, status, modelCode, modelName, count, currentTime)) {
            // 插入到第一行（最新记录在上）
            ui->tableWidget->insertRow(0);

            // 滑槽号（使用映射后的实际滑槽号）
            QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(actualSlotNumber));
            item0->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 0, item0);

            // 状态
            QTableWidgetItem* item1 = new QTableWidgetItem(status);
            item1->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 1, item1);

            // 车型代码
            QTableWidgetItem* item2 = new QTableWidgetItem(modelCode);
            item2->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 2, item2);

            // 车型名称
            QTableWidgetItem* item3 = new QTableWidgetItem(modelName);
            item3->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 3, item3);

            // 数量
            QTableWidgetItem* item4 = new QTableWidgetItem(QString::number(count));
            item4->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 4, item4);

            // 时间
            QTableWidgetItem* item5 = new QTableWidgetItem(currentTime);
            item5->setTextAlignment(Qt::AlignCenter);
            ui->tableWidget->setItem(0, 5, item5);
        }

        appendToLog(QString("滑槽指令数据已添加到表格 - %1, 车型: %2").arg(status).arg(modelName), false);
        
        // 如果工程组页面可见且显示当前班次，更新工程组统计表格
        if (ui->stackedWidget->currentWidget() == projectGroupPage && m_projectGroupDisplayShift == "current") {
            updateProjectGroupStatistics();
        }
    }
    
    // 根据状态处理可视化界面
    if (status == "实托盘搬入") {
        handleRealTrayIn(modelName, slotNumber);
    } else if (status == "空托盘搬出") {
        handleEmptyTrayOut(modelName, slotNumber);
    } else {
        appendToLog(QString("未处理的状态: %1").arg(status), false);
    }
    
    return true;
}

/**
 * @brief 处理服务端下发的车型绑定整包（vehicle_parts / vehicleparts）
 * 全量替换：写入 databody 中全部记录，不在包内的旧记录删除
 */
bool tcpClient::processVehiclePartsJson(const QJsonObject &obj)
{
    const QJsonArray databody = obj.value("databody").toArray();
    if (databody.isEmpty()) {
        appendToLog("车型绑定数据 databody 为空", true);
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog("数据库未打开，无法同步车型绑定", true);
        return false;
    }

    bool useTransaction = false;
    if (QSqlDriver *driver = db.driver()) {
        if (driver->hasFeature(QSqlDriver::Transactions)) {
            useTransaction = db.transaction();
            if (!useTransaction) {
                QString err = db.lastError().text();
                if (err.isEmpty()) {
                    err = QStringLiteral("驱动未返回详细原因，将不使用事务继续同步");
                }
                qDebug() << "车型绑定同步：开启事务失败，将不使用事务:" << err;
            }
        } else {
            qDebug() << "车型绑定同步：数据库驱动不支持事务，将直接执行";
        }
    }

    QSqlQuery delQuery(db);
    QMap<QString, int> preservedPalletCounts;
    {
        QSqlQuery preserveQuery(db);
        if (preserveQuery.exec(QStringLiteral(
                "SELECT model_code, current_pallet_count FROM model_bindings"))) {
            while (preserveQuery.next()) {
                const QString code = preserveQuery.value(0).toString();
                const int palletCount = preserveQuery.value(1).toInt();
                preservedPalletCounts[code] = palletCount;
            }
        }
    }
    if (!delQuery.exec(QStringLiteral("DELETE FROM model_bindings"))) {
        if (useTransaction) {
            db.rollback();
        }
        appendToLog(QString("清空车型绑定失败: %1").arg(delQuery.lastError().text()), true);
        return false;
    }

    QSqlQuery insQuery(db);
    insQuery.prepare(QStringLiteral(
        "INSERT INTO model_bindings (assembly_number, model_code, model_name, count, current_pallet_count) "
        "VALUES (?, ?, ?, ?, ?)"));

    int inserted = 0;
    for (const QJsonValue &val : databody) {
        if (!val.isObject()) {
            continue;
        }
        const QJsonObject item = val.toObject();
        const QString vehicleCode = item.value(QStringLiteral("vehicle_code")).toString().trimmed();
        const QString vehicleName = item.value(QStringLiteral("vehicle_name")).toString().trimmed();
        const QString partName = item.value(QStringLiteral("part_name")).toString().trimmed();
        const int storageQty = item.value(QStringLiteral("storage_quantity")).toInt(0);
        const QString assemblyNumber = ProductionInstructionColumn::parseAssemblyIdFromJsonObject(item);

        if (vehicleCode.isEmpty()) {
            qWarning() << "跳过无效车型绑定项: vehicle_code 为空";
            continue;
        }

        const QString modelName = vehicleName + partName;
        const int currentPalletCount = preservedPalletCounts.value(vehicleCode, 0);

        insQuery.addBindValue(assemblyNumber);
        insQuery.addBindValue(vehicleCode);
        insQuery.addBindValue(modelName);
        insQuery.addBindValue(storageQty);
        insQuery.addBindValue(currentPalletCount);
        if (!insQuery.exec()) {
            if (useTransaction) {
                db.rollback();
            }
            appendToLog(QString("写入车型绑定失败（代码=%1，名称=%2）: %3")
                            .arg(vehicleCode, modelName, insQuery.lastError().text()),
                        true);
            return false;
        }
        ++inserted;
    }

    if (inserted == 0) {
        if (useTransaction) {
            db.rollback();
        }
        appendToLog("车型绑定数据无有效记录，已取消同步", true);
        return false;
    }

    if (useTransaction) {
        if (!db.commit()) {
            db.rollback();
            appendToLog(QString("提交车型绑定事务失败: %1").arg(db.lastError().text()), true);
            return false;
        }
    }

    if (ui && ui->tableWidgetVehicleBinding) {
        ui->tableWidgetVehicleBinding->setUpdatesEnabled(false);
    }
    loadModelBindingsFromDb();
    if (ui && ui->tableWidgetVehicleBinding) {
        ui->tableWidgetVehicleBinding->setUpdatesEnabled(true);
    }
    updateProjectGroupStatistics();

    const QString ts = obj.value(QStringLiteral("timestamp")).toString();
    if (ts.isEmpty()) {
        appendToLog(QString("已同步服务端车型绑定，共 %1 条").arg(inserted), false);
    } else {
        appendToLog(QString("已同步服务端车型绑定（%1），共 %2 条").arg(ts).arg(inserted), false);
    }
    return true;
}

/**
 * @brief 处理服务端 assembly_plan（更新当前托数；plan_qty 较当前托数增加时才写入生产指示）
 * action=show, type=assembly_plan
 */
void tcpClient::loadAssemblyPlanCountersFromDb()
{
    m_assemblyPlanLastPlanQtyByLine.clear();
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("数据库未打开，无法恢复 assembly_plan 累计托数"), true);
        return;
    }

    QSqlQuery query(db);
    if (!query.exec(QStringLiteral(
            "SELECT plan_key, plan_qty FROM assembly_plan_counters"))) {
        appendToLog(QStringLiteral("恢复 assembly_plan 累计托数失败: %1")
                        .arg(query.lastError().text()), true);
        return;
    }

    int loaded = 0;
    while (query.next()) {
        const QString key = query.value(0).toString();
        if (key.isEmpty()) {
            continue;
        }
        m_assemblyPlanLastPlanQtyByLine.insert(key, qMax(0, query.value(1).toInt()));
        ++loaded;
    }
    appendToLog(QStringLiteral("已从数据库恢复 assembly_plan 累计托数 %1 条").arg(loaded), false);
}

bool tcpClient::saveAssemblyPlanCounter(const QString &key, const QString &vehicleCode,
                                        const QString &vehiclePartName,
                                        const QString &productionLine, int planQty)
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen() || key.isEmpty() || vehiclePartName.isEmpty()) {
        return false;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT INTO assembly_plan_counters "
        "(plan_key, vehicle_code, vehicle_part_name, production_line, plan_qty, update_time) "
        "VALUES (?, ?, ?, ?, ?, NOW()) "
        "ON DUPLICATE KEY UPDATE vehicle_code=VALUES(vehicle_code), "
        "vehicle_part_name=VALUES(vehicle_part_name), production_line=VALUES(production_line), "
        "plan_qty=VALUES(plan_qty), update_time=NOW()"));
    query.addBindValue(key);
    query.addBindValue(vehicleCode.isEmpty() ? QVariant() : QVariant(vehicleCode));
    query.addBindValue(vehiclePartName);
    query.addBindValue(productionLine);
    query.addBindValue(qMax(0, planQty));
    if (!query.exec()) {
        appendToLog(QStringLiteral("保存 assembly_plan 累计托数失败（键=%1，数量=%2）: %3")
                        .arg(key).arg(planQty).arg(query.lastError().text()), true);
        return false;
    }
    return true;
}

bool tcpClient::processAssemblyPlanJson(const QJsonObject &obj)
{
    const QJsonArray data = obj.value(QStringLiteral("data")).toArray();
    if (data.isEmpty()) {
        appendToLog(QStringLiteral("assembly_plan 数据 data 为空"), true);
        return false;
    }

    QSqlDatabase db = QSqlDatabase::database();

    auto assemblyPlanLineCountKey = [](const QString &vehicleCode, const QString &vehiclePartName,
                                       const QString &productionLine) -> QString {
        const QString baseKey = vehicleCode.isEmpty() ? vehiclePartName : vehicleCode;
        return baseKey + QChar('|') + productionLine.trimmed();
    };

    struct AssemblyPlanUpdate {
        QString vehiclePartName;
        QString vehicleCode;
        QString assemblyId;
        int planQty = 0;
        QString productionLine;
    };

    QVector<AssemblyPlanUpdate> updates;
    updates.reserve(data.size());
    int skipped = 0;
    for (const QJsonValue &val : data) {
        if (!val.isObject()) {
            ++skipped;
            continue;
        }

        const QJsonObject item = val.toObject();
        const QString vehiclePartName = item.value(QStringLiteral("vehicle_part_name")).toString().trimmed();
        const QString vehicleCode = item.value(QStringLiteral("vehicle_code")).toString().trimmed();
        const QString assemblyId = ProductionInstructionColumn::parseAssemblyIdFromJsonObject(item);
        const int planQty = item.value(QStringLiteral("plan_qty")).toInt(0);
        const QString productionLine =
            ProductionInstructionColumn::formatProductionLineFromJson(item.value(QStringLiteral("line")));

        if (vehiclePartName.isEmpty()) {
            qWarning() << "跳过 assembly_plan 项: vehicle_part_name 为空";
            ++skipped;
            continue;
        }

        AssemblyPlanUpdate updateEntry;
        updateEntry.vehiclePartName = vehiclePartName;
        updateEntry.vehicleCode = vehicleCode;
        updateEntry.assemblyId = assemblyId;
        updateEntry.planQty = planQty;
        updateEntry.productionLine = productionLine;
        updates.append(updateEntry);
    }

    if (updates.isEmpty()) {
        appendToLog(QStringLiteral("assembly_plan 无有效记录，已跳过"), true);
        return false;
    }

    // production_instruction_server 与 assembly_plan_counters 必须作为同一批次提交。
    // 任一保存失败时回滚数据库，并从数据库恢复界面和内存基准，避免出现
    // “累计值已推进，但对应生产指示尚未落库”的永久漏单。
    if (!beginDatabaseTransaction(db, QStringLiteral("assembly_plan：生产指示与累计基准"))) {
        return false;
    }
    auto rollbackAssemblyPlanBatch = [this, &db]() {
        db.rollback();
        loadProductionInstructionServerFromDb();
        loadAssemblyPlanCountersFromDb();
        loadModelBindingsFromDb();
    };

    QStringList appendedInstructionNames;
    QStringList batchRealtimeVehicleNames;
    QStringList increasedModelsLog;
    QStringList baselineModelsLog;
    QStringList deferredModelsLog;
    QStringList unchangedModelsLog;
    int bindingUpdatedCount = 0;
    bool batchFailed = false;

    auto persistCounter = [this](const QString &lineKey, const AssemblyPlanUpdate &entry,
                                 int planQty) -> bool {
        if (!saveAssemblyPlanCounter(lineKey, entry.vehicleCode, entry.vehiclePartName,
                                     entry.productionLine, planQty)) {
            return false;
        }
        m_assemblyPlanLastPlanQtyByLine[lineKey] = planQty;
        return true;
    };

    for (const AssemblyPlanUpdate &entry : updates) {
        const QString lineKey =
            assemblyPlanLineCountKey(entry.vehicleCode, entry.vehiclePartName, entry.productionLine);
        const int newCount = entry.planQty;
        const int oldCount = m_assemblyPlanLastPlanQtyByLine.value(lineKey, -1);

        updateModelBindingFromAssemblyPlan(entry.vehicleCode, entry.assemblyId, entry.vehiclePartName,
                                           newCount, entry.productionLine);
        ++bindingUpdatedCount;

        if (oldCount < 0) {
            if (!persistCounter(lineKey, entry, newCount)) {
                batchFailed = true;
                break;
            }
            baselineModelsLog << QStringLiteral("%1[%2]=%3")
                                     .arg(entry.vehiclePartName, entry.productionLine)
                                     .arg(newCount);
            continue;
        }

        // 服务端按班次将累计托数归零：更新基准但不生成负数增量。
        if (newCount == 0 && oldCount > 0) {
            if (!persistCounter(lineKey, entry, 0)) {
                batchFailed = true;
                break;
            }
            baselineModelsLog << QStringLiteral("%1[%2]按班次归零(%3→0)")
                                     .arg(entry.vehiclePartName, entry.productionLine)
                                     .arg(oldCount);
            continue;
        }

        // 非零回退也不应产生负数生产指示；将服务端当前值作为新的基准。
        if (newCount < oldCount) {
            if (!persistCounter(lineKey, entry, newCount)) {
                batchFailed = true;
                break;
            }
            baselineModelsLog << QStringLiteral("%1[%2]托数回退(%3→%4)，已重置基准")
                                     .arg(entry.vehiclePartName, entry.productionLine)
                                     .arg(oldCount)
                                     .arg(newCount);
            continue;
        }

        if (newCount > oldCount) {
            const int delta = newCount - oldCount;
            int appendedCount = 0;
            for (int i = 0; i < delta; ++i) {
                if (appendProductionInstructionVehicleName(entry.vehiclePartName, entry.productionLine)) {
                    appendedInstructionNames << entry.vehiclePartName;
                    batchRealtimeVehicleNames << entry.vehiclePartName;
                    ++appendedCount;
                } else {
                    // 表格已满时停止本车型的本批追加。累计基准只推进到实际成功
                    // 写入的托数；下次收到相同 plan_qty 时会继续补写剩余数量。
                    break;
                }
            }

            const int persistedCount = oldCount + appendedCount;
            if (appendedCount > 0) {
                increasedModelsLog << QStringLiteral("%1[%2](%3→%4,+%5)")
                                          .arg(entry.vehiclePartName, entry.productionLine)
                                          .arg(oldCount)
                                          .arg(persistedCount)
                                          .arg(appendedCount);
            }
            if (appendedCount < delta) {
                deferredModelsLog << QStringLiteral("%1[%2]尚有%3托待表格腾出空间后补写")
                                         .arg(entry.vehiclePartName, entry.productionLine)
                                         .arg(delta - appendedCount);
            }
            if (persistedCount != oldCount && !persistCounter(lineKey, entry, persistedCount)) {
                batchFailed = true;
                break;
            }
            continue;
        }

        if (!persistCounter(lineKey, entry, newCount)) {
            batchFailed = true;
            break;
        }
        unchangedModelsLog << QStringLiteral("%1[%2]接收%3/基准%4")
                                  .arg(entry.vehiclePartName, entry.productionLine)
                                  .arg(newCount)
                                  .arg(oldCount);
    }

    if (batchFailed
        || (!appendedInstructionNames.isEmpty() && !saveProductionInstructionServerToDb(false))) {
        rollbackAssemblyPlanBatch();
        appendToLog(QStringLiteral("assembly_plan：保存失败，本批生产指示和累计基准已全部回滚"), true);
        return false;
    }
    if (!commitDatabaseTransaction(db, QStringLiteral("assembly_plan：生产指示与累计基准"))) {
        rollbackAssemblyPlanBatch();
        return false;
    }
    if (!batchRealtimeVehicleNames.isEmpty()) {
        appendProductionInstructionRealtimeRecord(batchRealtimeVehicleNames.join(QStringLiteral(",")));
    }

    if (!deferredModelsLog.isEmpty()) {
        appendToLog(QStringLiteral("assembly_plan：生产指示表格空间不足，未推进对应累计基准；%1")
                        .arg(deferredModelsLog.join(QStringLiteral("；"))),
                    true);
    }

    const QString ts = obj.value(QStringLiteral("timestamp")).toString();
    const QString noIncreaseDetail = !unchangedModelsLog.isEmpty()
                                         ? unchangedModelsLog.join(QStringLiteral("；"))
                                         : (!baselineModelsLog.isEmpty()
                                                ? QStringLiteral("本次数据用于建立或重置累计基准")
                                                : QStringLiteral("接收值未形成有效增量"));
    if (!increasedModelsLog.isEmpty()) {
        const QString increasedSummary = increasedModelsLog.join(QStringLiteral("；"));
        if (ts.isEmpty()) {
            appendToLog(QStringLiteral("assembly_plan：当前托数已更新 %1 条，托数增加并写入生产指示（写入次数=plan_qty-上次同产线plan_qty）：%2")
                            .arg(bindingUpdatedCount)
                            .arg(increasedSummary),
                        false);
        } else {
            appendToLog(QStringLiteral("assembly_plan（%1）：当前托数已更新 %2 条，托数增加并写入生产指示（写入次数=plan_qty-上次同产线plan_qty）：%3")
                            .arg(ts)
                            .arg(bindingUpdatedCount)
                            .arg(increasedSummary),
                        false);
        }
    } else if (ts.isEmpty()) {
        appendToLog(QStringLiteral("assembly_plan：当前托数已更新 %1 条，无托数增加，未写入生产指示；%2")
                        .arg(bindingUpdatedCount)
                        .arg(noIncreaseDetail),
                    false);
    } else {
        appendToLog(QStringLiteral("assembly_plan（%1）：当前托数已更新 %2 条，无托数增加，未写入生产指示；%3")
                        .arg(ts)
                        .arg(bindingUpdatedCount)
                        .arg(noIncreaseDetail),
                    false);
    }
    if (!baselineModelsLog.isEmpty()) {
        appendToLog(QStringLiteral("assembly_plan：首次收到以下车型+产线计划，已建立基准未写入生产指示：%1")
                        .arg(baselineModelsLog.join(QStringLiteral("；"))),
                    false);
    }
    if (skipped > 0) {
        qDebug() << "assembly_plan 跳过无效项:" << skipped;
    }
    return true;
}

/**
 * @brief 处理生产数据上报JSON
 * @param obj JSON对象
 * @param saveToTable 是否保存到表格和数据库（默认true）
 * @return 处理是否成功
 */
bool tcpClient::processProductionDataJson(const QJsonObject &obj, bool saveToTable)
{
    if (!assemblyIndicatorTable) {
        appendToLog("总成指示表未初始化，无法处理生产数据", true);
        return false;
    }
    
    // 获取databody数组
    QJsonArray databody = obj.value("databody").toArray();
    if (databody.isEmpty()) {
        appendToLog("生产数据databody为空", false);
        return false;
    }
    
    appendToLog(QString("收到生产数据上报，共%1条记录").arg(databody.size()), false);
    
    bool hasUpdate = false;
    
    // 遍历databody数组
    for (int i = 0; i < databody.size(); ++i) {
        QJsonObject item = databody[i].toObject();
        
        // 提取参数（适配新的JSON格式）
        QString partName = item.value("vehicle_part_info").toString().trimmed();
        int productionQty = item.value("production_quantity").toInt();
        double slotOutActual = item.value("engineering_beat").toDouble();
        
        if (partName.isEmpty()) {
            appendToLog(QString("第%1条记录：车型名称为空，跳过").arg(i + 1), false);
            continue;
        }
        
        // 根据车型名称查找对应的表格行（每3行为一组：总装引取行、计划行、实际行）
        int assemblyRow = -1;
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(row, 0);
            if (vehicleNameItem && vehicleNameItem->text().trimmed() == partName) {
                assemblyRow = row; // 总装引取行（第一行），列0-4是合并的单元格
                break;
            }
        }
        
        if (assemblyRow < 0) {
            appendToLog(QString("未找到车型%1对应的表格行，跳过").arg(partName), false);
            continue;
        }
        
        // 获取收容数（列1）- 列0-4是合并的单元格，应该从assemblyRow获取
        QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
        if (!capacityItem) {
            appendToLog(QString("车型%1的收容数不存在，跳过").arg(partName), false);
            continue;
        }
        
        double capacity = capacityItem->text().trimmed().toDouble();
        if (capacity <= 0) {
            appendToLog(QString("车型%1的收容数无效，跳过").arg(partName), false);
            continue;
        }
        
        // 更新产量（列2）- 列0-4是合并的单元格，应该从assemblyRow获取
        QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
        if (yieldItem) {
            yieldItem->setText(QString::number(productionQty));
            hasUpdate = true;
        }
        
        // 更新节拍（列4）- 保存为整数，列0-4是合并的单元格，应该从assemblyRow获取
        QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);
        int rhythmInt = 0;
        if (rhythmItem) {
            // 将节拍转换为整数（直接截断小数部分，不四舍五入）
            rhythmInt = static_cast<int>(slotOutActual);
            rhythmItem->setText(QString::number(rhythmInt));
            hasUpdate = true;
        }
        
        // 计算并更新生产总托数（列3）= 产量 / 收容数，向上取整，列0-4是合并的单元格，应该从assemblyRow获取
        if (productionQty > 0 && capacity > 0) {
            int totalTrays = static_cast<int>(std::ceil(productionQty / capacity));
            QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
            if (totalTraysItem) {
                totalTraysItem->setText(QString::number(totalTrays));
                hasUpdate = true;
            }
        }
        
        // 计算并更新计划列数据（列6开始的时间列）
        // 公式：二级表头值 * 60 / 节拍 / 收容数，取整数部分（向下取整）
        // 使用整数节拍进行计算
        if (rhythmInt > 0 && capacity > 0) {
            QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
            TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
            if (header) {
                // 遍历时间列（列6开始，跳过休息列22）
                for (int timeCol = 6; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
                    if (timeCol == 22) {
                        continue; // 跳过休息列
                    }
                    
                    // 获取二级表头值
                    QString secondLevelValueStr = header->getSecondLevelHeader(timeCol);
                    if (secondLevelValueStr.isEmpty()) {
                        continue;
                    }
                    
                    bool secondLevelOk = false;
                    double secondLevelValue = secondLevelValueStr.toDouble(&secondLevelOk);
                    if (!secondLevelOk) {
                        continue;
                    }
                    
                    // 计算：二级表头值 * 60 / 节拍 / 收容数（使用整数节拍）
                    double planValue = (secondLevelValue * 60.0) / rhythmInt / capacity;
                    
                    // 直接取整数部分（向下取整，不四舍五入）
                    QString planValueStr = QString::number(static_cast<int>(planValue));
                    
                    // 设置计划行的值（计划行是assemblyRow + 1）
                    int planRow = assemblyRow + 1;
                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
                    if (planItem) {
                        planItem->setText(planValueStr);
                        hasUpdate = true;
                    }
                }
            }
        }
        
        appendToLog(QString("已更新车型%1：产量=%2，节拍=%3").arg(partName).arg(productionQty).arg(rhythmInt), false);
    }
    
    // 如果有更新，保存到数据库
    // 注意：即使处于历史表格模式，也应该保存实时接收的生产数据
    if (hasUpdate && saveToTable) {
        // 保存产量和节拍到配置表（assembly_indicator_config）
        saveAssemblyIndicatorToDb(false); // false表示不显示弹窗
        
        // 保存当前班次数据和历史数据
        saveAssemblyIndicatorCurrentShift();
        saveAssemblyIndicatorHistory();
        appendToLog("生产数据已保存到数据库（包括产量和节拍）", false);
    }
    
    return hasUpdate;
}

bool tcpClient::isDateTimeInCurrentShiftWindow(const QDateTime &recordDateTime)
{
    if (!recordDateTime.isValid()) {
        return false;
    }
    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    QString currentShift = getCurrentShift();
    QDateTime now = QDateTime::currentDateTime();
    QDate today = now.date();
    QDateTime shiftStartTime;
    QDateTime shiftEndTime;
    if (currentShift == "白班") {
        shiftStartTime = QDateTime(today, m_dayShiftStart);
        shiftEndTime = QDateTime(today, m_dayShiftEnd);
    } else {
        shiftStartTime = QDateTime(today, m_nightShiftStart);
        shiftEndTime = QDateTime(today.addDays(1), m_nightShiftEnd);
    }
    if (currentShift == "白班") {
        return recordDateTime.date() == today
               && recordDateTime >= shiftStartTime
               && recordDateTime < shiftEndTime;
    }
    QDate recordDate = recordDateTime.date();
    if (recordDate == today || recordDate == today.addDays(1)) {
        return recordDateTime >= shiftStartTime && recordDateTime < shiftEndTime;
    }
    return false;
}

namespace {
struct AssemblyTimeBlock {
    int startCol = 0;
    QTime startTime;
    QTime endTime;
    bool crossesMidnight = false;
    QString timeRangeLabel;
};

int clipAssemblyIndicatorTimeCol(int col, int tableColumnCount)
{
    if (tableColumnCount <= 7) {
        return -1;
    }
    const int totalIdx = tableColumnCount - 1;
    const int maxTimeIdx = totalIdx - 1;
    if (col < 6) {
        return 6;
    }
    if (col == 22) {
        return 21;
    }
    if (col >= tableColumnCount) {
        return maxTimeIdx;
    }
    if (col >= totalIdx) {
        return maxTimeIdx;
    }
    if (col > maxTimeIdx) {
        return maxTimeIdx;
    }
    return col;
}

/**
 * 总装引取行：按库里的数值恢复显示。最右「正数」列以左无数据显式为 0，以右保持空（与全量同步语义一致）。
 */
void restoreAssemblyPickupRowFromTimeData(QTableWidget *table, int assemblyRow, const QJsonObject &timeData)
{
    if (!table) {
        return;
    }
    const int totalCols = table->columnCount();
    const int totalIdx = totalCols - 1;
    int maxDataCol = -1;
    for (auto it = timeData.begin(); it != timeData.end(); ++it) {
        const int col = it.key().toInt();
        if (col == 22) {
            continue;
        }
        const int v = static_cast<int>(it.value().toObject().value("value").toDouble());
        if (v > 0) {
            maxDataCol = qMax(maxDataCol, col);
        }
    }
    for (int col = 6; col < totalIdx; ++col) {
        if (col == 22) {
            continue;
        }
        QTableWidgetItem *assemblyItem = table->item(assemblyRow, col);
        if (!assemblyItem) {
            continue;
        }
        int intValue = 0;
        const QString key = QString::number(col);
        if (timeData.contains(key)) {
            intValue = static_cast<int>(timeData[key].toObject().value("value").toDouble());
        }
        if (maxDataCol < 0) {
            assemblyItem->setText(intValue > 0 ? QString::number(intValue) : QString());
        } else if (col > maxDataCol) {
            assemblyItem->setText(QString());
        } else {
            assemblyItem->setText(intValue > 0 ? QString::number(intValue) : QStringLiteral("0"));
        }
    }
}

/**
 * 表格已更新后：根据当前行最右正数列（及可选的本条指令列 rightEdgeHintCol），
 * 把左侧空格填 0、右侧置空。hint 用于「整行此前无正数」时仍能按本条时段列补前导 0。
 */
void normalizeAssemblyPickupRowLeadingZeros(QTableWidget *table, int assemblyRow, int rightEdgeHintCol = -1)
{
    if (!table) {
        return;
    }
    const int totalCols = table->columnCount();
    int maxDataCol = -1;
    const int totalIdx = totalCols - 1;
    for (int col = 6; col < totalIdx; ++col) {
        if (col == 22) {
            continue;
        }
        QTableWidgetItem *it = table->item(assemblyRow, col);
        if (!it) {
            continue;
        }
        const QString t = it->text().trimmed();
        if (t.isEmpty()) {
            continue;
        }
        bool ok = false;
        const int v = t.toInt(&ok);
        if (ok && v > 0) {
            maxDataCol = qMax(maxDataCol, col);
        }
    }
    if (rightEdgeHintCol >= 6 && rightEdgeHintCol < totalIdx && rightEdgeHintCol != 22) {
        maxDataCol = qMax(maxDataCol, rightEdgeHintCol);
    } else if (rightEdgeHintCol == 22) {
        maxDataCol = qMax(maxDataCol, 21);
    }
    if (maxDataCol < 0) {
        return;
    }
    for (int col = 6; col < totalIdx; ++col) {
        if (col == 22) {
            continue;
        }
        QTableWidgetItem *it = table->item(assemblyRow, col);
        if (!it) {
            continue;
        }
        if (col > maxDataCol) {
            it->setText(QString());
        } else if (it->text().trimmed().isEmpty()) {
            it->setText(QStringLiteral("0"));
        }
    }
}
} // namespace

int tcpClient::findAssemblyIndicatorColumnForDateTime(const QDateTime &dateTime, const QString &shiftType)
{
    if (!assemblyIndicatorTable) {
        return -1;
    }
    QHeaderView *headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView *header = static_cast<TwoLevelHeaderView *>(headerView);
    if (!header) {
        return -1;
    }
    const QTime currentTime = dateTime.time();
    const QString &currentShift = shiftType;
    const int totalCols = assemblyIndicatorTable->columnCount();
    const int timeColEndExclusive = totalCols - 1;

    QVector<AssemblyTimeBlock> blocks;
    blocks.reserve(32);
    QString prevFirstLevel;
    for (int col = 6; col < timeColEndExclusive; ++col) {
        if (col == 22) {
            continue;
        }
        const QString firstLevelText = header->getFirstLevelHeader(col);
        if (firstLevelText.isEmpty()) {
            prevFirstLevel.clear();
            continue;
        }
        if (firstLevelText == prevFirstLevel) {
            continue;
        }
        prevFirstLevel = firstLevelText;

        const QStringList timeRanges = firstLevelText.split("\n");
        if (timeRanges.size() < 2) {
            continue;
        }
        QString dayShiftRange;
        QString nightShiftRange;
        if (timeRanges.size() >= 3 && timeRanges[0].contains("加班")) {
            dayShiftRange = timeRanges[1];
            nightShiftRange = timeRanges[2];
        } else {
            dayShiftRange = timeRanges[0];
            nightShiftRange = timeRanges[1];
        }
        const QString timeRange = (currentShift == "白班") ? dayShiftRange : nightShiftRange;
        const QStringList times = timeRange.split("-");
        if (times.size() < 2) {
            continue;
        }
        QTime startTime = QTime::fromString(times[0].trimmed(), "H:mm");
        QTime endTime = QTime::fromString(times[1].trimmed(), "H:mm");
        if (!startTime.isValid() || !endTime.isValid()) {
            continue;
        }
        bool crossesMidnight = false;
        if (currentShift == "夜班" && startTime > endTime) {
            crossesMidnight = true;
        }
        AssemblyTimeBlock b;
        b.startCol = col;
        b.startTime = startTime;
        b.endTime = endTime;
        b.crossesMidnight = crossesMidnight;
        b.timeRangeLabel = timeRange;
        blocks.append(b);
    }

    if (blocks.isEmpty()) {
        return -1;
    }

    // 1) 落在某时段内：按 15 分钟子列
    for (const AssemblyTimeBlock &b : blocks) {
        bool inRange = false;
        if (b.crossesMidnight) {
            inRange = (currentTime >= b.startTime || currentTime <= b.endTime);
        } else {
            inRange = (currentTime >= b.startTime && currentTime <= b.endTime);
        }
        if (!inRange) {
            continue;
        }
        int currentMinutes = 0;
        if (b.crossesMidnight && currentTime <= b.endTime) {
            const QTime midnight(0, 0);
            const int minutesToMidnight = b.startTime.secsTo(QTime(23, 59, 59)) / 60 + 1;
            const int minutesFromMidnight = midnight.secsTo(currentTime) / 60;
            currentMinutes = minutesToMidnight + minutesFromMidnight;
        } else {
            currentMinutes = b.startTime.secsTo(currentTime) / 60;
        }
        int targetColumnIndex = 0;
        if (currentMinutes >= 45) {
            targetColumnIndex = 3;
        } else if (currentMinutes >= 30) {
            targetColumnIndex = 2;
        } else if (currentMinutes >= 15) {
            targetColumnIndex = 1;
        } else {
            targetColumnIndex = 0;
        }
        const int bestCol = clipAssemblyIndicatorTimeCol(b.startCol + targetColumnIndex, totalCols);
        qDebug() << QString("总成表时间列匹配：时间%1 -> 列%2（段%3，子列%4）")
                        .arg(currentTime.toString("HH:mm"))
                        .arg(bestCol)
                        .arg(b.timeRangeLabel)
                        .arg(targetColumnIndex);
        return bestCol;
    }

    // 2) 不在任一时段：归到「前一个」时段（表头从左到右，上一段的第 4 子列）
    int prevSegmentLastCol = -1;
    for (const AssemblyTimeBlock &b : blocks) {
        if (b.crossesMidnight) {
            if (currentTime > b.endTime && currentTime < b.startTime) {
                prevSegmentLastCol = b.startCol + 3;
            }
        } else {
            if (currentTime > b.endTime) {
                prevSegmentLastCol = b.startCol + 3;
            }
        }
    }
    if (prevSegmentLastCol >= 0) {
        const int c = clipAssemblyIndicatorTimeCol(prevSegmentLastCol, totalCols);
        qDebug() << QString("总成表时间列回退（前一时段）：时间%1 -> 列%2")
                        .arg(currentTime.toString("HH:mm"))
                        .arg(c);
        return c;
    }

    // 3) 早于表内第一段开始等：用「最后一段」的最后一列（时间轴上最近的上一档）
    const AssemblyTimeBlock &lastB = blocks.last();
    const int lastCol = clipAssemblyIndicatorTimeCol(lastB.startCol + 3, totalCols);
    qDebug() << QString("总成表时间列回退（末段）：时间%1 -> 列%2")
                    .arg(currentTime.toString("HH:mm"))
                    .arg(lastCol);
    return lastCol;
}

/**
 * @brief 处理总装指令 JSON：使用 modelName、timestamp；每条消息在对应时段列 +1（不读取 exchangeCount）
 * @param obj JSON对象
 * @param saveToTable 是否保存到表格和数据库（默认true）
 * @return 处理是否成功
 */
bool tcpClient::processAssemblyInstructionJson(const QJsonObject &obj, bool saveToTable)
{
    if (!assemblyIndicatorTable) {
        appendToLog("总成指示表未初始化，无法处理总装指令", true);
        return false;
    }
    
    // 解析JSON字段（每条指令固定计 1 次，忽略 exchangeCount 等次数字段）
    QString modelName = obj.value("modelName").toString();
    QString timestamp = obj.value("timestamp").toString();
    const int pickupDelta = 1;
    
    if (modelName.isEmpty()) {
        appendToLog("总装指令：车型名称为空", true);
        return false;
    }
    
    // 解析时间戳
    QDateTime dateTime = QDateTime::fromString(timestamp, "yyyy-MM-dd HH:mm:ss");
    if (!dateTime.isValid()) {
        appendToLog(QString("总装指令：时间戳格式错误 (%1)").arg(timestamp), true);
        return false;
    }
    
    QTime currentTime = dateTime.time();
    QString currentShift = getCurrentShift();
    
    appendToLog(QString("收到总装指令: 车型=%1, 时间=%2（本条计 1 次）")
                .arg(modelName).arg(timestamp), false);
    
    // 如果是历史表格模式，不更新表格显示
    bool shouldUpdateDisplay = !m_isHistoryTableMode;
    
    // 查找对应车型的总装引取行（每3行为一组，第0行是总装引取行）
    int assemblyRow = -1;
    for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
        QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(row, 0);
        if (vehicleNameItem && vehicleNameItem->text().trimmed() == modelName.trimmed()) {
            assemblyRow = row; // 总装引取行
            break;
        }
    }
    
    if (assemblyRow < 0) {
        appendToLog(QString("总装指令：未找到车型%1，跳过更新").arg(modelName), false);
        return false;
    }
    
    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
    if (!header) {
        return false;
    }
    
    int bestCol = findAssemblyIndicatorColumnForDateTime(dateTime, currentShift);
    
    if (bestCol < 0) {
        appendToLog(QString("总装指令：车型%1的时间（%2）不在任何时间段内（班次：%3），跳过更新")
                    .arg(modelName).arg(currentTime.toString("HH:mm")).arg(currentShift), false);
        return false;
    }
    
    // 更新总装引取行的数据
    if (shouldUpdateDisplay) {
        // 当前表格模式：更新UI并保存
        QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, bestCol);
        int hintCol = -1;
        if (assemblyItem) {
            int currentValue = assemblyItem->text().trimmed().toInt();
            int newValue = currentValue + pickupDelta;
            assemblyItem->setText(newValue > 0 ? QString::number(newValue) : QStringLiteral("0"));
            hintCol = bestCol;
            appendToLog(QString("总装指令：车型%1时间列%2本时段+1：原=%3，合计=%4")
                        .arg(modelName).arg(bestCol).arg(currentValue).arg(newValue), false);
        }
        normalizeAssemblyPickupRowLeadingZeros(assemblyIndicatorTable, assemblyRow, hintCol);
        updateAssemblyPickupTotalForRow(assemblyRow);
        
        // 保存到数据库
        if (saveToTable) {
            qDebug() << "总装指令：准备保存到数据库";
            saveAssemblyIndicatorCurrentShift();
            saveAssemblyIndicatorHistory();
            appendToLog("总装指令数据已保存到数据库", false);
        } else {
            qDebug() << "总装指令：saveToTable=false，不保存到数据库";
        }
    } else {
        // 历史表格模式：直接更新数据库中的数据
        if (saveToTable) {
            QSqlDatabase db = QSqlDatabase::database();
            if (db.isOpen()) {
                QDate currentDate = QDate::currentDate();
                QString shiftType = getCurrentShift();
                
                // 从当前班次表读取该车型的总装引取行数据
                QSqlQuery query(db);
                query.prepare("SELECT time_data FROM assembly_indicator_records "
                             "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'assembly'");
                query.addBindValue(modelName);
                query.addBindValue(currentDate);
                query.addBindValue(shiftType);
                
                if (query.exec() && query.next()) {
                    QString timeDataStr = query.value(0).toString();
                    
                    // 解析JSON数据
                    QJsonParseError parseError;
                    QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
                    if (parseError.error == QJsonParseError::NoError) {
                        QJsonObject timeData = doc.object();
                        
                        // 获取二级表头值
                        QString secondLevelValueStr = header->getSecondLevelHeader(bestCol);
                        int secondLevelValue = secondLevelValueStr.toInt();
                        
                        // 该时间段列累加引取次数（与表格模式一致，不按累计总数取 max）
                        QString colKey = QString::number(bestCol);
                        int currentValue = 0;
                        if (timeData.contains(colKey)) {
                            QJsonObject colData = timeData[colKey].toObject();
                            currentValue = static_cast<int>(colData["value"].toDouble());
                        }
                        int newValue = currentValue + pickupDelta;
                        
                        // 更新JSON对象
                        QJsonObject colData;
                        colData["column_index"] = bestCol;
                        colData["second_level_value"] = secondLevelValue;
                        colData["value"] = newValue;
                        timeData[colKey] = colData;
                        
                        // 保存回数据库
                        QJsonDocument updatedDoc(timeData);
                        QString updatedTimeDataStr = updatedDoc.toJson(QJsonDocument::Compact);
                        
                        query.prepare("UPDATE assembly_indicator_records "
                                     "SET time_data = ?, update_time = ? "
                                     "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'assembly'");
                        query.addBindValue(updatedTimeDataStr);
                        query.addBindValue(QDateTime::currentDateTime());
                        query.addBindValue(modelName);
                        query.addBindValue(currentDate);
                        query.addBindValue(shiftType);
                        
                        if (query.exec()) {
                            appendToLog(QString("总装指令（历史模式）：车型%1时间列%2本时段+1：原=%3，合计=%4")
                                        .arg(modelName).arg(bestCol).arg(currentValue).arg(newValue), false);
                            qDebug() << QString("历史模式：车型%1总装引取时间列%2 +1：原=%3 -> %4")
                                        .arg(modelName).arg(bestCol).arg(currentValue).arg(newValue);
                        } else {
                            qWarning() << "历史模式：更新总装引取行数据失败:" << query.lastError().text();
                        }
                    } else {
                        qWarning() << "历史模式：解析总装引取行JSON数据失败:" << parseError.errorString();
                    }
                } else {
                    // 如果数据库中没有该车型的数据，记录日志
                    qDebug() << QString("历史模式：车型%1在当前班次表中不存在，跳过更新").arg(modelName);
                    appendToLog(QString("总装指令（历史模式）：车型%1在当前班次表中不存在，跳过更新").arg(modelName), false);
                }
            }
            
            // 保存到历史表（使用更新后的数据）
            saveAssemblyIndicatorHistory();
            appendToLog("总装指令数据已保存到历史表", false);
        } else {
            qDebug() << "总装指令：saveToTable=false，不保存到数据库";
        }
    }
    
    return true;
}

bool tcpClient::processAssemblyPickupFullSyncJson(const QJsonObject &obj, bool saveToTable)
{
    if (!assemblyIndicatorTable) {
        appendToLog("总成指示表未初始化，无法处理总装引取全量", true);
        return false;
    }
    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    QJsonArray records = obj.value("records").toArray();
    if (records.isEmpty()) {
        records = obj.value("data").toArray();
    }
    if (records.isEmpty()) {
        records = obj.value("list").toArray();
    }

    QString currentShift = getCurrentShift();
    appendToLog(QString("收到总装引取全量：当前班次=%1，记录条数=%2")
                    .arg(currentShift)
                    .arg(records.size()),
                false);

    QHeaderView *headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView *header = static_cast<TwoLevelHeaderView *>(headerView);
    if (!header) {
        appendToLog("总装引取全量：表头无效", true);
        return false;
    }

    QHash<QString, QHash<int, int>> countsByModel;
    int parsedOk = 0;
    int skippedShift = 0;
    int skippedCol = 0;

    for (const QJsonValue &v : records) {
        if (!v.isObject()) {
            continue;
        }
        QJsonObject rec = v.toObject();
        QString modelName = rec.value("modelName").toString().trimmed();
        QString timeStr = rec.value("time").toString().trimmed();
        if (modelName.isEmpty() || timeStr.isEmpty()) {
            continue;
        }
        QDateTime dt = QDateTime::fromString(timeStr, "yyyy-MM-dd HH:mm:ss");
        if (!dt.isValid()) {
            dt = QDateTime::fromString(timeStr, "yyyy-MM-dd hh:mm:ss");
        }
        if (!dt.isValid()) {
            continue;
        }
        if (!isDateTimeInCurrentShiftWindow(dt)) {
            skippedShift++;
            continue;
        }
        int bestCol = findAssemblyIndicatorColumnForDateTime(dt, currentShift);
        if (bestCol < 0) {
            skippedCol++;
            continue;
        }
        countsByModel[modelName][bestCol] += 1;
        parsedOk++;
    }

    bool shouldUpdateDisplay = !m_isHistoryTableMode;
    int totalCols = assemblyIndicatorTable->columnCount();

    if (shouldUpdateDisplay) {
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            QTableWidgetItem *vehicleNameItem = assemblyIndicatorTable->item(row, 0);
            if (!vehicleNameItem || vehicleNameItem->text().trimmed().isEmpty()) {
                continue;
            }
            for (int col = 6; col < totalCols - 1; ++col) {
                if (col == 22) {
                    continue;
                }
                QTableWidgetItem *assemblyItem = assemblyIndicatorTable->item(row, col);
                if (assemblyItem) {
                    assemblyItem->setText("");
                }
            }
        }

        for (auto modelIt = countsByModel.constBegin(); modelIt != countsByModel.constEnd(); ++modelIt) {
            const QString &modelName = modelIt.key();
            int assemblyRow = -1;
            for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                QTableWidgetItem *vehicleNameItem = assemblyIndicatorTable->item(row, 0);
                if (vehicleNameItem && vehicleNameItem->text().trimmed() == modelName) {
                    assemblyRow = row;
                    break;
                }
            }
            if (assemblyRow < 0) {
                continue;
            }
            const QHash<int, int> &colMap = modelIt.value();
            int maxDataCol = -1;
            for (auto colIt = colMap.constBegin(); colIt != colMap.constEnd(); ++colIt) {
                const int c = colIt.key();
                if (c != 22) {
                    maxDataCol = qMax(maxDataCol, c);
                }
            }
            if (maxDataCol < 0) {
                continue;
            }
            // 从最左时间列到「有数据的最右列」：无计数写 0；该列以右保持空
            for (int col = 6; col < totalCols - 1; ++col) {
                if (col == 22) {
                    continue;
                }
                QTableWidgetItem *assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                if (!assemblyItem) {
                    continue;
                }
                if (col > maxDataCol) {
                    assemblyItem->setText(QString());
                } else {
                    const int cnt = colMap.value(col, 0);
                    assemblyItem->setText(cnt > 0 ? QString::number(cnt) : QStringLiteral("0"));
                }
            }
            updateAssemblyPickupTotalForRow(assemblyRow);
        }

        if (saveToTable) {
            saveAssemblyIndicatorCurrentShift();
            saveAssemblyIndicatorHistory();
            appendToLog("总装引取全量：已写入表格并保存当前班次与历史", false);
        }
    } else {
        if (saveToTable) {
            QSqlDatabase db = QSqlDatabase::database();
            if (!db.isOpen()) {
                appendToLog("总装引取全量：数据库未打开（历史模式）", true);
                return false;
            }
            QDate currentDate = QDate::currentDate();
            QSqlQuery query(db);
            int dbUpdated = 0;
            for (auto modelIt = countsByModel.constBegin(); modelIt != countsByModel.constEnd(); ++modelIt) {
                const QString vehicleName = modelIt.key();
                const QHash<int, int> &colMap = modelIt.value();

                query.prepare("SELECT 1 FROM assembly_indicator_records "
                              "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'assembly'");
                query.addBindValue(vehicleName);
                query.addBindValue(currentDate);
                query.addBindValue(currentShift);
                if (!query.exec() || !query.next()) {
                    continue;
                }

                int maxDataCol = -1;
                for (auto colIt = colMap.constBegin(); colIt != colMap.constEnd(); ++colIt) {
                    const int c = colIt.key();
                    if (c != 22) {
                        maxDataCol = qMax(maxDataCol, c);
                    }
                }
                if (maxDataCol < 0) {
                    continue;
                }

                QJsonObject assemblyTimeData;
                for (int col = 6; col < totalCols - 1; ++col) {
                    if (col == 22) {
                        continue;
                    }
                    QString secondLevelValueStr = header->getSecondLevelHeader(col);
                    if (secondLevelValueStr.isEmpty()) {
                        secondLevelValueStr = QString::number(col);
                    }
                    int secondLevelValue = secondLevelValueStr.toInt();
                    const int cnt = (col > maxDataCol) ? 0 : colMap.value(col, 0);
                    QJsonObject colData;
                    colData["column_index"] = col;
                    colData["second_level_value"] = secondLevelValue;
                    colData["value"] = cnt;
                    assemblyTimeData[QString::number(col)] = colData;
                }
                QString assemblyTimeDataStr = QJsonDocument(assemblyTimeData).toJson(QJsonDocument::Compact);
                query.prepare("UPDATE assembly_indicator_records SET time_data = ?, update_time = ? "
                              "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'assembly'");
                query.addBindValue(assemblyTimeDataStr);
                query.addBindValue(QDateTime::currentDateTime());
                query.addBindValue(vehicleName);
                query.addBindValue(currentDate);
                query.addBindValue(currentShift);
                if (query.exec()) {
                    dbUpdated++;
                } else {
                    qWarning() << "总装引取全量（历史模式）更新失败:" << query.lastError().text();
                }
            }
            saveAssemblyIndicatorHistory();
            appendToLog(QString("总装引取全量（历史模式）：已更新数据库 assembly 行 %1 个车型").arg(dbUpdated), false);
        }
    }

    int colBucketCount = 0;
    for (auto it = countsByModel.constBegin(); it != countsByModel.constEnd(); ++it) {
        colBucketCount += it.value().size();
    }
    appendToLog(QString("总装引取全量统计：计入班次=%1，非本班次=%2，无匹配列=%3，车型数=%4，列计数桶=%5")
                    .arg(parsedOk)
                    .arg(skippedShift)
                    .arg(skippedCol)
                    .arg(countsByModel.size())
                    .arg(colBucketCount),
                false);
    return true;
}

/**
 * @brief 查找缓冲区中第一个完整的JSON对象
 * @param buffer 数据缓冲区
 * @return 完整JSON对象的结束位置（字节位置，包含），如果未找到完整对象则返回-1
 */
int tcpClient::findCompleteJsonObject(const QByteArray &buffer)
{
    if (buffer.isEmpty()) {
        return -1;
    }
    
    int braceCount = 0;
    bool inString = false;
    bool escapeNext = false;
    bool foundStart = false;
    
    // 直接处理字节数组，避免字符位置和字节位置不匹配的问题
    for (int i = 0; i < buffer.size(); ++i) {
        char ch = buffer[i];
        
        if (escapeNext) {
            escapeNext = false;
            continue;
        }
        
        if (ch == '\\') {
            escapeNext = true;
            continue;
        }
        
        if (ch == '"') {
            inString = !inString;
            continue;
        }
        
        if (inString) {
            continue;
        }
        
        if (ch == '{') {
            if (!foundStart) {
                foundStart = true;
            }
            braceCount++;
        } else if (ch == '}') {
            braceCount--;
            if (foundStart && braceCount == 0) {
                // 找到了完整的JSON对象
                return i + 1; // 返回字节位置+1（包含结束的大括号）
            }
        }
    }
    
    // 没有找到完整的JSON对象
    return -1;
}

/**
 * @brief 处理服务端JSON数据（支持多个连续的JSON对象）
 * @param data JSON数据
 * @param saveToTable 是否保存并显示到数据表格（默认true）
 */
void tcpClient::processServerJsonData(const QByteArray &data, bool saveToTable)
{
    // 清理数据：移除可能的控制字符和空白字符
    QByteArray cleanedData = data;
    
    // 移除开头的反引号、单引号或其他控制字符
    while (!cleanedData.isEmpty()) {
        char firstChar = cleanedData[0];
        if (firstChar == '`' || firstChar == '\'' || firstChar == '\0' || 
            (firstChar < 0x20 && firstChar != '\n' && firstChar != '\r' && firstChar != '\t')) {
            cleanedData.remove(0, 1);
        } else {
            break;
        }
    }
    
    // 移除末尾的控制字符
    while (!cleanedData.isEmpty()) {
        char lastChar = cleanedData[cleanedData.size() - 1];
        if (lastChar == '\0' || (lastChar < 0x20 && lastChar != '\n' && lastChar != '\r' && lastChar != '\t')) {
            cleanedData.remove(cleanedData.size() - 1, 1);
        } else {
            break;
        }
    }
    
    // 转换为QString，尝试使用UTF-8编码
    QString jsonString = QString::fromUtf8(cleanedData);
    
    // 如果UTF-8解析失败或包含乱码，尝试使用本地编码（Windows中文系统通常是GBK）
    if (jsonString.contains(QChar::ReplacementCharacter) || 
        (jsonString.isEmpty() && !cleanedData.isEmpty())) {
        // 尝试使用本地编码（在Windows中文系统上通常是GBK）
        jsonString = QString::fromLocal8Bit(cleanedData);
        qDebug() << "使用本地编码解析JSON数据";
        
        // 如果本地编码也失败，尝试直接使用Latin1然后转换
        if (jsonString.contains(QChar::ReplacementCharacter)) {
            jsonString = QString::fromLatin1(cleanedData);
            qDebug() << "使用Latin1编码解析JSON数据";
        }
    }
    
    // 记录清理后的数据用于调试
    qDebug() << "清理后的JSON数据:" << jsonString;
    qDebug() << "清理后的JSON数据(hex):" << cleanedData.toHex(' ');
    
    // 检测并分割多个连续的JSON对象（通过查找 "}{" 模式）
    QStringList jsonObjects;
    int startPos = 0;
    int braceCount = 0;
    bool inString = false;
    bool escapeNext = false;
    
    for (int i = 0; i < jsonString.length(); ++i) {
        QChar ch = jsonString[i];
        
        if (escapeNext) {
            escapeNext = false;
            continue;
        }
        
        if (ch == '\\') {
            escapeNext = true;
            continue;
        }
        
        if (ch == '"') {
            inString = !inString;
            continue;
        }
        
        if (!inString) {
            if (ch == '{') {
                if (braceCount == 0) {
                    startPos = i;
                }
                braceCount++;
            } else if (ch == '}') {
                braceCount--;
                if (braceCount == 0) {
                    // 找到一个完整的JSON对象
                    QString jsonObj = jsonString.mid(startPos, i - startPos + 1);
                    jsonObjects.append(jsonObj);
                }
            }
        }
    }
    
    // 如果没有找到多个对象，尝试作为单个对象处理
    if (jsonObjects.isEmpty()) {
        jsonObjects.append(jsonString);
    }
    
    // 处理每个JSON对象
    int successCount = 0;
    for (int i = 0; i < jsonObjects.size(); ++i) {
        if (processSingleJsonObject(jsonObjects[i], saveToTable)) {
            successCount++;
        }
    }
    
    if (jsonObjects.size() > 1) {
        appendToLog(QString("处理了 %1 个JSON对象，成功 %2 个").arg(jsonObjects.size()).arg(successCount), false);
    }
}

/**
 * @brief 处理实托盘搬入
 * 如果指定了slotNumber，根据slotNumber确定要检查的槽位（最靠近出口的3个槽）
 * slotNumber=1或4 -> 第一个槽（索引20），slotNumber=2或5 -> 第二个槽（索引19），slotNumber=3或6 -> 第三个槽（索引18）
 * 如果未指定slotNumber，从出口开始向前查找，找到最靠近出口且不为空的槽位
 * 匹配该位置的车型，如果匹配就清空该槽位，不匹配则跳过
 */
void tcpClient::handleRealTrayIn(const QString &modelName, int slotNumber)
{
    Q_UNUSED(modelName);
    Q_UNUSED(slotNumber);
    return; // 路线部品界面已移除，暂不匹配/维护滑槽车型

    QString trimmedModel = modelName.trimmed();
    
    // 如果指定了slotNumber，先从出口往前找，找到最靠近出口且有车型的一行（3个连续槽位）
    if (slotNumber > 0) {
        // 确定slotNumber对应的位置（1、2、3）
        int positionInRow = -1;
        if (slotNumber == 1 || slotNumber == 4) {
            positionInRow = 0; // 第一个位置
        } else if (slotNumber == 2 || slotNumber == 5) {
            positionInRow = 1; // 第二个位置
        } else if (slotNumber == 3 || slotNumber == 6) {
            positionInRow = 2; // 第三个位置
        }
        
        if (positionInRow >= 0) {
            // 从出口往前找，找到最靠近出口且有车型的一行（3个连续槽位）
            // 最靠近出口的一行是索引18、19、20，如果没有车型，继续往前找（15、16、17等）
            int rowStartIndex = -1;
            
            // 从最靠近出口的一行开始（索引18、19、20），往前查找
            for (int startIdx = 18; startIdx >= 0; startIdx -= 3) {
                // 检查这一行（3个连续槽位）是否至少有一个有车型
                bool hasVehicleInRow = false;
                
                // 检查这一行的3个槽位
                for (int offset = 0; offset < 3 && (startIdx + offset) <= 20; ++offset) {
                    int slotIndex = startIdx + offset;
                    int labelIndex = slotIndex + 1;
                    
                    // 如果槽位是索引20，先检查出口标签
                    if (slotIndex == 20 && m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
                        QString exitText = m_realTrayLabels[22]->text().trimmed();
                        if (!exitText.isEmpty() && exitText != m_realTrayExitLabelText) {
                            hasVehicleInRow = true;
                            break;
                        }
                    }
                    
                    // 检查普通槽位标签
                    if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
                        QString labelText = m_realTrayLabels[labelIndex]->text().trimmed();
                        if (!labelText.isEmpty()) {
                            hasVehicleInRow = true;
                            break;
                        }
                    }
                }
                
                // 如果这一行有车型，使用这一行
                if (hasVehicleInRow) {
                    rowStartIndex = startIdx;
                    break;
                }
            }
            
            // 如果找到了有车型的一行
            if (rowStartIndex >= 0 && rowStartIndex <= 18) {
                // 计算目标槽位索引（这一行的第positionInRow个位置）
                int targetSlotIndex = rowStartIndex + positionInRow;
                
                if (targetSlotIndex >= 0 && targetSlotIndex <= 20) {
                    int labelIndex = targetSlotIndex + 1; // 标签索引 = 数组索引 + 1（标签0是入口）
                    
                    // 如果目标槽位是索引20，先检查出口标签
                    if (targetSlotIndex == 20 && m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
                        QString exitText = m_realTrayLabels[22]->text().trimmed();
                        if (!exitText.isEmpty() && exitText != m_realTrayExitLabelText) {
                            // 提取车型名称（去除初始文本前缀）
                            QString vehicleName = exitText;
                            if (vehicleName.startsWith(m_realTrayExitLabelText)) {
                                vehicleName = vehicleName.mid(vehicleName.indexOf("\n") + 1).trimmed();
                            }
                            
                            if (!vehicleName.isEmpty()) {
                                if (vehicleName == trimmedModel) {
                                    // 匹配成功，清空出口标签
                                    m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
                                    // 清空对应的数组（最后一个槽位，索引20）
                                    if (m_realTraySlots.size() > 20) {
                                        m_realTraySlots[20] = "";
                                    }
                                    saveVisualizationRecords();
                                    
                                    appendToLog(QString("实托盘搬入: 匹配到槽位%1（slotNumber=%2，位置%3）的车型%4，已清空")
                                               .arg(targetSlotIndex + 1).arg(slotNumber).arg(positionInRow + 1).arg(modelName), false);
                                    return;
                                } else {
                                    // 车型不匹配，记录异常
                                    int actualSlotNo = mapSlotNumberToActualSlot(slotNumber);
                                    QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                                    insertExceptionRecord(actualSlotNo, modelName, "实托盘搬入", "出口车型不匹配", currentDate);
                                    appendToLog(QString("实托盘搬入: 槽位%1（slotNumber=%2，位置%3）的车型%4与%5不匹配，已记录异常").arg(targetSlotIndex + 1).arg(slotNumber).arg(positionInRow + 1).arg(vehicleName).arg(modelName), false);
                                    return;
                                }
                            }
                        }
                    }
                    
                    // 检查目标槽位的标签
                    if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
                        QString labelText = m_realTrayLabels[labelIndex]->text().trimmed();
                        
                        if (!labelText.isEmpty()) {
                            if (labelText == trimmedModel) {
                                // 匹配成功，清空该槽位
                                if (targetSlotIndex < m_realTraySlots.size()) {
                                    m_realTraySlots[targetSlotIndex] = "";
                                }
                                m_realTrayLabels[labelIndex]->setText("");
                                
                                // 保存到数据库
                                saveVisualizationRecords();
                                
                                appendToLog(QString("实托盘搬入: 匹配到槽位%1（slotNumber=%2，位置%3）的车型%4，已清空")
                                           .arg(targetSlotIndex + 1).arg(slotNumber).arg(positionInRow + 1).arg(modelName), false);
                                return;
                            } else {
                                // 车型不匹配，记录异常
                                int actualSlotNo = mapSlotNumberToActualSlot(slotNumber);
                                QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                                insertExceptionRecord(actualSlotNo, modelName, "实托盘搬入", "出口车型不匹配", currentDate);
                                appendToLog(QString("实托盘搬入: 槽位%1（slotNumber=%2，位置%3）的车型%4与%5不匹配，已记录异常").arg(targetSlotIndex + 1).arg(slotNumber).arg(positionInRow + 1).arg(labelText).arg(modelName), false);
                                return;
                            }
                        } else {
                            // 目标槽位为空，跳过
                            appendToLog(QString("实托盘搬入: 槽位%1（slotNumber=%2，位置%3）为空，跳过")
                                       .arg(targetSlotIndex + 1).arg(slotNumber).arg(positionInRow + 1), false);
                            return;
                        }
                    }
                }
            } else {
                // 没有找到有车型的一行，跳过
                appendToLog(QString("实托盘搬入: 未找到最靠近出口且有车型的一行（slotNumber=%1），跳过").arg(slotNumber), false);
                return;
            }
        }
    }
    
    // 如果未指定slotNumber或slotNumber无效，使用原来的逻辑
    // 首先检查出口标签（索引22），这是最靠近出口的位置
    if (m_realTrayLabels.size() > 22 && m_realTrayLabels[22]) {
        QString exitText = m_realTrayLabels[22]->text().trimmed();
        // 如果出口标签包含车型信息（格式可能是"初始文本\n车型"或只有车型）
        if (!exitText.isEmpty() && exitText != m_realTrayExitLabelText) {
            // 提取车型名称（去除初始文本前缀）
            QString vehicleName = exitText;
            if (vehicleName.startsWith(m_realTrayExitLabelText)) {
                vehicleName = vehicleName.mid(vehicleName.indexOf("\n") + 1).trimmed();
            }
            
            if (!vehicleName.isEmpty()) {
                // 找到最靠近出口且不为空的位置（出口标签）
                if (vehicleName == trimmedModel) {
                    // 匹配成功，清空出口标签
                    m_realTrayLabels[22]->setText(m_realTrayExitLabelText);
                    // 清空对应的数组（最后一个槽位，索引20）
                    if (m_realTraySlots.size() > 20) {
                        m_realTraySlots[20] = "";
                    }
                    saveVisualizationRecords();
                    
                    appendToLog(QString("实托盘搬入: 匹配到出口的车型%1，已清空").arg(modelName), false);
                    return;
                } else {
                    // 出口位置的车型不匹配，记录异常（出口位置对应索引20，滑槽号2103）
                    QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                    insertExceptionRecord(2103, modelName, "实托盘搬入", "出口车型不匹配", currentDate);
                    appendToLog(QString("实托盘搬入: 最靠近出口的车型%1与%2不匹配，已记录异常").arg(vehicleName).arg(modelName), false);
                    return;
                }
            }
        }
    }
    
    // 如果出口标签为空，从槽位21开始向前查找，找到第一个不为空的槽位
    // 从标签读取数据，确保与显示一致（标签索引21-1对应数组索引20-0）
    for (int i = 20; i >= 0; --i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（标签0是入口）
        
        if (labelIndex < m_realTrayLabels.size() && m_realTrayLabels[labelIndex]) {
            QString labelText = m_realTrayLabels[labelIndex]->text().trimmed();
            
            // 如果标签不为空，说明该槽位有车型
            if (!labelText.isEmpty()) {
                // 找到最靠近出口且不为空的槽位
                appendToLog(QString("实托盘搬入: 找到最靠近出口的槽位%1，车型=%2").arg(i + 1).arg(labelText), false);
                
                if (labelText == trimmedModel) {
                    // 匹配成功，清空该槽位
                    if (i < m_realTraySlots.size()) {
                        m_realTraySlots[i] = "";
                    }
                    m_realTrayLabels[labelIndex]->setText("");
                    
                    // 保存到数据库
                    saveVisualizationRecords();
                    
                    appendToLog(QString("实托盘搬入: 匹配到槽位%1的车型%2，已清空").arg(i + 1).arg(modelName), false);
                    return;
                } else {
                    // 最靠近出口且不为空的槽位车型不匹配，记录异常
                    int slotNo = getSlotNoFromIndex(i, true); // 实托盘
                    QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                    insertExceptionRecord(slotNo, modelName, "实托盘搬入", "出口车型不匹配", currentDate);
                    appendToLog(QString("实托盘搬入: 最靠近出口的槽位%1的车型%2与%3不匹配，已记录异常").arg(i + 1).arg(labelText).arg(modelName), false);
                    return;
                }
            }
        }
    }
    
    // 如果所有槽位都为空，说明没有车型，直接跳过
    appendToLog(QString("实托盘搬入: 所有槽位为空，无法匹配车型%1，跳过").arg(modelName), false);
}

/**
 * @brief 处理空托盘搬入
 * 空托盘是从下往上进入的（从出口向入口方向），所以最上方是入口（索引0-2），最下方是出口（索引18-20）
 * 如果指定了slotNo，从入口往后找，找到最靠近入口且有车型的一行（3个连续槽位）
 * slotNo=4（第8个字节）->2103，对应右边槽位（positionInRow=2），slotNo=5（第9个字节）->2102，对应中间槽位（positionInRow=1），slotNo=6（第10个字节）->2101，对应左边槽位（positionInRow=0）
 * 如果未指定slotNo，从入口开始向后查找，找到最靠近入口且不为空的空托盘槽位
 * 匹配该位置的车型，如果匹配就清空该槽位，不匹配则跳过
 * 注意：入口位置不增加实际便次
 */
void tcpClient::handleEmptyTrayIn(const QString &modelName, int slotNo)
{
    Q_UNUSED(modelName);
    Q_UNUSED(slotNo);
    return; // 路线部品界面已移除，暂不匹配/维护滑槽车型

    QString trimmedModel = modelName.trimmed();
    
    // 如果指定了slotNo，使用新的逻辑
    if (slotNo >= 4 && slotNo <= 6) {
        // 确定slotNo对应的位置（0、1、2）
        // slotNo=4（第一个字节）->2103，对应右边槽位（positionInRow=2）
        // slotNo=5（第二个字节）->2102，对应中间槽位（positionInRow=1）
        // slotNo=6（第三个字节）->2101，对应左边槽位（positionInRow=0）
        // 注意：空托盘搬入指令的slotNo=4、5、6映射为2103、2102、2101（与实托盘相同）
        int positionInRow = 6 - slotNo; // slotNo=4->2, slotNo=5->1, slotNo=6->0

        // 从入口往后找，找到最靠近入口且有车型的一行（3个连续槽位）
        // 最靠近入口的一行是索引0、1、2，如果没有车型，继续往后找（3、4、5等）
        int rowStartIndex = -1;

        // 从最靠近入口的一行开始（索引0、1、2），往后查找
        for (int startIdx = 0; startIdx <= 18; startIdx += 3) {
            // 检查这一行（3个连续槽位）是否至少有一个有车型
            bool hasVehicleInRow = false;
            
            // 检查这一行的3个槽位
            for (int offset = 0; offset < 3 && (startIdx + offset) <= 20; ++offset) {
                int slotIndex = startIdx + offset;
                int labelIndex = slotIndex + 1;
                
                // 如果槽位是索引20，先检查出口标签
                if (slotIndex == 20 && m_emptyTrayLabels.size() > 22 && m_emptyTrayLabels[22]) {
                    QString exitText = m_emptyTrayLabels[22]->text().trimmed();
                    if (!exitText.isEmpty() && exitText != m_emptyTrayExitLabelText) {
                        hasVehicleInRow = true;
                        break;
                    }
                }
                
                // 检查普通槽位标签
                if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
                    QString labelText = m_emptyTrayLabels[labelIndex]->text().trimmed();
                    if (!labelText.isEmpty()) {
                        hasVehicleInRow = true;
                        break;
                    }
                }
            }
            
            // 如果这一行有车型，使用这一行
            if (hasVehicleInRow) {
                rowStartIndex = startIdx;
                break;
            }
        }
        
        // 如果找到了有车型的一行
        if (rowStartIndex >= 0 && rowStartIndex <= 18) {
            // 注意：不再检查出口标签，因为是从入口开始查找
            // 计算目标槽位索引（这一行的第positionInRow个位置）
            int targetSlotIndex = rowStartIndex + positionInRow;
            
            if (targetSlotIndex >= 0 && targetSlotIndex <= 20) {
                int labelIndex = targetSlotIndex + 1; // 标签索引 = 数组索引 + 1（标签0是入口）
                
                
                // 检查目标槽位的标签
                if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
                    QString labelText = m_emptyTrayLabels[labelIndex]->text().trimmed();
                    
                    if (!labelText.isEmpty()) {
                        if (labelText == trimmedModel) {
                            // 匹配成功，清空该槽位（不增加实际便次）
                            if (targetSlotIndex < m_emptyTraySlots.size()) {
                                m_emptyTraySlots[targetSlotIndex] = "";
                            }
                            m_emptyTrayLabels[labelIndex]->setText("");
                            
                            // 保存到数据库
                            saveEmptyTrayVisualizationRecords();
                            
                            appendToLog(QString("空托盘搬入: 匹配到槽位%1（slotNo=%2，位置%3）的车型%4，已清空")
                                       .arg(targetSlotIndex + 1).arg(slotNo).arg(positionInRow + 1).arg(modelName), false);
                            return;
                        } else {
                            // 车型不匹配，记录异常
                            // slotNo=4（第一个字节）->2103
                            // slotNo=5（第二个字节）->2102
                            // slotNo=6（第三个字节）->2101
                            int actualSlotNo = mapSlotNumberToActualSlot(slotNo);
                            QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                            insertExceptionRecord(actualSlotNo, modelName, "空托盘搬入", "入口车型不匹配", currentDate);
                                appendToLog(QString("空托盘搬入: 槽位%1（slotNo=%2，位置%3）的车型%4与%5不匹配，已记录异常").arg(targetSlotIndex + 1).arg(slotNo).arg(positionInRow + 1).arg(labelText).arg(modelName), false);
                            return;
                        }
                    } else {
                        // 目标槽位为空，跳过
                        appendToLog(QString("空托盘搬入: 槽位%1（slotNo=%2，位置%3）为空，跳过")
                                   .arg(targetSlotIndex + 1).arg(slotNo).arg(positionInRow + 1), false);
                        return;
                    }
                }
            }
        } else {
            // 没有找到有车型的一行，跳过
            appendToLog(QString("空托盘搬入: 未找到最靠近入口且有车型的一行（slotNo=%1），跳过").arg(slotNo), false);
            return;
        }
    }
    
    // 如果未指定slotNo或slotNo无效，使用原来的逻辑
    // 从入口开始向后查找，找到第一个不为空的槽位（最靠近入口的位置）
    // 从标签读取数据，确保与显示一致（标签索引1-21对应数组索引0-20）
    for (int i = 0; i <= 20; ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
            QString labelText = m_emptyTrayLabels[labelIndex]->text().trimmed();
            
            // 如果标签不为空，说明该槽位有车型
            if (!labelText.isEmpty()) {
                // 找到最靠近入口且不为空的槽位
                appendToLog(QString("空托盘搬入: 找到最靠近入口的槽位%1，车型=%2").arg(i + 1).arg(labelText), false);
                
                if (labelText == trimmedModel) {
                    // 匹配成功，清空该槽位（不增加实际便次）
                    if (i < m_emptyTraySlots.size()) {
                        m_emptyTraySlots[i] = "";
                    }
                    m_emptyTrayLabels[labelIndex]->setText("");
                    
                    // 保存到数据库
                    saveEmptyTrayVisualizationRecords();
                    
                    appendToLog(QString("空托盘搬入: 匹配到槽位%1的车型%2，已清空").arg(i + 1).arg(modelName), false);
                    return;
                } else {
                    // 最靠近入口且不为空的槽位车型不匹配，记录异常
                    int slotNo = getSlotNoFromIndex(i, false); // 空托盘
                    QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
                    insertExceptionRecord(slotNo, modelName, "空托盘搬入", "入口车型不匹配", currentDate);
                    appendToLog(QString("空托盘搬入: 最靠近入口的槽位%1的车型%2与%3不匹配，已记录异常").arg(i + 1).arg(labelText).arg(modelName), false);
                    return;
                }
            }
        }
    }
    
    // 如果所有槽位都为空，说明没有车型，直接跳过
    appendToLog(QString("空托盘搬入: 所有槽位为空，无法匹配车型%1，跳过").arg(modelName), false);
}

/**
 * @brief 处理空托盘搬出
 * 改为从下往上进入（从出口向入口方向，上下顺序跟实滑槽相反）
 * 从左往右进入（左右顺序跟实滑槽相同：2001->2002->2003）
 * 如果指定了slotNumber，在第一次收到时先推进3个槽位，然后根据slotNumber写入对应位置
 * slotNumber=1或4 -> 左边槽位（索引18，列2003），slotNumber=2或5 -> 中间槽位（索引19，列2002），slotNumber=3或6 -> 右边槽位（索引20，列2001）
 * 如果未指定slotNumber，使用原来的逻辑
 */
void tcpClient::handleEmptyTrayOut(const QString &modelName, int slotNumber)
{
    Q_UNUSED(modelName);
    Q_UNUSED(slotNumber);
    return; // 路线部品界面已移除，暂不维护空滑槽车型

    // 如果指定了slotNumber，使用新的逻辑
    if (slotNumber > 0) {
        // 确定slotNumber对应的位置（从下往上，从左往右：18、19、20）
        // 与实滑槽的左右顺序相同（从左往右），但上下顺序相反（从下往上）
        // 左边（col=0）对应2003，数组索引18；中间（col=1）对应2002，数组索引19；右边（col=2）对应2001，数组索引20
        int positionInRow = -1;
        if (slotNumber == 1 || slotNumber == 4) {
            positionInRow = 18; // 左边槽位（列2003，数组索引18）
        } else if (slotNumber == 2 || slotNumber == 5) {
            positionInRow = 19; // 中间槽位（列2002，数组索引19）
        } else if (slotNumber == 3 || slotNumber == 6) {
            positionInRow = 20; // 右边槽位（列2001，数组索引20）
        }
        
        if (positionInRow >= 18 && positionInRow <= 20) {
            // 如果是第一次（批次计数为0），先推进3个位置（从入口向出口方向）
            if (m_emptyTrayBatchCount == 0) {
                advanceEmptyTrayVisualizationBy3(modelName);
            }
            
            // 根据位置索引写入对应的槽位（从下往上）
            if (positionInRow < m_emptyTraySlots.size()) {
                m_emptyTraySlots[positionInRow] = modelName;
                
                // 更新对应槽的标签显示（标签索引positionInRow+1，跳过入口标签0）
                if ((positionInRow + 1) < m_emptyTrayLabels.size() && m_emptyTrayLabels[positionInRow + 1]) {
                    m_emptyTrayLabels[positionInRow + 1]->setText(modelName);
                }
                
                // 更新批次计数
                m_emptyTrayBatchCount = (m_emptyTrayBatchCount + 1) % 3;
                
                // 保存到数据库
                saveEmptyTrayVisualizationRecords();
                
                appendToLog(QString("空托盘搬出: 车型%1已添加到槽位%2（slotNumber=%3，位置%4，从下往上）")
                           .arg(modelName)
                           .arg(positionInRow + 1)
                           .arg(slotNumber)
                           .arg(positionInRow + 1), false);
                return;
            } else {
                appendToLog(QString("空托盘搬出: 无法添加车型到第%1个槽: %2").arg(positionInRow + 1).arg(modelName), true);
                return;
            }
        }
    }
    
    // 如果未指定slotNumber或slotNumber无效，使用原来的逻辑
    // 先检查是否有任何槽位有内容，如果有就需要推进（检查位置0-20，21个槽位）
    bool hasContent = false;
    for (int i = 0; i < m_emptyTraySlots.size() && i < 21; ++i) {
        if (!m_emptyTraySlots[i].isEmpty()) {
            hasContent = true;
            break;
        }
    }
    
    // 如果有内容，先推进所有车型（从入口向出口方向）
    if (hasContent) {
        advanceEmptyTrayVisualization();
    }
    
    // 在最后一个槽位（数组索引20，对应标签索引21，最靠近出口）添加新车型
    if (m_emptyTraySlots.size() > 20) {
        m_emptyTraySlots[20] = modelName;
    }
    
    // 更新标签显示（数组索引20对应标签索引21）
    if (21 < m_emptyTrayLabels.size() && m_emptyTrayLabels[21]) {
        m_emptyTrayLabels[21]->setText(modelName);
    }
    
    appendToLog(QString("空托盘搬出: 车型%1已添加到槽位21（最靠近出口）%2").arg(modelName).arg(hasContent ? "（已推进）" : ""), false);
    
    // 保存到数据库
    saveEmptyTrayVisualizationRecords();
}

/**
 * @brief 推进空托盘可视化显示3个位置
 * 改为从入口向出口方向推进（从下往上进入，所以需要从入口向出口推进）
 * @param modelName 新进入的车型名称（参数保留用于兼容，但异常记录使用被挤出去的车型）
 */
void tcpClient::advanceEmptyTrayVisualizationBy3(const QString &modelName)
{
    Q_UNUSED(modelName);
    return; // 路线部品界面已移除

    // 从入口向出口方向推进3个位置（从左向右）
    // 数组索引0-20对应21个槽位，索引0是入口，索引20是出口
    
    // 先检查21个槽位是否都满了
    bool allSlotsFull = true;
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        if (m_emptyTraySlots[i].isEmpty()) {
            allSlotsFull = false;
            break;
        }
    }
    
    // 先保存当前状态到临时数组，避免覆盖
    QVector<QString> tempSlots = m_emptyTraySlots;
    
    // 如果21个槽位都满了，先清空最靠近入口的3个槽位（索引0、1、2，最靠近入口），不写入到出口标签
    if (allSlotsFull) {
        // 记录异常信息：最靠近入口的3个槽位（索引0、1、2）被挤出去的车型
        // 空托盘从下往上进入，索引0、1、2是入口（最上方），新车型进入时会挤出去这些位置的车型
        // 滑槽号对应：索引0对应2001，索引1对应2002，索引2对应2003
        QString currentDate = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");
        
        // 记录索引0的异常（滑槽号2001）- 记录被挤出去的车型名称
        if (tempSlots.size() > 0 && !tempSlots[0].isEmpty()) {
            insertExceptionRecord(2001, tempSlots[0], "空托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 记录索引1的异常（滑槽号2002）- 记录被挤出去的车型名称
        if (tempSlots.size() > 1 && !tempSlots[1].isEmpty()) {
            insertExceptionRecord(2002, tempSlots[1], "空托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 记录索引2的异常（滑槽号2003）- 记录被挤出去的车型名称
        if (tempSlots.size() > 2 && !tempSlots[2].isEmpty()) {
            insertExceptionRecord(2003, tempSlots[2], "空托盘搬入", "槽位满，异常取出", currentDate);
        }
        
        // 清空最靠近入口的3个槽位（索引0、1、2），为新车型腾出空间
        m_emptyTraySlots[0] = "";
        m_emptyTraySlots[1] = "";
        m_emptyTraySlots[2] = "";
        
        // 确保出口标签保持初始文本，不写入内容
        if (m_emptyTrayLabels.size() > 22 && m_emptyTrayLabels[22]) {
            m_emptyTrayLabels[22]->setText(m_emptyTrayExitLabelText);
        }
        
        appendToLog("空滑槽21个槽位已满，已清空最靠近入口的3个槽位（索引0、1、2），开始推进所有槽位，已记录异常信息", false);
    } else {
        // 如果没满，使用原来的逻辑处理最前面3个槽位
        // 如果索引0有内容，直接清空（不显示在出口标签），因为从下往上进入，最前面的会被推出
        if (tempSlots.size() > 0 && !tempSlots[0].isEmpty()) {
            // 不显示在出口标签，直接清空索引0
            m_emptyTraySlots[0] = "";
        }
        
        // 如果索引1有内容，移动到索引0
        if (tempSlots.size() > 1 && !tempSlots[1].isEmpty()) {
            if (m_emptyTraySlots.size() > 0) {
                m_emptyTraySlots[0] = tempSlots[1];
                m_emptyTraySlots[1] = "";
            }
        }
        
        // 如果索引2有内容，移动到索引1
        if (tempSlots.size() > 2 && !tempSlots[2].isEmpty()) {
            if (m_emptyTraySlots.size() > 1) {
                m_emptyTraySlots[1] = tempSlots[2];
                m_emptyTraySlots[2] = "";
            }
        }
    }
    
    // 从左向右推进3个位置（从索引3到索引20）
    // 这样所有槽位都会从入口向出口方向移动3个位置，为新的数据腾出空间
    for (int i = 3; i <= 20; ++i) {
        if (i < tempSlots.size() && !tempSlots[i].isEmpty()) {
            // 向左移动3格（向入口方向移动）
            int targetIndex = i - 3;
            if (targetIndex >= 0 && targetIndex < m_emptyTraySlots.size()) {
                m_emptyTraySlots[targetIndex] = tempSlots[i];
                m_emptyTraySlots[i] = "";
            }
        }
    }
    
    // 更新所有滑槽标签显示（标签索引1-21对应数组索引0-20）
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
            m_emptyTrayLabels[labelIndex]->setText(m_emptyTraySlots[i]);
        }
    }
    
    // 清除出口标签（如果索引20为空，确保出口标签保持初始文本）
    if (m_emptyTrayLabels.size() > 22 && m_emptyTrayLabels[22]) {
        if (m_emptyTraySlots.size() <= 20 || m_emptyTraySlots[20].isEmpty()) {
            // 索引20为空，确保出口标签保持初始文本
            m_emptyTrayLabels[22]->setText(m_emptyTrayExitLabelText);
        } else {
            // 如果满槽清空后，索引20可能被移动过来的数据填充，但不应该写入到出口标签
            // 只有在非满槽情况下，索引0的内容才会写入到出口标签（已在上面处理）
        }
    }
    
    // 保存可视化记录到数据库
    saveEmptyTrayVisualizationRecords();
}

/**
 * @brief 推进空托盘可视化显示
 * 改为从入口向出口方向推进（从下往上进入，所以需要从入口向出口推进）
 */
void tcpClient::advanceEmptyTrayVisualization()
{
    return; // 路线部品界面已移除

    // 如果第一个槽位（索引0，最靠近入口）有内容，直接清空（不显示在出口标签）
    // 因为从下往上进入，最前面的会被推出，但不显示在出口标签
    if (m_emptyTraySlots.size() > 0 && !m_emptyTraySlots[0].isEmpty()) {
        m_emptyTraySlots[0] = "";
    }
    
    // 从左到右推进（从索引1到20），每个位置的内容移动到前一个位置（向入口方向移动）
    // 这样索引1的内容会移动到索引0，索引2的内容会移动到索引1，以此类推
    for (int i = 1; i <= 20; ++i) {
        if (i < m_emptyTraySlots.size() && i - 1 >= 0) {
            m_emptyTraySlots[i - 1] = m_emptyTraySlots[i];
            m_emptyTraySlots[i] = "";
        }
    }
    
    // 更新所有标签显示（标签索引1-21对应数组索引0-20）
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
            m_emptyTrayLabels[labelIndex]->setText(m_emptyTraySlots[i]);
        }
    }
    
    // 确保出口标签始终保持初始文本，不显示车型
    if (22 < m_emptyTrayLabels.size() && m_emptyTrayLabels[22]) {
        m_emptyTrayLabels[22]->setText(m_emptyTrayExitLabelText);
    }
}

/**
 * @brief 保存空托盘可视化记录到数据库
 */
void tcpClient::saveEmptyTrayVisualizationRecords()
{
    return; // 路线部品界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过保存空托盘可视化记录";
        return;
    }
    
    QSqlQuery query;
    
    // 先清空旧记录
    if (!query.exec("DELETE FROM empty_tray_visualization_records")) {
        appendToLog("清空空托盘可视化记录表失败: " + query.lastError().text(), true);
        return;
    }
    
    // 插入当前所有槽位的记录（保存位置1-21，21个槽位，数组索引0-20）
    QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");
    query.prepare("INSERT INTO empty_tray_visualization_records (slot_position, vehicle_name, update_time) VALUES (?, ?, ?)");
    
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        if (!m_emptyTraySlots[i].isEmpty()) {
            query.addBindValue(i + 1); // 槽位位置（1-21）
            query.addBindValue(m_emptyTraySlots[i]);
            query.addBindValue(currentTime);
            if (!query.exec()) {
                appendToLog(QString("保存空托盘可视化记录失败（槽位%1）: %2").arg(i + 1).arg(query.lastError().text()), true);
            }
        }
    }
    
    qDebug() << "空托盘可视化记录已保存到数据库";
}

/**
 * @brief 从数据库加载空托盘可视化记录
 */
void tcpClient::loadEmptyTrayVisualizationRecords()
{
    return; // 路线部品界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载空托盘可视化记录";
        return;
    }
    
    // 确保数组已初始化
    if (m_emptyTraySlots.size() != 21) {
        m_emptyTraySlots.resize(21);
        for (int i = 0; i < 21; ++i) {
            m_emptyTraySlots[i] = "";
        }
    }
    
    // 先清空当前数组
    for (int i = 0; i < m_emptyTraySlots.size(); ++i) {
        m_emptyTraySlots[i] = "";
    }
    
    QSqlQuery query("SELECT slot_position, vehicle_name FROM empty_tray_visualization_records ORDER BY slot_position");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询空托盘可视化记录失败:" << query.lastError().text();
        return;
    }
    
    while (query.next()) {
        int slotPosition = query.value(0).toInt();
        QString vehicleName = query.value(1).toString();
        
        // 槽位位置是1-21，数组索引是0-20（槽位位置 = 数组索引 + 1）
        if (slotPosition >= 1 && slotPosition <= 21) {
            int arrayIndex = slotPosition - 1;
            if (arrayIndex < m_emptyTraySlots.size()) {
                m_emptyTraySlots[arrayIndex] = vehicleName;
            }
        }
    }
    
    // 更新标签显示（标签索引1-21对应数组索引0-20）
    for (int i = 0; i < 21 && i < m_emptyTraySlots.size(); ++i) {
        int labelIndex = i + 1; // 标签索引 = 数组索引 + 1（跳过入口标签0）
        if (labelIndex < m_emptyTrayLabels.size() && m_emptyTrayLabels[labelIndex]) {
            m_emptyTrayLabels[labelIndex]->setText(m_emptyTraySlots[i]);
        }
    }
    
    // 确保出口标签始终保持初始文本，不显示车型
    if (22 < m_emptyTrayLabels.size() && m_emptyTrayLabels[22]) {
        m_emptyTrayLabels[22]->setText(m_emptyTrayExitLabelText);
    }
    
    qDebug() << "空托盘可视化记录已从数据库加载";
}

/**
 * @brief 保存统计信息到数据库
 */
void tcpClient::saveStatisticsInfo()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过保存统计信息";
        return;
    }

    QSqlQuery query;
    const QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");

    auto saveOne = [&](const QString &statType, int value, const QString &failMsg) {
        query.prepare("INSERT INTO statistics_info (stat_type, count_value, update_time) VALUES (?, ?, ?) "
                      "ON DUPLICATE KEY UPDATE count_value = ?, update_time = ?");
        query.addBindValue(statType);
        query.addBindValue(value);
        query.addBindValue(currentTime);
        query.addBindValue(value);
        query.addBindValue(currentTime);
        if (!query.exec()) {
            appendToLog(failMsg + query.lastError().text(), true);
        }
    };

    // 兼容旧库的汇总字段
    saveOne(QStringLiteral("planned_count"), m_plannedCount, QStringLiteral("保存第一节便次失败: "));
    saveOne(QStringLiteral("planned_section2"), m_plannedSection2Count, QStringLiteral("保存第二节计划便次失败: "));
    saveOne(QStringLiteral("planned_meal"), m_plannedMealCount, QStringLiteral("保存吃饭计划便次失败: "));
    saveOne(QStringLiteral("actual_count"), m_actualCount, QStringLiteral("保存实际便次汇总失败: "));
    saveOne(QStringLiteral("delayed_count"), m_delayedCount, QStringLiteral("保存第三节便次失败: "));
    saveOne(QStringLiteral("section4_count"), m_section4Count, QStringLiteral("保存第四节便次失败: "));
    saveOne(QStringLiteral("planned_overtime"), m_plannedOvertimeCount, QStringLiteral("保存加班计划便次失败: "));
    saveOne(QStringLiteral("total_count"), m_totalCount, QStringLiteral("保存总数便次失败: "));

    // 分节实际便次（重启后恢复用）
    saveOne(QStringLiteral("section1_actual"), m_section1ActualCount, QStringLiteral("保存第一节实际便次失败: "));
    saveOne(QStringLiteral("section2_actual"), m_section2ActualCount, QStringLiteral("保存第二节实际便次失败: "));
    saveOne(QStringLiteral("section3_actual"), m_section3ActualCount, QStringLiteral("保存第三节实际便次失败: "));
    saveOne(QStringLiteral("section4_actual"), m_section4ActualCount, QStringLiteral("保存第四节实际便次失败: "));
    saveOne(QStringLiteral("meal_actual"), m_mealActualCount, QStringLiteral("保存吃饭实际便次失败: "));
    saveOne(QStringLiteral("overtime_actual"), m_overtimeActualCount, QStringLiteral("保存加班实际便次失败: "));

    qDebug() << "统计信息已保存到数据库";
}

bool tcpClient::isTimeInRange(const QTime &time, const QTime &start, const QTime &end)
{
    if (!start.isValid() || !end.isValid() || start == end) return false;
    return start < end ? (time >= start && time < end) : (time >= start || time < end);
}

QPair<QTime,QTime> tcpClient::actualTimeRange(int row, const QString &shift) const
{
    const auto &v = (shift == QStringLiteral("夜班")) ? m_actualNightTimes : m_actualDayTimes;
    return (row >= 0 && row < v.size()) ? v.at(row) : qMakePair(QTime(), QTime());
}

int tcpClient::getActualStatisticsSectionByTime(const QTime &time, const QString &shift) const
{
    const auto &v = (shift == QStringLiteral("夜班")) ? m_actualNightTimes : m_actualDayTimes;
    for (int i = 0; i < v.size() && i < 6; ++i)
        if (isTimeInRange(time, v[i].first, v[i].second)) return i == 2 ? 0 : (i < 2 ? i + 1 : i);
    return -1;
}

void tcpClient::initActualStatisticsTimeConfig()
{
    if (m_actualDayTimes.size() == 6) return;
    m_actualDayTimes = QVector<QPair<QTime,QTime>>() << qMakePair(QTime(7,30),QTime(9,40)) << qMakePair(QTime(9,40),QTime(11,30)) << qMakePair(QTime(11,30),QTime(12,15)) << qMakePair(QTime(12,15),QTime(14,25)) << qMakePair(QTime(14,25),QTime(16,15)) << qMakePair(QTime(16,15),QTime(18,0));
    m_actualNightTimes = QVector<QPair<QTime,QTime>>() << qMakePair(QTime(17,15),QTime(19,25)) << qMakePair(QTime(19,25),QTime(21,15)) << qMakePair(QTime(21,15),QTime(22,0)) << qMakePair(QTime(22,0),QTime(0,15)) << qMakePair(QTime(0,15),QTime(2,15)) << qMakePair(QTime(2,15),QTime(5,0));
    QSqlQuery q;
    q.exec("CREATE TABLE IF NOT EXISTS actual_statistics_time_config (shift_type VARCHAR(20), slot_index INT, start_time VARCHAR(8), end_time VARCHAR(8), PRIMARY KEY(shift_type,slot_index))");
    bool has = false;
    if (q.exec("SELECT COUNT(*) FROM actual_statistics_time_config") && q.next()) has = q.value(0).toInt() >= 12;
    if (has) loadActualStatisticsTimeConfig(); else saveActualStatisticsTimeConfig();
}

void tcpClient::loadActualStatisticsTimeConfig()
{
    QSqlQuery q("SELECT shift_type,slot_index,start_time,end_time FROM actual_statistics_time_config");
    while (q.next()) {
        auto &v = (q.value(0).toString() == QStringLiteral("夜班")) ? m_actualNightTimes : m_actualDayTimes;
        int i = q.value(1).toInt(); if (i < 0 || i >= 6) continue;
        QTime s = QTime::fromString(q.value(2).toString(), "HH:mm"), e = QTime::fromString(q.value(3).toString(), "HH:mm");
        if (s.isValid() && e.isValid()) v[i] = qMakePair(s,e);
    }
}

void tcpClient::saveActualStatisticsTimeConfig()
{
    QSqlQuery q; q.prepare("INSERT INTO actual_statistics_time_config(shift_type,slot_index,start_time,end_time) VALUES(?,?,?,?) ON DUPLICATE KEY UPDATE start_time=VALUES(start_time),end_time=VALUES(end_time)");
    for (const auto &entry : {qMakePair(QStringLiteral("白班"), m_actualDayTimes), qMakePair(QStringLiteral("夜班"), m_actualNightTimes)})
        for (int i=0;i<entry.second.size();++i) { q.bindValue(0,entry.first); q.bindValue(1,i); q.bindValue(2,entry.second[i].first.toString("HH:mm")); q.bindValue(3,entry.second[i].second.toString("HH:mm")); q.exec(); }
}

void tcpClient::onStatisticsActualHeaderDoubleClicked(int logicalIndex)
{
    if (logicalIndex != 2) return;
    QDialog dlg(this); dlg.setWindowTitle(QStringLiteral("实际便次时间设置"));
    QVBoxLayout *layout = new QVBoxLayout(&dlg); QComboBox *shift = new QComboBox(&dlg); shift->addItems({QStringLiteral("白班"),QStringLiteral("夜班")}); layout->addWidget(shift);
    const QStringList names = {QStringLiteral("第一节"),QStringLiteral("第二节"),QStringLiteral("吃饭时间"),QStringLiteral("第三节"),QStringLiteral("第四节"),QStringLiteral("加班时间")};
    QVector<QTimeEdit*> edits; for (int i=0;i<6;++i) { auto *row=new QHBoxLayout; row->addWidget(new QLabel(names[i],&dlg)); auto *s=new QTimeEdit(&dlg),*e=new QTimeEdit(&dlg); s->setDisplayFormat("HH:mm"); e->setDisplayFormat("HH:mm"); row->addWidget(s); row->addWidget(new QLabel("-",&dlg)); row->addWidget(e); layout->addLayout(row); edits<<s<<e; }
    auto load=[&](){ const auto &v=(shift->currentText()==QStringLiteral("夜班"))?m_actualNightTimes:m_actualDayTimes; for(int i=0;i<6;++i){edits[2*i]->setTime(v[i].first);edits[2*i+1]->setTime(v[i].second);} }; load(); connect(shift,&QComboBox::currentTextChanged,this,[&](const QString&){load();});
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel,&dlg); layout->addWidget(buttons); connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject); connect(buttons,&QDialogButtonBox::accepted,&dlg,[&](){ auto &v=(shift->currentText()==QStringLiteral("夜班"))?m_actualNightTimes:m_actualDayTimes; for(int i=0;i<6;++i)v[i]=qMakePair(edits[2*i]->time(),edits[2*i+1]->time()); for(int i=0;i<6;++i)for(int j=i+1;j<6;++j)if(v[i].first!=v[i].second&&v[j].first!=v[j].second&&(isTimeInRange(v[i].first,v[j].first,v[j].second)||isTimeInRange(v[j].first,v[i].first,v[i].second))) {QMessageBox::warning(&dlg,"时间冲突","时间范围不能重叠");return;} saveActualStatisticsTimeConfig(); updateStatisticsTableDisplay(); dlg.accept(); }); dlg.exec();
}

/**
 * @brief 从数据库加载统计信息
 */
void tcpClient::loadStatisticsInfo()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载统计信息";
        return;
    }

    // 检查统计表格是否已创建
    if (!statisticsTableWidget) {
        qDebug() << "统计信息表格未创建，跳过加载统计信息";
        return;
    }

    QSqlQuery query("SELECT stat_type, count_value FROM statistics_info");
    if (query.lastError().isValid()) {
        qDebug() << "查询统计信息失败:" << query.lastError().text();
        return;
    }

    bool hasSectionActualKeys = false;
    int legacyActualCount = -1;

    while (query.next()) {
        const QString statType = query.value(0).toString();
        const int countValue = query.value(1).toInt();

        if (statType == "planned_count") {
            m_plannedCount = countValue;
            m_displayedPlannedCount = countValue;
            m_planTotal = m_plannedCount;
            if (m_currentDisplayShift == "current" && plannedCountLabel) {
                plannedCountLabel->setText(QString("第一节便次：%1便").arg(m_plannedCount));
            }
        } else if (statType == "planned_section2") {
            m_plannedSection2Count = countValue;
        } else if (statType == "planned_overtime") {
            m_plannedOvertimeCount = countValue;
        } else if (statType == "planned_meal") {
            m_plannedMealCount = countValue;
        } else if (statType == "actual_count") {
            legacyActualCount = countValue;
            m_actualCount = countValue;
            m_displayedActualCount = countValue;
            if (m_currentDisplayShift == "current" && actualCountLabel) {
                actualCountLabel->setText(QString("第二节便次：%1便").arg(m_actualCount));
            }
        } else if (statType == "delayed_count") {
            m_delayedCount = countValue;
            m_displayedDelayedCount = countValue;
            if (m_currentDisplayShift == "current" && delayedCountLabel) {
                delayedCountLabel->setText(QString("第三节便次：%1便").arg(m_delayedCount));
            }
        } else if (statType == "section4_count") {
            m_section4Count = countValue;
            m_displayedSection4Count = countValue;
            if (section4CountLabel) {
                section4CountLabel->setText(QString("第四节便次：%1便").arg(m_section4Count));
            }
        } else if (statType == "total_count") {
            m_totalCount = countValue;
            m_displayedTotalCount = countValue;
            if (totalCountLabel) {
                totalCountLabel->setText(QString("总数便次：%1便").arg(m_totalCount));
            }
        } else if (statType == "section1_actual") {
            hasSectionActualKeys = true;
            m_section1ActualCount = countValue;
        } else if (statType == "section2_actual") {
            hasSectionActualKeys = true;
            m_section2ActualCount = countValue;
        } else if (statType == "section3_actual") {
            hasSectionActualKeys = true;
            m_section3ActualCount = countValue;
        } else if (statType == "section4_actual") {
            hasSectionActualKeys = true;
            m_section4ActualCount = countValue;
        } else if (statType == "meal_actual") {
            hasSectionActualKeys = true;
            m_mealActualCount = countValue;
        } else if (statType == "overtime_actual") {
            hasSectionActualKeys = true;
            m_overtimeActualCount = countValue;
        }
    }

    // 旧库只有汇总 actual_count：兼容放入第四节
    if (!hasSectionActualKeys && legacyActualCount > 0) {
        m_section1ActualCount = m_section2ActualCount = m_section3ActualCount = 0;
        m_mealActualCount = 0;
        m_overtimeActualCount = 0;
        m_section4ActualCount = legacyActualCount;
    }

    m_actualCount = m_section1ActualCount + m_section2ActualCount + m_section3ActualCount
                    + m_section4ActualCount;
    if (m_currentDisplayShift == "current") {
        m_displayedSection1ActualCount = m_section1ActualCount;
        m_displayedSection2ActualCount = m_section2ActualCount;
        m_displayedSection3ActualCount = m_section3ActualCount;
        m_displayedSection4ActualCount = m_section4ActualCount;
        m_displayedMealActualCount = m_mealActualCount;
        m_displayedOvertimeActualCount = m_overtimeActualCount;
        m_displayedActualCount = m_actualCount;
    }

    updateTotalCountDisplay();
    updateStatisticsTableDisplay();

    if (shiftDisplayButton) {
        updateShiftDisplayButton();
    }

    qDebug() << "统计信息已从数据库加载"
             << "s1=" << m_section1ActualCount
             << "s2=" << m_section2ActualCount
             << "s3=" << m_section3ActualCount
             << "s4=" << m_section4ActualCount
             << "meal=" << m_mealActualCount
             << "ot=" << m_overtimeActualCount;
}

/**
 * @brief 插入异常记录到数据库
 */
void tcpClient::insertExceptionRecord(int slotNo, const QString &modelName, const QString &status, const QString &exceptionInfo, const QString &date)
{
    Q_UNUSED(slotNo);
    Q_UNUSED(modelName);
    Q_UNUSED(status);
    Q_UNUSED(exceptionInfo);
    Q_UNUSED(date);
    return; // 异常记录界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过插入异常记录";
        return;
    }
    
    QSqlQuery query;
    query.prepare("INSERT INTO exception_records (slot_no, model_name, status, exception_info, date) VALUES (?, ?, ?, ?, ?)");
    query.addBindValue(slotNo);
    query.addBindValue(modelName);
    query.addBindValue(status);
    query.addBindValue(exceptionInfo);
    query.addBindValue(date);
    if (!query.exec()) {
        appendToLog("插入异常记录失败: " + query.lastError().text(), true);
        qWarning() << "插入异常记录失败:" << query.lastError().text();
    } else {
        qDebug() << QString("异常记录已插入: 滑槽号=%1, 车型=%2, 状态=%3, 异常信息=%4, 日期=%5")
                    .arg(slotNo).arg(modelName).arg(status).arg(exceptionInfo).arg(date);

        appendToLog(QString("【异常记录】滑槽号=%1, 车型=%2, 状态=%3, %4, 时间=%5")
                        .arg(slotNo)
                        .arg(modelName)
                        .arg(status)
                        .arg(exceptionInfo)
                        .arg(date),
                    true);

        if (m_enableExceptionPopup) {
            const QString msg =
                QString("【异常记录】\n滑槽号：%1\n车型名称：%2\n送入送出状态：%3\n异常信息：%4\n时间：%5")
                    .arg(slotNo)
                    .arg(modelName)
                    .arg(status)
                    .arg(exceptionInfo)
                    .arg(date);
            m_pendingExceptionMessages.append(msg);
        }
        
        // 同时更新表格显示（仅当该记录属于当前班次时才显示）
        if (exceptionTableWidget) {
            // 解析记录时间
            QDateTime recordDateTime = QDateTime::fromString(date, "yyyy-MM-dd HH:mm:ss");
            if (recordDateTime.isValid()) {
                // 如果班次设置未加载，先加载
                if (!m_shiftConfigLoaded) {
                    loadShiftConfig();
                }
                
                QString currentShift = getCurrentShift();
                QDateTime now = QDateTime::currentDateTime();
                QDate today = now.date();
                
                // 计算当前班次的时间范围（使用数据库中的班次设置）
                QDateTime shiftStartTime, shiftEndTime;
                if (currentShift == "白班") {
                    // 白班：当天 dayShiftStart - dayShiftEnd
                    shiftStartTime = QDateTime(today, m_dayShiftStart);
                    shiftEndTime = QDateTime(today, m_dayShiftEnd);
                } else {
                    // 夜班：当天 nightShiftStart - 次日 nightShiftEnd（需要加载当天和隔天的数据）
                    shiftStartTime = QDateTime(today, m_nightShiftStart);
                    shiftEndTime = QDateTime(today.addDays(1), m_nightShiftEnd);
                }
                
                // 判断记录是否在当前班次的时间范围内
                bool isInShift = false;
                if (currentShift == "白班") {
                    // 白班：当天 dayShiftStart - dayShiftEnd
                    isInShift = (recordDateTime.date() == today && 
                                recordDateTime >= shiftStartTime && 
                                recordDateTime < shiftEndTime);
                } else {
                    // 夜班：当天 nightShiftStart - 次日 nightShiftEnd（包括当天和隔天的数据）
                    isInShift = (recordDateTime >= shiftStartTime && recordDateTime < shiftEndTime);
                }
                
                // 只显示当前班次的记录
                if (isInShift) {
                    exceptionTableWidget->insertRow(0);
                    
                    // 滑槽号
                    QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(slotNo));
                    item0->setTextAlignment(Qt::AlignCenter);
                    exceptionTableWidget->setItem(0, 0, item0);
                    
                    // 车型名称
                    QTableWidgetItem* item1 = new QTableWidgetItem(modelName);
                    item1->setTextAlignment(Qt::AlignCenter);
                    exceptionTableWidget->setItem(0, 1, item1);
                    
                    // 送入送出状态
                    QTableWidgetItem* item2 = new QTableWidgetItem(status);
                    item2->setTextAlignment(Qt::AlignCenter);
                    exceptionTableWidget->setItem(0, 2, item2);
                    
                    // 异常信息
                    QTableWidgetItem* item3 = new QTableWidgetItem(exceptionInfo);
                    item3->setTextAlignment(Qt::AlignCenter);
                    exceptionTableWidget->setItem(0, 3, item3);
                    
                    // 日期
                    QTableWidgetItem* item4 = new QTableWidgetItem(date);
                    item4->setTextAlignment(Qt::AlignCenter);
                    exceptionTableWidget->setItem(0, 4, item4);
                }
            }
        }
    }
}

/**
 * @brief 从数据库加载异常记录（仅加载当前班次的记录）
 */
void tcpClient::loadExceptionRecords()
{
    return; // 异常记录界面已移除

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载异常记录";
        return;
    }
    
    // 检查表格是否已创建
    if (!exceptionTableWidget) {
        qDebug() << "异常表格未创建，跳过加载异常记录";
        return;
    }
    
    // 清空表格
    exceptionTableWidget->setRowCount(0);
    
    // 确保班次设置已加载（如果未加载，先加载）
    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    
    // 获取当前班次（使用最新的班次设置）
    QString currentShift = getCurrentShift();
    QDateTime now = QDateTime::currentDateTime();
    QDate today = now.date();
    
    // 计算当前班次的时间范围（使用数据库中的班次设置）
    QDateTime shiftStartTime, shiftEndTime;
    if (currentShift == "白班") {
        // 白班：当天 dayShiftStart - dayShiftEnd
        shiftStartTime = QDateTime(today, m_dayShiftStart);
        shiftEndTime = QDateTime(today, m_dayShiftEnd);
    } else {
        // 夜班：当天 nightShiftStart - 次日 nightShiftEnd（需要加载当天和隔天的数据）
        shiftStartTime = QDateTime(today, m_nightShiftStart);
        shiftEndTime = QDateTime(today.addDays(1), m_nightShiftEnd);
    }
    
    qDebug() << QString("loadExceptionRecords: 当前班次=%1, 时间范围=%2 到 %3")
                .arg(currentShift)
                .arg(shiftStartTime.toString("yyyy-MM-dd HH:mm:ss"))
                .arg(shiftEndTime.toString("yyyy-MM-dd HH:mm:ss"));
    
    // 查询所有异常记录
    QSqlQuery query("SELECT slot_no, model_name, status, exception_info, date FROM exception_records ORDER BY id DESC");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询异常记录失败:" << query.lastError().text();
        return;
    }
    
    int row = 0;
    while (query.next()) {
        int slotNo = query.value(0).toInt();
        QString modelName = query.value(1).toString();
        QString status = query.value(2).toString();
        QString exceptionInfo = query.value(3).toString();
        QString dateStr = query.value(4).toString();
        
        // 解析记录时间
        QDateTime recordDateTime = QDateTime::fromString(dateStr, "yyyy-MM-dd HH:mm:ss");
        if (!recordDateTime.isValid()) {
            // 如果日期格式不正确，跳过该记录
            continue;
        }
        
        // 判断记录是否在当前班次的时间范围内
        // 使用更严格的时间范围判断，确保只加载当前班次的数据
        bool isInShift = false;
        if (currentShift == "白班") {
            // 白班：当天 dayShiftStart - dayShiftEnd（不跨天）
            // 必须同时满足：日期是今天，且时间在范围内
            isInShift = (recordDateTime.date() == today && 
                        recordDateTime >= shiftStartTime && 
                        recordDateTime < shiftEndTime);
        } else {
            // 夜班：当天 nightShiftStart - 次日 nightShiftEnd（跨天）
            // 必须满足：时间在范围内，且不能是前一个夜班的数据
            // 通过比较记录日期和当前日期，确保只加载当前夜班的数据
            QDate recordDate = recordDateTime.date();
            if (recordDate == today || recordDate == today.addDays(1)) {
                // 记录日期是今天或明天，且时间在范围内
                isInShift = (recordDateTime >= shiftStartTime && recordDateTime < shiftEndTime);
            } else {
                // 记录日期不是今天或明天，肯定不是当前班次的数据
                isInShift = false;
            }
        }
        
        // 只显示当前班次的记录
        if (!isInShift) {
            continue;
        }
        
        exceptionTableWidget->insertRow(row);
        
        // 滑槽号
        QTableWidgetItem* item0 = new QTableWidgetItem(QString::number(slotNo));
        item0->setTextAlignment(Qt::AlignCenter);
        exceptionTableWidget->setItem(row, 0, item0);
        
        // 车型名称
        QTableWidgetItem* item1 = new QTableWidgetItem(modelName);
        item1->setTextAlignment(Qt::AlignCenter);
        exceptionTableWidget->setItem(row, 1, item1);
        
        // 送入送出状态
        QTableWidgetItem* item2 = new QTableWidgetItem(status);
        item2->setTextAlignment(Qt::AlignCenter);
        exceptionTableWidget->setItem(row, 2, item2);
        
        // 异常信息
        QTableWidgetItem* item3 = new QTableWidgetItem(exceptionInfo);
        item3->setTextAlignment(Qt::AlignCenter);
        exceptionTableWidget->setItem(row, 3, item3);
        
        // 日期
        QTableWidgetItem* item4 = new QTableWidgetItem(dateStr);
        item4->setTextAlignment(Qt::AlignCenter);
        exceptionTableWidget->setItem(row, 4, item4);
        
        row++;
    }
    
    qDebug() << QString("异常记录已从数据库加载（当前班次：%1），共%2条").arg(currentShift).arg(row);
}

/**
 * @brief 初始化班次记录表
 */
void tcpClient::initShiftTable()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过初始化班次记录表";
        return;
    }
    
    QSqlQuery query;
    // 班次记录表
    if (query.exec("CREATE TABLE IF NOT EXISTS shift_records ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "shift_type VARCHAR(20),"
                   "actual_count INT,"
                   "shift_date DATE,"
                   "shift_time TIME,"
                   "create_time DATETIME)")) {
        qDebug() << "班次记录表创建/检查成功";
    } else {
        qWarning() << "班次记录表创建失败:" << query.lastError().text();
    }
}

/**
 * @brief 检查班次变化
 * 根据数据库中的班次设置，在班次切换时间保存记录并清零
 * 班次切换时会重置统计并刷新仍在使用的班次数据
 */
void tcpClient::checkShiftChange()
{
    // 如果班次设置未加载，先加载
    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    
    QDateTime now = QDateTime::currentDateTime();
    QTime currentTime = now.time();
    QDate currentDate = now.date();
    
    // 使用从数据库读取的班次设置
    QTime dayShiftStart = m_dayShiftStart;
    QTime nightShiftStart = m_nightShiftStart;
    
    // 检查是否是白班开始时间
    if (currentTime.hour() == dayShiftStart.hour() && currentTime.minute() == dayShiftStart.minute()) {
        // 获取当前班次（使用保存的班次设置）
        QString currentShift = getCurrentShift();
        // 获取前一个班次（夜班）
        QString previousShift = (currentShift == "白班") ? "夜班" : "白班";
        
        // 保存当前实际便次到数据库（前一个班次记录）
        saveShiftRecord(previousShift);
        
        // 清零四节实际便次及吃饭/加班时间，开始记录新班次数据
        m_section1ActualCount = m_section2ActualCount = m_section3ActualCount = m_section4ActualCount = 0;
        m_mealActualCount = 0;
        m_overtimeActualCount = 0;
        m_actualCount = 0;
        m_displayedSection1ActualCount = m_displayedSection2ActualCount = m_displayedSection3ActualCount = m_displayedSection4ActualCount = 0;
        m_displayedMealActualCount = 0;
        m_displayedOvertimeActualCount = 0;
        m_displayedActualCount = 0;
        if (m_currentDisplayShift == "current" && actualCountLabel) {
            actualCountLabel->setText(QString("第二节便次：%1便").arg(m_actualCount));
        }
        updateTotalCountDisplay();
        saveStatisticsInfo();
        
        // 如果当前正在显示总成指示表页面且是当前表格模式，清空UI并重新加载
        if (ui->stackedWidget->currentIndex() == 5 && !m_isHistoryTableMode && assemblyIndicatorTable) {
            // 清空UI表格的时间列数据（列6开始）
            bool wasBlocked = assemblyIndicatorTable->blockSignals(true);
            try {
                for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                    int assemblyRow = row;
                    int planRow = row + 1;
                    int actualRow = row + 2;
                    // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                        if (assemblyItem) {
                            assemblyItem->setText("");
                            // 重置背景色为默认（白色）
                            assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                            assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                    // 清空计划行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                        if (planItem) {
                            planItem->setText("");
                            // 重置背景色为默认（白色）
                            planItem->setBackground(QBrush(QColor(255, 255, 255)));
                            planItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                    // 清空实际行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                        if (actualItem) {
                            actualItem->setText("");
                            // 重置背景色为默认（白色）
                            actualItem->setBackground(QBrush(QColor(255, 255, 255)));
                            actualItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                }
            } catch (...) {
                assemblyIndicatorTable->blockSignals(wasBlocked);
                throw;
            }
            assemblyIndicatorTable->blockSignals(wasBlocked);
            
            // 重新加载当前班次数据
            loadAssemblyIndicatorFromDb(currentDate, currentShift);
            appendToLog(QString("班次切换：已清空并重新加载总成指示表当前表格（%1数据）").arg(currentShift), false);
        }
        
        appendToLog(QString("班次切换：%1结束，实际便次已保存。%2开始，实际便次已清零").arg(previousShift).arg(currentShift), false);
        
        // 更新工程组统计的班次按钮
        if (projectGroupShiftButton) {
            projectGroupShiftButton->setText(currentShift);
        }
        // 如果当前正在显示工程组记录页面，更新统计表格
        if (ui->stackedWidget->currentWidget() == projectGroupPage) {
            updateProjectGroupStatistics();
        }
        
        // 重新加载异常记录（显示新班次的记录）
        clearProductionInstructionRealtimeRecords();
        loadExceptionRecords();
    }
    // 检查是否是夜班开始时间
    else if (currentTime.hour() == nightShiftStart.hour() && currentTime.minute() == nightShiftStart.minute()) {
        // 获取当前班次（使用保存的班次设置）
        QString currentShift = getCurrentShift();
        // 获取前一个班次（白班）
        QString previousShift = (currentShift == "白班") ? "夜班" : "白班";
        
        // 保存当前实际便次到数据库（前一个班次记录）
        saveShiftRecord(previousShift);
        
        // 清零四节实际便次及吃饭/加班时间，开始记录新班次数据
        m_section1ActualCount = m_section2ActualCount = m_section3ActualCount = m_section4ActualCount = 0;
        m_mealActualCount = 0;
        m_overtimeActualCount = 0;
        m_actualCount = 0;
        m_displayedSection1ActualCount = m_displayedSection2ActualCount = m_displayedSection3ActualCount = m_displayedSection4ActualCount = 0;
        m_displayedMealActualCount = 0;
        m_displayedOvertimeActualCount = 0;
        m_displayedActualCount = 0;
        if (m_currentDisplayShift == "current" && actualCountLabel) {
            actualCountLabel->setText(QString("第二节便次：%1便").arg(m_actualCount));
        }
        updateTotalCountDisplay();
        saveStatisticsInfo();
        
        // 清空总成指示表当前班次的数据（数据库）
        // 夜班可能跨天，需要判断日期
        QDate shiftDate = currentDate;
        // 如果当前时间是夜班开始时间，夜班数据属于今天
        // 但如果是在凌晨（白班开始之前），夜班数据应该属于昨天
        if (currentTime.hour() < dayShiftStart.hour() || 
            (currentTime.hour() == dayShiftStart.hour() && currentTime.minute() < dayShiftStart.minute())) {
            // 凌晨时段，夜班数据属于昨天
            shiftDate = currentDate.addDays(-1);
        }
        // 如果当前正在显示总成指示表页面且是当前表格模式，清空UI并重新加载
        if (ui->stackedWidget->currentIndex() == 5 && !m_isHistoryTableMode && assemblyIndicatorTable) {
            // 清空UI表格的时间列数据（列6开始）
            bool wasBlocked = assemblyIndicatorTable->blockSignals(true);
            try {
                for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                    int assemblyRow = row;
                    int planRow = row + 1;
                    int actualRow = row + 2;
                    // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                        if (assemblyItem) {
                            assemblyItem->setText("");
                            // 重置背景色为默认（白色）
                            assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                            assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                    // 清空计划行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                        if (planItem) {
                            planItem->setText("");
                            // 重置背景色为默认（白色）
                            planItem->setBackground(QBrush(QColor(255, 255, 255)));
                            planItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                    // 清空实际行的所有时间列（列6开始，跳过休息列22）
                    for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                        if (col == 22) {
                            continue; // 跳过休息列
                        }
                        QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                        if (actualItem) {
                            actualItem->setText("");
                            // 重置背景色为默认（白色）
                            actualItem->setBackground(QBrush(QColor(255, 255, 255)));
                            actualItem->setForeground(QBrush(QColor(0, 0, 0)));
                        }
                    }
                }
            } catch (...) {
                assemblyIndicatorTable->blockSignals(wasBlocked);
                throw;
            }
            assemblyIndicatorTable->blockSignals(wasBlocked);
            
            // 重新加载当前班次数据
            loadAssemblyIndicatorFromDb(shiftDate, currentShift);
            appendToLog(QString("班次切换：已清空并重新加载总成指示表当前表格（%1数据）").arg(currentShift), false);
        }
        
        appendToLog(QString("班次切换：%1结束，实际便次已保存。%2开始，实际便次已清零").arg(previousShift).arg(currentShift), false);
        
        // 更新工程组统计的班次按钮
        if (projectGroupShiftButton) {
            projectGroupShiftButton->setText(currentShift);
        }
        // 如果当前正在显示工程组记录页面，更新统计表格
        if (ui->stackedWidget->currentWidget() == projectGroupPage) {
            updateProjectGroupStatistics();
        }
        
        // 重新加载异常记录（显示新班次的记录）
        clearProductionInstructionRealtimeRecords();
        loadExceptionRecords();
    }
}

/**
 * @brief 保存班次记录到数据库
 * @param shiftType 班次类型（"白班"或"夜班"）
 */
void tcpClient::saveShiftRecord(const QString &shiftType)
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过保存班次记录";
        return;
    }
    
    QDateTime now = QDateTime::currentDateTime();
    QDate currentDate = now.date();
    QTime currentTime = now.time();
    
    // 如果是保存夜班记录，且当前时间是7:15，日期应该是昨天
    if (shiftType == "夜班" && currentTime.hour() == 7 && currentTime.minute() == 15) {
        currentDate = currentDate.addDays(-1);
    }
    
    QSqlQuery query;
    query.prepare("INSERT INTO shift_records (shift_type, actual_count, shift_date, shift_time, create_time) "
                  "VALUES (?, ?, ?, ?, ?)");
    query.addBindValue(shiftType);
    query.addBindValue(m_actualCount);
    query.addBindValue(currentDate.toString("yyyy-MM-dd"));
    query.addBindValue(currentTime.toString("hh:mm:ss"));
    query.addBindValue(now.toString("yyyy-MM-dd hh:mm:ss"));
    
    if (!query.exec()) {
        appendToLog(QString("保存%1记录失败: %2").arg(shiftType).arg(query.lastError().text()), true);
        qWarning() << "保存班次记录失败:" << query.lastError().text();
    } else {
        appendToLog(QString("已保存%1记录：实际便次=%2便，日期=%3，时间=%4")
                   .arg(shiftType)
                   .arg(m_actualCount)
                   .arg(currentDate.toString("yyyy-MM-dd"))
                   .arg(currentTime.toString("hh:mm:ss")), false);
        qDebug() << QString("班次记录已保存：%1，实际便次=%2").arg(shiftType).arg(m_actualCount);
    }
}

/**
 * @brief 初始化班次设置表
 */
void tcpClient::initShiftConfigTable()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过初始化班次设置表";
        return;
    }
    
    QSqlQuery query;
    // 班次设置表
    if (query.exec("CREATE TABLE IF NOT EXISTS shift_config ("
                   "id INT PRIMARY KEY AUTO_INCREMENT,"
                   "shift_type VARCHAR(20) UNIQUE,"
                   "start_time TIME,"
                   "end_time TIME,"
                   "update_time VARCHAR(255))")) {
        qDebug() << "班次设置表创建/检查成功";
    } else {
        qWarning() << "班次设置表创建失败:" << query.lastError().text();
    }
}

/**
 * @brief 保存班次设置到数据库
 */
void tcpClient::saveShiftConfig()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        QMessageBox::warning(this, "错误", "数据库未连接，无法保存班次设置！");
        return;
    }
    
    if (!timeEditDayShiftStart || !timeEditDayShiftEnd || 
        !timeEditNightShiftStart || !timeEditNightShiftEnd) {
        QMessageBox::warning(this, "错误", "班次设置控件未初始化！");
        return;
    }
    
    QTime dayShiftStart = timeEditDayShiftStart->time();
    QTime dayShiftEnd = timeEditDayShiftEnd->time();
    QTime nightShiftStart = timeEditNightShiftStart->time();
    QTime nightShiftEnd = timeEditNightShiftEnd->time();
    
    QString currentTime = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");
    QSqlQuery query;
    
    // 保存白班设置
    query.prepare("INSERT INTO shift_config (shift_type, start_time, end_time, update_time) VALUES (?, ?, ?, ?) "
                  "ON DUPLICATE KEY UPDATE start_time = ?, end_time = ?, update_time = ?");
    query.addBindValue("白班");
    query.addBindValue(dayShiftStart.toString("HH:mm:ss"));
    query.addBindValue(dayShiftEnd.toString("HH:mm:ss"));
    query.addBindValue(currentTime);
    query.addBindValue(dayShiftStart.toString("HH:mm:ss"));
    query.addBindValue(dayShiftEnd.toString("HH:mm:ss"));
    query.addBindValue(currentTime);
    
    if (!query.exec()) {
        appendToLog("保存白班设置失败: " + query.lastError().text(), true);
        QMessageBox::warning(this, "保存失败", "保存白班设置失败: " + query.lastError().text());
        return;
    }
    
    // 保存夜班设置
    query.prepare("INSERT INTO shift_config (shift_type, start_time, end_time, update_time) VALUES (?, ?, ?, ?) "
                  "ON DUPLICATE KEY UPDATE start_time = ?, end_time = ?, update_time = ?");
    query.addBindValue("夜班");
    query.addBindValue(nightShiftStart.toString("HH:mm:ss"));
    query.addBindValue(nightShiftEnd.toString("HH:mm:ss"));
    query.addBindValue(currentTime);
    query.addBindValue(nightShiftStart.toString("HH:mm:ss"));
    query.addBindValue(nightShiftEnd.toString("HH:mm:ss"));
    query.addBindValue(currentTime);
    
    if (!query.exec()) {
        appendToLog("保存夜班设置失败: " + query.lastError().text(), true);
        QMessageBox::warning(this, "保存失败", "保存夜班设置失败: " + query.lastError().text());
        return;
    }
    
    // 更新成员变量
    m_dayShiftStart = dayShiftStart;
    m_dayShiftEnd = dayShiftEnd;
    m_nightShiftStart = nightShiftStart;
    m_nightShiftEnd = nightShiftEnd;
    m_shiftConfigLoaded = true;
    
    appendToLog(QString("班次设置已保存: 白班 %1-%2, 夜班 %3-%4")
                .arg(dayShiftStart.toString("HH:mm"))
                .arg(dayShiftEnd.toString("HH:mm"))
                .arg(nightShiftStart.toString("HH:mm"))
                .arg(nightShiftEnd.toString("HH:mm")));
    
    // 确保使用最新的班次设置刷新相关表格
    // 注意：成员变量已经更新，getCurrentShift() 会使用新的班次设置
    QString currentShift = getCurrentShift();
    qDebug() << QString("班次设置已更新，当前班次: %1, 开始刷新表格").arg(currentShift);
    qDebug() << QString("白班: %1-%2, 夜班: %3-%4")
                .arg(m_dayShiftStart.toString("HH:mm"))
                .arg(m_dayShiftEnd.toString("HH:mm"))
                .arg(m_nightShiftStart.toString("HH:mm"))
                .arg(m_nightShiftEnd.toString("HH:mm"));
    
    // 刷新相关表格（根据新的班次设置重新加载数据）
    loadExceptionRecords();           // 刷新异常记录表格
    updateProjectGroupStatistics();   // 刷新工程组记录表格
    
    appendToLog(QString("表格已根据新的班次设置刷新（当前班次: %1）").arg(currentShift), false);
    
    QMessageBox::information(this, "保存成功", 
                            QString("班次设置已保存！\n\n"
                                   "白班: %1 - %2\n"
                                   "夜班: %3 - %4\n\n"
                                   "相关表格已自动刷新")
                            .arg(dayShiftStart.toString("HH:mm"))
                            .arg(dayShiftEnd.toString("HH:mm"))
                            .arg(nightShiftStart.toString("HH:mm"))
                            .arg(nightShiftEnd.toString("HH:mm")));
}

/**
 * @brief 从数据库加载班次设置
 */
void tcpClient::loadShiftConfig()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载班次设置";
        return;
    }
    
    if (!timeEditDayShiftStart || !timeEditDayShiftEnd || 
        !timeEditNightShiftStart || !timeEditNightShiftEnd) {
        qDebug() << "班次设置控件未初始化，跳过加载班次设置";
        return;
    }
    
    QSqlQuery query("SELECT shift_type, start_time, end_time FROM shift_config");
    
    if (query.lastError().isValid()) {
        qDebug() << "查询班次设置失败:" << query.lastError().text();
        return;
    }
    
    while (query.next()) {
        QString shiftType = query.value(0).toString();
        QString startTimeStr = query.value(1).toString();
        QString endTimeStr = query.value(2).toString();
        
        QTime startTime = QTime::fromString(startTimeStr, "HH:mm:ss");
        QTime endTime = QTime::fromString(endTimeStr, "HH:mm:ss");
        
        if (shiftType == "白班") {
            if (startTime.isValid()) {
                m_dayShiftStart = startTime;
                if (timeEditDayShiftStart) {
                    timeEditDayShiftStart->setTime(startTime);
                }
            }
            if (endTime.isValid()) {
                m_dayShiftEnd = endTime;
                if (timeEditDayShiftEnd) {
                    timeEditDayShiftEnd->setTime(endTime);
                }
            }
        } else if (shiftType == "夜班") {
            if (startTime.isValid()) {
                m_nightShiftStart = startTime;
                if (timeEditNightShiftStart) {
                    timeEditNightShiftStart->setTime(startTime);
                }
            }
            if (endTime.isValid()) {
                m_nightShiftEnd = endTime;
                if (timeEditNightShiftEnd) {
                    timeEditNightShiftEnd->setTime(endTime);
                }
            }
        }
    }
    
    m_shiftConfigLoaded = true;
    qDebug() << QString("班次设置已从数据库加载: 白班 %1-%2, 夜班 %3-%4")
                .arg(m_dayShiftStart.toString("HH:mm"))
                .arg(m_dayShiftEnd.toString("HH:mm"))
                .arg(m_nightShiftStart.toString("HH:mm"))
                .arg(m_nightShiftEnd.toString("HH:mm"));
}

/**
 * @brief 保存班次设置按钮点击处理
 */
void tcpClient::onSaveShiftConfigClicked()
{
    saveShiftConfig();
}

/**
 * @brief 构建可视化数据JSON对象
 * @return JSON对象
 */
QJsonObject tcpClient::buildVisualizationData()
{
    QJsonObject root;
    root["action"] = "show";
    root["type"] = "AGT Transport";
    
    // 统计信息
    QJsonObject statistics;
    statistics["planned_count"] = m_plannedCount;   // 第一节便次
    statistics["actual_count"] = m_actualCount;    // 第二节便次
    statistics["delayed_count"] = m_delayedCount;  // 第三节便次
    statistics["section4_count"] = m_section4Count; // 第四节便次
    statistics["total_count"] = m_totalCount;      // 总数便次
    root["statistics"] = statistics;
    
    // 两个7行×3车型的路上区表，按“从上到下、每行车型1到车型3”展开为21个槽位。
    // 上报只发纯车型名，不含测试用的代码显示行。
    const auto buildTraySlots = [this](const QTableWidget *table, int firstVehicleColumn) {
        QJsonArray traySlots;
        for (int row = 0; row < ProductionInstructionColumn::kInTransitRowCount; ++row) {
            for (int offset = 0; offset < 3; ++offset) {
                QString modelName;
                if (table && row < table->rowCount()) {
                    modelName = inTransitVehicleNameFromItem(table->item(row, firstVehicleColumn + offset));
                }
                traySlots.append(modelName);
            }
        }
        return traySlots;
    };

    root["real_tray_slots"] =
        buildTraySlots(m_productionInstructionServerInTransitTable,
                       ProductionInstructionColumn::kInTransitVehicleFirst);
    root["empty_tray_slots"] =
        buildTraySlots(m_productionInstructionPlcInTransitTable,
                       ProductionInstructionColumn::kPlcInTransitVehicleFirst);
    
    return root;
}

/**
 * @brief 心跳完成：停止pong超时检测、清零重发计数、关闭通讯超时提示（pong与总装计划/零件应答共用）
 */
void tcpClient::markServerHeartbeatAlive()
{
    m_serverHeartbeatPongTimer->stop();
    m_serverHeartbeatRetryCount = 0;
    m_serverHeartbeatEpisodeCounted = false; // 心跳恢复，下次异常重新计一次
    if (m_serverCommunicationWarningDialog) {
        m_serverCommunicationWarningDialog->close();
        m_serverCommunicationWarningDialog = nullptr;
    }
}

/**
 * @brief 读取上报模式开关（config.ini [Server]）
 *        ReportOnChange=true（默认）：连上后全量上报一次，之后仅数据变化时上报，并每 ReportRefreshSeconds 秒兜底全量上报；
 *        ReportOnChange=false：沿用旧方式，每5秒全量上报。每次服务端重连时重新读取，改完无需重新编译。
 */
void tcpClient::loadReportMode()
{
    QSettings settings(QCoreApplication::applicationDirPath() + QStringLiteral("/config.ini"),
                       QSettings::IniFormat);
    const QString keyMode = QStringLiteral("Server/ReportOnChange");
    const QString keySecs = QStringLiteral("Server/ReportRefreshSeconds");
    if (!settings.contains(keyMode)) {
        settings.setValue(keyMode, true);
    }
    if (!settings.contains(keySecs)) {
        settings.setValue(keySecs, 60);
    }
    settings.sync();
    const bool onChange = settings.value(keyMode, true).toBool();
    const int secs = qBound(10, settings.value(keySecs, 60).toInt(), 3600);
    if (onChange != m_reportOnChange || secs != m_reportRefreshSecs || !m_reportModeLogged) {
        m_reportOnChange = onChange;
        m_reportRefreshSecs = secs;
        m_reportModeLogged = true;
        appendToLog(onChange
                        ? QStringLiteral("上报模式：变化上报（连上全量一次，数据变化时上报，每%1秒兜底全量）").arg(secs)
                        : QStringLiteral("上报模式：定时全量（每5秒上报，旧方式）"), false);
    }
}

/**
 * @brief 判断本次是否需要上报
 * @param payload 本次构建的报文
 * @param lastPayload 上次成功写入的报文
 * @param lastSentMs 上次成功上报时刻（m_reportClock），-1 表示本次连接尚未上报
 * @param reason 输出：上报原因，用于日志核对
 */
bool tcpClient::shouldSendReport(const QByteArray &payload, const QByteArray &lastPayload,
                                 qint64 lastSentMs, QString *reason) const
{
    if (!m_reportOnChange) {
        *reason = QStringLiteral("定时");
        return true;
    }
    if (lastSentMs < 0 || lastPayload.isEmpty()) {
        *reason = QStringLiteral("连接后首次");
        return true;
    }
    if (payload != lastPayload) {
        *reason = QStringLiteral("数据变化");
        return true;
    }
    if (m_reportClock.elapsed() - lastSentMs >= static_cast<qint64>(m_reportRefreshSecs) * 1000) {
        *reason = QStringLiteral("兜底全量");
        return true;
    }
    return false;
}

/**
 * @brief 读取便次统计报文的 JSON 格式开关（config.ini [Server] CompactVisualizationJson，默认 true=紧凑单行）
 *        改为 false 则发送缩进多行，用于对照排查；每次服务端重连时重新读取，改完无需重新编译。
 */
void tcpClient::loadVisualizationJsonFormat()
{
    QSettings settings(QCoreApplication::applicationDirPath() + QStringLiteral("/config.ini"),
                       QSettings::IniFormat);
    const QString key = QStringLiteral("Server/CompactVisualizationJson");
    if (!settings.contains(key)) {
        settings.setValue(key, true); // 写入默认值，方便现场直接找到并修改
        settings.sync();
    }
    const bool compact = settings.value(key, true).toBool();
    if (compact != m_compactVisualizationJson || !m_visualizationJsonFormatLogged) {
        m_compactVisualizationJson = compact;
        m_visualizationJsonFormatLogged = true;
        appendToLog(compact ? QStringLiteral("便次统计报文格式：紧凑单行（Compact）")
                            : QStringLiteral("便次统计报文格式：缩进多行（Indented，对照测试模式）"), false);
    }
}

/**
 * @brief 发送可视化数据到服务端
 */
void tcpClient::sendVisualizationDataToServer()
{
    // 检查服务端连接状态
    if (!m_serverSocket || m_serverSocket->state() != QAbstractSocket::ConnectedState) {
        qDebug() << "服务端未连接，跳过发送可视化数据";
        return; // 未连接，不发送
    }

    // 构建JSON数据
    QJsonObject jsonData = buildVisualizationData();
    QJsonDocument doc(jsonData);
    // 默认 Compact；config.ini 的 [Server] CompactVisualizationJson=false 时发送缩进多行（仅用于对照测试）
    const QByteArray jsonBytes = doc.toJson(m_compactVisualizationJson ? QJsonDocument::Compact : QJsonDocument::Indented);

    // 变化上报模式：内容与上次一致且未到兜底间隔时不发送；定时模式每次都发送
    QString reason;
    if (shouldSendReport(jsonBytes, m_lastVisualizationPayload, m_lastVisualizationSentMs, &reason)) {
        qint64 bytesWritten = m_serverSocket->write(jsonBytes);
        if (bytesWritten > 0) {
            m_lastVisualizationPayload = jsonBytes;
            m_lastVisualizationSentMs = m_reportClock.elapsed();
            qDebug() << "已发送便次统计数据到服务端，大小:" << bytesWritten << "字节，原因:" << reason;
            // 成功时不写入日志，减少日志量
        } else {
            // 写入失败：不更新“上次上报内容”，下个周期会再次尝试
            appendToLog("发送便次统计数据到服务端失败", true);
            qWarning() << "发送便次统计数据失败";
        }
    }

    // 与便次统计报文错开1秒，避免两个JSON在同一时刻连续写入TCP流。
    // 无论便次统计本周期是否发送，都在1秒后检查工程组报文（其内部同样按变化/兜底判断）。
    if (!m_projectGroupDataTimer->isActive()) {
        m_projectGroupDataTimer->start();
    }
}

/**
 * @brief 构建工程组数据JSON对象
 * @return JSON对象
 */
QJsonObject tcpClient::buildProjectGroupData()
{
    QJsonObject root;
    root["action"] = "show";
    root["type"] = "Project Group Statistics";
    const QString currentShift = getCurrentShift();
    root["shift"] = currentShift;

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，返回空的各车型搬运数据";
        root["statistics"] = QJsonArray();
        return root;
    }

    QSqlQuery query;
    query.prepare("SELECT DISTINCT model_name FROM model_bindings ORDER BY model_name");
    if (!query.exec()) {
        qWarning() << "查询车型列表失败:" << query.lastError().text();
        root["statistics"] = QJsonArray();
        return root;
    }

    QMap<QString, int> realOutCount;
    QMap<QString, int> emptyInCount;
    while (query.next()) {
        const QString modelName = query.value(0).toString().trimmed();
        if (modelName.isEmpty()) {
            continue;
        }
        realOutCount[modelName] = 0;
        emptyInCount[modelName] = 0;
    }

    const ProjectGroupShiftWindow window = resolveProjectGroupShiftWindow(QDateTime::currentDateTime(), false);
    const QDateTime shiftStartTime = window.start;
    const QDateTime shiftEndTime = window.end;

    query.prepare("SELECT model_name, status, time FROM data_records "
                  "WHERE status IN ('实托盘搬出', '空托盘搬入') "
                  "AND (time LIKE ? OR time LIKE ?)");
    const QString dayA = shiftStartTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%");
    const QString dayB = shiftEndTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%");
    query.addBindValue(dayA);
    query.addBindValue(dayB);
    if (!query.exec()) {
        qWarning() << "查询搬运统计数据失败:" << query.lastError().text();
        root["statistics"] = QJsonArray();
        return root;
    }

    while (query.next()) {
        const QString modelName = query.value(0).toString().trimmed();
        const QString status = query.value(1).toString();
        const QString timeStr = query.value(2).toString();

        QDateTime recordTime = QDateTime::fromString(timeStr, "yyyy-MM-dd HH:mm:ss");
        if (!recordTime.isValid()) {
            recordTime = QDateTime::fromString(timeStr, "yyyy-MM-dd hh:mm:ss");
        }
        if (!recordTime.isValid()) {
            continue;
        }

        if (!(recordTime >= shiftStartTime && recordTime < shiftEndTime)) {
            continue;
        }
        if (!realOutCount.contains(modelName)) {
            continue;
        }

        if (status == QStringLiteral("实托盘搬出")) {
            realOutCount[modelName]++;
        } else if (status == QStringLiteral("空托盘搬入")) {
            emptyInCount[modelName]++;
        }
    }

    // 人工修正值与“各车型搬运数据”界面保持一致，避免界面显示与上报值不一致。
    const QString shiftKey = window.shiftKey;
    query.prepare("SELECT model_name, status, count_value "
                  "FROM project_group_manual_counts WHERE shift_key = ?");
    query.addBindValue(shiftKey);
    if (query.exec()) {
        while (query.next()) {
            const QString modelName = query.value(0).toString().trimmed();
            const QString status = query.value(1).toString();
            if (!realOutCount.contains(modelName)) {
                continue;
            }
            if (status == QStringLiteral("实托盘搬出")) {
                realOutCount[modelName] = query.value(2).toInt();
            } else if (status == QStringLiteral("空托盘搬入")) {
                emptyInCount[modelName] = query.value(2).toInt();
            }
        }
    } else {
        qWarning() << "查询各车型搬运人工修正数据失败:" << query.lastError().text();
    }

    QJsonArray statisticsArray;
    QList<QString> modelNames = realOutCount.keys();
    std::sort(modelNames.begin(), modelNames.end());
    for (const QString &modelName : modelNames) {
        QJsonObject modelData;
        modelData["model_name"] = modelName;
        modelData["real_tray_out"] = realOutCount.value(modelName);
        modelData["empty_tray_in"] = emptyInCount.value(modelName);
        modelData["real_tray_in"] = 0;
        modelData["empty_tray_out"] = 0;
        statisticsArray.append(modelData);
    }

    root["statistics"] = statisticsArray;
    return root;
}

/**
 * @brief 发送工程组数据到服务端
 */
void tcpClient::sendProjectGroupDataToServer()
{
    // 检查服务端连接状态
    if (!m_serverSocket || m_serverSocket->state() != QAbstractSocket::ConnectedState) {
        qDebug() << "服务端未连接，跳过发送工程组数据";
        return; // 未连接，不发送
    }

    // 构建JSON数据
    QJsonObject jsonData = buildProjectGroupData();
    QJsonDocument doc(jsonData);
    const QByteArray jsonBytes = doc.toJson(QJsonDocument::Compact);

    // 变化上报模式：内容与上次一致且未到兜底间隔时不发送；定时模式每次都发送
    QString reason;
    if (!shouldSendReport(jsonBytes, m_lastProjectGroupPayload, m_lastProjectGroupSentMs, &reason)) {
        return;
    }

    // 发送数据
    qint64 bytesWritten = m_serverSocket->write(jsonBytes);
    if (bytesWritten > 0) {
        m_lastProjectGroupPayload = jsonBytes;
        m_lastProjectGroupSentMs = m_reportClock.elapsed();
        qDebug() << "已发送工程组数据到服务端，大小:" << bytesWritten << "字节，原因:" << reason;
        // 成功时不写入日志，减少日志量
    } else {
        // 写入失败：不更新“上次上报内容”，下个周期会再次尝试
        appendToLog("发送工程组数据到服务端失败", true);
        qWarning() << "发送工程组数据失败";
    }
}

/**
 * @brief 获取当前班次（"白班"或"夜班"）
 * @return 当前班次字符串
 */
QString tcpClient::getCurrentShift()
{
    QDateTime now = QDateTime::currentDateTime();
    return getShiftFromDateTime(now);
}

/**
 * @brief 根据日期时间获取班次（"白班"或"夜班"）
 * @param dateTime 日期时间
 * @return 班次字符串（"白班"或"夜班"）
 */
QString tcpClient::getShiftFromDateTime(const QDateTime &dateTime)
{
    // 如果班次设置未加载，先加载
    if (!m_shiftConfigLoaded) {
        loadShiftConfig();
    }
    
    QTime currentTime = dateTime.time();
    QDate currentDate = dateTime.date();
    
    // 使用从数据库读取的班次设置
    QTime dayShiftStart = m_dayShiftStart;
    QTime dayShiftEnd = m_dayShiftEnd;
    QTime nightShiftStart = m_nightShiftStart;
    QTime nightShiftEnd = m_nightShiftEnd;
    
    // 判断当前时间属于哪个班次
    // 白班：dayShiftStart - dayShiftEnd（通常在同一天）
    // 夜班：nightShiftStart - 次日 nightShiftEnd（跨天）
    
    // 先判断是否在白班时间范围内
    bool isDayShift = false;
    if (dayShiftStart <= dayShiftEnd) {
        // 白班在同一天内（例如 7:15 - 17:30）
        isDayShift = (currentTime >= dayShiftStart && currentTime < dayShiftEnd);
    } else {
        // 白班跨天（例如 22:00 - 次日 6:00），这种情况较少见
        isDayShift = (currentTime >= dayShiftStart || currentTime < dayShiftEnd);
    }
    
    if (isDayShift) {
        return "白班";
    } else {
        return "夜班";
    }
}

tcpClient::ProjectGroupShiftWindow tcpClient::resolveProjectGroupShiftWindow(const QDateTime &anchor, bool previous)
{
    ProjectGroupShiftWindow window;
    QDateTime moment = anchor.isValid() ? anchor : QDateTime::currentDateTime();
    if (previous) {
        const ProjectGroupShiftWindow current = resolveProjectGroupShiftWindow(moment, false);
        moment = current.start.addSecs(-1);
    }

    window.shift = getShiftFromDateTime(moment);
    const bool dayShift = window.shift == QStringLiteral("白班");
    const QTime startTime = dayShift ? m_dayShiftStart : m_nightShiftStart;
    const QTime endTime = dayShift ? m_dayShiftEnd : m_nightShiftEnd;

    QDate startDate = moment.date();
    if (endTime <= startTime && moment.time() < endTime) {
        startDate = startDate.addDays(-1);
    }

    window.start = QDateTime(startDate, startTime);
    window.end = QDateTime(startDate, endTime);
    if (window.end <= window.start) {
        window.end = window.end.addDays(1);
    }
    window.shiftKey = startDate.toString(QStringLiteral("yyyy-MM-dd"))
                      + QLatin1Char('_') + window.shift;
    return window;
}

/**
 * @brief 更新班次显示按钮文本
 */
void tcpClient::updateShiftDisplayButton()
{
    if (!shiftDisplayButton) {
        return;
    }
    
    QString currentShift = getCurrentShift();
    QString buttonText;
    
    if (m_currentDisplayShift == "current") {
        buttonText = QString("当前班次：%1").arg(currentShift);
        shiftDisplayButton->setStyleSheet(
            "QPushButton {"
            "font-size: 12pt;"
            "font-weight: bold;"
            "padding: 8px 16px;"
            "min-width: 100px;"
            "border: 2px solid #4CAF50;"
            "border-radius: 5px;"
            "background-color: #E8F5E9;"
            "}"
            "QPushButton:hover {"
            "background-color: #C8E6C9;"
            "}"
        );
    } else {
        QString previousShift = (currentShift == "白班") ? "夜班" : "白班";
        buttonText = QString("前一个班次：%1").arg(previousShift);
        shiftDisplayButton->setStyleSheet(
            "QPushButton {"
            "font-size: 12pt;"
            "font-weight: bold;"
            "padding: 8px 16px;"
            "min-width: 100px;"
            "border: 2px solid #FF9800;"
            "border-radius: 5px;"
            "background-color: #FFF3E0;"
            "}"
            "QPushButton:hover {"
            "background-color: #FFE0B2;"
            "}"
        );
    }
    
    shiftDisplayButton->setText(buttonText);
}

/**
 * @brief 班次显示按钮点击处理
 */
void tcpClient::onShiftDisplayButtonClicked()
{
    if (m_currentDisplayShift == "current") {
        // 切换到前一个班次
        m_currentDisplayShift = "previous";
        loadPreviousShiftStatistics();
        updateShiftDisplayButton();
        
        // 启动自动恢复定时器
        m_shiftDisplayAutoResetTimer->start();
        
        appendToLog("已切换到前一个班次数据", false);
    } else {
        // 切换回当前班次
        restoreCurrentShiftDisplay();
    }
}

/**
 * @brief 加载前一个班次的统计信息
 */
void tcpClient::loadPreviousShiftStatistics()
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载前一个班次统计信息";
        return;
    }
    
    QString currentShift = getCurrentShift();
    QString previousShift = (currentShift == "白班") ? "夜班" : "白班";
    
    QSqlQuery query;
    // 查询前一个班次的最新记录
    query.prepare("SELECT actual_count FROM shift_records WHERE shift_type = ? ORDER BY create_time DESC LIMIT 1");
    query.addBindValue(previousShift);
    
    if (!query.exec()) {
        appendToLog(QString("查询前一个班次（%1）记录失败: %2").arg(previousShift).arg(query.lastError().text()), true);
        qWarning() << "查询前一个班次记录失败:" << query.lastError().text();
        return;
    }
    
    // 获取前一个班次的实际便次
    int previousActualCount = 0;
    if (query.next()) {
        previousActualCount = query.value(0).toInt();
    }
    
    // 更新显示的统计信息（前一个班次仅保存了总实际便次，四节显示用总数放在第二节累计）
    m_displayedActualCount = previousActualCount;
    m_displayedSection1ActualCount = 0;
    m_displayedSection2ActualCount = previousActualCount;
    m_displayedSection3ActualCount = 0;
    m_displayedSection4ActualCount = 0;
    m_displayedMealActualCount = 0;
    m_displayedOvertimeActualCount = 0;
    m_displayedPlannedCount = m_plannedCount;
    m_displayedDelayedCount = m_delayedCount;
    m_displayedSection4Count = m_section4Count;
    m_displayedTotalCount = previousActualCount;
    
    // 更新标签显示
    if (plannedCountLabel) plannedCountLabel->setText(QString("第一节便次：%1便").arg(m_displayedPlannedCount));
    if (actualCountLabel) actualCountLabel->setText(QString("第二节便次：%1便").arg(m_displayedActualCount));
    if (delayedCountLabel) delayedCountLabel->setText(QString("第三节便次：%1便").arg(m_displayedDelayedCount));
    if (section4CountLabel) section4CountLabel->setText(QString("第四节便次：%1便").arg(m_displayedSection4Count));
    if (totalCountLabel) totalCountLabel->setText(QString("总数便次：%1便").arg(m_displayedTotalCount));
    updateStatisticsTableDisplay();
    
    qDebug() << QString("已加载前一个班次（%1）数据：第二节便次=%2").arg(previousShift).arg(previousActualCount);
}

/**
 * @brief 恢复显示当前班次数据
 */
void tcpClient::restoreCurrentShiftDisplay()
{
    // 检查是否与当前班次不一致
    QString currentShift = getCurrentShift();
    
    if (m_currentDisplayShift == "previous") {
        // 恢复显示当前班次数据
        m_currentDisplayShift = "current";
        m_displayedPlannedCount = m_plannedCount;
        m_displayedActualCount = m_actualCount;
        m_displayedSection1ActualCount = m_section1ActualCount;
        m_displayedSection2ActualCount = m_section2ActualCount;
        m_displayedSection3ActualCount = m_section3ActualCount;
        m_displayedSection4ActualCount = m_section4ActualCount;
        m_displayedMealActualCount = m_mealActualCount;
        m_displayedOvertimeActualCount = m_overtimeActualCount;
        m_displayedDelayedCount = m_delayedCount;
        m_displayedSection4Count = m_section4Count;
        m_displayedTotalCount = m_totalCount;
        
        // 更新标签显示
        if (plannedCountLabel) plannedCountLabel->setText(QString("第一节便次：%1便").arg(m_displayedPlannedCount));
        if (actualCountLabel) actualCountLabel->setText(QString("第二节便次：%1便").arg(m_displayedActualCount));
        if (delayedCountLabel) delayedCountLabel->setText(QString("第三节便次：%1便").arg(m_displayedDelayedCount));
        if (section4CountLabel) section4CountLabel->setText(QString("第四节便次：%1便").arg(m_displayedSection4Count));
        if (totalCountLabel) totalCountLabel->setText(QString("总数便次：%1便").arg(m_displayedTotalCount));
        updateStatisticsTableDisplay();
        
        updateShiftDisplayButton();
        
        // 停止自动恢复定时器
        m_shiftDisplayAutoResetTimer->stop();
        
        appendToLog(QString("已恢复显示当前班次（%1）数据").arg(currentShift), false);
    }
}

/**
 * @brief 更新各车型搬运绿色卡片（车型列表不变时只改文字，避免反复删建控件）
 */
void tcpClient::rebuildProjectGroupCards(QGridLayout *layout, const QList<QPair<QString, int>> &items,
                                         const QString &unit, const QString &status)
{
    if (!layout) {
        return;
    }

    QList<QLabel *> existing;
    existing.reserve(layout->count());
    for (int i = 0; i < layout->count(); ++i) {
        if (QLayoutItem *li = layout->itemAt(i)) {
            if (QLabel *lbl = qobject_cast<QLabel *>(li->widget())) {
                existing.append(lbl);
            }
        }
    }

    bool canReuse = (existing.size() == items.size());
    if (canReuse) {
        for (int i = 0; i < items.size(); ++i) {
            if (existing.at(i)->property("modelName").toString() != items.at(i).first) {
                canReuse = false;
                break;
            }
        }
    }

    if (canReuse) {
        for (int i = 0; i < items.size(); ++i) {
            existing.at(i)->setText(QStringLiteral("%1\n%2%3")
                                        .arg(items.at(i).first)
                                        .arg(items.at(i).second)
                                        .arg(unit));
            existing.at(i)->setProperty("projectGroupStatus", status);
        }
        return;
    }

    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            delete w;
        }
        delete item;
    }

    constexpr int kCols = 3;
    for (int i = 0; i < items.size(); ++i) {
        const auto &pair = items.at(i);
        QLabel *card = new QLabel();
        card->setAlignment(Qt::AlignCenter);
        card->setWordWrap(true);
        card->setProperty("modelName", pair.first);
        card->setProperty("projectGroupStatus", status);
        card->installEventFilter(this);
        card->setText(QStringLiteral("%1\n%2%3").arg(pair.first).arg(pair.second).arg(unit));
        card->setMinimumHeight(88);
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        card->setStyleSheet(
            "QLabel {"
            "background-color: #2E7D32;"
            "color: white;"
            "border-radius: 14px;"
            "padding: 14px 12px;"
            "font-size: 14pt;"
            "font-weight: bold;"
            "}");
        layout->addWidget(card, i / kCols, i % kCols);
    }

    // 让三列等宽
    for (int c = 0; c < kCols; ++c) {
        layout->setColumnStretch(c, 1);
    }
}

/**
 * @brief 更新各车型搬运数据卡片（左侧实托盘搬出 / 右侧空托盘搬入）
 */
void tcpClient::updateProjectGroupStatistics()
{
    if (!projectGroupRealOutCardsLayout || !projectGroupEmptyInCardsLayout) {
        return;
    }

    // P3：不在「各车型搬运」页时只标记脏数据，进入页面再刷新，避免后台全表统计卡主线程
    if (!ui || ui->stackedWidget->currentWidget() != projectGroupPage) {
        m_projectGroupStatsDirty = true;
        return;
    }
    m_projectGroupStatsDirty = false;

    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过更新各车型搬运数据";
        return;
    }

    QSqlQuery query;
    query.prepare("SELECT DISTINCT model_name FROM model_bindings ORDER BY model_name");
    if (!query.exec()) {
        appendToLog(QString("查询车型列表失败: %1").arg(query.lastError().text()), true);
        qWarning() << "查询车型列表失败:" << query.lastError().text();
        return;
    }

    QMap<QString, int> realOutCount;
    QMap<QString, int> emptyInCount;
    while (query.next()) {
        const QString modelName = query.value(0).toString().trimmed();
        if (modelName.isEmpty()) {
            continue;
        }
        realOutCount[modelName] = 0;
        emptyInCount[modelName] = 0;
    }

    const bool viewingPreviousShift = m_projectGroupDisplayShift == QStringLiteral("previous");
    const ProjectGroupShiftWindow window = resolveProjectGroupShiftWindow(
        QDateTime::currentDateTime(), viewingPreviousShift);
    const QDateTime shiftStartTime = window.start;
    const QDateTime shiftEndTime = window.end;

    query.prepare("SELECT model_name, status, time FROM data_records "
                  "WHERE status IN ('实托盘搬出', '空托盘搬入') "
                  "AND (time LIKE ? OR time LIKE ?)");
    query.addBindValue(shiftStartTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%"));
    query.addBindValue(shiftEndTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%"));
    if (!query.exec()) {
        appendToLog(QString("查询搬运统计数据失败: %1").arg(query.lastError().text()), true);
        qWarning() << "查询搬运统计数据失败:" << query.lastError().text();
        return;
    }

    while (query.next()) {
        const QString modelName = query.value(0).toString().trimmed();
        const QString status = query.value(1).toString();
        const QString timeStr = query.value(2).toString();

        QDateTime recordTime = QDateTime::fromString(timeStr, "yyyy-MM-dd HH:mm:ss");
        if (!recordTime.isValid()) {
            recordTime = QDateTime::fromString(timeStr, "yyyy-MM-dd hh:mm:ss");
        }
        if (!recordTime.isValid()) {
            continue;
        }

        const bool isInShift = (recordTime >= shiftStartTime && recordTime < shiftEndTime);
        if (!isInShift || !realOutCount.contains(modelName)) {
            continue;
        }

        if (status == QStringLiteral("实托盘搬出")) {
            realOutCount[modelName]++;
        } else if (status == QStringLiteral("空托盘搬入")) {
            emptyInCount[modelName]++;
        }
    }

    const QString shiftKey = window.shiftKey;
    query.prepare("SELECT model_name,status,count_value FROM project_group_manual_counts WHERE shift_key=?");
    query.addBindValue(shiftKey);
    if (query.exec()) {
        while (query.next()) {
            const QString model = query.value(0).toString().trimmed();
            const QString status = query.value(1).toString();
            if (status == QStringLiteral("实托盘搬出")) realOutCount[model] = query.value(2).toInt();
            else if (status == QStringLiteral("空托盘搬入")) emptyInCount[model] = query.value(2).toInt();
        }
    }

    QList<QString> modelNames = realOutCount.keys();
    std::sort(modelNames.begin(), modelNames.end());

    QList<QPair<QString, int>> realOutItems;
    QList<QPair<QString, int>> emptyInItems;
    realOutItems.reserve(modelNames.size());
    emptyInItems.reserve(modelNames.size());
    for (const QString &modelName : modelNames) {
        realOutItems.append(qMakePair(modelName, realOutCount.value(modelName)));
        emptyInItems.append(qMakePair(modelName, emptyInCount.value(modelName)));
    }

    rebuildProjectGroupCards(projectGroupRealOutCardsLayout, realOutItems,
                             QStringLiteral("托"), QStringLiteral("实托盘搬出"));
    rebuildProjectGroupCards(projectGroupEmptyInCardsLayout, emptyInItems,
                             QStringLiteral("托"), QStringLiteral("空托盘搬入"));

    qDebug() << QString("各车型搬运数据已更新，共%1个车型").arg(modelNames.size());
}

void tcpClient::onProjectGroupCardDoubleClicked(QLabel *card)
{
    if (!card || !showPasswordDialog(QStringLiteral("密码验证"), QStringLiteral("请输入密码以修改车型搬运数量："))) return;
    const QString model = card->property("modelName").toString();
    const QString status = card->property("projectGroupStatus").toString();
    if (model.isEmpty() || status.isEmpty()) return;
    bool ok = false;
    const int current = card->text().split('\n').value(1).remove(QRegularExpression("[^0-9-]")).toInt();
    const int value = QInputDialog::getInt(this, QStringLiteral("修改车型搬运数量"),
                                           QStringLiteral("请输入 %1（%2）的数量：").arg(model, status), current, 0, 999999, 1, &ok);
    if (!ok) return;
    const bool viewingPreviousShift = m_projectGroupDisplayShift == QStringLiteral("previous");
    const ProjectGroupShiftWindow window = resolveProjectGroupShiftWindow(
        QDateTime::currentDateTime(), viewingPreviousShift);
    const QString shiftKey = window.shiftKey;
    const QDateTime now = QDateTime::currentDateTime();
    QSqlQuery query;
    query.prepare("INSERT INTO project_group_manual_counts(shift_key,model_name,status,count_value,update_time) VALUES(?,?,?,?,?) ON DUPLICATE KEY UPDATE count_value=VALUES(count_value),update_time=VALUES(update_time)");
    query.addBindValue(shiftKey); query.addBindValue(model); query.addBindValue(status); query.addBindValue(value); query.addBindValue(now.toString("yyyy-MM-dd HH:mm:ss"));
    if (!query.exec()) { QMessageBox::warning(this, QStringLiteral("保存失败"), query.lastError().text()); return; }
    updateProjectGroupStatistics();
}

/**
 * @brief 左侧「各部品实件搬运数据」一键清空
 */
void tcpClient::onProjectGroupRealOutClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空实件搬运数据"),
                            QStringLiteral("请输入密码以清空左侧各车型实件搬运数量："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空当前显示班次下「各部品实件搬运数据」全部车型数量吗？\n"
                                             "（将删除对应「实托盘搬出」记录）"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    clearProjectGroupSideCounts(QStringLiteral("实托盘搬出"), QStringLiteral("各部品实件搬运数据"));
}

/**
 * @brief 右侧「各部品空托盘搬运数据」一键清空
 */
void tcpClient::onProjectGroupEmptyInClearClicked()
{
    if (!showPasswordDialog(QStringLiteral("清空空托盘搬运数据"),
                            QStringLiteral("请输入密码以清空右侧各车型空托盘搬运数量："))) {
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
                              QStringLiteral("确定清空当前显示班次下「各部品空托盘搬运数据」全部车型数量吗？\n"
                                             "（将删除对应「空托盘搬入」记录）"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    clearProjectGroupSideCounts(QStringLiteral("空托盘搬入"), QStringLiteral("各部品空托盘搬运数据"));
}

/**
 * @brief 清空各车型搬运一侧在当前显示班次内的数量
 */
void tcpClient::clearProjectGroupSideCounts(const QString &status, const QString &sideTitle)
{
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog(QStringLiteral("数据库未打开，无法清空%1").arg(sideTitle), true);
        return;
    }

    const bool viewingPreviousShift = m_projectGroupDisplayShift == QStringLiteral("previous");
    const ProjectGroupShiftWindow window = resolveProjectGroupShiftWindow(
        QDateTime::currentDateTime(), viewingPreviousShift);
    const QString displayShift = window.shift;
    const QDateTime shiftStartTime = window.start;
    const QDateTime shiftEndTime = window.end;

    if (!db.transaction()) {
        appendToLog(QStringLiteral("清空%1失败：无法开启数据库事务").arg(sideTitle), true);
        return;
    }

    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "SELECT id, time FROM data_records WHERE status = ? AND (time LIKE ? OR time LIKE ?)"));
    query.addBindValue(status);
    query.addBindValue(shiftStartTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%"));
    query.addBindValue(shiftEndTime.date().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("%"));
    if (!query.exec()) {
        db.rollback();
        appendToLog(QStringLiteral("查询待清空记录失败: %1").arg(query.lastError().text()), true);
        return;
    }

    QList<int> idsToDelete;
    while (query.next()) {
        const int id = query.value(0).toInt();
        const QString timeStr = query.value(1).toString();
        QDateTime recordTime = QDateTime::fromString(timeStr, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        if (!recordTime.isValid()) {
            recordTime = QDateTime::fromString(timeStr, QStringLiteral("yyyy-MM-dd hh:mm:ss"));
        }
        if (!recordTime.isValid()) {
            continue;
        }
        if (recordTime >= shiftStartTime && recordTime < shiftEndTime) {
            idsToDelete.append(id);
        }
    }

    int deleted = 0;
    if (!idsToDelete.isEmpty()) {
        QStringList idPlaceholders;
        idPlaceholders.reserve(idsToDelete.size());
        for (int i = 0; i < idsToDelete.size(); ++i) {
            idPlaceholders.append(QStringLiteral("?"));
        }
        QSqlQuery delQuery(db);
        delQuery.prepare(QStringLiteral("DELETE FROM data_records WHERE id IN (%1)")
                             .arg(idPlaceholders.join(QLatin1Char(','))));
        for (int id : idsToDelete) {
            delQuery.addBindValue(id);
        }
        if (!delQuery.exec()) {
            db.rollback();
            appendToLog(QStringLiteral("清空%1失败: %2").arg(sideTitle, delQuery.lastError().text()), true);
            return;
        }
        deleted = delQuery.numRowsAffected();
    }
    QSqlQuery delOverride(db);
    delOverride.prepare(QStringLiteral("DELETE FROM project_group_manual_counts WHERE shift_key=? AND status=?"));
    delOverride.addBindValue(window.shiftKey);
    delOverride.addBindValue(status);
    if (!delOverride.exec() || !db.commit()) {
        db.rollback();
        appendToLog(QStringLiteral("清空%1失败：无法删除人工修正数量").arg(sideTitle), true);
        return;
    }

    m_projectGroupStatsDirty = false;
    updateProjectGroupStatistics();

    appendToLog(QStringLiteral("已清空%1（班次：%2），删除记录 %3 条")
                    .arg(sideTitle, displayShift)
                    .arg(deleted),
                false);
}

/**
 * @brief 工程组记录界面班次按钮点击处理
 */
void tcpClient::onProjectGroupShiftButtonClicked()
{
    if (m_projectGroupDisplayShift == "current") {
        // 切换到前一个班次
        m_projectGroupDisplayShift = "previous";
        QString currentShift = getCurrentShift();
        QString previousShift = (currentShift == "白班") ? "夜班" : "白班";
        
        // 更新按钮文本
        if (projectGroupShiftButton) {
            projectGroupShiftButton->setText(previousShift);
        }
        
        // 更新统计表格
        updateProjectGroupStatistics();
        
        // 启动自动恢复定时器
        m_projectGroupShiftAutoResetTimer->start();
        
        appendToLog(QString("各车型搬运数据已切换到前一个班次（%1）").arg(previousShift), false);
    } else {
        // 切换回当前班次
        m_projectGroupDisplayShift = "current";
        QString currentShift = getCurrentShift();
        
        // 更新按钮文本
        if (projectGroupShiftButton) {
            projectGroupShiftButton->setText(currentShift);
        }
        
        // 停止自动恢复定时器
        m_projectGroupShiftAutoResetTimer->stop();
        
        updateProjectGroupStatistics();
        
        appendToLog(QString("各车型搬运数据已切换回当前班次（%1）").arg(currentShift), false);
    }
}

/**
 * @brief 工程组记录界面班次自动恢复处理
 */
void tcpClient::onProjectGroupShiftAutoReset()
{
    if (m_projectGroupDisplayShift == "previous") {
        // 自动恢复为当前班次
        m_projectGroupDisplayShift = "current";
        QString currentShift = getCurrentShift();
        
        // 更新按钮文本
        if (projectGroupShiftButton) {
            projectGroupShiftButton->setText(currentShift);
        }
        
        // 更新统计表格
        updateProjectGroupStatistics();
        
        appendToLog(QString("各车型搬运数据已自动恢复为当前班次（%1）").arg(currentShift), false);
    }
}

/**
 * @brief 保存总装指示表参量设置到数据库（只保存产量和节拍）
 * @param showMessageBox 是否显示保存成功的弹窗，默认为true
 */
void tcpClient::saveAssemblyIndicatorToDb(bool showMessageBox)
{
    if (!assemblyIndicatorTable) {
        appendToLog("总装指示表未初始化，无法保存", true);
        return;
    }

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        appendToLog("数据库未打开，无法保存总装指示表参量", true);
        QMessageBox::warning(this, "保存失败", "数据库未连接，请先连接数据库！");
        return;
    }

    QDateTime currentDateTime = QDateTime::currentDateTime();

    // 检查数据库驱动是否支持事务
    QSqlDriver* driver = db.driver();
    bool supportsTransactions = driver && driver->hasFeature(QSqlDriver::Transactions);
    
    // 尝试开始事务（如果失败，继续执行，不使用事务）
    bool useTransaction = false;
    if (supportsTransactions) {
        useTransaction = db.transaction();
        if (!useTransaction) {
            QString errorText = db.lastError().text();
            if (errorText.isEmpty()) {
                errorText = "未知错误（可能是数据库驱动不支持事务或连接状态异常）";
            }
            appendToLog(QString("开始事务失败，将不使用事务保存: %1").arg(errorText), false);
            qDebug() << "数据库驱动信息:" << db.driverName() << "支持事务:" << supportsTransactions;
        } else {
            qDebug() << "事务已开始";
        }
    } else {
        appendToLog("数据库驱动不支持事务，将不使用事务保存", false);
        qDebug() << "数据库驱动不支持事务";
    }

    QSqlQuery query(db);
    int savedCount = 0;
    int errorCount = 0;
    QString lastError;

    // 遍历所有行（每3行代表一个车型：总装引取行、计划行、实际行）
    for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
        int assemblyRow = row;
        int planRow = row + 1;

        // 获取基础信息
        // 注意：列0-4是合并的3行，item在assemblyRow上
        QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(assemblyRow, 0);
        QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
        QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
        QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);

        if (!vehicleNameItem) {
            continue;
        }

        QString vehicleName = vehicleNameItem->text().trimmed();
        if (vehicleName.isEmpty()) {
            continue;
        }

        // 解析参量数据（只保存产量和节拍）
        int capacity = 0;
        int yield = 0;
        double rhythm = 0.0;

        if (capacityItem) {
            capacity = capacityItem->text().trimmed().toInt();
        }
        if (yieldItem) {
            yield = yieldItem->text().trimmed().toInt();
        }
        if (rhythmItem) {
            rhythm = rhythmItem->text().trimmed().toDouble();
        }

        // 保存到参量设置表
        query.prepare("INSERT INTO assembly_indicator_config "
                     "(vehicle_name, capacity, yield, rhythm, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?) "
                     "ON DUPLICATE KEY UPDATE "
                     "capacity = ?, "
                     "yield = ?, "
                     "rhythm = ?, "
                     "update_time = ?");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(rhythm);
        query.addBindValue(currentDateTime);
        query.addBindValue(currentDateTime);
        
        // UPDATE部分的参数
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(rhythm);
        query.addBindValue(currentDateTime);

        if (!query.exec()) {
            errorCount++;
            QString errorMsg = QString("保存参量设置失败（车型：%1）: %2")
                               .arg(vehicleName).arg(query.lastError().text());
            appendToLog(errorMsg, true);
            qWarning() << errorMsg;
            lastError = query.lastError().text();
            
            // 如果错误太多，提前回滚
            if (errorCount > 10) {
                if (useTransaction) {
                    appendToLog("错误过多，停止保存并回滚事务", true);
                    db.rollback();
                }
                QMessageBox::warning(this, "保存失败", 
                                    QString("保存过程中发生过多错误！\n已回滚所有更改。\n\n最后错误：%1").arg(lastError));
                return;
            }
        } else {
            savedCount++;
        }
    }

    // 如果有错误，回滚事务（如果使用了事务）
    if (errorCount > 0) {
        if (useTransaction) {
            appendToLog(QString("保存过程中发生 %1 个错误，回滚事务").arg(errorCount), true);
            db.rollback();
        }
        QMessageBox::warning(this, "保存失败", 
                            QString("保存参量设置时发生错误！\n\n成功：%1条\n失败：%2条\n\n错误信息：%3")
                            .arg(savedCount).arg(errorCount).arg(lastError));
        return;
    }

    // 提交事务（如果使用了事务）
    if (useTransaction) {
        if (!db.commit()) {
            QString commitError = db.lastError().text();
            if (commitError.isEmpty()) {
                commitError = "未知错误";
            }
            appendToLog(QString("保存参量设置事务提交失败: %1").arg(commitError), true);
            db.rollback();
            QMessageBox::warning(this, "保存失败", 
                                QString("保存参量设置时事务提交失败！\n\n错误：%1").arg(commitError));
            return;
        } else {
            qDebug() << "事务已提交";
        }
    }

    appendToLog(QString("参量设置已保存（%1条记录）").arg(savedCount), false);
    
    // 只有在需要显示弹窗时才显示
    if (showMessageBox) {
        QMessageBox::information(this, "保存成功", QString("数据保存成功！\n共保存 %1 条记录").arg(savedCount));
    }
}

/**
 * @brief 保存当前班次数据到当前班次表
 */
void tcpClient::saveAssemblyIndicatorCurrentShift()
{
    if (!assemblyIndicatorTable) {
        return;
    }

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    // 获取当前日期和班次
    QDate currentDate = QDate::currentDate();
    QString shiftType = getCurrentShift();
    QDateTime currentDateTime = QDateTime::currentDateTime();

    // 获取表头以获取二级表头值
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
    if (!header) {
        return;
    }

    // 获取加班时间（如果没有设置则为0）
    double overtimeHours = m_overtimeHours;
    if (overtimeHours < 0) {
        overtimeHours = 0.0;
    }

    QSqlQuery query(db);
    int totalCols = assemblyIndicatorTable->columnCount();

    // 如果在历史表格模式下，先从数据库读取当前班次表的数据，然后更新对应车型的数据
    if (m_isHistoryTableMode) {
        // 从当前班次表读取所有车型的数据
        query.prepare("SELECT vehicle_name, capacity, yield, total_trays, rhythm, "
                     "row_type, time_data, overtime_hours "
                     "FROM assembly_indicator_records "
                     "WHERE record_date = ? AND shift_type = ? "
                     "ORDER BY vehicle_name, row_type");
        
        query.addBindValue(currentDate);
        query.addBindValue(shiftType);
        
        if (!query.exec()) {
            qWarning() << "从当前班次表读取数据失败:" << query.lastError().text();
            return;
        }
        
        // 使用Map来组织数据：vehicle_name -> (row_type -> (baseInfo, timeData))
        QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehiclePlanData;
        QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleActualData;
        
        while (query.next()) {
            QString vehicleName = query.value(0).toString();
            int capacity = query.value(1).toInt();
            int yield = query.value(2).toInt();
            int totalTrays = query.value(3).toInt();
            double rhythm = query.value(4).toDouble();
            QString rowType = query.value(5).toString();
            QString timeDataStr = query.value(6).toString();
            
            // 解析JSON数据
            QJsonParseError parseError;
            QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError) {
                qWarning() << "解析时间数据JSON失败:" << parseError.errorString();
                continue;
            }
            
            QJsonObject timeData = doc.object();
            QPair<int, QPair<int, QPair<int, double>>> baseInfo = qMakePair(capacity, qMakePair(yield, qMakePair(totalTrays, rhythm)));
            
            if (rowType == "plan") {
                vehiclePlanData[vehicleName] = qMakePair(baseInfo, timeData);
            } else if (rowType == "actual") {
                vehicleActualData[vehicleName] = qMakePair(baseInfo, timeData);
            }
        }
        
        // 遍历表格，找到需要更新的车型，更新其实际行数据
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(row, 0);
            if (!vehicleNameItem) {
                continue;
            }
            
            QString vehicleName = vehicleNameItem->text().trimmed();
            if (vehicleName.isEmpty()) {
                continue;
            }
            
            // 如果该车型在数据库中不存在，跳过（这种情况不应该发生，但为了安全起见）
            if (!vehicleActualData.contains(vehicleName)) {
                continue;
            }
            
            // 获取该车型的实际行数据
            auto actualData = vehicleActualData[vehicleName];
            QJsonObject timeData = actualData.second;
            
            // 从表格中读取实际行的最新数据（在历史模式下，表格可能已经更新了，但显示的是历史数据）
            // 实际上，在历史模式下，表格不应该被更新，所以我们需要从数据库读取
            // 但是，如果收到新数据，我们需要更新数据库中的数据
            // 这里我们直接使用从数据库读取的数据，因为表格在历史模式下不应该被更新
        }
        
        // 保存更新后的数据到数据库
        for (auto it = vehiclePlanData.begin(); it != vehiclePlanData.end(); ++it) {
            QString vehicleName = it.key();
            auto planData = it.value();
            auto baseInfo = planData.first;
            QJsonObject timeData = planData.second;
            
            int capacity = baseInfo.first;
            int yield = baseInfo.second.first;
            int totalTrays = baseInfo.second.second.first;
            double rhythm = baseInfo.second.second.second;
            
            // 将JSON对象转换为字符串
            QJsonDocument doc(timeData);
            QString timeDataStr = doc.toJson(QJsonDocument::Compact);
            
            // 保存计划行
            query.prepare("INSERT INTO assembly_indicator_records "
                         "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                         "time_data, overtime_hours, shift_type, record_date, create_time, update_time) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                         "ON DUPLICATE KEY UPDATE "
                         "capacity = ?, "
                         "yield = ?, "
                         "total_trays = ?, "
                         "rhythm = ?, "
                         "time_data = ?, "
                         "overtime_hours = ?, "
                         "update_time = ?");
            
            query.addBindValue(vehicleName);
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue("plan");
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(shiftType);
            query.addBindValue(currentDate);
            query.addBindValue(currentDateTime);
            query.addBindValue(currentDateTime);
            
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(currentDateTime);
            
            query.exec();
        }
        
        for (auto it = vehicleActualData.begin(); it != vehicleActualData.end(); ++it) {
            QString vehicleName = it.key();
            auto actualData = it.value();
            auto baseInfo = actualData.first;
            QJsonObject timeData = actualData.second;
            
            int capacity = baseInfo.first;
            int yield = baseInfo.second.first;
            int totalTrays = baseInfo.second.second.first;
            double rhythm = baseInfo.second.second.second;
            
            // 将JSON对象转换为字符串
            QJsonDocument doc(timeData);
            QString timeDataStr = doc.toJson(QJsonDocument::Compact);
            
            // 保存实际行
            query.prepare("INSERT INTO assembly_indicator_records "
                         "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                         "time_data, overtime_hours, shift_type, record_date, create_time, update_time) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                         "ON DUPLICATE KEY UPDATE "
                         "capacity = ?, "
                         "yield = ?, "
                         "total_trays = ?, "
                         "rhythm = ?, "
                         "time_data = ?, "
                         "overtime_hours = ?, "
                         "update_time = ?");
            
            query.addBindValue(vehicleName);
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue("actual");
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(shiftType);
            query.addBindValue(currentDate);
            query.addBindValue(currentDateTime);
            query.addBindValue(currentDateTime);
            
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(currentDateTime);
            
            query.exec();
        }
        
        qDebug() << QString("保存当前班次表完成（历史模式），共处理 %1 个车型").arg(vehiclePlanData.size());
        return;
    }

    // 当前表格模式：从表格读取数据并保存
    // 遍历所有行（每3行代表一个车型：总装引取行、计划行、实际行）
    for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
        int assemblyRow = row;
        int planRow = row + 1;
        int actualRow = row + 2;

        // 获取基础信息
        // 注意：列0-4是合并的3行，item在assemblyRow上
        QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(assemblyRow, 0);
        QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
        QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
        QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
        QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);

        if (!vehicleNameItem) {
            continue;
        }

        QString vehicleName = vehicleNameItem->text().trimmed();
        if (vehicleName.isEmpty()) {
            continue;
        }

        // 解析基础数据
        int capacity = 0;
        int yield = 0;
        int totalTrays = 0;
        double rhythm = 0.0;

        if (capacityItem) {
            capacity = capacityItem->text().trimmed().toInt();
        }
        if (yieldItem) {
            yield = yieldItem->text().trimmed().toInt();
        }
        if (totalTraysItem) {
            totalTrays = totalTraysItem->text().trimmed().toInt();
        }
        if (rhythmItem) {
            rhythm = rhythmItem->text().trimmed().toDouble();
        }

        // 收集所有时间列的总装引取值、计划值和实际值到JSON对象
        QJsonObject assemblyTimeData;
        QJsonObject planTimeData;
        QJsonObject actualTimeData;

        const int timeDataEndExclusive = assemblyIndicatorTotalColumnIndex();
        for (int col = 6; col < timeDataEndExclusive; ++col) {
            // 跳过休息列（列22）
            if (col == 22) {
                continue;
            }

            // 获取二级表头值
            QString secondLevelValueStr = header->getSecondLevelHeader(col);
            if (secondLevelValueStr.isEmpty()) {
                secondLevelValueStr = QString::number(col);
            }

            int secondLevelValue = secondLevelValueStr.toInt();

            // 获取总装引取值、计划值和实际值
            double assemblyValue = 0.0;
            double planValue = 0.0;
            double actualValue = 0.0;

            QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
            QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);

            if (assemblyItem) {
                QString assemblyStr = assemblyItem->text().trimmed();
                if (!assemblyStr.isEmpty()) {
                    assemblyValue = assemblyStr.toDouble();
                }
            }
            if (planItem) {
                QString planStr = planItem->text().trimmed();
                if (!planStr.isEmpty()) {
                    planValue = planStr.toDouble();
                }
            }
            if (actualItem) {
                QString actualStr = actualItem->text().trimmed();
                if (!actualStr.isEmpty()) {
                    actualValue = actualStr.toDouble();
                }
            }

            // 构建时间列数据对象
            QJsonObject assemblyColData;
            assemblyColData["column_index"] = col;
            assemblyColData["second_level_value"] = secondLevelValue;
            assemblyColData["value"] = assemblyValue;
            assemblyTimeData[QString::number(col)] = assemblyColData;
            
            QJsonObject colData;
            colData["column_index"] = col;
            colData["second_level_value"] = secondLevelValue;
            colData["value"] = planValue;
            planTimeData[QString::number(col)] = colData;

            QJsonObject actualColData;
            actualColData["column_index"] = col;
            actualColData["second_level_value"] = secondLevelValue;
            actualColData["value"] = actualValue;
            actualTimeData[QString::number(col)] = actualColData;
        }

        // 将JSON对象转换为字符串
        QJsonDocument assemblyDoc(assemblyTimeData);
        QString assemblyTimeDataStr = assemblyDoc.toJson(QJsonDocument::Compact);
        
        QJsonDocument planDoc(planTimeData);
        QString planTimeDataStr = planDoc.toJson(QJsonDocument::Compact);
        
        QJsonDocument actualDoc(actualTimeData);
        QString actualTimeDataStr = actualDoc.toJson(QJsonDocument::Compact);
        
        qDebug() << QString("准备保存车型%1：总装引取行数据=%2").arg(vehicleName).arg(assemblyTimeDataStr);

        // 保存总装引取行到当前班次表
        query.prepare("INSERT INTO assembly_indicator_records "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                     "ON DUPLICATE KEY UPDATE "
                     "capacity = ?, "
                     "yield = ?, "
                     "total_trays = ?, "
                     "rhythm = ?, "
                     "time_data = ?, "
                     "overtime_hours = ?, "
                     "update_time = ?");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("assembly");
        query.addBindValue(assemblyTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(currentDateTime);
        query.addBindValue(currentDateTime);
        
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue(assemblyTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(currentDateTime);

        if (!query.exec()) {
            qWarning() << QString("保存总装引取行到当前班次表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存总装引取行到当前班次表成功（车型：%1），数据长度=%2").arg(vehicleName).arg(assemblyTimeDataStr.length());
        }

        // 保存计划行到当前班次表
        query.prepare("INSERT INTO assembly_indicator_records "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                     "ON DUPLICATE KEY UPDATE "
                     "capacity = ?, "
                     "yield = ?, "
                     "total_trays = ?, "
                     "rhythm = ?, "
                     "time_data = ?, "
                     "overtime_hours = ?, "
                     "update_time = ?");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("plan");
        query.addBindValue(planTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(currentDateTime);
        query.addBindValue(currentDateTime);
        
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue(planTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(currentDateTime);

        if (!query.exec()) {
            qWarning() << QString("保存计划行到当前班次表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存计划行到当前班次表成功（车型：%1）").arg(vehicleName);
        }

        // 保存实际行到当前班次表
        query.prepare("INSERT INTO assembly_indicator_records "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
                     "ON DUPLICATE KEY UPDATE "
                     "capacity = ?, "
                     "yield = ?, "
                     "total_trays = ?, "
                     "rhythm = ?, "
                     "time_data = ?, "
                     "overtime_hours = ?, "
                     "update_time = ?");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("actual");
        query.addBindValue(actualTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(currentDateTime);
        query.addBindValue(currentDateTime);
        
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue(actualTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(currentDateTime);

        if (!query.exec()) {
            qWarning() << QString("保存实际行到当前班次表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存实际行到当前班次表成功（车型：%1）").arg(vehicleName);
        }
    }
    
    qDebug() << QString("保存当前班次表完成，共处理 %1 个车型").arg(assemblyIndicatorTable->rowCount() / 3);
}

/**
 * @brief 清空总成指示表当前班次的数据（数据库）
 * @param date 日期
 * @param shiftType 班次类型（"白班"或"夜班"）
 */
void tcpClient::clearAssemblyIndicatorCurrentShift(const QDate& date, const QString& shiftType)
{
    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过清空总成指示表当前班次数据";
        return;
    }

    QSqlQuery query(db);
    
    // 删除指定日期和班次的所有记录
    query.prepare("DELETE FROM assembly_indicator_records WHERE record_date = ? AND shift_type = ?");
    query.addBindValue(date);
    query.addBindValue(shiftType);
    
    if (!query.exec()) {
        qWarning() << QString("清空总成指示表当前班次数据失败（日期：%1，班次：%2）: %3")
                      .arg(date.toString("yyyy-MM-dd")).arg(shiftType).arg(query.lastError().text());
        appendToLog(QString("清空总成指示表当前班次数据失败: %1").arg(query.lastError().text()), true);
    } else {
        int deletedCount = query.numRowsAffected();
        qDebug() << QString("清空总成指示表当前班次数据成功（日期：%1，班次：%2），删除了 %3 条记录")
                    .arg(date.toString("yyyy-MM-dd")).arg(shiftType).arg(deletedCount);
        appendToLog(QString("已清空总成指示表当前班次数据（日期：%1，班次：%2，共 %3 条记录）")
                    .arg(date.toString("yyyy-MM-dd")).arg(shiftType).arg(deletedCount), false);
    }
}

/**
 * @brief 保存历史数据到历史表（每次PLC数据更新时调用）
 */
void tcpClient::saveAssemblyIndicatorHistory()
{
    if (!assemblyIndicatorTable) {
        return;
    }

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        return;
    }

    // 获取当前日期和班次
    QDate currentDate = QDate::currentDate();
    QString shiftType = getCurrentShift();
    QDateTime snapshotTime = QDateTime::currentDateTime(); // 快照时间

    // 获取表头以获取二级表头值
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
    if (!header) {
        return;
    }

    // 获取加班时间（如果没有设置则为0）
    double overtimeHours = m_overtimeHours;
    if (overtimeHours < 0) {
        overtimeHours = 0.0;
    }

    QSqlQuery query(db);
    
    // 如果在历史表格模式下，从当前班次表读取数据来保存，而不是从表格读取
    if (m_isHistoryTableMode) {
        // 从当前班次表读取数据
        query.prepare("SELECT vehicle_name, capacity, yield, total_trays, rhythm, "
                     "row_type, time_data, overtime_hours "
                     "FROM assembly_indicator_records "
                     "WHERE record_date = ? AND shift_type = ? "
                     "ORDER BY vehicle_name, row_type");
        
        query.addBindValue(currentDate);
        query.addBindValue(shiftType);
        
        if (!query.exec()) {
            qWarning() << "从当前班次表读取数据失败:" << query.lastError().text();
            return;
        }
        
        // 使用Map来组织数据
        QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehiclePlanData;
        QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleActualData;
        
        while (query.next()) {
            QString vehicleName = query.value(0).toString();
            int capacity = query.value(1).toInt();
            int yield = query.value(2).toInt();
            int totalTrays = query.value(3).toInt();
            double rhythm = query.value(4).toDouble();
            QString rowType = query.value(5).toString();
            QString timeDataStr = query.value(6).toString();
            double recordOvertimeHours = query.value(7).toDouble();
            
            // 解析JSON数据
            QJsonParseError parseError;
            QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError) {
                qWarning() << "解析时间数据JSON失败:" << parseError.errorString();
                continue;
            }
            
            QJsonObject timeData = doc.object();
            QPair<int, QPair<int, QPair<int, double>>> baseInfo = qMakePair(capacity, qMakePair(yield, qMakePair(totalTrays, rhythm)));
            
            if (rowType == "plan") {
                vehiclePlanData[vehicleName] = qMakePair(baseInfo, timeData);
            } else if (rowType == "actual") {
                vehicleActualData[vehicleName] = qMakePair(baseInfo, timeData);
            }
            
            // 使用记录中的加班时间
            if (recordOvertimeHours > overtimeHours) {
                overtimeHours = recordOvertimeHours;
            }
        }
        
        // 保存计划行到历史表
        for (auto it = vehiclePlanData.begin(); it != vehiclePlanData.end(); ++it) {
            QString vehicleName = it.key();
            auto planData = it.value();
            auto baseInfo = planData.first;
            QJsonObject timeData = planData.second;
            
            int capacity = baseInfo.first;
            int yield = baseInfo.second.first;
            int totalTrays = baseInfo.second.second.first;
            double rhythm = baseInfo.second.second.second;
            
            QJsonDocument doc(timeData);
            QString timeDataStr = doc.toJson(QJsonDocument::Compact);
            
            // 先删除旧记录（如果存在），然后插入新记录，确保不会产生重复
            query.prepare("DELETE FROM assembly_indicator_history "
                         "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = ?");
            query.addBindValue(vehicleName);
            query.addBindValue(currentDate);
            query.addBindValue(shiftType);
            query.addBindValue("plan");
            query.exec(); // 执行删除，忽略错误（如果记录不存在）
            
            // 插入新记录
            query.prepare("INSERT INTO assembly_indicator_history "
                         "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                         "time_data, overtime_hours, shift_type, record_date, snapshot_time, create_time, update_time) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
            
            query.addBindValue(vehicleName);
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue("plan");
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(shiftType);
            query.addBindValue(currentDate);
            query.addBindValue(snapshotTime);
            query.addBindValue(snapshotTime);
            query.addBindValue(snapshotTime);
            
            if (!query.exec()) {
                qWarning() << QString("保存计划行到历史表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
            } else {
                qDebug() << QString("保存计划行到历史表成功（车型：%1）").arg(vehicleName);
            }
        }
        
        // 保存实际行到历史表
        for (auto it = vehicleActualData.begin(); it != vehicleActualData.end(); ++it) {
            QString vehicleName = it.key();
            auto actualData = it.value();
            auto baseInfo = actualData.first;
            QJsonObject timeData = actualData.second;
            
            int capacity = baseInfo.first;
            int yield = baseInfo.second.first;
            int totalTrays = baseInfo.second.second.first;
            double rhythm = baseInfo.second.second.second;
            
            QJsonDocument doc(timeData);
            QString timeDataStr = doc.toJson(QJsonDocument::Compact);
            
            // 先删除旧记录（如果存在），然后插入新记录，确保不会产生重复
            query.prepare("DELETE FROM assembly_indicator_history "
                         "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = ?");
            query.addBindValue(vehicleName);
            query.addBindValue(currentDate);
            query.addBindValue(shiftType);
            query.addBindValue("actual");
            query.exec(); // 执行删除，忽略错误（如果记录不存在）
            
            // 插入新记录
            query.prepare("INSERT INTO assembly_indicator_history "
                         "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                         "time_data, overtime_hours, shift_type, record_date, snapshot_time, create_time, update_time) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
            
            query.addBindValue(vehicleName);
            query.addBindValue(capacity);
            query.addBindValue(yield);
            query.addBindValue(totalTrays);
            query.addBindValue(rhythm);
            query.addBindValue("actual");
            query.addBindValue(timeDataStr);
            query.addBindValue(overtimeHours);
            query.addBindValue(shiftType);
            query.addBindValue(currentDate);
            query.addBindValue(snapshotTime);
            query.addBindValue(snapshotTime);
            query.addBindValue(snapshotTime);
            
            if (!query.exec()) {
                qWarning() << QString("保存实际行到历史表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
            } else {
                qDebug() << QString("保存实际行到历史表成功（车型：%1）").arg(vehicleName);
            }
        }
        
        qDebug() << QString("保存历史表完成（历史模式），共处理 %1 个车型的计划行，%2 个车型的实际行")
                    .arg(vehiclePlanData.size()).arg(vehicleActualData.size());
        return; // 历史表格模式下，从数据库读取数据保存，直接返回
    }

    // 当前表格模式下，从表格读取数据保存
    int totalCols = assemblyIndicatorTable->columnCount();

    // 遍历所有行（每3行代表一个车型：总装引取行、计划行、实际行）
    for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
        int assemblyRow = row;
        int planRow = row + 1;
        int actualRow = row + 2;

        // 获取基础信息
        // 注意：列0-4是合并的3行，item在assemblyRow上
        QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(assemblyRow, 0);
        QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
        QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
        QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
        QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);

        if (!vehicleNameItem) {
            continue;
        }

        QString vehicleName = vehicleNameItem->text().trimmed();
        if (vehicleName.isEmpty()) {
            continue;
        }

        // 解析基础数据
        int capacity = 0;
        int yield = 0;
        int totalTrays = 0;
        double rhythm = 0.0;

        if (capacityItem) {
            capacity = capacityItem->text().trimmed().toInt();
        }
        if (yieldItem) {
            yield = yieldItem->text().trimmed().toInt();
        }
        if (totalTraysItem) {
            totalTrays = totalTraysItem->text().trimmed().toInt();
        }
        if (rhythmItem) {
            rhythm = rhythmItem->text().trimmed().toDouble();
        }

        // 收集所有时间列的总装引取值、计划值和实际值到JSON对象
        QJsonObject assemblyTimeData;
        QJsonObject planTimeData;
        QJsonObject actualTimeData;

        const int timeDataEndExclusive = assemblyIndicatorTotalColumnIndex();
        for (int col = 6; col < timeDataEndExclusive; ++col) {
            if (col == 22) {
                continue;
            }

            QString secondLevelValueStr = header->getSecondLevelHeader(col);
            if (secondLevelValueStr.isEmpty()) {
                secondLevelValueStr = QString::number(col);
            }

            int secondLevelValue = secondLevelValueStr.toInt();

            // 获取总装引取值、计划值和实际值
            double assemblyValue = 0.0;
            double planValue = 0.0;
            double actualValue = 0.0;

            QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
            QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);

            if (assemblyItem) {
                QString assemblyStr = assemblyItem->text().trimmed();
                if (!assemblyStr.isEmpty()) {
                    assemblyValue = assemblyStr.toDouble();
                }
            }
            if (planItem) {
                QString planStr = planItem->text().trimmed();
                if (!planStr.isEmpty()) {
                    planValue = planStr.toDouble();
                }
            }
            if (actualItem) {
                QString actualStr = actualItem->text().trimmed();
                if (!actualStr.isEmpty()) {
                    actualValue = actualStr.toDouble();
                }
            }

            // 构建时间列数据对象
            QJsonObject assemblyColData;
            assemblyColData["column_index"] = col;
            assemblyColData["second_level_value"] = secondLevelValue;
            assemblyColData["value"] = assemblyValue;
            assemblyTimeData[QString::number(col)] = assemblyColData;
            
            QJsonObject colData;
            colData["column_index"] = col;
            colData["second_level_value"] = secondLevelValue;
            colData["value"] = planValue;
            planTimeData[QString::number(col)] = colData;

            QJsonObject actualColData;
            actualColData["column_index"] = col;
            actualColData["second_level_value"] = secondLevelValue;
            actualColData["value"] = actualValue;
            actualTimeData[QString::number(col)] = actualColData;
        }

        // 将JSON对象转换为字符串
        QJsonDocument assemblyDoc(assemblyTimeData);
        QString assemblyTimeDataStr = assemblyDoc.toJson(QJsonDocument::Compact);
        
        QJsonDocument planDoc(planTimeData);
        QString planTimeDataStr = planDoc.toJson(QJsonDocument::Compact);
        
        QJsonDocument actualDoc(actualTimeData);
        QString actualTimeDataStr = actualDoc.toJson(QJsonDocument::Compact);

        // 保存总装引取行到历史表
        query.prepare("DELETE FROM assembly_indicator_history "
                     "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = ?");
        query.addBindValue(vehicleName);
        query.addBindValue(currentDate);
        query.addBindValue(shiftType);
        query.addBindValue("assembly");
        query.exec();
        
        query.prepare("INSERT INTO assembly_indicator_history "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, snapshot_time, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        
        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("assembly");
        query.addBindValue(assemblyTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);
        
        if (!query.exec()) {
            qWarning() << QString("保存总装引取行到历史表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存总装引取行到历史表成功（车型：%1），数据长度=%2").arg(vehicleName).arg(assemblyTimeDataStr.length());
        }

        // 保存计划行到历史表（如果已存在则更新，不存在则插入）
        // 先删除旧记录（如果存在），然后插入新记录，确保不会产生重复
        query.prepare("DELETE FROM assembly_indicator_history "
                     "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = ?");
        query.addBindValue(vehicleName);
        query.addBindValue(currentDate);
        query.addBindValue(shiftType);
        query.addBindValue("plan");
        query.exec(); // 执行删除，忽略错误（如果记录不存在）
        
        // 插入新记录
        query.prepare("INSERT INTO assembly_indicator_history "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, snapshot_time, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("plan");
        query.addBindValue(planTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);

        if (!query.exec()) {
            qWarning() << QString("保存计划行到历史表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存计划行到历史表成功（车型：%1）").arg(vehicleName);
        }

        // 保存实际行到历史表（如果已存在则更新，不存在则插入）
        // 先删除旧记录（如果存在），然后插入新记录，确保不会产生重复
        query.prepare("DELETE FROM assembly_indicator_history "
                     "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = ?");
        query.addBindValue(vehicleName);
        query.addBindValue(currentDate);
        query.addBindValue(shiftType);
        query.addBindValue("actual");
        query.exec(); // 执行删除，忽略错误（如果记录不存在）
        
        // 插入新记录
        query.prepare("INSERT INTO assembly_indicator_history "
                     "(vehicle_name, capacity, yield, total_trays, rhythm, row_type, "
                     "time_data, overtime_hours, shift_type, record_date, snapshot_time, create_time, update_time) "
                     "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");

        query.addBindValue(vehicleName);
        query.addBindValue(capacity);
        query.addBindValue(yield);
        query.addBindValue(totalTrays);
        query.addBindValue(rhythm);
        query.addBindValue("actual");
        query.addBindValue(actualTimeDataStr);
        query.addBindValue(overtimeHours);
        query.addBindValue(shiftType);
        query.addBindValue(currentDate);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);
        query.addBindValue(snapshotTime);

        if (!query.exec()) {
            qWarning() << QString("保存实际行到历史表失败（车型：%1）: %2").arg(vehicleName).arg(query.lastError().text());
        } else {
            qDebug() << QString("保存实际行到历史表成功（车型：%1）").arg(vehicleName);
        }
    }
    
    qDebug() << QString("保存历史表完成（当前模式），共处理 %1 个车型").arg(assemblyIndicatorTable->rowCount() / 3);
}

/**
 * @brief 从数据库加载总装指示表
 */
void tcpClient::loadAssemblyIndicatorFromDb(const QDate& date, const QString& shiftType)
{
    if (!assemblyIndicatorTable) {
        qDebug() << "总装指示表未初始化，跳过加载";
        return;
    }

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载总装指示表";
        return;
    }

    QSqlQuery query(db);
    
    // 第一步：从配置表加载固定参量（产量、节拍）
    QMap<QString, QPair<int, double>> configData; // vehicle_name -> (yield, rhythm)
    query.prepare("SELECT vehicle_name, capacity, yield, rhythm FROM assembly_indicator_config");
    if (query.exec()) {
        while (query.next()) {
            QString vehicleName = query.value(0).toString();
            int capacity = query.value(1).toInt();
            int yield = query.value(2).toInt();
            double rhythm = query.value(3).toDouble();
            configData[vehicleName] = qMakePair(yield, rhythm);
            qDebug() << QString("从配置表加载：车型=%1, 产量=%2, 节拍=%3").arg(vehicleName).arg(yield).arg(rhythm);
        }
    } else {
        qWarning() << "加载配置表失败:" << query.lastError().text();
    }

    // 第二步：从当前班次表加载时间数据
    query.prepare("SELECT vehicle_name, capacity, yield, total_trays, rhythm, "
                 "row_type, time_data, overtime_hours "
                 "FROM assembly_indicator_records "
                 "WHERE record_date = ? AND shift_type = ? "
                 "ORDER BY vehicle_name, row_type");

    query.addBindValue(date);
    query.addBindValue(shiftType);

    if (!query.exec()) {
        appendToLog(QString("加载总装指示表失败: %1").arg(query.lastError().text()), true);
        qWarning() << "加载总装指示表失败:" << query.lastError().text();
        return;
    }

    // 使用Map来组织数据：vehicle_name -> (baseInfo, timeData)
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleAssemblyData; // assembly行数据
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehiclePlanData; // plan行数据
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleActualData; // actual行数据
    double loadedOvertimeHours = 0.0;

    while (query.next()) {
        QString vehicleName = query.value(0).toString();
        int capacity = query.value(1).toInt();
        int yield = query.value(2).toInt();
        int totalTrays = query.value(3).toInt();
        double rhythm = query.value(4).toDouble();
        QString rowType = query.value(5).toString();
        QString timeDataStr = query.value(6).toString();
        double overtimeHours = query.value(7).toDouble();

        // 解析JSON数据
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            qWarning() << "解析时间数据JSON失败:" << parseError.errorString() << "车型:" << vehicleName << "行类型:" << rowType;
            continue;
        }

        QJsonObject timeData = doc.object();

        // 如果配置表中有该车型的参量，使用配置表的参量；否则使用当前班次表的参量（兼容旧数据）
        if (configData.contains(vehicleName)) {
            yield = configData[vehicleName].first;
            rhythm = configData[vehicleName].second;
        }

        // 保存基础信息和时间数据
        QPair<int, QPair<int, QPair<int, double>>> baseInfo = qMakePair(capacity, qMakePair(yield, qMakePair(totalTrays, rhythm)));
        
        if (rowType == "assembly") {
            vehicleAssemblyData[vehicleName] = qMakePair(baseInfo, timeData);
            qDebug() << QString("从当前班次表读取：车型=%1，行类型=总装引取，时间列数=%2").arg(vehicleName).arg(timeData.size());
        } else if (rowType == "plan") {
            vehiclePlanData[vehicleName] = qMakePair(baseInfo, timeData);
        } else if (rowType == "actual") {
            vehicleActualData[vehicleName] = qMakePair(baseInfo, timeData);
        }

        // 保存加班时间（取最大值，因为所有记录应该有相同的加班时间）
        if (overtimeHours > loadedOvertimeHours) {
            loadedOvertimeHours = overtimeHours;
        }
    }
    
    qDebug() << QString("从数据库加载完成：总装引取行%1个，计划行%2个，实际行%3个")
                .arg(vehicleAssemblyData.size()).arg(vehiclePlanData.size()).arg(vehicleActualData.size());

    // 四舍五入加班时间到0.25的倍数，避免浮点数精度问题
    loadedOvertimeHours = qRound(loadedOvertimeHours / 0.25) * 0.25;
    qDebug() << QString("从数据库加载的加班时间（四舍五入后）：%1小时").arg(loadedOvertimeHours);

    // 如果当前班次表没有数据，但配置表有数据，则只加载配置表的参量
    if (vehicleAssemblyData.isEmpty() && vehiclePlanData.isEmpty() && vehicleActualData.isEmpty() && !configData.isEmpty()) {
        qDebug() << QString("当前班次表无数据，仅加载配置表的参量设置");
        // 这里只加载参量，时间数据为空，后续会根据参量计算计划行
    }

    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);

    // 先恢复加班时间设置（如果需要）
    // 使用容差判断，避免浮点数精度问题导致误判
    if (qAbs(loadedOvertimeHours - m_overtimeHours) > 0.01) {
        // 如果之前有加班时间列，先移除
        if (m_overtimeHours > 0) {
            int colsToRemove = static_cast<int>(m_overtimeHours * 4);
            removeAssemblyIndicatorOvertimeColumns(colsToRemove);
        }
        
        if (loadedOvertimeHours > 0) {
            int colCountBeforeAdd = assemblyIndicatorTable->columnCount();
            addOvertimeColumns(loadedOvertimeHours);
            
            // 添加加班列后，更新所有计划行在新列中的值
            updatePlanRowsForOvertimeColumns(colCountBeforeAdd);
        }
        
        m_overtimeHours = loadedOvertimeHours;
        if (pushButtonOvertimeTime) {
            if (loadedOvertimeHours == 0.0) {
                pushButtonOvertimeTime->setText("选择加班时间");
            } else {
                int minutes = static_cast<int>(loadedOvertimeHours * 60);
                pushButtonOvertimeTime->setText(QString("加班时间: %1分钟").arg(minutes));
            }
        }
    }

    // 暂时阻止信号，避免在加载数据时触发itemChanged信号
    bool wasBlocked = assemblyIndicatorTable->blockSignals(true);

    try {
        // 先清空所有总装引取行、计划行和实际行的数据（时间列，列6开始）
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            int assemblyRow = row;
            int planRow = row + 1;
            int actualRow = row + 2;
            // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                if (assemblyItem) {
                    assemblyItem->setText("");
                }
            }
            // 清空计划行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                if (planItem) {
                    planItem->setText("");
                }
            }
            // 清空实际行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                if (actualItem) {
                    actualItem->setText("");
                }
            }
        }

        // 遍历所有车型，恢复数据
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            int assemblyRow = row;
            int planRow = row + 1;
            int actualRow = row + 2;

            // 注意：车型名称列（列0）是合并的3行，item在assemblyRow上
            QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(assemblyRow, 0);
            if (!vehicleNameItem) {
                continue;
            }

            QString vehicleName = vehicleNameItem->text().trimmed();
            
            // 优先从配置表加载参量（产量、节拍）
            int yield = 0;
            double rhythm = 0.0;
            int capacity = 0;
            if (configData.contains(vehicleName)) {
                yield = configData[vehicleName].first;
                rhythm = configData[vehicleName].second;
                // 从收容数列获取capacity（收容数从车型绑定表加载，不在这里修改）
                // 注意：前5列（列0-4）是合并的，item在assemblyRow上
                QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
                if (capacityItem) {
                    capacity = capacityItem->text().trimmed().toInt();
                }
                
                // 立即恢复产量和节拍到表格（无论是否有当前班次数据）
                // 注意：前5列（列0-4）是合并的，item在assemblyRow上
                QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
                if (yieldItem) {
                    yieldItem->setText(QString::number(yield));
                }
                
                QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);
                if (rhythmItem) {
                    rhythmItem->setText(QString::number(static_cast<int>(rhythm)));
                }
                
                // 如果有产量和节拍，计算生产总托数
                if (yield > 0 && capacity > 0) {
                    int totalTrays = static_cast<int>(std::ceil(static_cast<double>(yield) / capacity));
                    QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
                    if (totalTraysItem) {
                        totalTraysItem->setText(QString::number(totalTrays));
                    }
                }
            }
            
            // 恢复总装引取行数据
            if (vehicleAssemblyData.contains(vehicleName)) {
                auto assemblyData = vehicleAssemblyData[vehicleName];
                QJsonObject timeData = assemblyData.second;

                // 恢复总装引取行时间列（最右正数以左显式 0，以右空）
                restoreAssemblyPickupRowFromTimeData(assemblyIndicatorTable, assemblyRow, timeData);
                updateAssemblyPickupTotalForRow(assemblyRow);
            }
            
            // 恢复计划行数据
            if (vehiclePlanData.contains(vehicleName)) {
                auto planData = vehiclePlanData[vehicleName];
                auto baseInfo = planData.first;
                QJsonObject timeData = planData.second;

                // 如果配置表有参量，使用配置表的；否则使用当前班次表的（兼容旧数据）
                if (!configData.contains(vehicleName)) {
                    capacity = baseInfo.first;
                    yield = baseInfo.second.first;
                    rhythm = baseInfo.second.second.second;
                }
                int totalTrays = baseInfo.second.second.first;

                // 恢复基础信息（如果配置表没有数据才恢复，因为配置表优先）
                // 注意：前5列（列0-4）是合并的，item在assemblyRow上
                if (!configData.contains(vehicleName)) {
                    QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(assemblyRow, 1);
                    if (capacityItem) {
                        capacityItem->setText(QString::number(capacity));
                    }

                    QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(assemblyRow, 2);
                    if (yieldItem) {
                        yieldItem->setText(QString::number(yield));
                    }

                    QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(assemblyRow, 3);
                    if (totalTraysItem) {
                        totalTraysItem->setText(QString::number(totalTrays));
                    }

                    QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(assemblyRow, 4);
                    if (rhythmItem) {
                        rhythmItem->setText(QString::number(static_cast<int>(rhythm)));
                    }
                }

                // 恢复计划行时间列数据
                bool hasTimeData = false;
                for (auto it = timeData.begin(); it != timeData.end(); ++it) {
                    QString colKey = it.key();
                    int col = colKey.toInt();
                    
                    if (col == 22) {
                        continue; // 跳过休息列
                    }

                    QJsonObject colData = it.value().toObject();
                    double value = colData["value"].toDouble();

                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                    if (planItem) {
                        // 计划行使用整数格式（向下取整）
                        int intValue = static_cast<int>(value);
                        planItem->setText(QString::number(intValue));
                        if (intValue > 0) {
                            hasTimeData = true;
                        }
                    }
                }
                
                // 如果时间数据为空，但配置表有参量，则根据参量计算计划行数据
                if (!hasTimeData && configData.contains(vehicleName) && yield > 0 && rhythm > 0.0 && capacity > 0) {
                    // 获取表头
                    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
                    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
                    if (header) {
                        // 遍历所有时间列（列6开始，跳过休息列22）
                        for (int timeCol = 6; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
                            if (timeCol == 22) {
                                continue; // 跳过休息列
                            }

                            // 获取二级表头值
                            QString secondLevelValueStr = header->getSecondLevelHeader(timeCol);
                            if (secondLevelValueStr.isEmpty()) {
                                continue;
                            }

                            bool secondLevelOk = false;
                            double secondLevelValue = secondLevelValueStr.toDouble(&secondLevelOk);
                            if (!secondLevelOk) {
                                continue;
                            }

                            // 计算：二级表头值 * 60 / 节拍 / 收容数
                            double planValue = (secondLevelValue * 60.0) / rhythm / capacity;

                            // 直接取整数部分（向下取整，不四舍五入）
                            QString planValueStr = QString::number(static_cast<int>(planValue));

                            // 设置计划行的值
                            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
                            if (planItem) {
                                planItem->setText(planValueStr);
                            } else {
                                // 如果单元格不存在，创建一个新的
                                planItem = new QTableWidgetItem(planValueStr);
                                planItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
                                planItem->setFlags(planItem->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
                                assemblyIndicatorTable->setItem(planRow, timeCol, planItem);
                            }
                        }
                    }
                }
            } else if (configData.contains(vehicleName)) {
                // 如果当前班次表没有数据，但配置表有参量，则加载参量
                QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(planRow, 2);
                if (yieldItem) {
                    yieldItem->setText(QString::number(yield));
                }

                QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(planRow, 4);
                if (rhythmItem) {
                    rhythmItem->setText(QString::number(static_cast<int>(rhythm)));
                }

                // 如果产量和节拍不为0，则计算并加载生产总托数和计划行数据
                if (yield > 0 && rhythm > 0.0 && capacity > 0) {
                    // 计算并设置生产总托数 = 产量 / 收容数
                    int totalTrays = yield / capacity;
                    QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(planRow, 3);
                    if (totalTraysItem) {
                        totalTraysItem->setText(QString::number(totalTrays));
                    }

                    // 计算并设置计划行的时间列数据
                    // 获取表头
                    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
                    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
                    if (header) {
                        // 遍历所有时间列（列6开始，跳过休息列22）
                        for (int timeCol = 6; timeCol < assemblyIndicatorTable->columnCount() - 1; ++timeCol) {
                            if (timeCol == 22) {
                                continue; // 跳过休息列
                            }

                            // 获取二级表头值
                            QString secondLevelValueStr = header->getSecondLevelHeader(timeCol);
                            if (secondLevelValueStr.isEmpty()) {
                                continue;
                            }

                            bool secondLevelOk = false;
                            double secondLevelValue = secondLevelValueStr.toDouble(&secondLevelOk);
                            if (!secondLevelOk) {
                                continue;
                            }

                            // 计算：二级表头值 * 60 / 节拍 / 收容数
                            double planValue = (secondLevelValue * 60.0) / rhythm / capacity;

                            // 直接取整数部分（向下取整，不四舍五入）
                            QString planValueStr = QString::number(static_cast<int>(planValue));

                            // 设置计划行的值
                            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, timeCol);
                            if (planItem) {
                                planItem->setText(planValueStr);
                            } else {
                                // 如果单元格不存在，创建一个新的
                                planItem = new QTableWidgetItem(planValueStr);
                                planItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
                                planItem->setFlags(planItem->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
                                assemblyIndicatorTable->setItem(planRow, timeCol, planItem);
                            }
                        }
                    }
                }
            }

            // 恢复实际行数据
            if (vehicleActualData.contains(vehicleName)) {
                auto actualData = vehicleActualData[vehicleName];
                QJsonObject timeData = actualData.second;

                // 恢复实际行时间列数据
                for (auto it = timeData.begin(); it != timeData.end(); ++it) {
                    QString colKey = it.key();
                    int col = colKey.toInt();
                    
                    if (col == 22) {
                        continue; // 跳过休息列
                    }

                    QJsonObject colData = it.value().toObject();
                    double value = colData["value"].toDouble();

                    QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                    if (actualItem) {
                        if (value > 0) {
                            // 实际行使用整数格式（数量）
                            int actualValue = static_cast<int>(value);
                            actualItem->setText(QString::number(actualValue));
                            
                            // 对比计划值，如果差值超过±1则标红
                            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                            if (planItem) {
                                QString planValueStr = planItem->text().trimmed();
                                if (!planValueStr.isEmpty()) {
                                    bool ok = false;
                                    int planValue = planValueStr.toInt(&ok);
                                    if (ok) {
                                        // 计算差值
                                        int diff = actualValue - planValue;
                                        
                                        // 如果差值超过±1，标红；否则恢复默认颜色
                                        if (diff > 1 || diff < -1) {
                                            actualItem->setBackground(QBrush(QColor(255, 0, 0))); // 红色背景
                                            actualItem->setForeground(QBrush(QColor(255, 255, 255))); // 白色文字
                                        } else {
                                            // 恢复默认颜色
                                            actualItem->setBackground(QBrush());
                                            actualItem->setForeground(QBrush());
                                        }
                                    }
                                }
                            }
                        } else {
                            actualItem->setText("");
                            // 清空时恢复默认颜色
                            actualItem->setBackground(QBrush());
                            actualItem->setForeground(QBrush());
                        }
                    }
                }
            }
        }
    } catch (...) {
        // 确保即使出现异常也恢复信号
        assemblyIndicatorTable->blockSignals(wasBlocked);
        throw;
    }

    // 恢复信号
    assemblyIndicatorTable->blockSignals(wasBlocked);

    for (int r = 0; r < assemblyIndicatorTable->rowCount(); r += 3) {
        updateAssemblyPickupTotalForRow(r);
    }

    appendToLog(QString("总装指示表数据已加载（日期：%1，班次：%2，加班时间：%3小时）")
                .arg(date.toString("yyyy-MM-dd")).arg(shiftType).arg(loadedOvertimeHours), false);
    qDebug() << QString("总装指示表数据已从数据库加载（日期：%1，班次：%2）").arg(date.toString("yyyy-MM-dd")).arg(shiftType);
    m_assemblyIndicatorLoaded = true;
}

/**
 * @brief 更新按钮选中状态和显示/隐藏班次时间按钮
 * @param isHistoryMode 是否为历史表格模式
 */
void tcpClient::updateTableModeButtons(bool isHistoryMode)
{
    // 更新当前表格按钮状态
    if (pushButtonCurrentTable) {
        pushButtonCurrentTable->setChecked(!isHistoryMode);
        if (!isHistoryMode) {
            // 选中状态样式
            pushButtonCurrentTable->setStyleSheet(
                "QPushButton {"
                "background-color: #4CAF50;"
                "color: white;"
                "font-weight: bold;"
                "border: 2px solid #45a049;"
                "border-radius: 4px;"
                "padding: 5px 15px;"
                "}"
                "QPushButton:hover {"
                "background-color: #45a049;"
                "}"
            );
        } else {
            // 未选中状态样式
            pushButtonCurrentTable->setStyleSheet(
                "QPushButton {"
                "background-color: #f0f0f0;"
                "color: #333;"
                "font-weight: normal;"
                "border: 2px solid #ddd;"
                "border-radius: 4px;"
                "padding: 5px 15px;"
                "}"
                "QPushButton:hover {"
                "background-color: #e0e0e0;"
                "}"
            );
        }
    }
    
    // 更新历史表格按钮状态
    if (pushButtonHistoryTable) {
        pushButtonHistoryTable->setChecked(isHistoryMode);
        if (isHistoryMode) {
            // 选中状态样式
            pushButtonHistoryTable->setStyleSheet(
                "QPushButton {"
                "background-color: #4CAF50;"
                "color: white;"
                "font-weight: bold;"
                "border: 2px solid #45a049;"
                "border-radius: 4px;"
                "padding: 5px 15px;"
                "}"
                "QPushButton:hover {"
                "background-color: #45a049;"
                "}"
            );
        } else {
            // 未选中状态样式
            pushButtonHistoryTable->setStyleSheet(
                "QPushButton {"
                "background-color: #f0f0f0;"
                "color: #333;"
                "font-weight: normal;"
                "border: 2px solid #ddd;"
                "border-radius: 4px;"
                "padding: 5px 15px;"
                "}"
                "QPushButton:hover {"
                "background-color: #e0e0e0;"
                "}"
            );
        }
    }
    
    // 显示/隐藏时间和班次选择按钮
    if (pushButtonSelectHistoryDateShift) {
        pushButtonSelectHistoryDateShift->setVisible(isHistoryMode);
        // 如果切换到历史表格模式，重置按钮文本
        if (isHistoryMode) {
            pushButtonSelectHistoryDateShift->setText("选择班次时间");
        }
    }
    
    // 显示/隐藏导出按钮
    if (pushButtonExportHistoryTable) {
        // 只有在历史表格模式下才显示导出按钮
        pushButtonExportHistoryTable->setVisible(isHistoryMode);
    }
}

/**
 * @brief 当前表格按钮点击处理
 */
void tcpClient::onCurrentTableButtonClicked()
{
    // 如果已经是当前表格模式，不做任何操作
    if (!m_isHistoryTableMode) {
        return;
    }
    
    // 切换到当前表格模式
    m_isHistoryTableMode = false;
    updateTableModeButtons(false);
    
    // 先清空表格，然后加载当前班次数据
    if (assemblyIndicatorTable) {
        // 暂时阻止信号
        bool wasBlocked = assemblyIndicatorTable->blockSignals(true);
        try {
            // 清空所有行的数据（时间列，列6开始）
            for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                int assemblyRow = row;
                int planRow = row + 1;
                int actualRow = row + 2;
                // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                    if (assemblyItem) {
                        assemblyItem->setText("");
                        // 重置背景色为默认（白色）
                        assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                        assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                // 清空计划行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                    if (planItem) {
                        planItem->setText("");
                        // 重置背景色为默认（白色）
                        planItem->setBackground(QBrush(QColor(255, 255, 255)));
                        planItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                // 清空实际行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                    if (actualItem) {
                        actualItem->setText("");
                        // 重置背景色为默认（白色）
                        actualItem->setBackground(QBrush(QColor(255, 255, 255)));
                        actualItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
            }
        } catch (...) {
            assemblyIndicatorTable->blockSignals(wasBlocked);
            throw;
        }
        // 恢复信号
        assemblyIndicatorTable->blockSignals(wasBlocked);
    }
    // 加载当前班次数据
    QDate currentDate = QDate::currentDate();
    QString currentShift = getCurrentShift();
    loadAssemblyIndicatorFromDb(currentDate, currentShift);
    syncStatisticsFromAssemblyIndicator();
    updateStatisticsTableDisplay();
    appendToLog("已切换到当前表格模式", false);
}

/**
 * @brief 历史表格按钮点击处理
 */
void tcpClient::onHistoryTableButtonClicked()
{
    // 如果已经是历史表格模式，不做任何操作
    if (m_isHistoryTableMode) {
        return;
    }
    
    // 切换到历史表格模式
    m_isHistoryTableMode = true;
    updateTableModeButtons(true);
    
    // 切换到历史表格模式，清空表格数据，不弹窗
    if (assemblyIndicatorTable) {
        // 暂时阻止信号
        bool wasBlocked = assemblyIndicatorTable->blockSignals(true);
        try {
            // 清空所有行的数据（时间列，列6开始）
            for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                int assemblyRow = row;
                int planRow = row + 1;
                int actualRow = row + 2;
                // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                    if (assemblyItem) {
                        assemblyItem->setText("");
                        // 重置背景色为默认（白色）
                        assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                        assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                // 清空计划行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                    if (planItem) {
                        planItem->setText("");
                        // 重置背景色为默认（白色）
                        planItem->setBackground(QBrush(QColor(255, 255, 255)));
                        planItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                // 清空实际行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                    if (actualItem) {
                        actualItem->setText("");
                        // 重置背景色为默认（白色）
                        actualItem->setBackground(QBrush(QColor(255, 255, 255)));
                        actualItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
            }
        } catch (...) {
            assemblyIndicatorTable->blockSignals(wasBlocked);
            throw;
        }
        // 恢复信号
        assemblyIndicatorTable->blockSignals(wasBlocked);
    }
    appendToLog("已切换到历史表格模式，请点击\"选择班次时间\"按钮选择要查看的历史数据", false);
}

/**
 * @brief 选择历史数据时间和班次按钮点击处理
 */
void tcpClient::onSelectHistoryDateShiftClicked()
{
    if (!m_isHistoryTableMode) {
        return; // 只有在历史表格模式下才有效
    }
    
    // 创建日期和班次选择对话框
    QDialog dialog(this);
    dialog.setWindowTitle("选择时间和班次");
    QVBoxLayout* layout = new QVBoxLayout(&dialog);
    
    // 日期选择
    QLabel* dateLabel = new QLabel("选择日期：", &dialog);
    QDateEdit* dateEdit = new QDateEdit(&dialog);
    dateEdit->setDate(QDate::currentDate());
    dateEdit->setCalendarPopup(true);
    dateEdit->setDisplayFormat("yyyy-MM-dd");
    QHBoxLayout* dateLayout = new QHBoxLayout();
    dateLayout->addWidget(dateLabel);
    dateLayout->addWidget(dateEdit);
    layout->addLayout(dateLayout);
    
    // 班次选择
    QLabel* shiftLabel = new QLabel("选择班次：", &dialog);
    QComboBox* shiftComboBox = new QComboBox(&dialog);
    shiftComboBox->addItem("白班");
    shiftComboBox->addItem("夜班");
    shiftComboBox->setCurrentText(getCurrentShift()); // 默认选择当前班次
    QHBoxLayout* shiftLayout = new QHBoxLayout();
    shiftLayout->addWidget(shiftLabel);
    shiftLayout->addWidget(shiftComboBox);
    layout->addLayout(shiftLayout);
    
    // 确定和取消按钮
    QDialogButtonBox* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttonBox);
    
    // 显示对话框
    if (dialog.exec() == QDialog::Accepted) {
        QDate selectedDate = dateEdit->date();
        QString selectedShift = shiftComboBox->currentText();
        
        // 保存选择的时间和班次
        m_selectedHistoryDate = selectedDate;
        m_selectedHistoryShift = selectedShift;
        
        // 更新按钮文本为选择的时间和班次
        if (pushButtonSelectHistoryDateShift) {
            pushButtonSelectHistoryDateShift->setText(QString("%1 %2").arg(selectedDate.toString("yyyy-MM-dd")).arg(selectedShift));
        }
        
        // 从历史表加载数据（函数内部会输出相应的日志）
        loadAssemblyIndicatorHistoryFromDb(selectedDate, selectedShift);
    }
}

/**
 * @brief 导出历史表格按钮点击处理
 */
void tcpClient::onExportHistoryTableClicked()
{
    // 检查是否在历史表格模式下
    if (!m_isHistoryTableMode) {
        QMessageBox::warning(this, "提示", "请先切换到历史表格模式");
        return;
    }
    
    // 检查是否已选择日期和班次
    if (!m_selectedHistoryDate.isValid() || m_selectedHistoryShift.isEmpty()) {
        QMessageBox::warning(this, "提示", "请先选择要导出的日期和班次");
        return;
    }
    
    // 检查表格是否为空
    if (!assemblyIndicatorTable || assemblyIndicatorTable->rowCount() == 0) {
        QMessageBox::warning(this, "提示", "表格为空，无法导出");
        return;
    }
    
    // 直接使用Excel格式导出（.xls格式，支持单元格合并）
    exportAssemblyIndicatorTableToHTML();
}

/**
 * @brief 导出总装指示表数据为CSV文件
 */
void tcpClient::exportAssemblyIndicatorTableToCSV()
{
    // 生成默认文件名：总装指示表_日期_班次.csv
    QString defaultFileName = QString("总装指示表_%1_%2.csv")
                              .arg(m_selectedHistoryDate.toString("yyyy-MM-dd"))
                              .arg(m_selectedHistoryShift);
    
    // 弹出文件保存对话框
    QString fileName = QFileDialog::getSaveFileName(this,
                                                    "导出总装指示表",
                                                    defaultFileName,
                                                    "CSV文件 (*.csv)");
    
    if (fileName.isEmpty()) {
        return; // 用户取消了保存
    }
    
    // 创建CSV文件
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::critical(this, "错误", QString("无法创建文件: %1").arg(fileName));
        return;
    }
    
    // 手动写入UTF-8 BOM（0xEF, 0xBB, 0xBF），以便Excel正确识别UTF-8编码
    QByteArray bom;
    bom.append((char)0xEF);
    bom.append((char)0xBB);
    bom.append((char)0xBF);
    file.write(bom);
    
    QTextStream out(&file);
    // Qt 6: 使用setEncoding代替setCodec
    out.setEncoding(QStringConverter::Utf8);
    
    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(headerView);
    
    int colCount = assemblyIndicatorTable->columnCount();
    int rowCount = assemblyIndicatorTable->rowCount();
    
    // 写入表头信息
    out << "总装指示表历史数据\n";
    out << QString("日期：%1\n").arg(m_selectedHistoryDate.toString("yyyy-MM-dd"));
    out << QString("班次：%1\n").arg(m_selectedHistoryShift);
    out << QString("导出时间：%1\n\n").arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"));
    
    // 写入表头（第一行：一级表头）
    for (int col = 0; col < colCount; ++col) {
        if (header) {
            QString firstLevelText = header->getFirstLevelHeader(col);
            // 替换换行符为空格，便于CSV显示
            firstLevelText = firstLevelText.replace('\n', ' ');
            out << "\"" << firstLevelText << "\"";
        } else {
            out << "\"\"";
        }
        
        if (col < colCount - 1) {
            out << ",";
        }
    }
    out << "\n";
    
    // 写入表头（第二行：二级表头）
    for (int col = 0; col < colCount; ++col) {
        if (header) {
            QString secondLevelText = header->getSecondLevelHeader(col);
            out << "\"" << secondLevelText << "\"";
        } else {
            // 如果没有自定义表头，使用默认表头
            out << "\"" << assemblyIndicatorTable->horizontalHeaderItem(col)->text() << "\"";
        }
        
        if (col < colCount - 1) {
            out << ",";
        }
    }
    out << "\n";
    
    // 写入数据行（改进格式：模拟合并单元格效果）
    for (int row = 0; row < rowCount; ++row) {
        // 每3行为一组（总装引取行、计划行、实际行）
        int groupRow = row % 3; // 0=总装引取行, 1=计划行, 2=实际行
        
        for (int col = 0; col < colCount; ++col) {
            QString cellText;
            
            // 列0-4（车型名称、收容数、产量、生产总托数、节拍）在原表格中是合并的3行
            // 只在第一行（总装引取行）输出内容，其他行留空以模拟合并效果
            if (col >= 0 && col <= 4) {
                if (groupRow == 0) {
                    // 总装引取行：显示合并单元格的内容
                    int assemblyRow = (row / 3) * 3;
                    QTableWidgetItem* item = assemblyIndicatorTable->item(assemblyRow, col);
                    if (item) {
                        cellText = item->text();
                    }
                } else {
                    // 计划行和实际行：留空（模拟合并单元格效果）
                    cellText = "";
                }
            } else {
                // 列5及之后：正常输出每行的内容
                QTableWidgetItem* item = assemblyIndicatorTable->item(row, col);
                if (item) {
                    cellText = item->text();
                }
            }
            
            // CSV格式：字段用双引号包围，内部的双引号要转义为两个双引号
            cellText = cellText.replace("\"", "\"\"");
            out << "\"" << cellText << "\"";
            
            if (col < colCount - 1) {
                out << ",";
            }
        }
        out << "\n";
    }
    
    file.close();
    
    // 导出成功提示
    QMessageBox::information(this, "成功", QString("数据已成功导出到:\n%1\n\n提示：CSV格式不支持单元格合并，\n合并列在第一行显示内容，其他行留空。\n如需完整的单元格合并效果，\n请选择Excel格式导出。").arg(fileName));
    appendToLog(QString("总装指示表数据已导出到CSV: %1").arg(fileName), false);
}

/**
 * @brief 导出总装指示表数据为Excel文件（.xls格式，支持单元格合并）
 * 
 * 实际上是HTML格式的内容，但保存为.xls扩展名，这样双击时会自动用Excel/WPS打开
 */
void tcpClient::exportAssemblyIndicatorTableToHTML()
{
    // 生成默认文件名：总装指示表_日期_班次.xls
    QString defaultFileName = QString("总装指示表_%1_%2.xls")
                              .arg(m_selectedHistoryDate.toString("yyyy-MM-dd"))
                              .arg(m_selectedHistoryShift);
    
    // 弹出文件保存对话框
    QString fileName = QFileDialog::getSaveFileName(this,
                                                    "导出总装指示表（Excel格式）",
                                                    defaultFileName,
                                                    "Excel文件 (*.xls)");
    
    if (fileName.isEmpty()) {
        return; // 用户取消了保存
    }
    
    // 创建HTML文件
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::critical(this, "错误", QString("无法创建文件: %1").arg(fileName));
        return;
    }
    
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    
    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = dynamic_cast<TwoLevelHeaderView*>(headerView);
    
    int colCount = assemblyIndicatorTable->columnCount();
    int rowCount = assemblyIndicatorTable->rowCount();
    
    // 写入HTML文档头部
    out << "<!DOCTYPE html>\n";
    out << "<html>\n";
    out << "<head>\n";
    out << "<meta charset=\"UTF-8\">\n";
    out << "<title>总装指示表 - " << m_selectedHistoryDate.toString("yyyy-MM-dd") << " " << m_selectedHistoryShift << "</title>\n";
    out << "<style>\n";
    out << "body { font-family: Arial, 'Microsoft YaHei', sans-serif; margin: 20px; }\n";
    out << "h1 { color: #333; text-align: center; }\n";
    out << ".info { text-align: center; color: #666; margin-bottom: 20px; }\n";
    out << "table { border-collapse: collapse; width: 100%; margin: 20px auto; }\n";
    out << "th, td { border: 1px solid #ccc; padding: 8px; text-align: center; }\n";
    out << "th { background-color: #4CAF50; color: white; font-weight: bold; }\n";
    out << ".header-row-1 th { background-color: #4CAF50; color: white; font-weight: bold; }\n";
    out << ".header-row-2 th { background-color: #4CAF50; color: white; font-weight: bold; }\n";
    out << ".assembly-row { background-color: #E8F5E9; }\n";
    out << ".plan-row { background-color: #FFF3E0; }\n";
    out << ".actual-row { background-color: #E3F2FD; }\n";
    out << "</style>\n";
    out << "</head>\n";
    out << "<body>\n";
    
    // 写入标题和信息
    out << "<h1>总装指示表历史数据</h1>\n";
    out << "<div class=\"info\">\n";
    out << "<p>日期：" << m_selectedHistoryDate.toString("yyyy-MM-dd") << "</p>\n";
    out << "<p>班次：" << m_selectedHistoryShift << "</p>\n";
    out << "<p>导出时间：" << QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss") << "</p>\n";
    out << "</div>\n";
    
    // 开始写入表格
    out << "<table>\n";
    
    // 写入第一行表头（一级表头，需要合并列）
    out << "<tr class=\"header-row-1\">\n";
    
    // 前5列（车型名称、收容数、产量、生产总托数、节拍）跨两行（一级和二级表头）
    for (int col = 0; col <= 4; ++col) {
        QString firstLevelText;
        if (header) {
            firstLevelText = header->getFirstLevelHeader(col);
        }
        // 先转义HTML特殊字符，再替换换行符为<br>
        firstLevelText = firstLevelText.toHtmlEscaped();
        firstLevelText = firstLevelText.replace('\n', "<br>");
        out << "<th rowspan=\"2\">" << firstLevelText << "</th>\n";
    }
    
    // 列5（托盘搬运）跨两行
    if (header) {
        QString firstLevelText = header->getFirstLevelHeader(5);
        // 先转义HTML特殊字符，再替换换行符为<br>
        firstLevelText = firstLevelText.toHtmlEscaped();
        firstLevelText = firstLevelText.replace('\n', "<br>");
        out << "<th rowspan=\"2\">" << firstLevelText << "</th>\n";
    }
    
    // 列6开始是时间列，每个一级表头跨4列（除了休息列22是1列）
    int col = 6;
    QString lastFirstLevelText;
    int colspan = 0;
    
    while (col < colCount) {
        if (col == 22) {
            // 休息列：单独一列，跨两行（一级和二级表头）
            QString firstLevelText;
            if (header) {
                firstLevelText = header->getFirstLevelHeader(col);
            }
            // 先转义HTML特殊字符，再替换换行符为<br>
            firstLevelText = firstLevelText.toHtmlEscaped();
            firstLevelText = firstLevelText.replace('\n', "<br>");
            out << "<th rowspan=\"2\">" << firstLevelText << "</th>\n";
            col++;
        } else {
            // 时间列：每个时间段跨4列
            QString firstLevelText;
            if (header) {
                firstLevelText = header->getFirstLevelHeader(col);
            }
            // 先转义HTML特殊字符，再替换换行符为<br>
            firstLevelText = firstLevelText.toHtmlEscaped();
            firstLevelText = firstLevelText.replace('\n', "<br>");
            
            // 检查接下来有多少列属于同一个一级表头
            colspan = 1;
            int nextCol = col + 1;
            while (nextCol < colCount && nextCol != 22) {
                QString nextFirstLevelText;
                if (header) {
                    nextFirstLevelText = header->getFirstLevelHeader(nextCol);
                }
                if (nextFirstLevelText == header->getFirstLevelHeader(col)) {
                    colspan++;
                    nextCol++;
                } else {
                    break;
                }
            }
            
            // 输出合并的一级表头
            if (colspan > 1) {
                out << "<th colspan=\"" << colspan << "\">" << firstLevelText << "</th>\n";
            } else {
                out << "<th>" << firstLevelText << "</th>\n";
            }
            
            col += colspan;
        }
    }
    
    out << "</tr>\n";
    
    // 写入第二行表头（二级表头）
    out << "<tr class=\"header-row-2\">\n";
    // 前6列（0-5）和休息列（22）已经在一级表头中使用rowspan=2，所以这里跳过
    for (int col = 6; col < colCount; ++col) {
        // 跳过休息列（列22），因为它在一级表头中已经使用了rowspan=2
        if (col == 22) {
            continue;
        }
        
        QString secondLevelText;
        if (header) {
            secondLevelText = header->getSecondLevelHeader(col);
        }
        
        // 先转义HTML特殊字符，再替换换行符为<br>
        secondLevelText = secondLevelText.toHtmlEscaped();
        secondLevelText = secondLevelText.replace('\n', "<br>");
        
        out << "<th>" << secondLevelText << "</th>\n";
    }
    out << "</tr>\n";
    
    // 写入数据行（支持单元格合并）
    for (int row = 0; row < rowCount; ++row) {
        int groupRow = row % 3; // 0=总装引取行, 1=计划行, 2=实际行
        
        // 设置行样式类
        QString rowClass;
        if (groupRow == 0) {
            rowClass = "assembly-row";
        } else if (groupRow == 1) {
            rowClass = "plan-row";
        } else {
            rowClass = "actual-row";
        }
        
        out << "<tr class=\"" << rowClass << "\">\n";
        
        for (int col = 0; col < colCount; ++col) {
            QString cellText;
            QTableWidgetItem* item = assemblyIndicatorTable->item(row, col);
            
            if (item) {
                cellText = item->text().toHtmlEscaped();
            }
            
            // 列0-4（车型名称、收容数、产量、生产总托数、节拍）在原表格中是合并的3行
            if (col >= 0 && col <= 4) {
                if (groupRow == 0) {
                    // 总装引取行：输出合并单元格（rowspan=3）
                    out << "<td rowspan=\"3\">" << cellText << "</td>\n";
                }
                // 计划行和实际行：不输出这些列（因为已经被合并）
            } else if (col == 22) {
                // 列22（休息列）合并所有数据行为一个单元格
                if (row == 0) {
                    // 第一行：输出合并单元格（rowspan=所有行数），显示加班时间
                    out << "<td rowspan=\"" << rowCount << "\">" << cellText << "</td>\n";
                }
                // 其他行：不输出这列（因为已经被合并）
            } else {
                // 其他列：正常输出
                out << "<td>" << cellText << "</td>\n";
            }
        }
        
        out << "</tr>\n";
    }
    
    // 结束表格和HTML文档
    out << "</table>\n";
    out << "</body>\n";
    out << "</html>\n";
    
    file.close();
    
    // 导出成功提示
    QMessageBox::information(this, "成功", QString("数据已成功导出到:\n%1\n\n提示：文件可直接用Excel/WPS打开查看。").arg(fileName));
    appendToLog(QString("总装指示表数据已导出到Excel格式: %1").arg(fileName), false);
}

/**
 * @brief 从历史表加载总装指示表数据
 */
void tcpClient::loadAssemblyIndicatorHistoryFromDb(const QDate& date, const QString& shiftType)
{
    if (!assemblyIndicatorTable) {
        qDebug() << "总装指示表未初始化，跳过加载";
        return;
    }

    // 检查数据库是否已打开
    QSqlDatabase db = QSqlDatabase::database();
    if (!db.isOpen()) {
        qDebug() << "数据库未打开，跳过加载历史数据";
        return;
    }

    QSqlQuery query(db);
    // 使用子查询获取每个车型和行类型的最新快照时间，然后关联获取完整数据
    // 这样可以确保加载的是最新的快照数据，避免数据不一致的问题
    query.prepare("SELECT h1.vehicle_name, h1.capacity, h1.yield, h1.total_trays, h1.rhythm, "
                 "h1.row_type, h1.time_data, h1.overtime_hours "
                 "FROM assembly_indicator_history h1 "
                 "INNER JOIN ("
                 "  SELECT vehicle_name, row_type, MAX(snapshot_time) as max_snapshot_time "
                 "  FROM assembly_indicator_history "
                 "  WHERE record_date = ? AND shift_type = ? "
                 "  GROUP BY vehicle_name, row_type"
                 ") h2 ON h1.vehicle_name = h2.vehicle_name "
                 "     AND h1.row_type = h2.row_type "
                 "     AND h1.snapshot_time = h2.max_snapshot_time "
                 "WHERE h1.record_date = ? AND h1.shift_type = ? "
                 "ORDER BY h1.vehicle_name, h1.row_type");

    query.addBindValue(date);
    query.addBindValue(shiftType);
    query.addBindValue(date);
    query.addBindValue(shiftType);

    if (!query.exec()) {
        appendToLog(QString("加载历史数据失败: %1").arg(query.lastError().text()), true);
        qWarning() << "加载历史数据失败:" << query.lastError().text();
        return;
    }

    // 使用Map来组织数据：vehicle_name -> (baseInfo, timeData)
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleAssemblyData; // assembly行数据
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehiclePlanData; // plan行数据
    QMap<QString, QPair<QPair<int, QPair<int, QPair<int, double>>>, QJsonObject>> vehicleActualData; // actual行数据
    double loadedOvertimeHours = 0.0;

    while (query.next()) {
        QString vehicleName = query.value(0).toString();
        int capacity = query.value(1).toInt();
        int yield = query.value(2).toInt();
        int totalTrays = query.value(3).toInt();
        double rhythm = query.value(4).toDouble();
        QString rowType = query.value(5).toString();
        QString timeDataStr = query.value(6).toString();
        double overtimeHours = query.value(7).toDouble();

        // 解析JSON数据
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError) {
            qWarning() << "解析时间数据JSON失败:" << parseError.errorString() << "车型:" << vehicleName << "行类型:" << rowType;
            continue;
        }

        QJsonObject timeData = doc.object();

        // 保存基础信息和时间数据
        QPair<int, QPair<int, QPair<int, double>>> baseInfo = qMakePair(capacity, qMakePair(yield, qMakePair(totalTrays, rhythm)));
        
        if (rowType == "assembly") {
            vehicleAssemblyData[vehicleName] = qMakePair(baseInfo, timeData);
        } else if (rowType == "plan") {
            vehiclePlanData[vehicleName] = qMakePair(baseInfo, timeData);
        } else if (rowType == "actual") {
            vehicleActualData[vehicleName] = qMakePair(baseInfo, timeData);
        }

        // 保存加班时间（取最大值，因为所有记录应该有相同的加班时间）
        if (overtimeHours > loadedOvertimeHours) {
            loadedOvertimeHours = overtimeHours;
        }
    }

    // 四舍五入加班时间到0.25的倍数，避免浮点数精度问题
    loadedOvertimeHours = qRound(loadedOvertimeHours / 0.25) * 0.25;
    qDebug() << QString("从历史表加载的加班时间（四舍五入后）：%1小时").arg(loadedOvertimeHours);

    if (vehiclePlanData.isEmpty() && vehicleActualData.isEmpty()) {
        appendToLog(QString("未找到日期 %1 班次 %2 的历史数据，表格将显示为空").arg(date.toString("yyyy-MM-dd")).arg(shiftType), false);
        
        // 移除加班列（如果有）
        if (m_overtimeHours > 0) {
            int colsToRemove = static_cast<int>(m_overtimeHours * 4);
            removeAssemblyIndicatorOvertimeColumns(colsToRemove);
            m_overtimeHours = 0.0;
            if (pushButtonOvertimeTime) {
                pushButtonOvertimeTime->setText("选择加班时间");
            }
        }
        
        // 清空表格显示（保留基本参数，只清空时间列）
        bool wasBlocked = assemblyIndicatorTable->blockSignals(true);
        try {
            for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
                int assemblyRow = row;
                int planRow = row + 1;
                int actualRow = row + 2;
                
                // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                    if (assemblyItem) {
                        assemblyItem->setText("");
                        assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                        assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                
                // 清空计划行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                    if (planItem) {
                        planItem->setText("");
                        planItem->setBackground(QBrush(QColor(255, 255, 255)));
                        planItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
                
                // 清空实际行的所有时间列（列6开始，跳过休息列22）
                for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                    if (col == 22) {
                        continue; // 跳过休息列
                    }
                    QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                    if (actualItem) {
                        actualItem->setText("");
                        actualItem->setBackground(QBrush(QColor(255, 255, 255)));
                        actualItem->setForeground(QBrush(QColor(0, 0, 0)));
                    }
                }
            }
        } catch (...) {
            assemblyIndicatorTable->blockSignals(wasBlocked);
            throw;
        }
        assemblyIndicatorTable->blockSignals(wasBlocked);
        
        return;
    }

    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);

    // 先恢复加班时间设置（如果需要）
    // 使用容差判断，避免浮点数精度问题导致误判
    if (qAbs(loadedOvertimeHours - m_overtimeHours) > 0.01) {
        // 如果之前有加班时间列，先移除
        if (m_overtimeHours > 0) {
            int colsToRemove = static_cast<int>(m_overtimeHours * 4);
            removeAssemblyIndicatorOvertimeColumns(colsToRemove);
        }
        
        if (loadedOvertimeHours > 0) {
            int colCountBeforeAdd = assemblyIndicatorTable->columnCount();
            addOvertimeColumns(loadedOvertimeHours);
            updatePlanRowsForOvertimeColumns(colCountBeforeAdd);
        }
        
        m_overtimeHours = loadedOvertimeHours;
        if (pushButtonOvertimeTime) {
            if (loadedOvertimeHours == 0.0) {
                pushButtonOvertimeTime->setText("选择加班时间");
            } else {
                int minutes = static_cast<int>(loadedOvertimeHours * 60);
                pushButtonOvertimeTime->setText(QString("加班时间: %1分钟").arg(minutes));
            }
        }
    }

    // 暂时阻止信号，避免在加载数据时触发itemChanged信号
    bool wasBlocked = assemblyIndicatorTable->blockSignals(true);

    try {
        // 先清空所有总装引取行、计划行和实际行的数据（时间列，列6开始）
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            int assemblyRow = row;
            int planRow = row + 1;
            int actualRow = row + 2;
            
            // 清空总装引取行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* assemblyItem = assemblyIndicatorTable->item(assemblyRow, col);
                if (assemblyItem) {
                    assemblyItem->setText("");
                    assemblyItem->setBackground(QBrush(QColor(255, 255, 255)));
                    assemblyItem->setForeground(QBrush(QColor(0, 0, 0)));
                }
            }
            
            // 清空计划行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                if (planItem) {
                    planItem->setText("");
                    planItem->setBackground(QBrush(QColor(255, 255, 255)));
                    planItem->setForeground(QBrush(QColor(0, 0, 0)));
                }
            }
            
            // 清空实际行的所有时间列（列6开始，跳过休息列22）
            for (int col = 6; col < assemblyIndicatorTable->columnCount() - 1; ++col) {
                if (col == 22) {
                    continue; // 跳过休息列
                }
                QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                if (actualItem) {
                    actualItem->setText("");
                }
            }
        }

        // 遍历所有车型，恢复数据
        for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
            int assemblyRow = row;
            int planRow = row + 1;
            int actualRow = row + 2;

            // 注意：车型名称列（列0）是合并的3行，item在assemblyRow上
            QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(assemblyRow, 0);
            if (!vehicleNameItem) {
                continue;
            }

            QString vehicleName = vehicleNameItem->text().trimmed();
            
            // 恢复总装引取行数据
            if (vehicleAssemblyData.contains(vehicleName)) {
                auto assemblyData = vehicleAssemblyData[vehicleName];
                QJsonObject timeData = assemblyData.second;
                
                qDebug() << QString("加载总装引取行：车型=%1，数据列数=%2").arg(vehicleName).arg(timeData.size());

                restoreAssemblyPickupRowFromTimeData(assemblyIndicatorTable, assemblyRow, timeData);
                updateAssemblyPickupTotalForRow(assemblyRow);
                qDebug() << QString("总装引取行加载完成：车型=%1").arg(vehicleName);
            } else {
                qDebug() << QString("未找到车型%1的总装引取行数据").arg(vehicleName);
            }
            
            // 恢复计划行数据
            if (vehiclePlanData.contains(vehicleName)) {
                auto planData = vehiclePlanData[vehicleName];
                auto baseInfo = planData.first;
                QJsonObject timeData = planData.second;

                int capacity = baseInfo.first;
                int yield = baseInfo.second.first;
                int totalTrays = baseInfo.second.second.first;
                double rhythm = baseInfo.second.second.second;

                // 恢复基础信息
                QTableWidgetItem* capacityItem = assemblyIndicatorTable->item(planRow, 1);
                if (capacityItem) {
                    capacityItem->setText(QString::number(capacity));
                }

                QTableWidgetItem* yieldItem = assemblyIndicatorTable->item(planRow, 2);
                if (yieldItem) {
                    yieldItem->setText(QString::number(yield));
                }

                QTableWidgetItem* totalTraysItem = assemblyIndicatorTable->item(planRow, 3);
                if (totalTraysItem) {
                    totalTraysItem->setText(QString::number(totalTrays));
                }

                QTableWidgetItem* rhythmItem = assemblyIndicatorTable->item(planRow, 4);
                if (rhythmItem) {
                    rhythmItem->setText(QString::number(static_cast<int>(rhythm)));
                }

                // 恢复计划行时间列数据
                for (auto it = timeData.begin(); it != timeData.end(); ++it) {
                    QString colKey = it.key();
                    int col = colKey.toInt();
                    
                    if (col == 22) {
                        continue; // 跳过休息列
                    }

                    QJsonObject colData = it.value().toObject();
                    double value = colData["value"].toDouble();

                    QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                    if (planItem) {
                        // 计划行使用整数格式（向下取整）
                        int intValue = static_cast<int>(value);
                        planItem->setText(QString::number(intValue));
                    }
                }
            }

            // 恢复实际行数据
            if (vehicleActualData.contains(vehicleName)) {
                auto actualData = vehicleActualData[vehicleName];
                QJsonObject timeData = actualData.second;

                // 恢复实际行时间列数据
                for (auto it = timeData.begin(); it != timeData.end(); ++it) {
                    QString colKey = it.key();
                    int col = colKey.toInt();
                    
                    if (col == 22) {
                        continue; // 跳过休息列
                    }

                    QJsonObject colData = it.value().toObject();
                    double value = colData["value"].toDouble();

                    QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, col);
                    if (actualItem) {
                        if (value > 0) {
                            // 实际行使用整数格式（数量）
                            int actualValue = static_cast<int>(value);
                            actualItem->setText(QString::number(actualValue));
                            
                            // 对比计划值，如果差值超过±1则标红
                            QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, col);
                            if (planItem) {
                                QString planValueStr = planItem->text().trimmed();
                                if (!planValueStr.isEmpty()) {
                                    bool ok = false;
                                    int planValue = planValueStr.toInt(&ok);
                                    if (ok) {
                                        // 计算差值
                                        int diff = actualValue - planValue;
                                        
                                        // 如果差值超过±1，标红；否则恢复默认颜色
                                        if (diff > 1 || diff < -1) {
                                            actualItem->setBackground(QBrush(QColor(255, 0, 0))); // 红色背景
                                            actualItem->setForeground(QBrush(QColor(255, 255, 255))); // 白色文字
                                        } else {
                                            // 恢复默认颜色
                                            actualItem->setBackground(QBrush());
                                            actualItem->setForeground(QBrush());
                                        }
                                    }
                                }
                            }
                        } else {
                            actualItem->setText("");
                            // 清空时恢复默认颜色
                            actualItem->setBackground(QBrush());
                            actualItem->setForeground(QBrush());
                        }
                    }
                }
            }
        }
    } catch (...) {
        // 确保即使出现异常也恢复信号
        assemblyIndicatorTable->blockSignals(wasBlocked);
        throw;
    }

    // 恢复信号
    assemblyIndicatorTable->blockSignals(wasBlocked);

    for (int r = 0; r < assemblyIndicatorTable->rowCount(); r += 3) {
        updateAssemblyPickupTotalForRow(r);
    }

    appendToLog(QString("历史数据已加载（日期：%1，班次：%2，加班时间：%3小时）")
                .arg(date.toString("yyyy-MM-dd")).arg(shiftType).arg(loadedOvertimeHours), false);
    qDebug() << QString("历史数据已从数据库加载（日期：%1，班次：%2）").arg(date.toString("yyyy-MM-dd")).arg(shiftType);
}

/**
 * @brief 收到一条含实托盘搬出的 PLC 指令时，实际便次按当前时段 +1（每条指令只计 1 次，与车型数量无关）
 */
void tcpClient::incrementStatisticsActualByOnePlcInstruction()
{
    const QTime currentTime = QTime::currentTime();
    const QString currentShift = getCurrentShift();
    const int configuredSection = getActualStatisticsSectionByTime(currentTime, currentShift);
    // 吃饭时段：收到指令计入吃饭实际便次
    const bool inMealPeriod =
        (currentShift == QStringLiteral("白班") && currentTime >= QTime(11, 30) && currentTime < QTime(12, 15))
        || (currentShift == QStringLiteral("夜班") && currentTime >= QTime(21, 15) && currentTime < QTime(22, 0));

    auto syncDisplayedAndSave = [this]() {
        if (m_currentDisplayShift == QStringLiteral("current")) {
            m_displayedSection1ActualCount = m_section1ActualCount;
            m_displayedSection2ActualCount = m_section2ActualCount;
            m_displayedSection3ActualCount = m_section3ActualCount;
            m_displayedSection4ActualCount = m_section4ActualCount;
            m_displayedMealActualCount = m_mealActualCount;
            m_displayedOvertimeActualCount = m_overtimeActualCount;
        }
        m_actualCount = m_section1ActualCount + m_section2ActualCount + m_section3ActualCount
                        + m_section4ActualCount;
        updateStatisticsTableDisplay();
        saveStatisticsInfo();
    };

    if (inMealPeriod) {
        m_mealActualCount++;
        syncDisplayedAndSave();
        return;
    }

    int section = configuredSection;
    // 段间休息会回退到前一时段列（计入前一节）；吃饭列则计入吃饭
    if (section == 0) {
        m_mealActualCount++;
        syncDisplayedAndSave();
        return;
    }
    if (section == 5) {
        m_overtimeActualCount++;
        syncDisplayedAndSave();
        return;
    }
    if (section >= 1 && section <= 4) {
        if (section == 1) {
            m_section1ActualCount++;
        } else if (section == 2) {
            m_section2ActualCount++;
        } else if (section == 3) {
            m_section3ActualCount++;
        } else {
            m_section4ActualCount++;
        }
        syncDisplayedAndSave();
    }
}

/**
 * @brief 更新总成指示表的实际行（实托盘搬出时调用）
 * @param vehicleName 车型名称
 */
void tcpClient::updateAssemblyIndicatorActualRow(const QString& vehicleName)
{
    if (!assemblyIndicatorTable) {
        return;
    }

    // P3：首次实托盘搬出时按需加载总成指示，保证实际行可更新
    ensureAssemblyIndicatorLoaded();

    // 如果是历史表格模式，不更新表格显示（因为显示的是历史数据，不应该被新数据干扰）
    // 但仍然需要保存数据到当前班次表和历史表（因为保存的是当前班次的数据）
    bool shouldUpdateDisplay = !m_isHistoryTableMode;

    // 获取当前时间和班次
    QDateTime currentDateTime = QDateTime::currentDateTime();
    QTime currentTime = currentDateTime.time();
    QString currentShift = getCurrentShift();
    
    // 获取表头
    QHeaderView* headerView = assemblyIndicatorTable->horizontalHeader();
    TwoLevelHeaderView* header = static_cast<TwoLevelHeaderView*>(headerView);
    if (!header) {
        // 即使不更新显示，也需要保存数据
        if (!shouldUpdateDisplay) {
            saveAssemblyIndicatorCurrentShift();
            saveAssemblyIndicatorHistory();
        }
        return;
    }

    // 根据车型找到对应的实际行（每3行为一组：总装引取行、计划行、实际行）
    int actualRow = -1;
    for (int row = 0; row < assemblyIndicatorTable->rowCount(); row += 3) {
        QTableWidgetItem* vehicleNameItem = assemblyIndicatorTable->item(row, 0);
        if (vehicleNameItem && vehicleNameItem->text().trimmed() == vehicleName.trimmed()) {
            actualRow = row + 2; // 实际行是第三行
            break;
        }
    }

    if (actualRow < 0) {
        // 未找到对应的车型，记录日志但不报错
        appendToLog(QString("总成指示表：未找到车型%1，跳过更新实际行").arg(vehicleName), false);
        // 即使不更新显示，也需要保存数据
        if (!shouldUpdateDisplay) {
            saveAssemblyIndicatorCurrentShift();
            saveAssemblyIndicatorHistory();
        }
        return;
    }

    // 根据当前时间找到对应的时间列；若不在任何已有时间段内，则写入「前一个时间段的最后一列」
    int totalCols = assemblyIndicatorTable->columnCount();
    const int timeEndEx = totalCols - 1;
    
    // 遍历所有时间列，找到在当前时间范围内的列
    int bestCol = -1;
    
    for (int col = 6; col < timeEndEx; ++col) {
        if (col == 22) {
            continue; // 跳过休息列
        }

        // 获取一级表头（时间范围）
        QString firstLevelText = header->getFirstLevelHeader(col);
        if (firstLevelText.isEmpty()) {
            continue;
        }

        // 解析时间范围（格式：白班时间\n夜班时间 或 加班\n白班时间\n夜班时间）
        QStringList timeRanges = firstLevelText.split("\n");
        if (timeRanges.size() < 2) {
            continue; // 休息列仅“休息列”三字，无时间范围，此处跳过
        }

        QString dayShiftRange;
        QString nightShiftRange;
        
        // 如果是三行格式（加班列：加班\n白班时间\n夜班时间）
        if (timeRanges.size() >= 3 && timeRanges[0].contains("加班")) {
            dayShiftRange = timeRanges[1]; // 白班时间范围
            nightShiftRange = timeRanges[2]; // 夜班时间范围
            qDebug() << QString("总成指示表：检测到加班列，列%1，白班时间：%2，夜班时间：%3").arg(col).arg(dayShiftRange).arg(nightShiftRange);
        } else {
            // 两行格式（正常列：白班时间\n夜班时间）
            dayShiftRange = timeRanges[0]; // 白班时间范围
            nightShiftRange = timeRanges[1]; // 夜班时间范围
        }

        // 根据当前班次选择对应的时间范围
        QString timeRange = (currentShift == "白班") ? dayShiftRange : nightShiftRange;

        // 解析时间范围（格式：H:MM-H:MM 或 HH:MM-HH:MM，支持一位或两位小时数）
        QStringList times = timeRange.split("-");
        if (times.size() < 2) {
            continue;
        }

        // 使用 "H:mm" 格式支持一位或两位小时数（如 "7:30" 或 "07:30"）
        QTime startTime = QTime::fromString(times[0].trimmed(), "H:mm");
        QTime endTime = QTime::fromString(times[1].trimmed(), "H:mm");

        if (!startTime.isValid() || !endTime.isValid()) {
            qDebug() << QString("总成指示表：时间解析失败 - 列%1, 时间范围: %2, 开始时间: %3, 结束时间: %4")
                        .arg(col).arg(timeRange).arg(times[0].trimmed()).arg(times[1].trimmed());
            continue;
        }

        // 处理跨天的情况（夜班可能跨天）
        bool crossesMidnight = false;
        if (currentShift == "夜班" && startTime > endTime) {
            crossesMidnight = true;
        }

        // 判断当前时间是否在这个时间范围内
        bool inRange = false;
        if (crossesMidnight) {
            // 跨天情况：当前时间 >= 开始时间 或 当前时间 <= 结束时间
            inRange = (currentTime >= startTime || currentTime <= endTime);
        } else {
            // 正常情况：开始时间 <= 当前时间 <= 结束时间
            inRange = (currentTime >= startTime && currentTime <= endTime);
        }

        if (inRange) {
            // 计算当前时间在该时间段内的分钟数
            int currentMinutes = 0;
            if (crossesMidnight && currentTime <= endTime) {
                // 跨天且当前时间在结束时间之前（第二天）
                QTime midnight(0, 0);
                int minutesToMidnight = startTime.secsTo(QTime(23, 59, 59)) / 60 + 1;
                int minutesFromMidnight = midnight.secsTo(currentTime) / 60;
                currentMinutes = minutesToMidnight + minutesFromMidnight;
            } else {
                currentMinutes = startTime.secsTo(currentTime) / 60;
            }

            // 根据当前时间在该时间段内的相对位置，确定应该使用该时间段内的第几列
            // 规则：0-15分钟用第1列，15-30分钟用第2列，30-45分钟用第3列，45-60分钟用第4列
            int targetColumnIndex = 0; // 在该时间段内的列索引（0-3）
            if (currentMinutes >= 45) {
                targetColumnIndex = 3; // 第4列（45-60分钟）
            } else if (currentMinutes >= 30) {
                targetColumnIndex = 2; // 第3列（30-45分钟）
            } else if (currentMinutes >= 15) {
                targetColumnIndex = 1; // 第2列（15-30分钟）
            } else {
                targetColumnIndex = 0; // 第1列（0-15分钟）
            }

            // 在该时间段内查找匹配的列
            // 找到该时间段的所有列（同一一级表头索引的所有列）
            int firstLevelIndex = header->getFirstLevelIndex(col);
            if (firstLevelIndex >= 0) {
                // 收集该时间段内的所有列（排除休息列）
                QList<int> timeSlotColumns;
                for (int c = 6; c < timeEndEx; ++c) {
                    if (c == 22) {
                        continue; // 跳过休息列
                    }
                    int cFirstLevelIndex = header->getFirstLevelIndex(c);
                    if (cFirstLevelIndex == firstLevelIndex) {
                        timeSlotColumns.append(c);
                    }
                }
                
                // 每个时间段有4列，根据targetColumnIndex选择对应的列
                if (targetColumnIndex >= 0 && targetColumnIndex < timeSlotColumns.size()) {
                    bestCol = timeSlotColumns[targetColumnIndex];
                    break; // 找到后退出外层循环
                }
            }
        }
    }

    // 若不在任何已有时间段内，写入前一个时间段的最后一列
    if (bestCol < 0) {
        int bestFallbackCol = -1;
        QTime bestEndTime; // 无效表示尚未找到
        // 遍历所有一级表头（含加班），跳过4休息列，找「已结束且结束时间最晚」的时段
        for (int fl = 0; fl < 32; ++fl) {
            if (fl == 4) continue; // 休息列
            int anyCol = -1;
            for (int c = 6; c < timeEndEx; ++c) {
                if (c == 22) continue;
                if (header->getFirstLevelIndex(c) == fl) { anyCol = c; break; }
            }
            if (anyCol < 0) continue;
            QString firstLevelText = header->getFirstLevelHeader(anyCol);
            if (firstLevelText.isEmpty()) continue;
            QStringList timeRanges = firstLevelText.split("\n");
            if (timeRanges.size() < 2) continue;
            QString dayShiftRange, nightShiftRange;
            if (timeRanges.size() >= 3 && timeRanges[0].contains("加班")) {
                dayShiftRange = timeRanges[1];
                nightShiftRange = timeRanges[2];
            } else {
                dayShiftRange = timeRanges[0];
                nightShiftRange = timeRanges.size() >= 2 ? timeRanges[1] : QString();
            }
            QString timeRange = (currentShift == "白班") ? dayShiftRange : nightShiftRange;
            QStringList times = timeRange.split("-");
            if (times.size() < 2) continue;
            QTime startTime = QTime::fromString(times[0].trimmed(), "H:mm");
            QTime endTime = QTime::fromString(times[1].trimmed(), "H:mm");
            if (!startTime.isValid() || !endTime.isValid()) continue;
            // 该时段已结束：endTime <= currentTime（夜班跨日时 00:00<=00:10 等仍成立）
            if (endTime > currentTime) continue;
            // 该时段最后一列：同一一级表头下列号最大
            int lastCol = -1;
            for (int c = 6; c < timeEndEx; ++c) {
                if (c == 22) continue;
                if (header->getFirstLevelIndex(c) == fl && c > lastCol) lastCol = c;
            }
            if (lastCol < 0) continue;
            if (!bestEndTime.isValid() || endTime > bestEndTime) {
                bestEndTime = endTime;
                bestFallbackCol = lastCol;
            }
        }
        if (bestFallbackCol >= 0) {
            bestCol = bestFallbackCol;
            appendToLog(QString("总成指示表：车型%1的时间（%2）不在任何时间段内（班次：%3），已写入前一时段最后一列（列%4）")
                            .arg(vehicleName).arg(currentTime.toString("hh:mm")).arg(currentShift).arg(bestCol), false);
        }
        if (bestCol < 0) {
            qDebug() << QString("总成指示表：车型%1的时间（%2）不在任何时间段内且无前一时段（班次：%3），跳过更新")
                        .arg(vehicleName).arg(currentTime.toString("hh:mm")).arg(currentShift);
            appendToLog(QString("总成指示表：车型%1的时间（%2）不在任何时间段内（班次：%3），数据未记录到表格")
                            .arg(vehicleName).arg(currentTime.toString("hh:mm")).arg(currentShift), false);
            return;
        }
    }

    // 便次统计改为：本条 PLC 指令统一 +1（见 incrementStatisticsActualByOnePlcInstruction）
    // 此处仅按车型更新总成指示表实际行，不跟车型数累加便次

    // 只有在当前表格模式下才更新表格显示
    if (shouldUpdateDisplay) {
        // 更新实际行的值（累加模式：基于前一列的值+1）
        QTableWidgetItem* actualItem = assemblyIndicatorTable->item(actualRow, bestCol);
        int currentValue = 0;
        
        // 获取前一列的累加值作为基础
        int previousValue = 0;
        int previousCol = -1;
        for (int prevCol = bestCol - 1; prevCol >= 6; --prevCol) {
            if (prevCol == 22) {
                continue; // 跳过休息列
            }
            QTableWidgetItem* prevItem = assemblyIndicatorTable->item(actualRow, prevCol);
            if (prevItem) {
                QString prevValueStr = prevItem->text().trimmed();
                if (!prevValueStr.isEmpty()) {
                    bool ok = false;
                    double doubleValue = prevValueStr.toDouble(&ok);
                    if (ok) {
                        previousValue = static_cast<int>(doubleValue);
                        previousCol = prevCol;
                        break; // 找到最近的有值的列
                    }
                }
            }
        }
        qDebug() << QString("总成指示表累加模式：车型%1，当前列%2，前一列%3，前一列值%4")
                    .arg(vehicleName).arg(bestCol).arg(previousCol).arg(previousValue);
        
        if (actualItem) {
            // 如果单元格存在，读取当前值（支持整数和浮点数格式）
            QString currentValueStr = actualItem->text().trimmed();
            if (!currentValueStr.isEmpty()) {
                // 先尝试转换为浮点数（兼容"1.0"格式），然后转换为整数
                bool ok = false;
                double doubleValue = currentValueStr.toDouble(&ok);
                if (ok) {
                    currentValue = static_cast<int>(doubleValue);
                } else {
                    // 如果浮点数转换失败，尝试整数转换
                    int intValue = currentValueStr.toInt(&ok);
                    if (ok) {
                        currentValue = intValue;
                    }
                }
                // 累加1（在当前值基础上）
                currentValue += 1;
            } else {
                // 单元格存在但为空，初始值为前一列的值+1
                currentValue = previousValue + 1;
                qDebug() << QString("总成指示表累加：列%1为空，设置为前一列值+1=%2").arg(bestCol).arg(currentValue);
            }
            actualItem->setText(QString::number(currentValue));
        } else {
            // 如果单元格不存在，创建一个新的，初始值为前一列的值+1
            currentValue = previousValue + 1;
            qDebug() << QString("总成指示表累加：列%1不存在，创建并设置为前一列值+1=%2").arg(bestCol).arg(currentValue);
            actualItem = new QTableWidgetItem(QString::number(currentValue));
            actualItem->setTextAlignment(Qt::AlignCenter | Qt::AlignVCenter);
            actualItem->setFlags(actualItem->flags() & ~Qt::ItemIsEditable); // 设置为不可编辑
            assemblyIndicatorTable->setItem(actualRow, bestCol, actualItem);
        }
        
        // 更新当前列及之后所有列的值（累加传播，不含最右「合计」列）
        int updatedCols = 0;
        for (int nextCol = bestCol + 1; nextCol < timeEndEx; ++nextCol) {
            if (nextCol == 22) {
                continue; // 跳过休息列
            }
            QTableWidgetItem* nextItem = assemblyIndicatorTable->item(actualRow, nextCol);
            if (nextItem) {
                QString nextValueStr = nextItem->text().trimmed();
                if (!nextValueStr.isEmpty()) {
                    bool ok = false;
                    int nextValue = nextValueStr.toInt(&ok);
                    if (ok) {
                        // 后续列的值也需要+1
                        nextValue += 1;
                        nextItem->setText(QString::number(nextValue));
                        updatedCols++;
                    }
                }
            }
        }
        if (updatedCols > 0) {
            qDebug() << QString("总成指示表累加：已更新后续%1列的值").arg(updatedCols);
        }

        // 对比计划值，如果差值超过±1则标红
        int planRow = actualRow - 1; // 计划行是实际行的上一行
        int assemblyRow = actualRow - 2; // 总装引取行是实际行的上两行
        QTableWidgetItem* planItem = assemblyIndicatorTable->item(planRow, bestCol);
        if (planItem) {
            QString planValueStr = planItem->text().trimmed();
            if (!planValueStr.isEmpty()) {
                bool ok = false;
                int planValue = planValueStr.toInt(&ok);
                if (ok) {
                    // 计算差值
                    int diff = currentValue - planValue;
                    
                    // 如果差值超过±1，标红；否则恢复默认颜色
                    if (diff > 1 || diff < -1) {
                        actualItem->setBackground(QBrush(QColor(255, 0, 0))); // 红色背景
                        actualItem->setForeground(QBrush(QColor(255, 255, 255))); // 白色文字
                        appendToLog(QString("总成指示表：车型%1的实际值(%2)与计划值(%3)差值超过±1，已标红")
                                    .arg(vehicleName).arg(currentValue).arg(planValue), false);
                    } else {
                        // 恢复默认颜色
                        actualItem->setBackground(QBrush());
                        actualItem->setForeground(QBrush());
                    }
                }
            }
        }

        appendToLog(QString("总成指示表：车型%1的实际行已更新（时间列：%2，值：%3）")
                    .arg(vehicleName).arg(bestCol).arg(actualItem->text()), false);
        
        // 当前表格模式：从表格读取数据并保存
        saveAssemblyIndicatorCurrentShift(); // 保存到当前班次表
        saveAssemblyIndicatorHistory();      // 保存到历史表
    } else {
        // 历史表格模式：直接更新数据库中的数据
        QSqlDatabase db = QSqlDatabase::database();
        if (db.isOpen()) {
            QDate currentDate = QDate::currentDate();
            QString shiftType = getCurrentShift();
            
            // 从当前班次表读取该车型的实际行数据
            QSqlQuery query(db);
            query.prepare("SELECT time_data FROM assembly_indicator_records "
                         "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'actual'");
            query.addBindValue(vehicleName);
            query.addBindValue(currentDate);
            query.addBindValue(shiftType);
            
            if (query.exec() && query.next()) {
                QString timeDataStr = query.value(0).toString();
                
                // 解析JSON数据
                QJsonParseError parseError;
                QJsonDocument doc = QJsonDocument::fromJson(timeDataStr.toUtf8(), &parseError);
                if (parseError.error == QJsonParseError::NoError) {
                    QJsonObject timeData = doc.object();
                    
                    // 获取二级表头值
                    QString secondLevelValueStr = header->getSecondLevelHeader(bestCol);
                    int secondLevelValue = secondLevelValueStr.toInt();
                    
                    // 更新对应列的值（+1）
                    QString colKey = QString::number(bestCol);
                    int currentValue = 0;
                    if (timeData.contains(colKey)) {
                        QJsonObject colData = timeData[colKey].toObject();
                        currentValue = static_cast<int>(colData["value"].toDouble());
                    }
                    currentValue += 1;
                    
                    // 更新JSON对象
                    QJsonObject colData;
                    colData["column_index"] = bestCol;
                    colData["second_level_value"] = secondLevelValue;
                    colData["value"] = currentValue;
                    timeData[colKey] = colData;
                    
                    // 保存回数据库
                    QJsonDocument updatedDoc(timeData);
                    QString updatedTimeDataStr = updatedDoc.toJson(QJsonDocument::Compact);
                    
                    query.prepare("UPDATE assembly_indicator_records "
                                 "SET time_data = ?, update_time = ? "
                                 "WHERE vehicle_name = ? AND record_date = ? AND shift_type = ? AND row_type = 'actual'");
                    query.addBindValue(updatedTimeDataStr);
                    query.addBindValue(QDateTime::currentDateTime());
                    query.addBindValue(vehicleName);
                    query.addBindValue(currentDate);
                    query.addBindValue(shiftType);
                    
                    if (query.exec()) {
                        appendToLog(QString("总成指示表（历史模式）：收到车型%1的实托盘搬出数据，已更新数据库（时间列：%2，值：%3）")
                                    .arg(vehicleName).arg(bestCol).arg(currentValue), false);
                        qDebug() << QString("历史模式：已更新车型%1的实际行数据（时间列：%2，值：%3）")
                                    .arg(vehicleName).arg(bestCol).arg(currentValue);
                    } else {
                        qWarning() << "历史模式：更新实际行数据失败:" << query.lastError().text();
                    }
                }
            } else {
                // 如果数据库中没有该车型的数据，记录日志
                qDebug() << QString("历史模式：车型%1在当前班次表中不存在，跳过更新").arg(vehicleName);
            }
        }
        
        // 保存到历史表（使用更新后的数据）
        saveAssemblyIndicatorHistory();
    }
}

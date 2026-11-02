#ifndef TCPCLIENT_H
#define TCPCLIENT_H

#include <QWidget>
#include <QTcpSocket>
#include <QTimer>
#include <QElapsedTimer>
#include <QThread>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QSqlRecord>
#include <QDateTime>
#include <QLabel>
#include <QLoggingCategory>
#include <QDir>
#include <QFile>

class DbWorker;
class DataProcessWorker;
#include <QTextStream>
#include <QMutex>
#include <QStandardPaths>
#include <QMap>
#include <QVector>
#include <QGroupBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QTableWidget>
#include <QInputDialog>
#include <QDialog>
#include <QDate>
#include <QTime>
#include <QHeaderView>
#include <QPainter>
#include <QSet>
#include <QPair>
#include <QPointer>

// 前向声明
class QTableWidgetItem;
class QPushButton;
class QTimeEdit;
class QComboBox;
class QDateEdit;
class QVBoxLayout;
class QGridLayout;
class QMessageBox;
class QPlainTextEdit;

/**
 * @brief 自定义QHeaderView类，支持二级表头
 */
class TwoLevelHeaderView : public QHeaderView
{
public:
    explicit TwoLevelHeaderView(Qt::Orientation orientation, QWidget *parent = nullptr);

    // 设置一级表头文本
    void setFirstLevelHeader(int firstLevelIndex, const QString &text);
    // 设置二级表头文本
    void setSecondLevelHeader(int section, const QString &text);
    // 设置列索引到一级表头索引的映射
    void setSectionToFirstLevel(int section, int firstLevelIndex);
    // 获取二级表头文本
    QString getSecondLevelHeader(int section) const;
    // 获取一级表头文本
    QString getFirstLevelHeader(int section) const;
    // 获取列索引对应的一级表头索引
    int getFirstLevelIndex(int section) const;
    /// 在 logicalIndex 处插入列之前，将 >= insertPos 的 section 映射整体右移 1
    void shiftSectionMapsBeforeInsert(int insertPos);
    /// 删除 logicalIndex 列之后，移除该 section 的映射并将更大索引左移 1
    void shiftSectionMapsAfterRemove(int removedSection);

protected:
    void paintEvent(QPaintEvent *e) override;
    void paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const override;
    QSize sectionSizeFromContents(int logicalIndex) const override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

private:
    QMap<int, QString> m_firstLevelHeaders;  // 一级表头文本（firstLevelIndex -> text）
    QMap<int, QString> m_secondLevelHeaders; // 二级表头文本（section -> text）
    QMap<int, int> m_sectionToFirstLevel;     // 列索引到一级表头索引的映射（section -> firstLevelIndex）
};

QT_BEGIN_NAMESPACE
namespace Ui {
class tcpClient;
}
QT_END_NAMESPACE

/**
 * @brief TCP客户端主窗口类
 *
 * 提供TCP连接管理、数据发送接收、16进制数据处理等功能
 */
class tcpClient : public QWidget
{
    Q_OBJECT

public:
    tcpClient(QWidget *parent = nullptr);
    ~tcpClient();

signals:
    // 数据解析完成信号
    void dataParsed(int status1, unsigned int value1, unsigned int value2,
                    int status2, unsigned int value3, unsigned int value4,
                    const QString &currentTime);

private slots:
    // 界面切换槽函数
    void onConnectionPageClicked(); ///< 切换到连接界面
    void onTablePageClicked();      ///< 切换到表格界面
    void onVisualizationPageClicked(); ///< 切换到可视化记录界面
    void onProjectGroupPageClicked(); ///< 切换到各车型搬运数据界面
    void onModelSummaryPageClicked(); ///< 打开车型汇总界面
    void onProductionInstructionComparePageClicked(); ///< 切换到生产指示对比界面
    void onProductionInstructionHistoryRecordClicked(); ///< 打开生产指示历史记录界面
    void onProductionInstructionRealtimeRecordClicked(); ///< 打开生产指示实时记录界面
    void onProductionInstructionServerSaveToHistoryClicked(); ///< 生产指示保存到历史
    void onProductionInstructionPlcSaveToHistoryClicked(); ///< 空托盘车型保存到历史
    void onProductionInstructionErrorsSaveToHistoryClicked(); ///< 报错记录保存到历史
    void onProductionInstructionServerWorkClearClicked(); ///< 一键清空生产指示工作区（产线+车型）
    void onProductionInstructionPlcWorkClearClicked(); ///< 一键清空空托盘车型工作区（产线+车型）
    void onProductionInstructionHistoryViewClicked(); ///< 历史记录查看
    void onProductionInstructionHistoryDeleteClicked(); ///< 删除历史记录
    void onVehicleBindingPageClicked(); ///< 切换到车型绑定界面
    void onPlcTestDialogClicked(); ///< 打开 PLC 收发测试弹窗
    void updateProjectGroupStatistics(); ///< 刷新各车型搬运数据（实托盘搬出 / 空托盘搬入）卡片
    void rebuildProjectGroupCards(QGridLayout *layout, const QList<QPair<QString, int>> &items,
                                  const QString &unit, const QString &status); ///< 更新绿色卡片（同结构则改文字，否则重建）
    void clearProjectGroupSideCounts(const QString &status, const QString &sideTitle); ///< 清空各车型搬运一侧数量（删库+刷卡片）
    void onProjectGroupCardDoubleClicked(QLabel *card);
    void loadVehicleModelsToAssemblyIndicator(); ///< 加载绑定车型到总成指示表
    void onOvertimeTimeButtonClicked(); ///< 加班时间选择按钮点击处理
    void addOvertimeColumns(double hours); ///< 添加加班时间列到总成指示表（插在合计列之前）
    void updatePlanRowsForOvertimeColumns(int startCol); ///< 更新所有计划行在加班列中的值
    int assemblyIndicatorTotalColumnIndex() const; ///< 最后一列「总装引取合计」的列索引（columnCount()-1）
    void updateAssemblyPickupTotalForRow(int assemblyRow); ///< 汇总时间列更新总装引取合计
    void removeAssemblyIndicatorOvertimeColumns(int columns); ///< 从列39起删除若干加班列（保留末尾合计）
    void onCurrentTableButtonClicked(); ///< 当前表格按钮点击处理
    void onHistoryTableButtonClicked(); ///< 历史表格按钮点击处理
    void updateTableModeButtons(bool isHistoryMode); ///< 更新按钮选中状态和显示/隐藏班次时间按钮
    void onSelectHistoryDateShiftClicked(); ///< 选择历史数据时间和班次按钮点击处理
    void onExportHistoryTableClicked(); ///< 导出历史表格按钮点击处理
    void exportAssemblyIndicatorTableToCSV(); ///< 导出总装指示表数据为CSV文件
    void exportAssemblyIndicatorTableToHTML(); ///< 导出总装指示表数据为Excel文件（.xls格式，支持单元格合并）
    void loadAssemblyIndicatorHistoryFromDb(const QDate& date, const QString& shiftType); ///< 从历史表加载总装指示表数据
    void updateAssemblyIndicatorActualRow(const QString& vehicleName); ///< 更新总成指示表的实际行（实托盘搬出时调用，不累加便次统计）
    void incrementStatisticsActualByOnePlcInstruction(); ///< 收到一条含实托盘搬出的PLC指令时，实际便次按当前时段+1（每条指令只计1次）

    // 连接管理槽函数
    void onConnectClicked();      ///< 连接按钮点击处理
    void onDisconnectClicked();   ///< 断开按钮点击处理
    void onSendClicked();         ///< 发送按钮点击处理
    void onClearClicked();        ///< 清空日志按钮点击处理

    // 表格操作槽函数
    void onClearTableClicked();   ///< 清空表格按钮点击处理
    void onDeleteTableClicked();  ///< 删除选中表格按钮点击处理
    void onExportTableClicked();  ///< 导出表格按钮点击处理
    void onTableHeaderClicked(int logicalIndex); ///< 表格表头点击处理（筛选功能）
    void applyTableFilter(); ///< 应用表格筛选
    void clearTableFilter(); ///< 清除表格筛选
    void updateTableHeaderFilterIndicator(); ///< 更新表头筛选指示器
    bool matchesActiveTableFilter(int slotNo, const QString &status, const QString &modelCode,
                                  const QString &modelName, int count, const QString &time) const; ///< 判断新记录是否命中当前数据表格筛选（实时插入时使用）

    // 车型绑定表格操作槽函数
    void onAddVehicleClicked();   ///< 添加车型按钮点击处理
    void onDeleteVehicleClicked(); ///< 删除选中车型按钮点击处理
    void onClearVehicleTableClicked(); ///< 清空车型表格按钮点击处理
    void onExportVehicleTableClicked(); ///< 导出车型表格按钮点击处理
    void onVehicleBindingItemChanged(QTableWidgetItem *item); ///< 车型绑定表格数据变化处理
    void onAssemblyIndicatorItemChanged(QTableWidgetItem *item); ///< 总装指示表数据变化处理

    // 数据解析槽函数
    void onDataParsed(int status1, unsigned int value1, unsigned int value2,
                      int status2, unsigned int value3, unsigned int value4,
                      const QString &currentTime); ///< 处理解析完成的数据

    // 网络事件槽函数
    void onSocketConnected();     ///< Socket连接成功处理
    void onSocketDisconnected();  ///< Socket断开连接处理
    void onSocketError(QAbstractSocket::SocketError error); ///< Socket错误处理
    void onSocketReadyRead();     ///< Socket数据可读处理
    void onApplyPlcPacket(const QByteArray &data, bool ackAlreadySent); ///< 串行调度：主线程执行一条 PLC 业务
    void onApplyJsonObjects(const QStringList &jsonObjects, bool saveToTable); ///< 串行调度：主线程处理已拆好的 JSON
    void onDbWriteFailed(const QString &error); ///< DbWorker 写库失败回主线程打日志
    void onDbWorkerOpened(bool ok, const QString &error); ///< DbWorker 连接打开结果
    void onDbRecordInserted(); ///< DbWorker 插入成功后防抖刷新各车型搬运统计
    void onConnectionTimeout();   ///< 连接超时处理
    void onPlcAutoReconnect();    ///< PLC自动重连处理
    void onServerSocketConnected();     ///< 服务端Socket连接成功处理
    void onServerSocketDisconnected();  ///< 服务端Socket断开连接处理
    void onServerSocketError(QAbstractSocket::SocketError error); ///< 服务端Socket错误处理
    void onServerSocketReadyRead();     ///< 服务端Socket数据可读处理
    void onServerConnectionTimeout();   ///< 服务端连接超时处理
    void onServerAutoReconnect();       ///< 服务端自动重连处理
    void onServerHeartbeat();           ///< 服务端心跳发送处理（发送ping）
    void onServerHeartbeatPongTimeout(); ///< 服务端心跳应答超时处理（重发3次无应答则弹窗提示）
    void startAutoConnect();            ///< 启动时自动连接（加载数据库/连接配置后调用）

    // 密码管理槽函数
    void onSetPasswordClicked();  ///< 设置密码按钮点击处理

    // 数据库配置槽函数
    void onSaveDatabaseConfigClicked(); ///< 保存数据库配置按钮点击处理
    void onTestDatabaseConnectionClicked(); ///< 测试数据库连接按钮点击处理
    void onDbHealthCheck();       ///< 数据库健康检查（周期探测，断线自动重连）

    // 班次设置槽函数
    void onSaveShiftConfigClicked(); ///< 保存班次设置按钮点击处理

    // 连接配置槽函数
    void onSavePlcConnectionConfigClicked(); ///< 保存PLC连接配置按钮点击处理
    void onSaveServerConnectionConfigClicked(); ///< 保存服务端连接配置按钮点击处理
    void onServerConnectClicked(); ///< 服务端连接按钮点击处理
    void onServerDisconnectClicked(); ///< 服务端断开按钮点击处理
    void onExceptionPopupSwitchToggled(bool checked); ///< 异常弹窗提示开关切换处理
    void onProductionInstructionDoubleClickEditToggled(bool checked); ///< 生产指示双击修改车型开关切换处理
    void onSaveAreaNamesClicked();   ///< 保存生产指示对比页四个区域名称
    void onResetAreaNamesClicked();  ///< 区域名称恢复默认（仅填回输入框，点保存后生效）
    void applyAreaNamesToUi();       ///< 把区域名称应用到生产指示对比页标题
    void deleteProductionInstructionPlcCompareRow(int row); ///< 双击车型对比序号：输入密码后删除待对比行及左侧对应生产指示行

    // 统计信息双击编辑槽函数
    void onPlannedCountLabelDoubleClicked();   ///< 第一节便次标签双击处理
    void onStatisticsPlanCellDoubleClicked(int row); ///< 统计表计划便次单元格双击处理
    void onActualCountLabelDoubleClicked();    ///< 第二节便次标签双击处理
    void onDelayedCountLabelDoubleClicked();   ///< 第三节便次标签双击处理
    void onSection4CountLabelDoubleClicked();  ///< 第四节便次标签双击处理
    void onTotalCountLabelDoubleClicked();     ///< 总数便次标签双击处理
    void updateTotalCountDisplay();            ///< 更新总数便次显示（总数=第一节+第二节+第三节+第四节）

    // 滑槽标签双击编辑函数
    void onTraySlotLabelDoubleClicked(QLabel* label, bool isRealTray, int slotIndex); ///< 滑槽标签双击处理
    void onRealEntranceLongPressTimeout();  ///< 实滑槽「三车间滑槽出口」长按3秒超时：弹出清空确认
    void onEmptyEntranceLongPressTimeout(); ///< 空滑槽「三车间滑槽入口」长按3秒超时：弹出清空确认
    void onProjectGroupShiftButtonClicked(); ///< 各车型搬运数据界面班次按钮点击处理
    void onProjectGroupRealOutClearClicked(); ///< 左侧实件搬运数据一键清空
    void onProjectGroupEmptyInClearClicked(); ///< 右侧空托盘搬运数据一键清空
    void onProjectGroupShiftAutoReset(); ///< 各车型搬运数据界面班次自动恢复处理

private:
    // UI和状态管理
    void setupUI();               ///< 初始化用户界面
    void setupTable();            ///< 初始化表格
    void setupVehicleBindingTable(); ///< 初始化车型绑定表格
    void setupProductionInstructionComparePage(); ///< 初始化生产指示对比界面
    void setupProductionInstructionHistoryRecordDialog(); ///< 初始化历史记录查看界面
    void loadProductionInstructionHistoryRecords(); ///< 按类型与日期加载历史记录
    int deleteProductionInstructionHistoryByType(const QString &typeKey, const QDate &cutoffDate); ///< 按类型与截止日期删除历史记录，返回删除条数（失败返回-1）
    void updateProductionInstructionServerConfirmButtons(); ///< 为左侧服务端表格每行刷新确认按钮
    void onProductionInstructionServerRowConfirmed(int row); ///< 左侧服务端行确认（待对比）
    void onProductionInstructionServerCellDoubleClicked(int row, int column); ///< 未确认行双击修改车型
    void onProductionInstructionPlcCellDoubleClicked(int row, int column); ///< PLC空托盘行双击修改车型
    void onProductionInstructionServerInTransitCellDoubleClicked(int row, int column); ///< 实托盘搬出双击修改车型
    void onProductionInstructionPlcInTransitCellDoubleClicked(int row, int column); ///< 空托盘返回双击修改车型
    void onProductionInstructionServerInTransitClearClicked(); ///< 密码验证后清空实托盘搬出车型
    void onProductionInstructionPlcInTransitClearClicked(); ///< 密码验证后清空空托盘返回车型
    void clearProductionInstructionServerInTransitTable(bool persist = true); ///< 清空实托盘搬出上路途表车型；可由外层事务统一保存
    void clearProductionInstructionPlcInTransitTable(bool persist = true); ///< 清空空托盘返回上路途表车型；可由外层事务统一保存
    void applyProductionInstructionServerRowStatus(int row); ///< 刷新单行确认/不可编辑显示
    void refreshProductionInstructionServerRowStatuses(); ///< 刷新全部行确认/不可编辑显示
    int moveProductionInstructionServerRowToPlc(int row); ///< 确认后按序写入PLC表并填写映射序号，返回目标行（-1失败）
    int findProductionInstructionServerRowBySeq(int seqNo) const; ///< 按序号查找左侧工作行
    void adjustProductionInstructionPlcMappingsAfterServerShift(int fromServerRow); ///< 左侧上移后校正右侧映射序号
    void applyProductionInstructionPlcRowStatus(int row); ///< 刷新PLC工作表单行待对比/匹配显示
    void applyProductionInstructionPlcInTransitRowStatus(int row); ///< 刷新PLC路上区单行对比色
    void applyProductionInstructionServerInTransitRowStatus(int row); ///< 刷新服务端路上区底色
    void refreshProductionInstructionPlcRowStatuses(); ///< 刷新PLC工作表全部行状态
    void refreshProductionInstructionInTransitRowStatuses(); ///< 刷新两侧上路途区全部行状态
    void appendProductionInstructionInTransitRow(QTableWidget *table, const QStringList &vehicles,
                                                 bool isPlcSide); ///< 上路途区追加一行（未满往下写，满则挤掉第1行）
    void appendRealTrayOutToInTransit(const QStringList &vehicles); ///< 左侧「实托盘搬出」表写入
    void appendEmptyTrayReturnToInTransit(const QString &mapping, const QString &productionLine,
                                          const QStringList &vehicles); ///< 确认生产指示后，将映射、产线和车型滚动写入右侧「空托盘返回」底行
    void clearProductionInstructionServerRow(int row); ///< 清空生产指示指定工作行
    void clearProductionInstructionPlcWorkRow(int row); ///< 清空PLC指定工作行及对比状态
    bool saveProductionInstructionServerRowToHistory(int row); ///< 保存单行生产指示到历史
    bool saveProductionInstructionPlcRowToHistory(int row, int compareStatus); ///< 保存单行PLC到历史
    void setProductionInstructionPlcInTransitCompareStatus(int row, int compareStatus); ///< 设置路上区对比颜色状态
    void shiftProductionInstructionPlcInTransitCompareStatusesUp(); ///< 路上区满时上移对比状态
    int productionInstructionPlcSourceCompareStatus(int sourceRow) const; ///< 读取工作行当前对比状态
    void updateModelBindingFromAssemblyPlan(const QString &vehicleCode, const QString &assemblyNumber,
                                            const QString &modelName, int planQty,
                                            const QString &productionLine = QString()); ///< 按车型代码/产线更新绑定表
    bool ensureCamryBindingRowExists(const QString &vehicleCode, const QString &modelName,
                                     const QString &targetAssembly); ///< 确保凯美瑞1L/2L绑定行存在
    void handleProductionInstructionCompareSuccess(int workRow, int compareStatus = 2); ///< 对比成功后入库并上移工作区
    void handleProductionInstructionCompareFailure(int workRow); ///< 对比失败后保留当前工作行并刷新状态
    void shiftProductionInstructionServerRowsUp(int fromRow); ///< 工作区从指定行起上移一行
    void shiftProductionInstructionPlcWorkRowsUp(int fromRow); ///< PLC工作区从指定行起上移一行
    void refreshProductionInstructionServerConfirmButtonBindings(); ///< 刷新确认按钮与行号绑定
    QString resolveVehicleNameByModelCode(unsigned int modelCode) const; ///< 车型代码转名称
    QString resolveModelCodeByVehicleName(const QString &modelName) const; ///< 车型名称转代码（测试显示用）
    QString formatInTransitVehicleDisplay(const QString &modelName) const; ///< 路上区显示文本（可含代码）
    QString parseInTransitVehicleName(const QString &displayText) const; ///< 从路上区显示文本还原车型名
    void setInTransitVehicleCell(QTableWidgetItem *item, const QString &modelName); ///< 写入路上区车型格
    QString inTransitVehicleNameFromItem(const QTableWidgetItem *item) const; ///< 读取路上区车型格纯名称
    void compareProductionInstructionPlcWithEmptyTrayIn(const QStringList &plcModelNames,
                                                        bool bypassDuplicateCheck = false); ///< PLC空托盘搬入三车型对比；恢复队列时绕过实时防重复
    void onProductionInstructionPlcPauseClicked(); ///< 暂停/继续PLC车型对比
    void onProductionInstructionPlcExceptionClicked(); ///< 打开PLC车型异常处理
    void updateProductionInstructionPlcCompareState(); ///< 更新PLC车型对比状态显示
    bool saveProductionInstructionPlcPendingReportsToDb(bool manageTransaction = true); ///< 保存暂停期间PLC报文队列
    void loadProductionInstructionPlcPendingReportsFromDb(); ///< 加载暂停期间PLC报文队列
    void clearProductionInstructionServerTable(); ///< 清空左侧生产指示表格（保留序号与确认按钮）
    void clearProductionInstructionPlcTable(); ///< 清空PLC空托盘表格
    void archiveProductionInstructionServerTable(bool autoTriggered); ///< 保存历史并清空生产指示表
    void archiveProductionInstructionPlcTable(bool autoTriggered); ///< 保存历史并清空PLC表
    void archiveProductionInstructionErrorsTable(bool autoTriggered); ///< 保存历史并清空报错记录表
    void archiveReadyProductionInstructionRowsToHistory(); ///< 保存已确认且已对比的工作行到历史
    bool saveProductionInstructionServerToHistory(); ///< 保存生产指示到历史记录
    bool saveProductionInstructionPlcToHistory(); ///< 保存PLC空托盘到历史记录
    bool saveProductionInstructionErrorsToHistory(); ///< 保存报错记录到历史记录
    void clearProductionInstructionErrorTable(); ///< 清空报错记录表格
    bool isProductionInstructionServerTableFull() const; ///< 生产指示表是否已无空位
    bool isProductionInstructionPlcTableFull() const; ///< PLC表是否已无空行
    bool appendProductionInstructionVehicleName(const QString &modelName,
                                                const QString &productionLine = QString()); ///< 写入下一个空位
    void appendProductionInstructionRealtimeRecord(const QString &vehicleNames); ///< 写入实时记录（逗号分隔车型）
    void ensureProductionInstructionRealtimeTable(); ///< 初始化实时记录表格
    void setupProductionInstructionRealtimeRecordDialog(); ///< 初始化实时记录界面
    QStringList handleModelBindingPalletCountChange(const QString &modelName, int oldCount, int newCount,
                                                    bool writeRealtimeRecord = true,
                                                    const QString &productionLine = QString(),
                                                    bool appendToProductionInstructionTable = true); ///< 托数变化写入生产指示，返回本次写入的车型名列表
    void syncModelBindingLastPalletCountsFromUi(); ///< 从车型绑定界面同步上次托数
    bool areAllModelBindingPalletCountsZero() const; ///< 是否所有车型当前托数均为0
    bool saveProductionInstructionServerToDb(bool manageTransaction = true); ///< 保存生产指示（服务端）到数据库；可加入调用方事务
    void loadProductionInstructionServerFromDb(); ///< 从数据库加载生产指示（服务端）
    bool saveProductionInstructionPlcToDb(bool manageTransaction = true); ///< 保存空托盘车型（PLC）到数据库
    void loadProductionInstructionPlcFromDb(); ///< 从数据库加载空托盘车型（PLC）
    bool saveProductionInstructionErrorsToDb(bool manageTransaction = true); ///< 保存报错记录到数据库
    void loadProductionInstructionErrorsFromDb(); ///< 从数据库加载报错记录
    void loadProductionInstructionFromDb(); ///< 加载生产指示对比三块表格
    void loadProductionInstructionRealtimeFromDb(); ///< 从数据库加载实时记录
    QString productionInstructionRealtimeShiftLabel(); ///< 实时记录使用的班次名称（夜班显示为晚班）
    void clearProductionInstructionRealtimeRecords(); ///< 清空实时记录表格及数据库
    void purgeNonCurrentShiftProductionInstructionRealtimeRecords(); ///< 删除非当前班次时间窗口内的实时记录
    void insertProductionInstructionRealtimeRecordToDb(const QString &recordTime, const QString &vehicleNames,
                                                       const QString &shiftType); ///< 追加实时记录到数据库
    void appendProductionInstructionErrorRecord(int seqNo, const QString &errorTime,
                                                const QString &errorMessage); ///< 追加报错记录并入库
    void updateConnectionStatus(bool connected); ///< 更新连接状态显示
    void appendToLog(const QString &message, bool isError = false); ///< 添加日志信息
    void appendPlcIoLog(const QString &message, bool isError = false); ///< 仅写入 PLC 收发测试弹窗日志
    void logPlcReceivedPayload(const QByteArray &data); ///< 记录 PLC 发来的全部原始数据及可解析摘要
    void ensureServerDisconnectCountForToday(); ///< 跨天时清零服务端连接统计
    void resetServerLinkStats(); ///< 清零当日服务端连接统计（不改变当前连接状态）
    void loadServerDisconnectCount(); ///< 从 config.ini 加载当日连接统计
    void saveServerDisconnectCount(); ///< 保存当日连接统计到 config.ini
    void loadVisualizationJsonFormat(); ///< 读取便次统计报文JSON格式开关
    void loadReportMode();              ///< 读取上报模式开关（变化上报/定时全量）及兜底间隔
    bool shouldSendReport(const QByteArray &payload, const QByteArray &lastPayload, qint64 lastSentMs, QString *reason) const; ///< 判断本次是否需要上报
    void markServerHeartbeatAlive();    ///< 收到pong或总装计划/零件应答，视为一次心跳完成
    void recordServerLinkUp();                           ///< 服务端连接成功：计成功次数、结算本次离线时长
    void recordServerLinkLost(const QString &reason);    ///< 服务端连接丢失：整个链路只计一次（错误+断开信号去重）
    void recordServerConnectFail(const QString &reason); ///< 未建立连接即失败（拒绝/超时），计重连失败
    void recordServerHeartbeatTimeout();                 ///< 已连接但心跳连续无应答，一次异常只计一次
    void appendServerLinkEvent(const QString &text);     ///< 追加一条连接事件（测试弹窗“最近连接事件”）
    void refreshPlcTestDialogDisconnectLabel(); ///< 刷新测试弹窗中的服务端连接统计
    void flushPendingLogs();      ///< 批量刷新界面日志（错误立即刷，普通日志合并）
    void trimLogDocumentIfNeeded(); ///< 限制 textEditLog 行数，防止无限增长
    void applyModernStyle();      ///< 应用现代化样式
    void applyBuiltinStyle();     ///< 应用内置样式

    // 数据处理
    void sendData(const QByteArray &data); ///< 发送数据到服务器
    void processHexData(const QByteArray &data, bool ackAlreadySent = false); ///< 处理16进制数据；ackAlreadySent=true 时跳过写应答（已在 readyRead 发出）
    void startDbWorker();         ///< 启动数据库写线程
    void startDataProcessWorker(); ///< 启动 PLC 报文串行调度线程
    void stopWorkerThreads();     ///< 安全停止工作线程
    void deferredHeavyUiLoad();   ///< P3：窗口显示后分阶段加载重 UI 数据
    void ensureDataRecordsLoaded(); ///< 按需加载数据表格
    void ensureAssemblyIndicatorLoaded(); ///< 按需加载总成指示表
    void updateVisualization(const QString &vehicleName, bool isRealTray, int slotIndex = -1); ///< 更新可视化界面，slotIndex为-1时使用批次计数，0-2时直接指定位置
    void advanceVisualization(); ///< 推进可视化显示
    void advanceVisualizationBy3(); ///< 推进可视化显示3个位置
    void addDataToTable(int status1, unsigned int value1, unsigned int value2,
                        int status2, unsigned int value3, unsigned int value4,
                        const QString &currentTime); ///< 添加数据到表格

    void initDatabase();
    bool ensureDatabaseConnected(); ///< 检查/修复主线程默认数据库连接（断线自动重连）
    bool beginDatabaseTransaction(QSqlDatabase &db, const QString &operation); ///< 开启事务；自动清理遗留事务并重连
    bool commitDatabaseTransaction(QSqlDatabase &db, const QString &operation); ///< 提交事务；不支持事务时按自动提交处理
    void createDatabaseTables();    ///< 创建/补齐数据库表结构（启动与断线自动重连后共用）
    void loadDatabaseConfig(); ///< 从配置文件加载数据库配置
    void saveDatabaseConfig(); ///< 保存数据库配置到配置文件
    bool testDatabaseConnection(const QString &host, int port, const QString &database,
                                const QString &username, const QString &password); ///< 测试数据库连接
    void loadModelBindingsFromDb();
    void loadDataRecordsFromDb();
    void insertDataRecord(int slotNo, const QString &status, const QString &modelName, const QString &modelCode, int count, const QString &currentTime,
                          const QString &recordSource = QString()); ///< recordSource 空=plc；ed=ED
    bool deleteDataRecord(int slotNo, const QString &status, const QString &modelName, const QString &modelCode, int count, const QString &currentTime);
    void insertModelBinding(const QString &modelCode, const QString &modelName, int count,
                            const QString &assemblyNumber = QString(), int currentPalletCount = 0);
    void updateModelBinding(const QString &oldModelCode, const QString &oldModelName, int oldCount, int row);
    void updateModelBindingCurrentPalletCount(const QString &modelName, int currentPalletCount,
                                              bool updateProductionInstruction = true); ///< 按车型名称更新当前托数
    bool deleteModelBinding(const QString &modelName);
    bool clearModelBindings();
    void clearDataRecords();
    void saveVisualizationRecords(); ///< 保存可视化记录到数据库
    void loadVisualizationRecords(); ///< 从数据库加载可视化记录
    void saveStatisticsInfo(); ///< 保存统计信息到数据库
    void loadStatisticsInfo(); ///< 从数据库加载统计信息
    void saveAssemblyIndicatorToDb(bool showMessageBox = true); ///< 保存总装指示表参量设置到数据库（只保存产量和节拍）
    void loadAssemblyIndicatorFromDb(const QDate& date, const QString& shiftType); ///< 从数据库加载总装指示表
    void saveAssemblyIndicatorCurrentShift(); ///< 保存当前班次数据到当前班次表
    void clearAssemblyIndicatorCurrentShift(const QDate& date, const QString& shiftType); ///< 清空总成指示表当前班次的数据（数据库）
    void saveAssemblyIndicatorHistory(); ///< 保存历史数据到历史表（每次PLC数据更新时调用）
    QString getCurrentShift(); ///< 获取当前班次（"白班"或"夜班"）
    struct ProjectGroupShiftWindow {
        QString shift;
        QDateTime start;
        QDateTime end;
        QString shiftKey;
    };
    ProjectGroupShiftWindow resolveProjectGroupShiftWindow(const QDateTime &anchor, bool previous); ///< 各车型搬运数据的班次区间，结束时刻不包含
    void onShiftDisplayButtonClicked(); ///< 班次显示按钮点击处理
    void loadPreviousShiftStatistics(); ///< 加载前一个班次的统计信息
    void restoreCurrentShiftDisplay(); ///< 恢复显示当前班次数据
    void updateShiftDisplayButton(); ///< 更新班次显示按钮文本
    void initShiftTable(); ///< 初始化班次记录表
    void checkShiftChange(); ///< 检查班次变化
    void saveShiftRecord(const QString &shiftType); ///< 保存班次记录到数据库
    QStringList getVehicleModelList(); ///< 获取所有绑定的车型名称列表
    void saveConnectionConfig(const QString &configType, const QString &ip, int port); ///< 保存连接配置到数据库
    void loadConnectionConfig(); ///< 从数据库加载连接配置
    void initShiftConfigTable(); ///< 初始化班次设置表
    void saveShiftConfig(); ///< 保存班次设置到数据库
    void loadShiftConfig(); ///< 从数据库加载班次设置
    void updateServerConnectionStatus(bool connected); ///< 更新服务端连接状态显示
    int findCompleteJsonObject(const QByteArray &buffer); ///< 查找缓冲区中第一个完整的JSON对象
    void processServerJsonData(const QByteArray &data, bool saveToTable = true); ///< 处理服务端 JSON数据
    bool processSingleJsonObject(const QString &jsonString, bool saveToTable = true); ///< 处理单个JSON对象
    bool processProductionDataJson(const QJsonObject &obj, bool saveToTable = true); ///< 处理生产数据上报JSON
    bool processVehiclePartsJson(const QJsonObject &obj); ///< 服务端整包同步车型绑定（vehicle_parts）
    bool processAssemblyPlanJson(const QJsonObject &obj); ///< 服务端 assembly_plan：更新当前托数
    void loadAssemblyPlanCountersFromDb(); ///< 从数据库恢复 assembly_plan 累计托数
    bool saveAssemblyPlanCounter(const QString &key, const QString &vehicleCode,
                                 const QString &vehiclePartName, const QString &productionLine,
                                 int planQty); ///< 持久化 assembly_plan 累计托数
    bool processAssemblyInstructionJson(const QJsonObject &obj, bool saveToTable = true); ///< 总装指令：依车型+时间戳定位时段列，每条消息+1（忽略次数字段）
    bool processAssemblyPickupFullSyncJson(const QJsonObject &obj, bool saveToTable = true); ///< 处理总装引取全量同步（ED）
    bool isDateTimeInCurrentShiftWindow(const QDateTime &recordDateTime); ///< 时间是否落在当前班次窗口内
    int findAssemblyIndicatorColumnForDateTime(const QDateTime &dateTime, const QString &shiftType); ///< 总成表时间映射列；未落入任一时段时归到「前一时段」末列
    void sendVisualizationDataToServer(); ///< 发送可视化数据到服务端
    QJsonObject buildVisualizationData(); ///< 构建可视化数据JSON对象
    void sendProjectGroupDataToServer(); ///< 发送工程组数据到服务端
    QJsonObject buildProjectGroupData(); ///< 构建工程组数据JSON对象
    void handleRealTrayIn(const QString &modelName, int slotNumber = -1); ///< 处理实托盘搬入，slotNumber为-1时使用原逻辑，否则根据slotNumber确定位置
    void handleEmptyTrayIn(const QString &modelName, int slotNo = -1); ///< 处理空托盘搬入，slotNo为-1时使用原逻辑，否则根据slotNo确定位置
    void handleEmptyTrayOut(const QString &modelName, int slotNumber = -1); ///< 处理空托盘搬出，slotNumber为-1时使用原逻辑，否则根据slotNumber确定位置
    void advanceEmptyTrayVisualization(); ///< 推进空托盘可视化显示
    void advanceEmptyTrayVisualizationBy3(const QString &modelName = ""); ///< 推进空托盘可视化显示3个位置，modelName为新进入的车型名称（用于记录异常）
    void saveEmptyTrayVisualizationRecords(); ///< 保存空托盘可视化记录到数据库
    void loadEmptyTrayVisualizationRecords(); ///< 从数据库加载空托盘可视化记录
    void clearAllRealTrayVisualizationSlots();  ///< 清空实滑槽全部车型及数据库 visualization_records
    void clearAllEmptyTrayVisualizationSlots(); ///< 清空空滑槽全部车型及数据库 empty_tray_visualization_records
    int mapSlotNumberToActualSlot(int slotNumber); ///< 将指令滑槽号映射为实际滑槽号（1->2001, 2->2002, 3->2003, 4->2103, 5->2102, 6->2101）
    int getSlotNoFromIndex(int slotIndex, bool isRealTray); ///< 根据槽位索引获取滑槽号（实托盘：索引18、19、20对应2101、2102、2103；空托盘：索引18、19、20对应2001、2002、2003）

    // 密码管理函数
    void initPasswordTable();     ///< 初始化密码表
    void savePassword(const QString &password); ///< 保存密码到数据库
    QString loadPassword();       ///< 从数据库加载密码
    bool verifyPassword(const QString &inputPassword); ///< 验证密码
    bool showPasswordDialog(const QString &title, const QString &message); ///< 显示密码输入对话框
    void updatePasswordDisplay(); ///< 更新密码显示

    // 日志系统函数
    void initLogSystem();         ///< 初始化日志系统
    void setupLogDirectory();     ///< 设置日志目录
    void setupLogFile();          ///< 设置日志文件
    void reopenLogFileForDate(const QDate& date); ///< 按指定日期打开/切换日志文件（不调用 qDebug，供消息处理器内使用）
    void ensureLogFileForCurrentDate(); ///< 若已跨天则切换到当日日志文件
    void cleanupLogFiles();       ///< 清理旧日志文件
    static void logMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg); ///< 日志消息处理器

    // 事件处理
    void closeEvent(QCloseEvent *event) override; ///< 重写关闭事件
    bool eventFilter(QObject *obj, QEvent *event) override; ///< 事件过滤器，用于处理标签双击

private:
    Ui::tcpClient *ui;            ///< UI界面指针
    QTcpSocket *m_socket;         ///< PLC TCP Socket对象
    QTcpSocket *m_serverSocket;  ///< 服务端 TCP Socket对象
    QByteArray m_serverDataBuffer; ///< 服务端数据缓冲区（用于处理TCP分包）
    QTimer *m_connectionTimer;    ///< PLC连接超时定时器
    QTimer *m_serverConnectionTimer; ///< 服务端连接超时定时器
    QTimer *m_shiftCheckTimer;   ///< 班次检查定时器（每分钟检查一次）
    QTimer *m_visualizationDataTimer; ///< 可视化数据发送定时器（周期性发送便次统计，并链式触发工程组上报）
    QTimer *m_projectGroupDataTimer; ///< 工程组数据发送定时器（单次触发）
    QTimer *m_logFlushTimer = nullptr; ///< 界面日志批量刷新定时器
    struct PendingLogLine {
        QString text;
        bool isError = false;
    };
    QList<PendingLogLine> m_pendingLogLines; ///< 待刷到 textEditLog 的日志
    QTimer *m_shiftDisplayAutoResetTimer; ///< 班次显示自动恢复定时器（1分钟后恢复）
    QTimer *m_plcAutoReconnectTimer; ///< PLC自动重连定时器（每3秒检测一次）
    QTimer *m_serverAutoReconnectTimer; ///< 服务端自动重连定时器（每3秒检测一次）
    QTimer *m_serverHeartbeatTimer;     ///< 服务端心跳定时器（每30秒发送ping）
    QTimer *m_serverHeartbeatPongTimer; ///< 服务端心跳应答超时定时器（重发3次无应答则弹窗）
    int m_serverHeartbeatRetryCount;    ///< 服务端心跳重发次数（收到pong时清零）
    QPointer<QMessageBox> m_serverCommunicationWarningDialog; ///< 单例非模态通讯超时提示，防止重复堆叠
    QTimer *m_projectGroupShiftAutoResetTimer; ///< 工程组记录界面班次自动恢复定时器（1分钟后恢复）
    bool m_isConnected;           ///< PLC连接状态标志
    bool m_isServerConnected;     ///< 服务端连接状态标志
    bool m_isAutoReconnecting;   ///< 是否正在自动重连标志（PLC）
    bool m_plcManualDisconnect;  ///< PLC是否为用户手动断开（手动断开后不自动重连）
    bool m_serverManualDisconnect; ///< 服务端是否为用户手动断开（手动断开后不自动重连）
    int m_fullTrayCount;          ///< 满托盘时数量
    QDateTime m_lastStatus1Time;  ///< 旧版本兼容，已废弃
    QDateTime m_lastStatus2Time; ///< 旧版本兼容，已废弃
    QMap<QString, QDateTime> m_lastTrayTime; ///< 每个托盘的最后处理时间（key格式: "real_1" 或 "empty_1"）
    QLabel* labelConnectionStatus; ///< PLC连接状态标签（右下角）
    QLabel* m_labelServerStatus; ///< 服务端连接状态标签（右下角）
    QPushButton* pushButtonVisualizationPage; ///< 可视化记录页面按钮
    QWidget* visualizationPage; ///< 可视化记录页面
    QPushButton* pushButtonProjectGroupPage; ///< 各车型搬运数据页面按钮
    QPushButton* pushButtonModelSummaryPage; ///< 车型汇总按钮
    QWidget* projectGroupPage; ///< 各车型搬运数据页面
    QGridLayout* projectGroupRealOutCardsLayout; ///< 左侧实件（实托盘搬出）卡片网格（每行3个）
    QGridLayout* projectGroupEmptyInCardsLayout; ///< 右侧空托盘搬入卡片网格（每行3个）
    QPushButton* projectGroupShiftButton; ///< 各车型搬运数据班次显示按钮
    QPushButton* pushButtonAssemblyIndicatorPage; ///< 总成指示表页面按钮
    QWidget* assemblyIndicatorPage; ///< 总成指示表页面
    QTableWidget* assemblyIndicatorTable; ///< 总成指示表表格
    QPushButton* pushButtonProductionInstructionComparePage; ///< 生产指示对比页面按钮
    QPushButton* pushButtonPlcTest = nullptr; ///< 车型绑定旁的 PLC 收发测试按钮
    QPointer<QDialog> m_plcTestDialog; ///< PLC 收发测试弹窗（非模态）
    QPlainTextEdit* m_plcTestLogEdit = nullptr; ///< 测试弹窗中的 PLC 收发日志
    QLabel* m_serverDisconnectCountLabel = nullptr; ///< 测试弹窗中的当日服务端连接统计
    QPlainTextEdit* m_serverLinkEventEdit = nullptr; ///< 测试弹窗中的最近连接事件
    QStringList m_plcIoLogBuffer; ///< PLC 收发日志缓存（弹窗关闭后仍保留）
    int m_serverDisconnectCount = 0; ///< 当日服务端断联次数（曾连上后又异常丢失；手动断开不计）
    QDate m_serverDisconnectCountDate; ///< 断联次数对应的日期
    bool m_compactVisualizationJson = true;       ///< 便次统计报文是否紧凑单行（config.ini [Server] CompactVisualizationJson）
    bool m_visualizationJsonFormatLogged = false; ///< 是否已记录过当前格式
    bool m_reportOnChange = true;                 ///< true=连上发一次、变化再发、定时兜底全量；false=沿用旧的每5秒全量上报
    int m_reportRefreshSecs = 60;                 ///< 变化上报模式下的兜底全量上报间隔（秒）
    bool m_reportModeLogged = false;              ///< 是否已记录过上报模式
    QElapsedTimer m_reportClock;                  ///< 上报节拍时钟（单调时钟，不受系统改时间影响）
    QByteArray m_lastVisualizationPayload;        ///< 上次成功写入的便次统计报文
    QByteArray m_lastProjectGroupPayload;         ///< 上次成功写入的工程组报文
    qint64 m_lastVisualizationSentMs = -1;        ///< 上次便次统计上报时刻（m_reportClock），-1=本次连接尚未上报
    qint64 m_lastProjectGroupSentMs = -1;         ///< 上次工程组上报时刻（m_reportClock），-1=本次连接尚未上报
    int m_serverConnectSuccessCount = 0;      ///< 当日连接成功次数
    int m_serverConnectFailCount = 0;         ///< 当日连接/重连失败次数（拒绝、超时）
    int m_serverHeartbeatTimeoutCount = 0;    ///< 当日心跳无应答（通讯超时）次数
    qint64 m_serverOfflineSecs = 0;           ///< 当日累计离线秒数（已结算部分）
    bool m_serverLinkUp = false;              ///< 统计口径下的链路状态（与 m_isServerConnected 解耦，避免信号顺序影响计数）
    bool m_serverHeartbeatEpisodeCounted = false; ///< 本次心跳异常是否已计数
    QDateTime m_serverLinkDownSince;          ///< 本次离线起点（无效表示当前未处于待恢复的离线）
    QDateTime m_serverLastDisconnectTime;     ///< 最近一次断联时间
    QString m_serverLastDisconnectReason;     ///< 最近一次断联原因
    QStringList m_serverLinkEvents;           ///< 最近连接事件（内存保留，最多 100 条）
    QWidget* productionInstructionComparePage; ///< 生产指示对比页面
    QTableWidget* m_productionInstructionServerInTransitTable; ///< 生产指示-服务端路上区（序号+3车型）
    QTableWidget* m_productionInstructionPlcInTransitTable; ///< 空托盘返回区（序号+映射+产线+3车型）
    QTableWidget* m_productionInstructionServerTable; ///< 生产指示-服务端工作区（序号+产线+3车型+确认）
    QTableWidget* m_productionInstructionPlcTable; ///< 生产指示-PLC工作区（序号+产线+3车型）
    QTableWidget* m_productionInstructionErrorTable; ///< 生产指示对比-右侧报错记录（序号+时间+信息）
    QDialog* m_productionInstructionHistoryRecordDialog; ///< 生产指示对比-历史记录查看界面
    QComboBox* m_productionInstructionHistoryTypeCombo; ///< 历史记录类型选择
    QComboBox* m_productionInstructionHistoryDateModeCombo; ///< 历史记录日期模式（全部/指定日期）
    QDateEdit* m_productionInstructionHistoryDateEdit; ///< 历史记录指定日期
    QTableWidget* m_productionInstructionHistoryTable; ///< 历史记录结果表格
    QDialog* m_productionInstructionRealtimeRecordDialog; ///< 生产指示对比-实时记录界面
    QTableWidget* m_productionInstructionRealtimeTable; ///< 生产指示对比-实时记录表格
    QMap<QString, int> m_modelBindingLastPalletCount; ///< 车型代码->上次当前托数（手动改托数等）
    QMap<QString, int> m_assemblyPlanLastPlanQtyByLine; ///< 车型代码|产线->上次 assembly_plan plan_qty
    QSet<int> m_productionInstructionServerConfirmedRows; ///< 生产指示已确认行（0-based，左侧灰色不可编辑）
    QSet<int> m_productionInstructionPlcPendingCompareRows; ///< PLC工作区待对比行（0-based，黄色）
    QSet<int> m_productionInstructionPlcSkippedRows; ///< PLC工作区暂时跳过匹配的异常行（仍显示黄色）
    QSet<int> m_productionInstructionPlcMatchSuccessRows; ///< PLC工作区对比成功行（绿色）
    QSet<int> m_productionInstructionPlcMatchFailedRows; ///< PLC工作区对比失败行（红色）
    QSet<int> m_productionInstructionPlcInTransitSuccessRows; ///< PLC路上区对比成功行（0-6）
    QSet<int> m_productionInstructionPlcInTransitFailedRows; ///< PLC路上区对比失败行（0-6）
    QMap<int, QString> m_productionInstructionServerRowTimes; ///< 生产指示行记录时间（最后收到车型时间）
    QMap<int, QString> m_productionInstructionPlcRowTimes; ///< PLC行记录时间（左侧确认时间）
    QString m_lastProductionInstructionCompareSignature; ///< 最近一次PLC空托盘对比报文签名
    QDateTime m_lastProductionInstructionCompareTime; ///< 最近一次PLC空托盘对比时间
    QVector<QStringList> m_productionInstructionPlcPendingReports; ///< 暂停期间暂存的PLC车型报文
    bool m_productionInstructionPlcComparePaused; ///< 是否暂停PLC车型对比
    QPushButton* m_productionInstructionPlcPauseButton; ///< 暂停/继续车型对比按钮
    QPushButton* m_productionInstructionPlcExceptionButton; ///< 异常处理按钮
    QLabel* m_productionInstructionPlcCompareStateLabel; ///< 车型对比状态标签
    int m_productionInstructionPlcExceptionRow; ///< 当前待处理异常行
    QStringList m_productionInstructionPlcExceptionReport; ///< 当前待处理PLC车型报文
    int m_productionInstructionPlcForcedCompareRow = -1; ///< 人工指定的PLC对比目标行
    static constexpr int kProductionInstructionRowCount = 500; ///< 生产指示/PLC表格固定行数
    QPushButton* pushButtonOvertimeTime; ///< 加班时间选择按钮
    QPushButton* pushButtonSaveAssemblyIndicator; ///< 保存总装指示表按钮
    QPushButton* pushButtonCurrentTable; ///< 当前表格按钮
    QPushButton* pushButtonHistoryTable; ///< 历史表格按钮
    QPushButton* pushButtonSelectHistoryDateShift; ///< 选择历史数据的时间和班次按钮
    QPushButton* pushButtonExportHistoryTable; ///< 导出历史表格按钮
    double m_overtimeHours; ///< 当前选择的加班时间（小时）
    bool m_isHistoryTableMode; ///< 是否显示历史表格模式（true=历史表格，false=当前表格）
    QDate m_selectedHistoryDate; ///< 当前选择的历史日期
    QString m_selectedHistoryShift; ///< 当前选择的历史班次
    QVector<QLabel*> m_realTrayLabels; ///< 实滑槽标签（23个：入口1个 + 21个槽位 + 出口1个）
    QVector<QLabel*> m_emptyTrayLabels; ///< 空滑槽标签（23个：入口1个 + 21个槽位 + 出口1个）
    QVector<QString> m_realTraySlots; ///< 实滑槽每个位置显示的车型名称（21个槽位，位置0-20）
    QVector<QString> m_emptyTraySlots; ///< 空滑槽每个位置显示的车型名称（21个槽位，位置0-20）
    QString m_realTrayExitLabelText; ///< 实滑槽出口标签的初始文本（用于重置时恢复）
    QString m_emptyTrayExitLabelText; ///< 空滑槽出口标签的初始文本（用于重置时恢复）
    QGroupBox* groupBoxServerConnection; ///< 服务端连接设置GroupBox
    QLineEdit* lineEditServerIP; ///< 服务端IP输入框
    QLineEdit* lineEditServerPort; ///< 服务端端口输入框
    QPushButton* pushButtonSavePlcConfig; ///< 保存PLC连接配置按钮
    QPushButton* pushButtonSaveServerConfig; ///< 保存服务端连接配置按钮
    QPushButton* pushButtonServerConnect; ///< 服务端连接按钮
    QPushButton* pushButtonServerDisconnect; ///< 服务端断开按钮
    QLabel* labelServerConnectionStatus; ///< 服务端连接状态标签
    QGroupBox* groupBoxShiftConfig; ///< 班次设置GroupBox
    QTimeEdit* timeEditDayShiftStart; ///< 白班开始时间输入框
    QTimeEdit* timeEditDayShiftEnd; ///< 白班结束时间输入框
    QTimeEdit* timeEditNightShiftStart; ///< 夜班开始时间输入框
    QTimeEdit* timeEditNightShiftEnd; ///< 夜班结束时间输入框
    QPushButton* pushButtonSaveShiftConfig; ///< 保存班次设置按钮
    QCheckBox* checkBoxExceptionPopup; ///< 异常弹窗提示开关
    QCheckBox* checkBoxProductionInstructionDoubleClickEdit; ///< 允许双击修改生产指示车型开关

    // 生产指示对比页区域名称（0=实托盘搬出 1=空托盘返回 2=生产指示发送 3=车型对比），保存在数据库 connection_configs
    QString m_areaNames[4] = {QStringLiteral("实托盘搬出"), QStringLiteral("空托盘返回"),
                              QStringLiteral("生产指示发送"), QStringLiteral("车型对比")};
    QLabel* m_areaNameLabels[4] = {nullptr, nullptr, nullptr, nullptr};   ///< 生产指示对比页上的四个区域标题
    QLineEdit* m_areaNameEdits[4] = {nullptr, nullptr, nullptr, nullptr}; ///< 设置页里的四个名称输入框
    QGroupBox* groupBoxAreaNames = nullptr;                                ///< 设置页区域名称分组
    QString m_password;           ///< 存储的密码
    bool m_isPasswordSet;         ///< 密码是否已设置

    // 班次设置（从数据库读取）
    QTime m_dayShiftStart;        ///< 白班开始时间
    QTime m_dayShiftEnd;          ///< 白班结束时间
    QTime m_nightShiftStart;      ///< 夜班开始时间
    QTime m_nightShiftEnd;        ///< 夜班结束时间
    bool m_shiftConfigLoaded;     ///< 班次设置是否已加载

    // 实际便次独立时间配置：0-第一节，1-第二节，2-吃饭，3-第三节，4-第四节，5-加班
    QVector<QPair<QTime,QTime>> m_actualDayTimes;
    QVector<QPair<QTime,QTime>> m_actualNightTimes;
    void initActualStatisticsTimeConfig();
    void loadActualStatisticsTimeConfig();
    void saveActualStatisticsTimeConfig();
    void onStatisticsActualHeaderDoubleClicked(int logicalIndex);
    int getActualStatisticsSectionByTime(const QTime &time, const QString &shift) const;
    static bool isTimeInRange(const QTime &time, const QTime &start, const QTime &end);
    QPair<QTime,QTime> actualTimeRange(int row, const QString &shift) const;

    // 统计信息：单一表格（项目 | 计划便次 | 实际便次 | 差异），行：第一节便次、第二节便次、吃饭时间、第三节便次、第四节便次、加班时间、总数便次
    QTableWidget* statisticsTableWidget; ///< 统计信息表格
    QLabel* plannedCountLabel;    ///< 保留用于兼容（可为null）
    QLabel* actualCountLabel;
    QLabel* delayedCountLabel;
    QLabel* section4CountLabel;
    QLabel* totalCountLabel;
    QPushButton* shiftDisplayButton; ///< 班次显示按钮
    void updateStatisticsTableDisplay(); ///< 刷新统计表格所有单元格
    QString getStatisticsRowTimeRange(int rowIndex); ///< 根据独立班次时间配置返回统计表某行对应的时间范围
    int getStatisticsRowPlanMinutes(int rowIndex) const; ///< 统计表某行对应的计划用时（分钟）
    int getPlanSumForSecondLevelValue(int secondLevelValue) const; ///< 总成指示表时间列（二级表头值120/230/350/460）所有计划行的和
    int getActualSumForSecondLevelValue(int secondLevelValue) const; ///< 总成指示表时间列所有实际行的和（用于启动时从表格恢复统计）
    int getActualSumAtOrBeforeColumn(int col) const; ///< 实际行在指定列或往前第一个有数据列的和（列无数据时往前找）
    int getColumnForCurrentTime(); ///< 根据当前时间返回对应时间列索引（含fallback到前一时段最后一列）
    int getPlanSumForOvertimeLastColumn() const; ///< 加班时间列最后一列所有计划行的和（无加班返回0）
    int getPlanCountBySectionMinutes(int rowIndex) const; ///< 计划便次=该节分钟数/12，四舍五入
    void syncStatisticsFromAssemblyIndicator(); ///< 实际便次已改由 DB/PLC 指令累计，此函数仅刷新统计表显示
    int getSectionFromTimeColumn(int colIndex) const; ///< 根据总成指示表时间列索引返回便次节（1=第一节,2=第二节,3=第三节,4=第四节,0=吃饭/休息,5=加班）
    bool hasReachedStatisticsRow(int rowIndex); ///< 当前时间是否已到达统计表某行对应时段（未到则显示空）
    int m_planTotal;              ///< 计划便次（用于右侧表格及差异计算）
    int m_plannedCount;           ///< 第一节便次计划值
    int m_plannedSection2Count;   ///< 第二节便次计划值
    int m_plannedMealCount;       ///< 吃饭时间计划便次
    int m_actualCount;             ///< 第二节便次（保留兼容，总数=四节实际便次之和）
    int m_delayedCount;            ///< 第三节便次
    int m_section4Count;           ///< 第四节便次
    int m_plannedOvertimeCount;    ///< 加班计划便次
    int m_section1ActualCount;     ///< 第一节便次实际次数（实托盘搬出时按时间累加）
    int m_section2ActualCount;     ///< 第二节便次实际次数
    int m_section3ActualCount;     ///< 第三节便次实际次数
    int m_section4ActualCount;     ///< 第四节便次实际次数
    int m_mealActualCount;         ///< 吃饭时间实际次数（11:30-12:15/21:15-22:00 收到数据时累加）
    int m_overtimeActualCount;     ///< 加班时间实际次数（加班时段内每条PLC指令+1）
    int m_totalCount;              ///< 总数便次数值
    QString m_currentDisplayShift; ///< 当前显示的班次（"current"表示当前班次，"previous"表示前一个班次）
    QString m_projectGroupDisplayShift; ///< 各车型搬运数据界面显示的班次（"current"/"previous"）
    int m_displayedPlannedCount;   ///< 显示的第一节便次（可能是前一个班次的）
    int m_displayedActualCount;    ///< 显示的第二节便次（可能是前一个班次的）
    int m_displayedDelayedCount;   ///< 显示的第三节便次（可能是前一个班次的）
    int m_displayedSection4Count;   ///< 显示的第四节便次
    int m_displayedTotalCount;     ///< 显示的总数便次
    int m_displayedSection1ActualCount;  ///< 显示的第一节实际便次（前班次用）
    int m_displayedSection2ActualCount;
    int m_displayedSection3ActualCount;
    int m_displayedSection4ActualCount;
    int m_displayedMealActualCount;     ///< 显示的吃饭时间实际便次（前班次用）
    int m_displayedOvertimeActualCount; ///< 显示的加班时间实际便次（前班次用）

    // 实托盘批次处理相关
    int m_realTrayBatchCount;     ///< 当前批次已搬入的车型数量（0-3），0表示新批次开始
    QDateTime m_lastRealTrayOutTime; ///< 最后一次实托盘搬出的时间

    // 空托盘批次处理相关
    int m_emptyTrayBatchCount;    ///< 当前批次已搬出的车型数量（0-3），0表示新批次开始
    QTimer *m_realEntranceLongPressTimer;  ///< 实滑槽入口标签长按3秒定时器
    QTimer *m_emptyEntranceLongPressTimer; ///< 空滑槽入口标签长按3秒定时器

    QStringList m_pendingExceptionMessages; ///< 当前指令待弹窗的异常信息列表（一条指令只弹一次窗）
    bool m_enableExceptionPopup; ///< 是否启用异常弹窗提示
    bool m_allowProductionInstructionDoubleClickEdit; ///< 是否允许双击修改生产指示/空托盘车型

    // 数据库配置
    QString m_dbHost;             ///< 数据库主机地址
    int m_dbPort;                 ///< 数据库端口
    QString m_dbName;             ///< 数据库名称
    QString m_dbUsername;         ///< 数据库用户名
    QString m_dbPassword;         ///< 数据库密码
    QTimer *m_dbHealthTimer = nullptr;      ///< 数据库健康检查定时器（断线自动重连）
    bool m_dbLastConnected = false;         ///< 上次健康检查时数据库是否可用（用于状态变化日志）
    bool m_databaseTablesCreated = false;   ///< 表结构是否已创建（启动建表失败时，重连后补齐）

    // P0：写库 / PLC 报文调度工作线程
    QThread *m_dbThread = nullptr;
    DbWorker *m_dbWorker = nullptr;
    bool m_dbWorkerReady = false;
    QThread *m_dataProcessThread = nullptr;
    DataProcessWorker *m_dataProcessWorker = nullptr;
    bool m_dataRecordsLoaded = false;          ///< 数据表格是否已加载
    bool m_assemblyIndicatorLoaded = false;    ///< 总成指示表是否已加载
    bool m_projectGroupStatsDirty = true;      ///< 工程组卡片待刷新（非当前页时置位）
    QTimer *m_projectGroupStatsRefreshTimer = nullptr; ///< 写库完成后防抖刷新各车型搬运卡片

    // 日志系统成员变量
    QString m_logDirectory;       ///< 日志目录路径
    QString m_logFileName;        ///< 当前日志文件名
    QDate m_logFileDate;          ///< 当前日志文件对应的日历日期（用于跨天切换）
    QFile* m_logFile;             ///< 日志文件对象
    QTextStream* m_logStream;     ///< 日志流对象
    QMutex m_logMutex;            ///< 日志互斥锁
    static tcpClient* s_instance; ///< 静态实例指针（用于静态日志处理器）

    // 表格筛选相关
    QMap<int, QString> m_tableFilters; ///< 表格筛选条件（列索引 -> 筛选值）
    QList<QTableWidgetItem*> m_allTableItems; ///< 存储所有表格数据（用于筛选）

    // 异常表格相关
    QTableWidget* exceptionTableWidget; ///< 异常表格
    void insertExceptionRecord(int slotNo, const QString &modelName, const QString &status, const QString &exceptionInfo, const QString &date); ///< 插入异常记录到数据库
    void loadExceptionRecords(); ///< 从数据库加载异常记录（仅加载当前班次的记录）
    QString getShiftFromDateTime(const QDateTime &dateTime); ///< 根据日期时间获取班次（"白班"或"夜班"）
};

#endif // TCPCLIENT_H

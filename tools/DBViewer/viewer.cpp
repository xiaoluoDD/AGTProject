#include "viewer.h"
#include <QtWidgets>
#include <QJsonDocument>
#include <QJsonArray>

class Grid : public QAbstractTableModel {
public:
    using QAbstractTableModel::QAbstractTableModel;
    QStringList heads, notes;
    QList<Row> rows;
    int base = 0;
    void replace(QList<Row> data = {}, int offset = 0, QStringList labels = {}, QStringList tips = {})
    {
        beginResetModel();
        rows = std::move(data);
        base = offset;
        heads = std::move(labels);
        notes = std::move(tips);
        endResetModel();
    }
    int rowCount(const QModelIndex & = {}) const override { return rows.size(); }
    int columnCount(const QModelIndex & = {}) const override { return heads.size(); }
    QVariant headerData(int i, Qt::Orientation dir, int role) const override
    {
        if (dir == Qt::Horizontal) {
            if (role == Qt::ToolTipRole) return notes.value(i);
            if (role == Qt::DisplayRole) return heads.value(i);
        } else if (role == Qt::DisplayRole) return base + i + 1;
        return {};
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid()) return {};
        const auto &s = rows.at(index.row()).at(index.column());
        if (role == Qt::ForegroundRole && s.isNull()) return QColor("#8799a8");
        if (role == Qt::DisplayRole) return s.isNull() ? QString("NULL") : s;
        if (role == Qt::ToolTipRole) return Qt::convertFromPlainText(s.left(600));
        return {};
    }
};

static QLabel *label(const QString &text, const char *name = "label")
{
    auto w = new QLabel(text);
    w->setTextFormat(Qt::PlainText);
    w->setObjectName(name);
    return w;
}

static QPushButton *button(const QString &text, const char *name = "button")
{
    auto w = new QPushButton(text);
    w->setObjectName(name);
    w->setCursor(Qt::PointingHandCursor);
    return w;
}

static QComboBox *combo(int width = 0)
{
    auto w = new QComboBox;
    w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    w->setMinimumWidth(width);
    w->setMaxVisibleItems(16);
    return w;
}

Viewer::Viewer()
{
    setWindowTitle("数据库查看助手   /   MySQL   ·   只读");
    setWindowIcon(QIcon(QCoreApplication::applicationDirPath()+"/resources/viewer.ico"));
    setStyle(QStyleFactory::create("Fusion"));
    setStyleSheet(R"(
        QWidget {font-family:"Microsoft YaHei UI";font-size:14px;color:#1b354c;background:#f1f5f8}
        QLabel,QCheckBox {background:transparent}
        #brand {font-size:18px;font-weight:bold;color:#133c54}
        #muted {color:#567187;font-size:13px}
        #warning {color:#a5421d;font-size:13px}
        #badge {background:#daf3ed;color:#006a5e;font-weight:bold;padding:5px 12px;border-radius:6px}
        #side {background:#12344c;border-radius:14px}
        #hero {font-size:29px;font-weight:bold;color:white}
        #intro {color:#cee1ed;font-size:15px}
        #kicker {color:#70dfc7;font-weight:bold;letter-spacing:1px}
        #card {background:white;border:1px solid #dce5ec;border-radius:12px}
        #title {font-size:21px;font-weight:bold}
        QLineEdit,QSpinBox,QComboBox,QDateTimeEdit {
            min-height:26px;padding:3px 7px;border:1px solid #c7d5de;border-radius:5px;background:white;
            selection-background-color:#147971;selection-color:white}
        QComboBox QAbstractItemView {background:white;selection-background-color:#e0f4f1;selection-color:#06534d}
        QLineEdit:focus,QSpinBox:focus,QComboBox:focus,QDateTimeEdit:focus {border-color:#078273}
        QLineEdit:disabled,QDateTimeEdit:disabled,QComboBox:disabled {background:#eef2f4;color:#8a9ca8}
        QPushButton {min-height:26px;background:white;border:1px solid #c8d6df;padding:3px 13px;border-radius:5px}
        QPushButton:hover {background:#e6f5f3;border-color:#7dbab0}
        QPushButton:pressed {background:#c6e8e4}
        QPushButton#primary {background:#007769;color:white;border-color:#007769;font-weight:bold}
        QPushButton#primary:hover {background:#006358}
        QPushButton#trial {background:#214a63;color:white;border-color:#588098;min-height:34px}
        QPushButton#trial:hover {background:#2c6075}
        QPushButton:disabled,QPushButton#primary:disabled {background:#edf2f5;color:#899da8;border-color:#dce4e9}
        QListWidget,QTableView {border:1px solid #dae4ea;border-radius:6px;background:white;outline:0;
            alternate-background-color:#f6f9fb;selection-color:#07544f;selection-background-color:#d4f0ed}
        QListWidget::item {padding:9px;border-bottom:1px solid #edf2f5}
        QListWidget::item:hover {background:#ebf7f6}
        QListWidget::item:selected {background:#d8f2ed;color:#045d55;border-left:3px solid #008574}
        QHeaderView::section {background:#e5edf3;color:#20415b;padding:6px;border:0;
            border-right:1px solid #d5e1e8;border-bottom:1px solid #d5e1e8}
        QToolTip {background:#13384d;color:white;padding:6px;border:0}
    )");
    QFile config(QCoreApplication::applicationDirPath()+"/resources/agt.json");
    if (config.open(QIODevice::ReadOnly))
        dictionary = QJsonDocument::fromJson(config.readAll()).object();
    worker->moveToThread(&thread);
    connect(&thread,&QThread::finished,worker,&QObject::deleteLater);
    thread.start();
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(18,10,18,14);
    auto bar = new QHBoxLayout;
    auto icon = label("");
    icon->setPixmap(windowIcon().pixmap(36,36));
    bar->addWidget(icon);
    bar->addWidget(label("数据库查看助手","brand"));
    bar->addSpacing(8);
    bar->addWidget(label("只读","badge"));
    bar->addStretch();
    session = label("MySQL    /    1.0","muted");
    bar->addWidget(session);
    bar->addSpacing(8);
    auto help = button("使用说明");
    connect(help,&QPushButton::clicked,this,&Viewer::showHelp);
    bar->addWidget(help);
    layout->addLayout(bar);
    screens = new QStackedWidget;
    screens->addWidget(loginPage());
    screens->addWidget(browserPage());
    layout->addWidget(screens,1);
    status = label("请使用管理员分配的只读账号。密码仅用于本次连接。","muted");
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    layout->addWidget(status);
    resize(QSize(1190,760).boundedTo(screen()->availableGeometry().size()-QSize(30,55)));
    loadProfiles();
}

Viewer::~Viewer()
{
    thread.requestInterruption();
    QMetaObject::invokeMethod(worker,[this]{db.close();},Qt::BlockingQueuedConnection);
    thread.quit();
    thread.wait();
}

void Viewer::error(QString text)
{
    status->setText(text.section('\n',0,0));
    status->setToolTip(Qt::convertFromPlainText(text));
    if (screens->currentIndex() == 0) {
        loginError->setText(text.left(210));
        loginError->setToolTip(Qt::convertFromPlainText(text));
    } else {
        QMessageBox box(QMessageBox::Warning,"查看助手","",QMessageBox::Ok,this);
        box.setTextFormat(Qt::PlainText);
        box.setText(text);
        box.exec();
    }
}

template<class Job, class Done>
void Viewer::submit(QString message, Job job, Done done)
{
    if (busy) return;
    busy = true;
    screens->setEnabled(false);
    status->setText(message);
    status->setToolTip("");
    loginError->clear();
    setCursor(Qt::BusyCursor);
    auto finish = [this] {
        busy = false;
        unsetCursor();
        screens->setEnabled(true);
    };
    QMetaObject::invokeMethod(worker,[this,job,done,finish] {
        try {
            auto result = job();
            QMetaObject::invokeMethod(this,[done,finish,result] {
                finish();
                done(result);
            });
        } catch (const QString &message) {
            QMetaObject::invokeMethod(this,[this,finish,message] {
                finish();
                error(message);
            });
        }
    });
}

QWidget *Viewer::loginPage()
{
    auto page = new QWidget;
    auto layout = new QHBoxLayout(page);
    layout->setContentsMargins(12,6,12,6);
    layout->setSpacing(16);
    layout->addStretch();
    auto side = new QFrame;
    side->setObjectName("side");
    side->setFixedWidth(325);
    auto intro = new QVBoxLayout(side);
    intro->setContentsMargins(32,32,32,32);
    intro->addWidget(label("MYSQL   /   数据查询","kicker"));
    intro->addStretch();
    intro->addWidget(label("从一条记录开始","hero"));
    intro->addSpacing(20);
    intro->addWidget(label("01    连接现场数据库\n\n02    选择表，按时间或字段查询\n\n03    核对记录，导出 CSV","intro"));
    intro->addStretch();
    intro->addWidget(label("首次使用？先试试模拟数据。","intro"));
    auto trial = button("进入离线演示   →","trial");
    intro->addSpacing(6);
    intro->addWidget(trial);
    connect(trial,&QPushButton::clicked,this,[this]{connectTo(true);});
    layout->addWidget(side);
    auto card = new QFrame;
    card->setObjectName("card");
    card->setMaximumWidth(545);
    auto form = new QVBoxLayout(card);
    form->setContentsMargins(30,20,30,20);
    form->setSpacing(9);
    form->addStretch();
    form->addWidget(label("连接 MySQL","title"));
    form->addWidget(label("其他电脑连接时，请填写数据库服务器的实际地址。","muted"));
    form->addSpacing(6);
    auto group = new QGridLayout;
    group->setHorizontalSpacing(12);
    group->setVerticalSpacing(9);
    group->setColumnStretch(1,1);
    profiles = combo(170);
    auto remove = button("移除档案");
    group->addWidget(label("连接档案"),0,0);
    group->addWidget(profiles,0,1);
    group->addWidget(remove,0,2,1,2);
    host = new QLineEdit;
    port = new QSpinBox;
    port->setRange(1,65535);
    port->setButtonSymbols(QSpinBox::NoButtons);
    port->setFixedWidth(78);
    group->addWidget(label("服务器"),1,0);
    group->addWidget(host,1,1);
    group->addWidget(label("端口"),1,2);
    group->addWidget(port,1,3);
    schema = new QLineEdit;
    schema->setPlaceholderText("可留空，连接后选择数据库");
    user = new QLineEdit;
    user->setPlaceholderText("请输入只读账号");
    password = new QLineEdit;
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText("密码不会保存在本机");
    group->addWidget(label("数据库"),2,0);
    group->addWidget(schema,2,1,1,3);
    group->addWidget(label("用户名"),3,0);
    group->addWidget(user,3,1,1,3);
    group->addWidget(label("密　码"),4,0);
    group->addWidget(password,4,1,1,3);
    form->addLayout(group);
    tls = new QCheckBox("要求 TLS 加密连接");
    form->addWidget(tls);
    form->addWidget(label("连接成功后，本机将记住地址、端口、库名、账号及加密选项。","muted"));
    auto enter = button("连接数据库","primary");
    enter->setMinimumHeight(36);
    form->addWidget(enter);
    loginError = label("","warning");
    loginError->setWordWrap(true);
    loginError->setTextInteractionFlags(Qt::TextSelectableByMouse);
    loginError->setMaximumHeight(62);
    form->addWidget(loginError);
    form->addStretch();
    connect(enter,&QPushButton::clicked,this,[this]{connectTo(false);});
    connect(password,&QLineEdit::returnPressed,enter,&QPushButton::click);
    connect(profiles,&QComboBox::currentIndexChanged,this,&Viewer::loadProfile);
    connect(remove,&QPushButton::clicked,this,[this]{
        if (profiles->currentIndex() <= 0) return;
        profiles->removeItem(profiles->currentIndex());
        QVariantList list;
        for (int i = 1; i < profiles->count(); ++i) list << profiles->itemData(i);
        QSettings().setValue("profiles",list);
        profiles->setCurrentIndex(0);
        loadProfile(0);
    });
    layout->addWidget(card,2);
    layout->addStretch();
    return page;
}

void Viewer::loadProfiles()
{
    QSignalBlocker blocked(profiles);
    profiles->clear();
    profiles->addItem("新建连接");
    for (const auto &item : QSettings().value("profiles").toList()) {
        const auto m = item.toMap();
        QString desc = m["user"].toString()+"@"+m["host"].toString()+":"+m["port"].toString();
        if (!m["schema"].toString().isEmpty()) desc += " / "+m["schema"].toString();
        profiles->addItem(desc,m);
    }
    profiles->setCurrentIndex(profiles->count()>1 ? 1 : 0);
    loadProfile(profiles->currentIndex());
}

void Viewer::loadProfile(int i)
{
    auto m = profiles->itemData(i).toMap();
    host->setText(m.value("host","127.0.0.1").toString());
    port->setValue(m.value("port",3306).toInt());
    schema->setText(m.value("schema","agt_database").toString());
    user->setText(m.value("user").toString());
    password->clear();
    tls->setChecked(m.value("tls",true).toBool());
    loginError->clear();
}

void Viewer::saveProfile(const Login &l)
{
    QVariantMap item{{"host",l.host},{"port",l.port},{"user",l.user},{"schema",l.schema},{"tls",l.tls}};
    QVariantList list{item};
    for (int i = 1; i < profiles->count() && list.size()<20; ++i) {
        auto m = profiles->itemData(i).toMap();
        m["tls"] = l.tls;
        if (m != item) list << profiles->itemData(i);
    }
    QSettings().setValue("profiles",list);
    loadProfiles();
}

void Viewer::connectTo(bool sample)
{
    Login l{host->text().trimmed(),user->text().trimmed(),password->text(),schema->text().trimmed(),
            port->value(),tls->isChecked(),sample};
    if (!sample && (l.host.isEmpty() || l.user.isEmpty())) {
        error("请填写服务器地址和只读账号。");
        return;
    }
    password->clear();
    auto connectJob = [this,l] {
        try { return db.open(l); }
        catch (...) { db.close(); throw; }
    };
    l.password.clear();
    submit("正在连接…",connectJob,[this,l](QStringList list) {
        demo = l.demo;
        if (!demo) saveProfile(l);
        session->setText(demo ? "离线演示    /    模拟数据，未连接现场数据库"
                             : (l.user+" @ "+l.host+":"+QString::number(l.port)).left(60)
                               + (l.tls ? "    /    TLS" : "    /    优先加密"));
        screens->setCurrentIndex(1);
        schemas->clear();
        schemas->addItems(list);
        loadTables();
    });
}

void Viewer::disconnectDb()
{
    submit("正在断开…",[this]{db.close();return true;},[this](bool){
        grid->replace();
        tables->clear();
        search->clear();
        schemas->clear();
        fields.clear();
        names.clear();
        term->clear();
        screens->setCurrentIndex(0);
        session->setText("MySQL    /    1.0");
        status->setText("已退出，密码未保存。");
        password->setFocus();
    });
}

QWidget *Viewer::browserPage()
{
    auto page = new QWidget;
    auto outer = new QHBoxLayout(page);
    outer->setContentsMargins(0,5,0,0);
    auto splitter = new QSplitter;
    outer->addWidget(splitter);
    auto left = new QWidget;
    auto menu = new QVBoxLayout(left);
    menu->setContentsMargins(0,0,6,0);
    menu->setSpacing(9);
    schemas = combo(155);
    schemas->setToolTip("切换业务数据库");
    menu->addWidget(schemas);
    aliases = new QCheckBox("AGT 中文对照");
    aliases->setEnabled(!dictionary.isEmpty());
    menu->addWidget(aliases);
    search = new QLineEdit;
    search->setPlaceholderText("查找表名或中文名称");
    search->setClearButtonEnabled(true);
    menu->addWidget(search);
    tables = new QListWidget;
    tables->setMinimumWidth(165);
    tables->setTextElideMode(Qt::ElideRight);
    tables->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    menu->addWidget(tables,1);
    auto leave = button("断开并返回");
    menu->addWidget(leave);
    connect(leave,&QPushButton::clicked,this,&Viewer::disconnectDb);
    connect(schemas,&QComboBox::activated,this,&Viewer::loadTables);
    connect(search,&QLineEdit::textChanged,this,[this](const QString &s){
        for (int i=0; i<tables->count(); ++i)
            tables->item(i)->setHidden(!tables->item(i)->text().contains(s.trimmed(),Qt::CaseInsensitive));
    });
    connect(aliases,&QCheckBox::clicked,this,[this]{ listTables(); });
    connect(tables,&QListWidget::currentRowChanged,this,[this](int i){
        if (i >= 0) selectTable();
    });
    splitter->addWidget(left);
    panel = new QWidget;
    auto right = new QVBoxLayout(panel);
    right->setContentsMargins(6,0,0,0);
    right->setSpacing(8);
    auto bar = new QHBoxLayout;
    tableName = label("请选择数据表","brand");
    tableName->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    bar->addWidget(tableName,1);
    auto refresh = button("刷新");
    exportBtn = button("导出 CSV");
    bar->addWidget(refresh);
    bar->addWidget(exportBtn);
    right->addLayout(bar);
    auto filterBox = new QFrame;
    filterBox->setObjectName("card");
    auto filters = new QVBoxLayout(filterBox);
    filters->setContentsMargins(12,10,12,10);
    auto line = new QHBoxLayout;
    field = combo(120);
    match = combo(85);
    match->addItems({"包含","等于","为空值"});
    term = new QLineEdit;
    term->setPlaceholderText("输入查询值，留空不限");
    term->setClearButtonEnabled(true);
    auto clear = button("重置");
    auto go = button("查询","primary");
    line->addWidget(label("字段"));
    line->addWidget(field,3);
    line->addWidget(match);
    line->addWidget(term,5);
    line->addWidget(clear);
    line->addWidget(go);
    filters->addLayout(line);
    auto dates = new QHBoxLayout;
    when = combo(110);
    from = new QDateTimeEdit;
    until = new QDateTimeEdit;
    dates->addWidget(label("时间"));
    dates->addWidget(when,1);
    for (auto edit : {from,until}) {
        edit->setCalendarPopup(true);
        edit->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
        edit->setMinimumWidth(185);
        edit->setTimeZone(QTimeZone::UTC);
        if (edit == until) dates->addWidget(label("至"));
        dates->addWidget(edit,2);
    }
    filters->addLayout(dates);
    right->addWidget(filterBox);
    notice = label("","muted");
    notice->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    right->addWidget(notice);
    grid = new Grid(this);
    view = new QTableView;
    view->setModel(grid);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setSelectionMode(QAbstractItemView::ContiguousSelection);
    view->setAlternatingRowColors(true);
    view->setShowGrid(false);
    view->setWordWrap(false);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->verticalHeader()->setDefaultSectionSize(34);
    view->horizontalHeader()->setSectionsClickable(true);
    view->horizontalHeader()->setHighlightSections(false);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    right->addWidget(view,1);
    auto bottom = new QHBoxLayout;
    pages = label("");
    limit = combo(90);
    limit->addItems({"100","500","1000"});
    prev = button("上一页");
    next = button("下一页");
    bottom->addWidget(pages);
    bottom->addStretch();
    bottom->addWidget(label("每页"));
    bottom->addWidget(limit);
    bottom->addWidget(prev);
    bottom->addWidget(next);
    right->addLayout(bottom);
    splitter->addWidget(panel);
    splitter->setChildrenCollapsible(false);
    splitter->setSizes({247,900});
    splitter->setStretchFactor(1,1);
    connect(match,&QComboBox::currentIndexChanged,this,[this](int i){term->setEnabled(i!=Filter::IsNull);});
    connect(when,&QComboBox::currentIndexChanged,this,[this](int i){
        const bool day = i>0 && fields.value(when->currentData().toInt()).type=="date";
        for (auto edit : {from,until}) {
            edit->setEnabled(i>0);
            edit->setDisplayFormat(day ? "yyyy-MM-dd" : "yyyy-MM-dd HH:mm:ss");
        }
    });
    connect(term,&QLineEdit::returnPressed,this,&Viewer::apply);
    connect(go,&QPushButton::clicked,this,&Viewer::apply);
    connect(clear,&QPushButton::clicked,this,&Viewer::reset);
    connect(refresh,&QPushButton::clicked,this,[this]{fetch(applied);});
    connect(limit,&QComboBox::activated,this,[this]{
        auto f = applied; f.page = 0; f.size = limit->currentText().toInt(); fetch(f);
    });
    connect(prev,&QPushButton::clicked,this,[this]{auto f=applied; --f.page; fetch(f);});
    connect(next,&QPushButton::clicked,this,[this]{auto f=applied; ++f.page; fetch(f);});
    connect(view->horizontalHeader(),&QHeaderView::sectionClicked,this,[this](int i){
        if (fields.at(i).binary()) return;
        auto f = applied;
        f.descending = (f.sort == i) ? !f.descending : false;
        f.sort = i;
        f.page = 0;
        fetch(f);
    });
    connect(view,&QTableView::doubleClicked,this,[this](const QModelIndex &i){
        QDialog dlg(this);
        dlg.setWindowTitle(caption(i.column()));
        auto layout = new QVBoxLayout(&dlg);
        auto text = new QPlainTextEdit;
        text->setReadOnly(true);
        text->setPlainText(i.data().toString());
        layout->addWidget(text);
        dlg.resize(535,310);
        dlg.exec();
    });
    connect(exportBtn,&QPushButton::clicked,this,[this]{
        QString file = (demo ? "演示_" : "") + QString(table).replace(QRegularExpression("[^\\p{L}0-9_-]"),"_")
                       + QDateTime::currentDateTime().toString("_yyyyMMdd_HHmmss.csv");
        QString path = QFileDialog::getSaveFileName(this,"导出已查询的全部结果",
                                                     QDir::home().filePath(file),"CSV (*.csv)");
        if (!path.isEmpty()) exportData(path.endsWith(".csv",Qt::CaseInsensitive) ? path : path+".csv");
    });
    return page;
}

QString Viewer::title(const QString &name) const
{
    return aliases->isChecked() ? dictionary.value(name).toObject()["title"].toString() : QString();
}

QString Viewer::caption(int i) const
{
    const auto &name = fields.at(i).name;
    const auto entry = dictionary.value(table).toObject()["fields"].toObject()[name].toArray();
    return aliases->isChecked() && !entry.isEmpty() ? entry[0].toString()+"\n"+name : name;
}

QStringList Viewer::headings() const
{
    QStringList output;
    for (int i=0; i<fields.size(); ++i) output << caption(i);
    return output;
}

void Viewer::loadTables()
{
    tables->clear();
    search->clear();
    grid->replace();
    names.clear();
    table.clear();
    fields.clear();
    tableName->setText("加载数据表…");
    notice->clear();
    pages->clear();
    panel->setEnabled(false);
    QString name = schemas->currentText();
    aliases->setChecked(!dictionary.isEmpty() && (demo || name.compare("agt_database",Qt::CaseInsensitive)==0));
    submit("正在读取表名…",[this,name]{return db.tables(name);},[this](QStringList list){
        names = list;
        listTables();
    });
}

void Viewer::listTables()
{
    tables->clear();
    search->clear();
    for (const auto &name : names) {
        const QString prefix = title(name);
        auto item = new QListWidgetItem(prefix.isEmpty() ? name : prefix+"\n"+name,tables);
        item->setToolTip(Qt::convertFromPlainText(name));
    }
    if (names.isEmpty()) {
        tableName->setText("没有可查看的表");
        status->setText("当前库没有可读的基础表，请切换数据库或检查账号权限。");
    } else {
        tables->setCurrentRow(qMax(0,int(names.indexOf(table))));
    }
}

void Viewer::selectTable()
{
    table = names.at(tables->currentRow());
    tableName->setText(title(table).isEmpty() ? table : title(table)+"   /   "+table);
    tableName->setToolTip(Qt::convertFromPlainText(table));
    grid->replace();
    notice->clear();
    pages->clear();
    fields.clear();
    panel->setEnabled(false);
    submit("正在读取字段…",[this,name=table]{return db.columns(name);},[this](QList<Column> result){
        fields = result;
        populate();
        reset();
    });
}

void Viewer::populate()
{
    panel->setEnabled(true);
    exportBtn->setEnabled(false);
    prev->setEnabled(false);
    next->setEnabled(false);
    field->clear();
    when->clear();
    when->addItem("不限时间",-1);
    for (int i=0;i<fields.size();++i) {
        const auto &c = fields.at(i);
        if (c.binary()) continue;
        QString text = caption(i).replace('\n'," / ");
        field->addItem(text,i);
        if (c.date() || c.text()) {
            when->addItem(caption(i).section('\n',0,0),i);
            when->setItemData(when->count()-1,text,Qt::ToolTipRole);
        }
    }
    field->setEnabled(field->count()>0);
    when->setEnabled(when->count()>1);
}

void Viewer::reset()
{
    field->setCurrentIndex(0);
    match->setCurrentIndex(0);
    term->clear();
    when->setCurrentIndex(0);
    from->setDateTime(QDateTime(QDate::currentDate(),QTime(0,0),QTimeZone::UTC));
    until->setDateTime(QDateTime(QDate::currentDate(),QTime(23,59,59),QTimeZone::UTC));
    Filter f;
    f.size = limit->currentText().toInt();
    for (int i=0;i<fields.size();++i) {
        const auto &c = fields.at(i);
        if (c.binary()) continue;
        if (f.sort == -1 || c.key) f.sort = i;
        if (c.name == "seq_no" && c.key) { f.sort = i; f.descending = false; break; }
        if (c.name == "id" && c.key) { f.sort = i; break; }
    }
    applied = f;
    fetch(f);
}

void Viewer::apply()
{
    Filter f = applied;
    f.page = 0;
    f.size = limit->currentText().toInt();
    f.match = Filter::Match(match->currentIndex());
    f.value = term->text();
    f.column = field->count() && (f.match==Filter::IsNull || !f.value.isEmpty()) ? field->currentData().toInt() : -1;
    f.time = when->currentData().toInt();
    f.start = from->dateTime();
    f.end = until->dateTime();
    fetch(f);
}

void Viewer::fetch(Filter f)
{
    exportBtn->setEnabled(false);
    submit("正在查询…",[this,f]{return db.fetch(f);},[this,f](const Page &p){
        bool fit = grid->columnCount()==0;
        applied = f;
        QStringList tips;
        bool key = false, binary = false;
        for (const auto &c : fields) {
            QString tip = c.name+"  /  "+c.type+(c.key ? "  /  主键" : "");
            key |= c.key;
            binary |= c.binary();
            const auto a = dictionary.value(table).toObject()["fields"].toObject()[c.name].toArray();
            if (aliases->isChecked() && a.size()>1) tip += "\n"+a[1].toString();
            tips << Qt::convertFromPlainText(tip);
        }
        grid->replace(p.rows, f.page*f.size, headings(), tips);
        auto header = view->horizontalHeader();
        header->setSortIndicator(f.sort, f.descending ? Qt::DescendingOrder : Qt::AscendingOrder);
        header->setSortIndicatorShown(f.sort>=0);
        if (fit) {
            header->setResizeContentsPrecision(40);
            view->resizeColumnsToContents();
            for (int i=0;i<fields.size();++i)
                view->setColumnWidth(i,qBound(85,view->columnWidth(i)+12,360));
        }
        view->scrollToTop();
        prev->setEnabled(f.page>0);
        next->setEnabled(p.more);
        exportBtn->setEnabled(!p.rows.isEmpty());
        pages->setText(QString("第 %1 页    ·    本页 %2 条").arg(f.page+1).arg(p.rows.size()));
        QStringList clauses;
        if (f.column>=0) clauses << fields[f.column].name+" "+match->itemText(f.match)
                                  +(f.match==Filter::IsNull ? "" : " "+f.value.left(36));
        if (f.time>=0) {
            const QString fmt = fields[f.time].type=="date" ? "yyyy-MM-dd" : "yyyy-MM-dd HH:mm:ss";
            clauses << fields[f.time].name+"  "+f.start.toString(fmt)+" 至 "+f.end.toString(fmt);
        }
        notice->setText((clauses.isEmpty() ? "当前范围：全表" : "当前范围："+clauses.join("  ·  "))
                         + (key ? "     |     导出全部匹配记录（最多 5 万行）" : "     |     无主键，限导出 1000 行"));
        notice->setToolTip(Qt::convertFromPlainText(notice->text()));
        QString hint = "单击表头排序，悬停查看字段说明，双击单元格查看完整内容。";
        if (!key) hint = "此表没有主键，排序值重复时翻页可能重叠或遗漏。";
        if (binary) hint += "  二进制列仅显示和导出占位符。";
        if (p.rows.isEmpty()) hint = "本页没有记录，请检查筛选条件、重置或返回上一页。";
        status->setText(hint);
    });
}

void Viewer::exportData(const QString &path)
{
    auto headers = headings();
    for (auto &s : headers) s.replace('\n'," / ");
    submit("正在导出全部匹配记录…",[this,f=applied,path,headers]{return db.exportCsv(f,path,headers);},
           [this,path](int count){
        status->setText(QString("已导出 %1 条记录到 ").arg(count)+QDir::toNativeSeparators(path));
        status->setToolTip(Qt::convertFromPlainText(status->text()));
    });
}

void Viewer::showHelp()
{
    const auto path = QCoreApplication::applicationDirPath()+"/使用说明.html";
    if (!QFile::exists(path) || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        QMessageBox::information(this,"使用说明","请打开软件目录内的《使用说明.html》。\n完整解压后使用只读账号连接，也可先进入离线演示。");
}

#include "accessrecordsdialog.h" // 引入本窗口的接口声明。
#include "facedatabase.h" // 调用现有 SQLite 查询接口。
#include <QTableWidget> // 使用表格及表格条目显示记录。
#include <QHeaderView> // 配置表头与列宽。
#include <QVBoxLayout> // 垂直排列说明、表格和按钮。
#include <QHBoxLayout> // 水平排列刷新与关闭按钮。
#include <QPushButton> // 创建刷新和关闭按钮。
#include <QLabel> // 显示记录数量与查询错误。
#include <QDateTime> // 将数据库 UTC 时间转换为本机时间展示。
#include <QStringList> // 用有序文本列表填充各列。
#include <exception> // 捕获数据库查询异常。
namespace { // 显示转换函数仅供本源文件使用。
QString eventText(const QString& event, const QString& actuator) // 将数据库事件码翻译为易懂的显示文字。
{ // 事件显示转换开始。
    if (event == "accepted") return QStringLiteral("授权已接受"); // 接受授权不代表物理门已经打开。
    if (event == "ignored") return QStringLiteral("请求已忽略"); // 冷却或忙碌等原因见详情列。
    if (event == "close_requested") return QStringLiteral("已请求关闭"); // 表示发出了控制命令。
    if (event == "fault") return QStringLiteral("门控故障"); // 展示真实记录的故障事件。
    const bool timed = actuator == "continuous_servo_timed"; // 当前连续舵机没有角度或门磁反馈。
    if (event == "opened") return timed ? QStringLiteral("开门定时动作完成") : QStringLiteral("开门执行器回报"); // 不将动作回报冒充门位置确认。
    if (event == "closed") return timed ? QStringLiteral("关门定时动作完成") : QStringLiteral("关门执行器回报"); // 同样保留物理状态未测量的边界。
    return event; // 未知事件保留原值，便于后续扩展和排查。
} // 事件显示转换结束。
QString localTimeText(const QString& value) // 数据库存 UTC，界面按开发板当前时区显示。
{ // 时间转换开始。
    const auto time = QDateTime::fromString(value, Qt::ISODateWithMs); // 按当前数据库的 ISO 时间格式解析。
    return time.isValid() ? time.toLocalTime().toString("yyyy-MM-dd HH:mm:ss.zzz") : value; // 无法解析时保留原文，避免丢失信息。
} // 时间转换结束。
} // 私有辅助函数区域结束。
AccessRecordsDialog::AccessRecordsDialog(FaceDatabase& database, QWidget* parent) // 创建只读记录窗口。
    : QDialog(parent), database_(database) // 复用 GUI 线程的数据库连接。
{ // 构造函数开始。
    setObjectName("accessRecordsDialog"); // 使用固定对象名，方便学习和定位控件。
    setWindowTitle(QStringLiteral("通行事件记录")); // 窗口标题说明展示的是事件，非通行次数统计。
    setAttribute(Qt::WA_DeleteOnClose); // 关闭窗口时由 Qt 删除对象，避免长期保留闲置窗口。
    auto* layout = new QVBoxLayout(this); // 布局和子控件随窗口自动释放。
    auto* note = new QLabel(QStringLiteral("最近 100 条事件，新记录在上；时间按开发板本地时区显示。定时动作完成不代表门位置确认。"), this); // 解释排序和记录含义。
    note->setWordWrap(true); // 窗口变窄时说明自动换行。
    layout->addWidget(note); // 在表格上方显示说明。
    table_ = new QTableWidget(0, 9, this); // 先建立九列表格，行数由查询结果决定。
    table_->setObjectName("accessRecordsTable"); // 便于后续从对象树或调试中找到表格。
    table_->setHorizontalHeaderLabels(QStringList{"记录编号", "时间", "人员编号", "姓名", "核验方式", "事件", "执行器", "流程编号", "详情"}); // 各列与已有记录字段一一对应。
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers); // 查询窗口只读，编辑单元格不会误导用户以为修改了数据库。
    table_->setSelectionBehavior(QAbstractItemView::SelectRows); // 点击时选择整条事件。
    table_->setSelectionMode(QAbstractItemView::SingleSelection); // 保持单条选择，简化查看。
    table_->setAlternatingRowColors(true); // 相邻行交替底色，方便阅读。
    table_->setWordWrap(false); // 长详情放在提示中，避免每条记录撑高行。
    table_->verticalHeader()->setVisible(false); // 已有记录编号列，不再重复显示行号。
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents); // 根据内容安排列宽，超宽时使用横向滚动条。
    table_->horizontalHeader()->setStretchLastSection(true); // 最后一列使用剩余空间展示详情。
    table_->setSortingEnabled(false); // 保持数据库最新在上的顺序，避免按编号文本排序出错。
    layout->addWidget(table_, 1); // 表格占据窗口伸缩时的主要空间。
    message_ = new QLabel(this); // 底部提示查询是否成功及实际数量。
    message_->setWordWrap(true); // 长错误信息也能完整换行。
    layout->addWidget(message_); // 将状态提示放在表格下方。
    auto* buttons = new QHBoxLayout; // 按钮排列成一行。
    auto* refresh = new QPushButton(QStringLiteral("刷新"), this); // 用户手动拉取新记录，不增加后台查询定时器。
    refresh->setObjectName("refreshAccessRecords"); // 为刷新按钮设置稳定名字。
    auto* closeButton = new QPushButton(QStringLiteral("关闭"), this); // 关闭本窗口返回主界面。
    buttons->addWidget(refresh); // 刷新按钮放在左侧。
    buttons->addStretch(); // 中间弹性空间将关闭按钮推向右侧。
    buttons->addWidget(closeButton); // 关闭按钮放在右侧。
    layout->addLayout(buttons); // 按钮栏加入主布局。
    connect(refresh, &QPushButton::clicked, this, &AccessRecordsDialog::reload); // 点击刷新时调用已有查询接口。
    connect(closeButton, &QPushButton::clicked, this, &QDialog::close); // 关闭时触发 Qt 的窗口释放流程。
    resize(1000, 460); // 设置初始尺寸，仍允许用户调整窗口大小。
    reload(); // 首次打开即读取记录，无需先点击刷新。
} // 构造函数结束。
void AccessRecordsDialog::reload() // 所有数据库查询保持在 GUI 线程执行。
{ // 刷新函数开始。
    try // 查询失败不能让主界面退出。
    { // 查询与显示流程开始。
        const auto records = database_.recentAccessRecords(100); // 使用现有参数绑定 SQL，最多读取一百条。
        table_->setRowCount(0); // 清除旧数据及其条目，防止残留之前的查询结果。
        table_->setRowCount(static_cast<int>(records.size())); // 按实际记录数创建行。
        for (int row = 0; row < static_cast<int>(records.size()); ++row) // 依照数据库返回顺序遍历。
        { // 单条记录处理开始。
            const auto& record = records[static_cast<size_t>(row)]; // 常量引用避免复制字符串和记录对象。
            const QStringList values{QString::number(record.id), localTimeText(record.createdAt), record.number, record.name, record.method, eventText(record.event, record.actuator), record.actuator, QString::number(record.cycleId), record.detail}; // 将记录转换为各列的显示值。
            for (int column = 0; column < values.size(); ++column) // 依次创建九列单元格。
            { // 单元格处理开始。
                auto* item = new QTableWidgetItem(values[column]); // 新条目交给表格管理所有权。
                item->setToolTip(values[column]); // 鼠标悬停可查看被列宽截断的完整文字。
                if (column == 5) item->setToolTip(QStringLiteral("原始事件码：") + record.event); // 同时保留原始事件码，方便对照源码。
                if (column == 7) item->setToolTip(QStringLiteral("会话：") + record.sessionId + QStringLiteral("\n流程：") + QString::number(record.cycleId)); // 流程编号需结合会话区分重启前后。
                table_->setItem(row, column, item); // 表格接管条目，后续清表时自动释放。
            } // 单元格处理结束。
        } // 所有记录填充结束。
        message_->setStyleSheet(QString()); // 清除上次错误状态的颜色。
        message_->setText(QStringLiteral("显示 %1 条事件；刷新时间：%2。新事件请点击“刷新”查看。").arg(static_cast<int>(records.size())).arg(QDateTime::currentDateTime().toString("HH:mm:ss"))); // 零条同样是成功查询。
    } // 正常刷新结束。
    catch (const std::exception& error) // 捕获已有数据库接口的异常。
    { // 错误展示开始。
        table_->setRowCount(0); // 查询失败时不把旧记录当成本次最新结果。
        message_->setStyleSheet("color:#b00020;"); // 用明显颜色说明查询失败。
        message_->setText(QStringLiteral("读取失败：") + QString::fromUtf8(error.what())); // 显示具体原因，允许用户点击刷新重试。
    } // 错误处理结束。
} // 刷新函数结束。

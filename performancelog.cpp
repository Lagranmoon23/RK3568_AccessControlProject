#include "performancelog.h" // 引入日志类声明。
#include <QDir> // 创建日志子目录，兼容用户自定义数据路径。
#include <QDateTime> // 给文件名和每行内容添加可读时间。
#include <QTextStream> // 使用UTF-8输出中文，不依赖系统默认编码。
#include <QUuid> // 添加随机后缀，避免同时启动或时钟回退覆盖文件。
bool PerformanceLog::open(const QString& directory, const QString& prefix, const QString& extension) // 每次调用创建唯一文件，支持常规日志和独立测试结果。
{ // 打开日志开始。
    file_.close(); // 若以后重新打开，先关闭旧文件句柄。
    error_.clear(); // 清除上一次错误。
    if (!QDir().mkpath(directory)) { error_ = QStringLiteral("无法创建性能日志目录：") + directory; return false; } // 目录不可写时明确报告，门禁仍可运行。
    const auto name = QStringLiteral("%1-%2-%3.%4").arg(prefix).arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")).arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(8)).arg(extension); // 使用时间和随机后缀唯一命名。
    file_.setFileName(QDir(directory).filePath(name)); // 日志放在数据库旁的performance目录。
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::NewOnly)) { error_ = file_.errorString(); return false; } // 即使重名也拒绝覆盖已有日志。
    return append(QStringLiteral("DoorLearning 性能日志 | UTF-8 | 耗时单位ms，采样范围见报告说明；不包含所有调试日志。")); // 文件头解释口径，同时检查首次写入能否成功。
} // 打开日志结束。
bool PerformanceLog::append(const QString& text) // 只由GUI一秒定时器调用，不跨线程使用QFile。
{ // 追加日志开始。
    if (!file_.isOpen()) return false; // 未打开或已经失败时不访问文件。
    QTextStream stream(&file_); // 借用文件对象，流销毁不取得文件所有权。
    stream.setCodec("UTF-8"); // 明确中文编码，方便Windows编辑器打开。
    stream << QDateTime::currentDateTime().toString(Qt::ISODateWithMs) << ' ' << text << '\n'; // 每条汇总独占一行并附当前日历时间。
    stream.flush(); // 先把QTextStream缓冲提交给QFile。
    if (stream.status() != QTextStream::Ok || !file_.flush()) { // 检查写入或磁盘空间错误，不静默声称已保存。
        error_ = QStringLiteral("性能日志写入失败：") + file_.errorString(); // 保留具体错误供界面输出。
        file_.close(); // 停止后续文件写入，避免每秒重复报告同一错误。
        return false; // 让调用方保留控制台输出并报告一次错误。
    } // 文件写入检查结束。
    return true; // 本行已交给操作系统，不承诺突然断电时一定持久化。
} // 追加日志结束。

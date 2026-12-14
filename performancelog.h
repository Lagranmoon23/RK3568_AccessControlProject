#ifndef PERFORMANCELOG_H // 防止日志接口被重复包含。
#define PERFORMANCELOG_H // 定义头文件包含保护。
#include <QFile> // 文件对象随日志对象销毁而关闭，实现RAII资源管理。
#include <QString> // 保存路径、错误和待写文本。
class PerformanceLog // 普通C++类，只负责性能文本写入，不采集图像或控制硬件。
{ // 文件日志类开始。
public: // 提供打开和追加接口供GUI线程调用。
    PerformanceLog() = default; // 创建对象时不产生文件，初始化完成后再打开。
    PerformanceLog(const PerformanceLog&) = delete; // 禁止复制文件资源管理对象。
    PerformanceLog& operator=(const PerformanceLog&) = delete; // 避免两个对象误认为自己独占同一日志。
    bool open(const QString& directory, const QString& prefix = QStringLiteral("perf"), const QString& extension = QStringLiteral("txt")); // 创建唯一日志文件，常规运行和独立测试可选择不同命名。
    bool append(const QString& text); // 每秒追加一次并提交到操作系统文件缓冲。
    void close() { file_.close(); } // 一轮测试结束立即关闭文件，方便用户打开或复制报告。
    bool isOpen() const { return file_.isOpen(); } // 写入失败关闭后不继续重复刷错误。
    QString path() const { return file_.fileName(); } // 把实际完整路径打印给用户。
    const QString& errorString() const { return error_; } // 文件失败不影响门禁业务，通过此接口报告原因。
private: // 文件所有权只保留在本类内部。
    QFile file_; // 析构时自动关闭文件，不需要额外工作线程。
    QString error_; // 保存最近一次日志错误。
}; // 文件日志类结束。
#endif // 结束头文件包含保护。

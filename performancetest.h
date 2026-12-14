#ifndef PERFORMANCETEST_H // 防止测试记录器重复包含。
#define PERFORMANCETEST_H // 定义头文件保护。
#include "performancestats.h" // 独立统计本轮性能，不污染持续运行的统计窗口。
#include "performancelog.h" // 复用UTF-8文件写入和错误检查。
class PerformanceTest // 普通C++记录器，只在GUI线程调用，不创建额外线程。
{ // 记录器定义开始。
public: // 界面负责按钮和消息框，本类负责测试生命周期与报告。
    bool start(const QString& directory, const QString& conditions, qint64 now); // 创建独立文件并建立本轮采样起点。
    bool tick(qint64 now, const QString& conditions); // 每秒写入进度和现场条件，失败则结束记录。
    bool finish(const QString& reason, qint64 now, const QString& conditions); // 导出本轮汇总后立即关闭文件。
    PerformanceStats* statsForFrame(qint64 capturedAt) { return active_ && capturedAt >= startedAt_ ? &stats_ : nullptr; } // 不统计点击按钮之前已采集的在途帧。
    bool active() const { return active_; } // 界面据此更新按钮，不复制日志对象。
    qint64 startedAt() const { return startedAt_; } // 单调时间用于计算实际测试时长。
    QString path() const { return log_.path(); } // 返回最终可直接打开的日志路径。
    const QString& errorString() const { return error_; } // 文件失败通过界面提示一次。
private: // 一轮测试的状态由此对象独占。
    PerformanceStats stats_; // 与常规日志相互独立，开始时重置。
    PerformanceLog log_; // 文件关闭和析构遵循RAII。
    qint64 startedAt_ = 0; // 不使用可能被校时改变的日历时间计算时长。
    bool active_ = false; // 防止同一记录器并行启动多轮。
    QString error_; // 保存最近错误，不能把失败导出显示成成功。
}; // 记录器定义结束。
#endif // 结束头文件保护。

#include "performancetest.h" // 引入测试记录器接口。
bool PerformanceTest::start(const QString& directory, const QString& conditions, qint64 now) // 开始一轮默认60秒的测试。
{ // 开始逻辑。
    if (active_) return false; // 活跃测试必须先结束，不能覆盖已有结果。
    error_.clear(); // 清除上一轮错误。
    stats_ = PerformanceStats(); stats_.retainSession(); // 独立计数并保留本轮样本，持续日志不受影响。
    startedAt_ = now; // 起点也用于过滤测试前已经在途的帧。
    stats_.takeReport(now); // 建立每秒速率计时起点，避免首秒丢失计数。
    if (!log_.open(directory, "performance-test", "log")) { error_ = log_.errorString(); return false; } // 唯一文件名避免覆盖旧报告。
    active_ = log_.append("测试开始：计划60秒，可手动提前结束。\n仅测性能，不测识别准确率；前10次成功检测和特征任务分别排除耗时预热，FPS包含预热吞吐。\n开始条件：" + conditions); // 在报告头声明实际统计口径。
    if (!active_) { error_ = log_.errorString(); log_.close(); } // 首次写入失败不进入计时状态。
    return active_; // 文件创建并写入成功才允许界面开始倒计时。
} // 开始逻辑结束。
bool PerformanceTest::tick(qint64 now, const QString& conditions) // 由现有一秒GUI定时器调用。
{ // 周期记录开始。
    if (!active_) return false; // 已结束的记录器不再写入。
    QString report = stats_.takeReport(now); report.replace("last60s_ms", "session_ms"); // 本轮每秒速率使用独立统计，样本不来自上一次测试。
    if (log_.append(QString("进度：%1秒 | ").arg((now-startedAt_)/1000.0,0,'f',1) + conditions + "\n本轮累计窗口：" + report)) return true; // 同时记录场景变化，避免测试中切换页面却没有说明。
    error_ = log_.errorString(); active_ = false; log_.close(); // 失败立即停止，不继续显示正在测试。
    return false; // 通知界面报告文件写入失败，已写入的部分保留。
} // 周期记录结束。
bool PerformanceTest::finish(const QString& reason, qint64 now, const QString& conditions) // 汇总后关闭报告。
{ // 完成逻辑开始。
    if (!active_) return false; // 已结束的轮次不能再次写完成标记。
    active_ = false; // 首先停止后续采样，防止重复结束。
    const bool ok = log_.append("=== 测试结束：" + reason + " ===\n结束条件：" + conditions + "\n" + stats_.sessionReport(now, startedAt_) + "\n说明：P50是中位数，P95覆盖95%的样本；各阶段P95不能直接相加。FPS不是VNC客户端实际显示帧率；未提供成功率或端到端开门延迟。\n=== 报告结束 ==="); // 最终结果由本轮全部计数和有效耗时生成。
    if (!ok) error_ = log_.errorString(); // 不把磁盘满或写入失败当作成功保存。
    log_.close(); // 立即释放文件，用户可打开、复制或归档。
    return ok; // 界面按真实写入结果提示。
} // 完成逻辑结束。

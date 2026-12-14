#ifndef PERFORMANCESTATS_H // 防止统计头文件重复包含。
#define PERFORMANCESTATS_H // 定义包含保护。
#include <QStringList> // 测试结束时输出可阅读的分行汇总。
#include <QString> // 用文本输出汇总，不保存人脸图片或个人信息。
#include <QtGlobal> // 使用与帧时间戳一致的整数类型。
#include <deque> // 保存最近一分钟样本，旧样本自动淘汰。
#include <vector> // 排序时使用临时副本，不改变样本时间顺序。
#include <algorithm> // 计算分位数前进行排序。
#include <initializer_list> // 显式支持遍历各计时窗口的C++11初始化列表。
#include <cmath> // 检查计时值有效性并计算最近秩分位数。
class TimingWindow // 普通统计类，只允许 GUI 线程使用，无须增加互斥锁。
{ // 单项耗时窗口开始。
public: // 提供添加样本和汇总接口。
    void retainSession() { session_ = true; } // 独立测试保留本轮样本，不按60秒淘汰，仍受4096条容量限制。
    void add(double value, qint64 now) // value 单位为毫秒，now 使用单调时间。
    { // 添加样本开始。
        if (!std::isfinite(value) || value < 0) return; // 不统计非法或负耗时。
        samples_.push_back({now, value}); // 保存测量时刻，便于按实际时间淘汰。
        prune(now); // 添加时即控制历史数据大小。
        if (samples_.size() > 4096) samples_.pop_front(); // 极端高帧率下仍限制内存，常规30FPS一分钟不会触及上限。
    } // 添加样本结束。
    QString describe(qint64 now) // 普通日志汇总最近60秒，独立测试汇总本轮保留样本。
    { // 汇总开始。
        prune(now); // 没有新样本时也及时淘汰过期数据。
        if (samples_.empty()) return QStringLiteral("n=0,NA"); // 未运行的阶段用NA，不显示误导性的零毫秒。
        std::vector<double> values; // 复制少量数值用于排序，不复制摄像头图像。
        values.reserve(samples_.size()); // 提前申请容量，减少内存分配次数。
        for (const auto& sample : samples_) values.push_back(sample.value); // 只提取时间窗口中的耗时。
        std::sort(values.begin(), values.end()); // 从小到大排序以计算最近秩分位数。
        const auto p50 = static_cast<size_t>(std::ceil(values.size() * 0.50)) - 1; // 中位数采用最近秩定义。
        const auto p95 = static_cast<size_t>(std::ceil(values.size() * 0.95)) - 1; // 找到覆盖95%样本的位置。
        return QStringLiteral("n=%1,p50=%2,p95=%3,max=%4").arg(static_cast<int>(values.size())).arg(values[p50],0,'f',2).arg(values[p95],0,'f',2).arg(values.back(),0,'f',2); // 明确数量和毫秒数，方便复制对比。
    } // 汇总结束。
private: // 样本与淘汰实现只在内部使用。
    bool session_ = false; // 普通日志继续使用滚动窗口，只有独立测试切换为本轮窗口。
    struct Sample { qint64 at; double value; }; // 每条样本只保存单调时间与数值。
    std::deque<Sample> samples_; // 有限的最近样本，不写入数据库。
    void prune(qint64 now) // 只维护实际最近六十秒，而不是固定帧数。
    { // 淘汰开始。
        while (!session_ && !samples_.empty() && now - samples_.front().at > 60000) samples_.pop_front(); // 长时间停用某阶段后应显示无样本。
    } // 淘汰结束。
}; // 单项耗时窗口结束。
class PerformanceStats // 统一保存 GUI 接收到的统计数据，不接触 Worker 的资源。
{ // 汇总类开始。
public: // GUI 调用的计数和统计接口。
    TimingWindow captureRead, guiUpdate, detectorSdk, alignment, feature, workerTotal, resultAge, matching; // 各阶段独立统计，未执行的阶段不补零。
    TimingWindow guiResize, guiColor, guiOverlay, guiPixmap; // 在原GUI总计时下新增子阶段，便于验证瓶颈是否转移。
    void previewCompleted() { ++previewCount_; ++totalPreview_; } // 每个实际提交显示的新帧只计一次。
    bool inferenceCompleted(bool success, bool extracted) // 每个有效源帧回报只调用一次。
    { // 推理回报计数开始。
        ++inferenceCount_; ++totalInference_; // 包含失败回报，表示完成的 Worker 任务吞吐。
        if (!success) { ++errorCount_; ++totalErrors_; samplingCurrent_ = false; return false; } // 失败任务计数，但不混入成功耗时分位数。
        samplingCurrent_ = warmupRemaining_ == 0 && (!extracted || featureWarmupRemaining_ == 0); // 检测任务和实际特征提取分别预热，避免AE先运行就误认为识别也已预热。
        if (extracted) { ++featureCount_; ++totalFeature_; if (featureWarmupRemaining_ > 0) --featureWarmupRemaining_; } // 特征阶段前十次同样只预热，FPS仍按实际完成数量计算。
        if (warmupRemaining_ > 0) --warmupRemaining_; // FPS仍包含预热期间的真实吞吐，不伪造速率。
        return samplingCurrent_; // 通知调用者本次是否采集耗时样本。
    } // 推理回报计数结束。
    bool collectMatching() const { return samplingCurrent_; } // 模板比对使用同一次任务的预热判定。
    QString takeReport(qint64 now) // 一秒一次，由独立 GUI 定时器调用。
    { // 周期汇总开始。
        if (lastReportAt_ == 0) { lastReportAt_ = now; previewCount_=inferenceCount_=featureCount_=errorCount_=0; return QString(); } // 第一次建立统计起点，不把启动时长算作运行FPS。
        const double seconds = (now - lastReportAt_) / 1000.0; // 按实际经过时间计算，GUI定时器延迟时仍正确。
        if (seconds <= 0) return QString(); // 防止除零和无效时间。
        summary_ = QStringLiteral("预览 %1 FPS | 推理任务 %2 FPS | 特征 %3 FPS").arg(previewCount_/seconds,0,'f',1).arg(inferenceCount_/seconds,0,'f',1).arg(featureCount_/seconds,0,'f',1); // 速率统计最近实际报告间隔。
        const QString report = QStringLiteral("[PERF] interval_s=%1 | %2 | errors=%3 warmup_left=%4 | last60s_ms capture_read_sampled{%5} gui_submit{%6} detector_sdk{%7} align{%8} feature{%9} worker{%10} result_age{%11} match{%12}").arg(seconds,0,'f',2).arg(summary_).arg(errorCount_).arg(warmupRemaining_).arg(captureRead.describe(now)).arg(guiUpdate.describe(now)).arg(detectorSdk.describe(now)).arg(alignment.describe(now)).arg(feature.describe(now)).arg(workerTotal.describe(now)).arg(resultAge.describe(now)).arg(matching.describe(now)); // 一行包含各阶段样本量和P50/P95/最大值。
        lastReportAt_=now; previewCount_=inferenceCount_=featureCount_=errorCount_=0; // 每轮只重置速率计数，保留最近一分钟耗时样本。
        return report + QStringLiteral(" | feature_warmup_left=%1 | gui_resize{%2} gui_color{%3} gui_overlay{%4} gui_pixmap{%5}").arg(featureWarmupRemaining_).arg(guiResize.describe(now)).arg(guiColor.describe(now)).arg(guiOverlay.describe(now)).arg(guiPixmap.describe(now)); // 保留原指标并追加子阶段，统计单位仍为毫秒。
    } // 周期汇总结束。
    void retainSession() // 独立测试使用自己的统计对象，不清空原有持续日志。
    { // 设置所有计时窗口保留本轮样本。
        for (auto* timing : {&captureRead,&guiUpdate,&detectorSdk,&alignment,&feature,&workerTotal,&resultAge,&matching,&guiResize,&guiColor,&guiOverlay,&guiPixmap}) timing->retainSession(); // 数值样本容量仍有上限，避免无限增长。
    } // 常规一分钟内30FPS约1800帧，不会触及4096条上限。
    QString sessionReport(qint64 now, qint64 startedAt) // 导出整个测试的计数、平均FPS及耗时分位数。
    { // 结束汇总开始。
        const double seconds = std::max(0.001, (now-startedAt)/1000.0); // 使用真实单调时长，不假定恰好60秒。
        QStringList lines; // 分行显示，用户无需从一大行控制台文本中查找。
        lines << QString("实际测试时长：%1 秒").arg(seconds,0,'f',3); // 允许手动提前结束并记录真实时长。
        lines << QString("预览：%1 帧，平均 %2 FPS").arg(totalPreview_).arg(totalPreview_/seconds,0,'f',2); // FPS包含预热期间的实际吞吐。
        lines << QString("推理任务：%1 次，平均 %2 FPS；失败 %3 次").arg(totalInference_).arg(totalInference_/seconds,0,'f',2).arg(totalErrors_); // 任务数不冒充身份核验次数。
        lines << QString("特征提取：%1 次，平均 %2 FPS").arg(totalFeature_).arg(totalFeature_/seconds,0,'f',2); // 没有可用人脸时可能为0。
        lines << QString("预热剩余：检测 %1 次，特征 %2 次").arg(warmupRemaining_).arg(featureWarmupRemaining_); // 防止将未跑过的模型当作已预热。
        lines << "耗时统计：本轮有效样本，单位ms；每项最多4096条；n=0,NA表示未执行或未完成预热。"; // 对采样范围和容量做明确说明。
        lines << "采集读取（仅GUI实际预览帧）：" + captureRead.describe(now); // 不冒充采集线程所有帧统计。
        lines << "界面处理总计 gui_submit：" + guiUpdate.describe(now); // 包含预览准备和提交，不包含实际屏幕呈现。
        lines << "缩放 gui_resize：" + guiResize.describe(now); // 分别列出四个GUI子阶段。
        lines << "颜色转换 gui_color：" + guiColor.describe(now); // 辅助检查小图转换是否省时。
        lines << "叠框 gui_overlay：" + guiOverlay.describe(now); // 包括文字和测光框。
        lines << "Qt提交 gui_pixmap：" + guiPixmap.describe(now); // 不含VNC网络耗时。
        lines << "检测 detector_sdk：" + detectorSdk.describe(now); // 含SDK内部预处理及后处理。
        lines << "对齐 align：" + alignment.describe(now); // 只统计真实完成的对齐。
        lines << "特征 feature：" + feature.describe(now); // 只统计真实提特征，不补零。
        lines << "Worker总计 worker：" + workerTotal.describe(now); // 不含GUI模板匹配。
        lines << "结果帧年龄 result_age：" + resultAge.describe(now); // 不等于从相机曝光到开门的总延迟。
        lines << "模板匹配 match：" + matching.describe(now); // 不含连续帧确认或舵机动作。
        return lines.join("\n"); // 日志为UTF-8多行文本，可直接用编辑器打开。
    } // 本轮汇总结束。
    const QString& summary() const { return summary_; } // 状态栏复用速率结果，不重复统计。
private: // 所有状态由 GUI 线程独占。
    quint64 totalPreview_=0, totalInference_=0, totalFeature_=0, totalErrors_=0; // 本轮总计数不随每秒报告清零。
    qint64 lastReportAt_ = 0; // 报告间隔使用同一单调时钟。
    quint64 previewCount_=0, inferenceCount_=0, featureCount_=0, errorCount_=0; // 一秒统计计数器，不代表身份核验次数。
    int warmupRemaining_=10; // 初次模型运行排除十个成功任务的耗时样本。
    int featureWarmupRemaining_=10; // R50只在提特征时运行，因此独立排除前十个成功提特征任务。
    bool samplingCurrent_=false; // 同步模板匹配阶段的预热判定。
    QString summary_; // 保存用于状态栏的简短速率文字。
}; // 汇总类结束。
#endif // 结束统计头文件包含保护。

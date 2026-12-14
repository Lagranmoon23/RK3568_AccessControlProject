#ifndef LATESTFRAMEBUFFER_H
#define LATESTFRAMEBUFFER_H

#include <QMutex>
#include <QWaitCondition>
#include <QtGlobal>
#include <opencv2/core.hpp>
#include <atomic>

// 单生产者、多消费者；只保留最新帧，不是逐帧消费的队列。
// 所有消费者都必须把已发布的像素视为只读。
class LatestFrameBuffer
{
public:
    struct FramePacket
    {
        cv::Mat frame;                 // BGR，只读共享
        double captureMs = 0.0;
        quint64 frameId = 0;
        qint64 capturedAtMs = 0;        // steady_clock 时间，非日历时间
    };

    LatestFrameBuffer() = default;
    LatestFrameBuffer(const LatestFrameBuffer&) = delete;
    LatestFrameBuffer& operator=(const LatestFrameBuffer&) = delete;

    // 发布时只做一次 clone，调用期间源图像不得被其他线程修改。
    bool publish(const cv::Mat& frame, double captureMs, qint64 capturedAtMs);
    // 每个消费者独占自己的 lastFrameId，成功时才更新它和 packet。
    bool readIfNew(quint64& lastFrameId, FramePacket& packet);
    // 仅适用于可以阻塞的消费线程；禁止在 GUI 或事件驱动 Worker 槽中循环等待。
    bool waitForNew(quint64& lastFrameId, FramePacket& packet);
    // 不可重新启动；stop 后拒绝发布/读取，唤醒全部等待者。
    void stop();
    bool isStopped() const;
    static qint64 monotonicMs();

private:
    QMutex mutex;
    QWaitCondition changed;
    std::atomic<bool> stopped{false};
    FramePacket latest;
    quint64 nextFrameId = 0;           // 与 latest 一起由 mutex 保护
};

#endif // LATESTFRAMEBUFFER_H

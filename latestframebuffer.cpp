#include "latestframebuffer.h"

#include <QMutexLocker>
#include <chrono>
#include <utility>

bool LatestFrameBuffer::publish(const cv::Mat& frame, double captureMs, qint64 capturedAtMs)
{
    if (stopped.load() || frame.empty())
        return false;

    // 像素复制不持锁，避免阻塞消费者。相机后续复用内存也不影响此快照。
    FramePacket next;
    next.frame = frame.clone();
    next.captureMs = captureMs;
    next.capturedAtMs = capturedAtMs;
    {
        QMutexLocker lock(&mutex);
        if (stopped.load())
            return false;
        next.frameId = ++nextFrameId;
        std::swap(latest, next);      // 旧像素引用在解锁后的 next 析构中释放
        changed.wakeAll();
    }
    return true;
}

bool LatestFrameBuffer::readIfNew(quint64& lastFrameId, FramePacket& packet)
{
    QMutexLocker lock(&mutex);
    if (stopped.load() || latest.frameId == 0 || latest.frameId <= lastFrameId)
        return false;
    packet = latest;                  // 只拷贝 Mat 头部，增加引用计数
    lastFrameId = latest.frameId;
    return true;
}

bool LatestFrameBuffer::waitForNew(quint64& lastFrameId, FramePacket& packet)
{
    QMutexLocker lock(&mutex);
    // 必须用 while 检查条件；wait 会原子地释放锁，返回前重新获取锁。
    while (!stopped.load() && (latest.frameId == 0 || latest.frameId <= lastFrameId))
        changed.wait(&mutex);
    if (stopped.load())
        return false;
    packet = latest;
    lastFrameId = latest.frameId;
    return true;
}

void LatestFrameBuffer::stop()
{
    FramePacket retired;
    {
        QMutexLocker lock(&mutex);
        stopped.store(true);
        std::swap(latest, retired);   // 消费者已经持有的 Mat 引用仍然有效
        changed.wakeAll();
    }
}

bool LatestFrameBuffer::isStopped() const
{
    return stopped.load();
}

qint64 LatestFrameBuffer::monotonicMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

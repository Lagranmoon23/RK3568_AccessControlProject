#ifndef VERIFICATIONGATE_H
#define VERIFICATIONGATE_H
#include <QString>
#include <QtGlobal>
#include <opencv2/core.hpp>

// 连续三个不同源帧匹配同一身份才授权；中断/换人/位置跳变清空计数。
class VerificationGate {
public:
    bool observe(const QString& number, quint64 frameId, qint64 now, const cv::Rect& box) {
        if (number.isEmpty()) { reset(); return false; }
        if (frameId == 0 || frameId <= lastFrame_) return false;
        const cv::Rect overlap = box & lastBox_;
        const double unionArea = static_cast<double>(box.area()) + lastBox_.area() - overlap.area();
        if (number != candidate_ || now-lastAt_ > 800 || now < lastAt_
            || unionArea <= 0 || overlap.area()/unionArea < 0.2)
            count_ = 0;
        candidate_ = number; lastFrame_ = frameId; lastAt_ = now; lastBox_ = box;
        ++count_;
        if (count_ >= 3 && now >= cooldownUntil_) {
            count_ = 0;
            cooldownUntil_ = now + 3000;
            return true;
        }
        return false;
    }
    // 保留冷却期限，暂停后马上开启也不会重复授权。
    void reset() { candidate_.clear(); count_=0; lastFrame_=0; lastAt_=0; lastBox_=cv::Rect(); }
private:
    QString candidate_;
    int count_ = 0;
    quint64 lastFrame_ = 0;
    qint64 lastAt_ = 0;
    qint64 cooldownUntil_ = 0;
    cv::Rect lastBox_;
};
#endif

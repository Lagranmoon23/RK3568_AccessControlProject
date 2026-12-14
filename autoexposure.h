#ifndef AUTOEXPOSURE_H
#define AUTOEXPOSURE_H
#include <opencv2/core.hpp>
#include <cstdint>

// 只计算反馈，不访问摄像头、不操作界面，便于使用合成亮度独立验证。
class AutoExposure {
public:
    struct Measurement {
        bool measured = false;
        bool faceRegion = false;
        cv::Rect region;
        double gray = 0;
        double smoothedGray = 0;
        double highlights = 0;
        double shadows = 0;
        int suggestedExposure = 100;
    };
    void configure(int hardwareMin,int hardwareMax,int step);
    Measurement update(const cv::Mat& bgr,const cv::Rect& face,int currentExposure,std::int64_t nowMs);
    void applied(std::int64_t nowMs);
    void reset();
    int minimum() const { return minimum_; }
    int maximum() const { return maximum_; }
private:
    int alignExposure(double value) const;
    int minimum_=10,maximum_=300,step_=1,hardwareMin_=1;
    bool smoothingReady_=false;
    double smoothed_=0;
    std::int64_t lastMeasurement_=-1,settleUntil_=0;
    int settlingFrames_=0;
    Measurement last_;
};
#endif

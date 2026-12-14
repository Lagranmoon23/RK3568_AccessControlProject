#include "autoexposure.h"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

void AutoExposure::configure(int hardwareMin,int hardwareMax,int step) {
    if(hardwareMin<1 || hardwareMax<hardwareMin || step<1) throw std::invalid_argument("Invalid exposure capabilities");
    hardwareMin_=hardwareMin;step_=step;
    const int lower=std::max(10,hardwareMin),upper=std::min(300,hardwareMax);
    if(lower>upper) throw std::runtime_error("Camera does not support exposure range 10..300");
    minimum_=hardwareMin+((lower-hardwareMin+step-1)/step)*step;
    maximum_=hardwareMin+((upper-hardwareMin)/step)*step;
    if(minimum_>maximum_) throw std::runtime_error("Camera exposure range does not intersect software range 10..300");
    reset();
}
void AutoExposure::reset() {
    smoothingReady_=false;lastMeasurement_=-1;settleUntil_=0;settlingFrames_=0;last_=Measurement();
}
void AutoExposure::applied(std::int64_t nowMs) {
    // 曝光生效有延迟：至少等三个新帧且经过 120ms，再做下一次反馈。
    settlingFrames_=3;settleUntil_=nowMs+120;
    // 参数已经变化，不用上一曝光档位的旧亮度继续推动调整。
    smoothingReady_=false;
}
int AutoExposure::alignExposure(double value) const {
    const double bounded=std::max(double(minimum_),std::min(double(maximum_),value));
    const int rounded=hardwareMin_+int(std::lround((bounded-hardwareMin_)/step_))*step_;
    return std::max(minimum_,std::min(maximum_,rounded));
}
AutoExposure::Measurement AutoExposure::update(const cv::Mat& bgr,const cv::Rect& face,
                                               int currentExposure,std::int64_t nowMs) {
    Measurement result=last_;result.measured=false;result.suggestedExposure=currentExposure;
    if(bgr.empty() || bgr.type()!=CV_8UC3) return result;
    if(settlingFrames_>0) {--settlingFrames_;return result;}
    if(nowMs<settleUntil_ || (lastMeasurement_>=0 && nowMs-lastMeasurement_<100)) return result;
    const cv::Rect bounds(0,0,bgr.cols,bgr.rows);
    cv::Rect region=face & bounds;
    const bool useFace=region.width>=8 && region.height>=8;
    if(useFace) {
        const int xMargin=region.width/10,yMargin=region.height/10;
        region=cv::Rect(region.x+xMargin,region.y+yMargin,region.width-2*xMargin,region.height-2*yMargin);
    } else region=cv::Rect(bgr.cols/4,bgr.rows/4,std::max(1,bgr.cols/2),std::max(1,bgr.rows/2)) & bounds;
    cv::Mat sample,gray;
    const double scale=std::min(1.0,160.0/std::max(region.width,region.height));
    cv::resize(bgr(region),sample,cv::Size(std::max(1,int(region.width*scale)),std::max(1,int(region.height*scale))),0,0,cv::INTER_AREA);
    cv::cvtColor(sample,gray,cv::COLOR_BGR2GRAY);
    result.gray=cv::mean(gray)[0];
    result.highlights=double(cv::countNonZero(gray>=245))/gray.total();
    result.shadows=double(cv::countNonZero(gray<=40))/gray.total();
    const cv::Rect overlap=region & last_.region;
    const double unionArea=double(region.area())+last_.region.area()-overlap.area();
    if(useFace!=last_.faceRegion || unionArea<=0 || overlap.area()/unionArea<0.5) smoothingReady_=false;
    smoothed_=smoothingReady_ ? smoothed_*0.65+result.gray*0.35 : result.gray;
    smoothingReady_=true;result.smoothedGray=smoothed_;
    result.faceRegion=useFace;result.region=region;result.measured=true;
    double factor=1.0;
    // 高亮优先，避免左右脸平均后掩盖单侧过曝；只能改善采集，不能恢复已丢失的细节。
    if(result.highlights>=0.20) factor=0.45;
    else if(result.highlights>=0.08) factor=0.70;
    else if(smoothed_<90) factor=std::min(2.5,std::max(1.10,std::pow(105.0/std::max(5.0,smoothed_),0.8)));
    else if(smoothed_>125) factor=std::max(0.5,std::min(0.90,std::pow(105.0/smoothed_,0.8)));
    result.suggestedExposure=alignExposure(currentExposure*factor);
    lastMeasurement_=nowMs;last_=result;
    return result;
}

#ifndef FACEDETECTOR_H
#define FACEDETECTOR_H

#include <opencv2/core.hpp>
#include <retinaface.h>
#include <cstdint>

// 只管理 RetinaFace 检测，不管理按钮、绘制、识别或数据库。
// 模型上下文不对外暴露，也不允许复制或移动资源所有者。
class FaceDetector
{
public:
    struct Result
    {
        cv::Mat rgb;                 // 预处理后的原尺寸 RGB 图像
        retinaface_result faces{};   // 原图坐标下的检测框和关键点
        int status = -1;             // 0 表示推理成功
        double inferenceMs = 0.0;    // 仅统计原有 RKNN 检测接口耗时
        // FaceWorker 填入源帧信息；独立调用 detect 时保持默认值。
        std::uint64_t frameId = 0;
        std::int64_t capturedAtMs = 0;
        cv::Size sourceSize;
    };

    explicit FaceDetector(const char* modelPath);
    ~FaceDetector();

    FaceDetector(const FaceDetector&) = delete;
    FaceDetector& operator=(const FaceDetector&) = delete;
    FaceDetector(FaceDetector&&) = delete;
    FaceDetector& operator=(FaceDetector&&) = delete;

    bool isReady() const;
    int initializationResult() const;
    int modelWidth() const;
    int modelHeight() const;
    int modelChannel() const;

    // 输入 BGR 帧，返回 RGB 图像、检测结果和耗时，不持有调用方的帧。
    // 同一个实例由一个线程独占调用；此处不引入 QThread 或锁。
    Result detect(const cv::Mat& bgrFrame);

private:
    rknn_app_context_t context{};
    int initResult;
};

#endif // FACEDETECTOR_H

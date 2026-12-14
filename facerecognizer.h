#ifndef FACERECOGNIZER_H
#define FACERECOGNIZER_H

#include <string>
#include <vector>
#include <opencv2/core.hpp>
#include <rknn_api.h>

// 普通 C++ 资源管理类。以后可由推理线程独占，不直接操作界面。
class FaceRecognizer
{
public:
    struct Timings {
        double preprocessMs = 0;
        double inferenceMs = 0; // 输入提交、NPU 执行、输出获取。
        double postprocessMs = 0;
    };
    // 构造成功即表示模型可用；加载或属性检查失败时抛出异常。
    explicit FaceRecognizer(const std::string& modelPath);
    ~FaceRecognizer() noexcept;

    // RKNN 上下文只能有一个所有者，避免复制后重复释放。
    FaceRecognizer(const FaceRecognizer&) = delete;
    FaceRecognizer& operator=(const FaceRecognizer&) = delete;
    FaceRecognizer(FaceRecognizer&&) = delete;
    FaceRecognizer& operator=(FaceRecognizer&&) = delete;

    bool isReady() const noexcept;
    const rknn_tensor_attr& inputAttributes() const noexcept;
    const rknn_tensor_attr& outputAttributes() const noexcept;

    // 输入：112×112、CV_8UC3 的 BGR 对齐图。
    // 输出：512 维原始浮点特征，未做 L2 归一化。
    // 失败抛出异常；同一实例的调用应串行执行。
    std::vector<float> extract(const cv::Mat& alignedBgr);
    Timings lastTimings() const noexcept { return timings_; }

private:
    void queryAndValidateAttributes();
    void release() noexcept;

    rknn_context context_ = 0;
    rknn_tensor_attr inputAttributes_{};
    rknn_tensor_attr outputAttributes_{};
    Timings timings_;
};

#endif // FACERECOGNIZER_H

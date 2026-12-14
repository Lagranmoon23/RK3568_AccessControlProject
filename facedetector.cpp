#include "facedetector.h"

#include <opencv2/imgproc.hpp>
#include <chrono>

FaceDetector::FaceDetector(const char* modelPath)
    : initResult(init_retinaface_model(modelPath, &context))
{
}

FaceDetector::~FaceDetector()
{
    // 底层释放函数会检查空指针和零句柄；context 从零初始化。
    release_retinaface_model(&context);
}

bool FaceDetector::isReady() const
{
    return initResult == 0;
}

int FaceDetector::initializationResult() const
{
    return initResult;
}

int FaceDetector::modelWidth() const
{
    return context.model_width;
}

int FaceDetector::modelHeight() const
{
    return context.model_height;
}

int FaceDetector::modelChannel() const
{
    return context.model_channel;
}

FaceDetector::Result FaceDetector::detect(const cv::Mat& bgrFrame)
{
    Result result;
    if (!isReady())
    {
        result.status = initResult;
        return result;
    }
    if (bgrFrame.empty())
    {
        return result;
    }

    cv::cvtColor(bgrFrame, result.rgb, cv::COLOR_BGR2RGB);
    if (!result.rgb.isContinuous())
    {
        result.rgb = result.rgb.clone();
    }

    // image_buffer_t 仅借用本次 result.rgb 的内存，推理结束前始终有效。
    image_buffer_t image{};
    image.width = result.rgb.cols;
    image.height = result.rgb.rows;
    image.width_stride = result.rgb.cols;
    image.height_stride = result.rgb.rows;
    image.format = IMAGE_FORMAT_RGB888;
    image.virt_addr = result.rgb.data;
    image.size = static_cast<int>(result.rgb.total() * result.rgb.elemSize());
    image.fd = -1;

    // 缩放、letterbox 和后处理继续使用原 RetinaFace SDK 实现。
    const auto start = std::chrono::steady_clock::now();
    result.status = inference_retinaface_model(&context, &image, &result.faces);
    result.inferenceMs = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
    return result;
}

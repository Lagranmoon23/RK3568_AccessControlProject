#include "facerecognizer.h"
#include "facematcher.h"

#include <stdexcept>
#include <chrono>
#include <opencv2/imgproc.hpp>

namespace {
const int FaceSize = 112;

void requireSuccess(int result, const char* operation)
{
    if (result != RKNN_SUCC) {
        throw std::runtime_error(std::string(operation)
                                 + " failed: " + std::to_string(result));
    }
}

// outputs_get 成功后才创建此对象，保证异常路径也会归还输出缓冲区。
class OutputGuard
{
public:
    OutputGuard(rknn_context context, rknn_output& output)
        : context_(context), output_(output) {}

    ~OutputGuard() noexcept
    {
        rknn_outputs_release(context_, 1, &output_);
    }

    OutputGuard(const OutputGuard&) = delete;
    OutputGuard& operator=(const OutputGuard&) = delete;

private:
    rknn_context context_;
    rknn_output& output_;
};
}

FaceRecognizer::FaceRecognizer(const std::string& modelPath)
{
    if (modelPath.empty()) {
        throw std::invalid_argument("FaceRecognizer: model path is empty");
    }

    try {
        // size=0 表示传入模型文件路径，由 Runtime 加载文件。
        requireSuccess(rknn_init(&context_,
                                const_cast<char*>(modelPath.c_str()),
                                0, 0, nullptr), "Initialize face recognizer");
        queryAndValidateAttributes();
    } catch (...) {
        // 构造函数抛出异常时，本类的析构函数不会执行，必须在这里清理。
        release();
        throw;
    }
}

FaceRecognizer::~FaceRecognizer() noexcept
{
    release();
}

void FaceRecognizer::release() noexcept
{
    if (context_ != 0) {
        rknn_destroy(context_);
        context_ = 0;
    }
}

bool FaceRecognizer::isReady() const noexcept
{
    return context_ != 0;
}

const rknn_tensor_attr& FaceRecognizer::inputAttributes() const noexcept
{
    return inputAttributes_;
}

const rknn_tensor_attr& FaceRecognizer::outputAttributes() const noexcept
{
    return outputAttributes_;
}

void FaceRecognizer::queryAndValidateAttributes()
{
    rknn_input_output_num count{};
    requireSuccess(rknn_query(context_, RKNN_QUERY_IN_OUT_NUM,
                             &count, sizeof(count)), "Query tensor count");
    if (count.n_input != 1 || count.n_output != 1) {
        throw std::runtime_error("FaceRecognizer: expected one input and one output");
    }

    inputAttributes_.index = 0;
    outputAttributes_.index = 0;
    requireSuccess(rknn_query(context_, RKNN_QUERY_INPUT_ATTR,
                             &inputAttributes_, sizeof(inputAttributes_)),
                   "Query input attributes");
    requireSuccess(rknn_query(context_, RKNN_QUERY_OUTPUT_ATTR,
                             &outputAttributes_, sizeof(outputAttributes_)),
                   "Query output attributes");

    const rknn_tensor_attr& input = inputAttributes_;
    bool validShape = false;
    if (input.n_dims == 4 && input.dims[0] == 1) {
        if (input.fmt == RKNN_TENSOR_NCHW) {
            validShape = input.dims[1] == 3 && input.dims[2] == FaceSize
                         && input.dims[3] == FaceSize;
        } else if (input.fmt == RKNN_TENSOR_NHWC) {
            validShape = input.dims[1] == FaceSize && input.dims[2] == FaceSize
                         && input.dims[3] == 3;
        }
    }
    if (!validShape || input.n_elems != FaceSize * FaceSize * 3) {
        throw std::runtime_error("FaceRecognizer: expected a 1x112x112x3 input (NHWC or NCHW)");
    }
    if (outputAttributes_.n_elems != FaceMatcher::FeatureDim) {
        throw std::runtime_error("FaceRecognizer: expected 512 output elements");
    }
}

std::vector<float> FaceRecognizer::extract(const cv::Mat& alignedBgr)
{
    timings_=Timings();
    const auto start=std::chrono::steady_clock::now();
    if (!isReady()) {
        throw std::runtime_error("FaceRecognizer: model is not ready");
    }
    if (alignedBgr.empty() || alignedBgr.type() != CV_8UC3
        || alignedBgr.cols != FaceSize || alignedBgr.rows != FaceSize) {
        throw std::invalid_argument("FaceRecognizer: expected a 112x112 CV_8UC3 BGR image");
    }

    cv::Mat rgb;
    cv::cvtColor(alignedBgr, rgb, cv::COLOR_BGR2RGB);
    if (!rgb.isContinuous()) {
        rgb = rgb.clone();
    }

    rknn_input input{};
    input.index = 0;
    input.buf = rgb.data;
    input.size = static_cast<uint32_t>(rgb.total() * rgb.elemSize());
    input.type = RKNN_TENSOR_UINT8;
    input.fmt = RKNN_TENSOR_NHWC;
    // 允许 Runtime 转换类型和布局，并应用转换模型时配置的均值/标准差。
    // 此处不再手动归一化，避免同一操作执行两次。
    input.pass_through = 0;
    const auto inferenceStart=std::chrono::steady_clock::now();
    timings_.preprocessMs=std::chrono::duration<double,std::milli>(inferenceStart-start).count();
    requireSuccess(rknn_inputs_set(context_, 1, &input), "Set recognizer input");
    requireSuccess(rknn_run(context_, nullptr), "Run face recognizer");

    rknn_output output{};
    output.index = 0;
    output.want_float = 1; // INT8 输出由 Runtime 转换为浮点数。
    output.is_prealloc = 0;
    requireSuccess(rknn_outputs_get(context_, 1, &output, nullptr),
                   "Get recognizer output");
    OutputGuard outputGuard(context_, output);
    const auto postprocessStart=std::chrono::steady_clock::now();
    timings_.inferenceMs=std::chrono::duration<double,std::milli>(postprocessStart-inferenceStart).count();

    if (output.buf == nullptr
        || output.size < FaceMatcher::FeatureDim * sizeof(float)) {
        throw std::runtime_error("FaceRecognizer: incomplete output buffer");
    }
    const float* values = static_cast<const float*>(output.buf);
    // 必须先复制，函数结束时 outputGuard 会释放 Runtime 的缓冲区。
    std::vector<float> feature(values, values + FaceMatcher::FeatureDim);
    if (!FaceMatcher::isValidFeature(feature)) {
        throw std::runtime_error("FaceRecognizer: invalid feature vector");
    }
    timings_.postprocessMs=std::chrono::duration<double,std::milli>(
        std::chrono::steady_clock::now()-postprocessStart).count();
    return feature;
}

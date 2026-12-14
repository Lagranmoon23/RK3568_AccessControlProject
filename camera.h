#ifndef CAMERA_H
#define CAMERA_H

#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

// 普通 C++ 资源类：构造时打开并配置，析构时关闭。
// 由一个线程独占使用；当前由 CameraWorker 在采集线程中调用。
class Camera
{
public:
    struct ExposureState {
        int mode=1,exposure=100,gain=0;
        int minimum=1,maximum=5000,step=1;
        bool gainSupported=false;
    };
    Camera(int deviceIndex, int width, int height, int fps);
    ~Camera();

    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;
    Camera(Camera&&) = delete;
    Camera& operator=(Camera&&) = delete;

    bool isOpened() const;
    // 输出 OpenCV 原始 BGR 帧，不负责模型处理或界面显示。
    bool read(cv::Mat& frame);
    ExposureState exposureState();
    ExposureState beginSoftwareExposure();
    bool endSoftwareExposure() noexcept;
    int setExposure(int value);

private:
    cv::VideoCapture capture;
    int deviceIndex_=10;
    int controlFd_=-1;
    bool restorePending_=false;
    ExposureState savedExposure_;
    void openControls();
    int getControl(unsigned id);
    bool putControl(unsigned id,int value) noexcept;
};

#endif // CAMERA_H

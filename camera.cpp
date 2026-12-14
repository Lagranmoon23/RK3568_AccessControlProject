#include "camera.h"

#include <iostream>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdexcept>
#include <algorithm>
#include <string>

Camera::Camera(int deviceIndex, int width, int height, int fps)
    : deviceIndex_(deviceIndex)
{   
    capture.open(deviceIndex, cv::CAP_V4L2);
    if (capture.isOpened())
    {
        const bool formatSet = capture.set(cv::CAP_PROP_FOURCC,cv::VideoWriter::fourcc('M','J','P','G'));
        const bool widthSet = capture.set(cv::CAP_PROP_FRAME_WIDTH, width);
        const bool heightSet = capture.set(cv::CAP_PROP_FRAME_HEIGHT, height);
        const bool fpsSet = capture.set(cv::CAP_PROP_FPS, fps);

        // 不在打开时覆盖原曝光状态，软件 AE 启用前会保存并在关闭时恢复。

        if (!widthSet || !heightSet || !fpsSet ||!formatSet)
        {
            std::cerr << "Camera configuration rejected: format="<< formatSet
                      <<", width=" << widthSet
                      << ", height=" << heightSet << ", fps=" << fpsSet
                      << " (1=accepted, 0=rejected)" << std::endl;
        }

        // set 成功也不代表精确匹配；输出驱动回报值，便于手工核对。
        // FPS 是驱动报告的配置值，不是实际采集速度；0 可能表示无法查询。
        std::clog << "Camera requested: " << width << 'x' << height
                  << " @ " << fps << " FPS; driver reports: "
                  << capture.get(cv::CAP_PROP_FRAME_WIDTH) << 'x'
                  << capture.get(cv::CAP_PROP_FRAME_HEIGHT) << " @ "
                  << capture.get(cv::CAP_PROP_FPS) << " FPS" << std::endl;
    }
}

Camera::~Camera()
{
    if(!endSoftwareExposure()) std::cerr<<"Camera exposure restore failed"<<std::endl;
    capture.release();
    if(controlFd_>=0) ::close(controlFd_);
}

bool Camera::isOpened() const
{
    return capture.isOpened();
}

bool Camera::read(cv::Mat& frame)
{
    return capture.read(frame) && !frame.empty();
}

void Camera::openControls() {
    if(controlFd_>=0) return;
    const auto device=std::string("/dev/video")+std::to_string(deviceIndex_);
    controlFd_=::open(device.c_str(),O_RDWR|O_NONBLOCK|O_CLOEXEC);
    if(controlFd_<0) throw std::runtime_error("Cannot open V4L2 camera controls");
}
int Camera::getControl(unsigned id) {
    v4l2_control control{};control.id=id;
    if(ioctl(controlFd_,VIDIOC_G_CTRL,&control)<0) throw std::runtime_error("Cannot read V4L2 camera control");
    return control.value;
}
bool Camera::putControl(unsigned id,int value) noexcept {
    v4l2_control control{};control.id=id;control.value=value;
    return controlFd_>=0 && ioctl(controlFd_,VIDIOC_S_CTRL,&control)==0;
}
Camera::ExposureState Camera::exposureState() {
    openControls();ExposureState state;
    v4l2_queryctrl query{};query.id=V4L2_CID_EXPOSURE_ABSOLUTE;
    if(ioctl(controlFd_,VIDIOC_QUERYCTRL,&query)<0 || (query.flags&(V4L2_CTRL_FLAG_DISABLED|V4L2_CTRL_FLAG_READ_ONLY)))
        throw std::runtime_error("Camera has no writable absolute exposure control");
    state.minimum=query.minimum;state.maximum=query.maximum;state.step=query.step;
    state.mode=getControl(V4L2_CID_EXPOSURE_AUTO);
    state.exposure=getControl(V4L2_CID_EXPOSURE_ABSOLUTE);
    query={};query.id=V4L2_CID_GAIN;
    state.gainSupported=ioctl(controlFd_,VIDIOC_QUERYCTRL,&query)==0
        && !(query.flags&(V4L2_CTRL_FLAG_DISABLED|V4L2_CTRL_FLAG_READ_ONLY));
    if(state.gainSupported) state.gain=getControl(V4L2_CID_GAIN);
    return state;
}
Camera::ExposureState Camera::beginSoftwareExposure() {
    if(restorePending_) return exposureState();
    savedExposure_=exposureState();restorePending_=true;
    try {
        if(!putControl(V4L2_CID_EXPOSURE_AUTO,V4L2_EXPOSURE_MANUAL)
            || (savedExposure_.gainSupported && !putControl(V4L2_CID_GAIN,savedExposure_.gain)))
            throw std::runtime_error("Cannot enable manual exposure with fixed gain");
        auto state=exposureState();
        if(state.mode!=V4L2_EXPOSURE_MANUAL
            || (state.gainSupported && state.gain!=savedExposure_.gain))
            throw std::runtime_error("Camera rejected software AE control mode");
        return state;
    } catch(...) {endSoftwareExposure();throw;}
}
int Camera::setExposure(int value) {
    if(!restorePending_) throw std::logic_error("Software exposure is not active");
    value=std::max(savedExposure_.minimum,std::min(savedExposure_.maximum,value));
    if(!putControl(V4L2_CID_EXPOSURE_ABSOLUTE,value)) throw std::runtime_error("V4L2 exposure write failed");
    if(savedExposure_.gainSupported && getControl(V4L2_CID_GAIN)!=savedExposure_.gain
        && !putControl(V4L2_CID_GAIN,savedExposure_.gain)) throw std::runtime_error("Cannot maintain fixed gain");
    return getControl(V4L2_CID_EXPOSURE_ABSOLUTE);
}
bool Camera::endSoftwareExposure() noexcept {
    if(!restorePending_) return true;
    bool ok=putControl(V4L2_CID_EXPOSURE_AUTO,V4L2_EXPOSURE_MANUAL);
    ok=putControl(V4L2_CID_EXPOSURE_ABSOLUTE,savedExposure_.exposure) && ok;
    if(savedExposure_.gainSupported) ok=putControl(V4L2_CID_GAIN,savedExposure_.gain) && ok;
    ok=putControl(V4L2_CID_EXPOSURE_AUTO,savedExposure_.mode) && ok;
    if(ok) restorePending_=false;
    return ok;
}

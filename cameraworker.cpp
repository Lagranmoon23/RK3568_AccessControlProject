#include "cameraworker.h"

#include <QThread>
#include <QDebug>
#include <QElapsedTimer>
#include <utility>
#include <exception>
#include <stdexcept>
#include <algorithm>

CameraWorker::CameraWorker(std::shared_ptr<LatestFrameBuffer> buffer, QObject *parent)
    : QObject(parent), buffer(std::move(buffer))
{
}

CameraWorker::~CameraWorker()
{
    stopCapture();

}

void CameraWorker::startCapture()
{
    if (buffer->isStopped() || QThread::currentThread()->isInterruptionRequested())
        return;

    if (camera)
    {
        return;
    }


    try {
        camera.reset(new Camera(10, 1280, 720, 30));
    } catch(const std::exception& e) {
        buffer->stop();
        emit errorOccurred(QStringLiteral("相机初始化失败：")+e.what());
        return;
    }


    if (!camera->isOpened())
    {
        camera.reset();
        buffer->stop();

        emit errorOccurred("相机启动失败");

        return;
    }

    setAutoExposureEnabled(autoExposureRequested);

    timer = new QTimer(this);

    connect(timer,
            &QTimer::timeout,
            this,
            &CameraWorker::captureFrame);

    timer->start(33);
    emit initialized(); // 不把thread.start误认为设备已经打开成功。
}

void CameraWorker::captureFrame()
{
    if (buffer->isStopped() || QThread::currentThread()->isInterruptionRequested())
    {
        stopCapture();
        return;
    }

    if (!camera)
    {
        return;
    }

    cv::Mat frame;

    QElapsedTimer captureTimer;

    captureTimer.start();


    try {
        if (!camera->read(frame)) {
            if(++consecutiveReadFailures>=5) {
                stopCapture();buffer->stop();emit errorOccurred("相机连续取帧失败，请检查 USB 连接并重新启动应用");
            }
            return;
        }
        consecutiveReadFailures=0;
    } catch(const std::exception& e) {
        stopCapture();buffer->stop();emit errorOccurred(QStringLiteral("相机采集异常：")+e.what());return;
    }

    // 先结束取帧计时，避免诊断统计和日志影响 Capture 数值。
    const double captureMs =
        captureTimer.nsecsElapsed() / 1000000.0;

    // 仅诊断第1/30/60/90个成功帧，区分启动黑帧与持续黑帧。
    static int diagnosticFrameCount = 0;
    if (diagnosticFrameCount < 90)
    {
        ++diagnosticFrameCount;
        if (diagnosticFrameCount == 1 || diagnosticFrameCount == 30
            || diagnosticFrameCount == 60 || diagnosticFrameCount == 90)
        {
            const cv::Scalar mean = cv::mean(frame);
            qWarning() << "Camera sample:" << diagnosticFrameCount
                       << frame.cols << "x" << frame.rows
                       << "channels:" << frame.channels()
                       << "mean BGR:" << mean[0] << mean[1] << mean[2];
        }
    }

    const qint64 receivedAt=LatestFrameBuffer::monotonicMs();
    adjustExposure(frame,receivedAt);
    if(buffer->publish(frame, captureMs, receivedAt))
        emit frameAvailable();
}

void CameraWorker::setAutoExposureEnabled(bool enabled)
{
    autoExposureRequested=enabled;
    exposureController.reset();
    try {
        if(camera && enabled && !autoExposureActive) {
            const auto state=camera->beginSoftwareExposure();
            exposureController.configure(state.minimum,state.maximum,state.step);
            exposureTelemetry.minimum=exposureController.minimum();
            exposureTelemetry.maximum=exposureController.maximum();
            exposureTelemetry.gain=state.gain;
            const int bounded=std::max(exposureController.minimum(),std::min(exposureController.maximum(),state.exposure));
            exposureTelemetry.exposure=camera->setExposure(bounded);
            if(bounded!=state.exposure) exposureController.applied(LatestFrameBuffer::monotonicMs());
            autoExposureActive=true;
        } else if(camera && !enabled) {
            if(!camera->endSoftwareExposure()) throw std::runtime_error("Camera exposure restore failed");
            exposureTelemetry.exposure=camera->exposureState().exposure;
            autoExposureActive=false;
        }
        exposureTelemetry.enabled=autoExposureActive;
        exposureTelemetry.error.clear();
    } catch(const std::exception& e) {
        autoExposureActive=false;autoExposureRequested=false;
        const bool restored=!camera || camera->endSoftwareExposure();
        exposureTelemetry.enabled=false;
        exposureTelemetry.error=QString::fromUtf8(e.what())+(restored ? QString():QStringLiteral("；原参数恢复失败"));
    }
    exposureTelemetry.measurement=AutoExposure::Measurement();
    exposureTelemetry.measuredAtMs=LatestFrameBuffer::monotonicMs();
    emit exposureUpdated(exposureTelemetry);
}

void CameraWorker::updateMeteringRegion(const QRect& region,qint64 capturedAtMs,const QSize& sourceSize)
{
    faceRegion=region;faceCapturedAtMs=capturedAtMs;faceSourceSize=sourceSize;
}

void CameraWorker::adjustExposure(const cv::Mat& frame,qint64 nowMs)
{
    if(!autoExposureActive || !camera) return;
    const qint64 age=nowMs-faceCapturedAtMs;
    const bool useFace=age>=0 && age<=500 && faceSourceSize==QSize(frame.cols,frame.rows)
        && !faceRegion.isEmpty();
    const cv::Rect region=useFace ? cv::Rect(faceRegion.x(),faceRegion.y(),faceRegion.width(),faceRegion.height()):cv::Rect();
    try {
        auto measurement=exposureController.update(frame,region,exposureTelemetry.exposure,nowMs);
        if(!measurement.measured) return;
        const auto state=camera->exposureState();
        if(state.mode!=1) throw std::runtime_error("Camera left manual exposure mode");
        if(measurement.suggestedExposure!=exposureTelemetry.exposure || state.gain!=exposureTelemetry.gain) {
            const int actual=camera->setExposure(measurement.suggestedExposure);
            if(actual!=exposureTelemetry.exposure || state.gain!=exposureTelemetry.gain) exposureController.applied(nowMs);
            exposureTelemetry.exposure=actual;
        }
        exposureTelemetry.measurement=measurement;
        exposureTelemetry.sourceSize=QSize(frame.cols,frame.rows);
        exposureTelemetry.measuredAtMs=nowMs;
        exposureTelemetry.enabled=true;
        emit exposureUpdated(exposureTelemetry);
    } catch(const std::exception& e) {
        const QString error=QString::fromUtf8(e.what());
        setAutoExposureEnabled(false);
        exposureTelemetry.error=error+(exposureTelemetry.error.isEmpty() ? QString():QStringLiteral("；")+exposureTelemetry.error);
        emit exposureUpdated(exposureTelemetry);
    }
}

void CameraWorker::stopCapture()
{
    if(timer)
    {
        timer->stop();

        timer->deleteLater();

        timer=nullptr;
    }

    camera.reset();

}


#ifndef CAMERAWORKER_H
#define CAMERAWORKER_H

#include <QObject>
#include <QTimer>
#include <QString>
#include <QRect>
#include <QSize>
#include <QMetaType>
#include <memory>

#include "camera.h"
#include "latestframebuffer.h"
#include "autoexposure.h"

struct ExposureTelemetry {
    bool enabled=false;
    int exposure=100,gain=0,minimum=10,maximum=300;
    AutoExposure::Measurement measurement;
    qint64 measuredAtMs=0;
    QSize sourceSize;
    QString error;
};
Q_DECLARE_METATYPE(ExposureTelemetry)

class CameraWorker : public QObject
{
    Q_OBJECT
public:
    explicit CameraWorker(std::shared_ptr<LatestFrameBuffer> buffer, QObject *parent = nullptr);

    ~CameraWorker();

public slots:
    void startCapture();

    void stopCapture();
    void setAutoExposureEnabled(bool enabled);
    void updateMeteringRegion(const QRect& region,qint64 capturedAtMs,const QSize& sourceSize);

private slots:
    void captureFrame();

signals:
    void initialized(); // 摄像头打开且采集定时器建立后通知界面就绪。
    void frameAvailable(); // 只通知调度，不通过信号传递整张图像。
    void exposureUpdated(const ExposureTelemetry& telemetry);
    void errorOccurred(const QString &message);

private:
    std::shared_ptr<LatestFrameBuffer> buffer;
    std::unique_ptr<Camera> camera;

    QTimer* timer=nullptr;
    int consecutiveReadFailures=0;
    bool autoExposureRequested=true;
    bool autoExposureActive=false;
    AutoExposure exposureController;
    ExposureTelemetry exposureTelemetry;
    QRect faceRegion;
    QSize faceSourceSize;
    qint64 faceCapturedAtMs=0;
    void adjustExposure(const cv::Mat& frame,qint64 nowMs);
};

#endif // CAMERAWORKER_H

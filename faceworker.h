#ifndef FACEWORKER_H
#define FACEWORKER_H
#include <QMetaType>
#include <QObject>
#include <QString>
#include <memory>
#include <vector>
#include "facedetector.h"
#include "facerecognizer.h"
#include "latestframebuffer.h"

struct FaceAnalysis {
    FaceDetector::Result detection;
    std::vector<float> feature; // 已归一化，不共享可变模型缓冲区。
    cv::Rect targetBox;
    double alignmentMs = 0;
    double recognitionMs = 0;
    double totalMs = 0;
    QString error;
};
Q_DECLARE_METATYPE(FaceDetector::Result)
Q_DECLARE_METATYPE(FaceAnalysis)

class FaceWorker : public QObject {
    Q_OBJECT
public:
    explicit FaceWorker(std::shared_ptr<LatestFrameBuffer> buffer, QObject* parent=nullptr);
    ~FaceWorker();
public slots:
    void initialize();
    void shutdown(); // 在推理线程释放两个模型，之后退出事件循环。
    void processFrame(quint64 generation,bool extractFeature);
signals:
    void initialized(bool success, const QString& message);
    void resultReady(const FaceAnalysis& result, quint64 generation);
private:
    std::shared_ptr<LatestFrameBuffer> buffer;
    quint64 lastFrameId = 0;
    std::unique_ptr<FaceDetector> detector;
    std::unique_ptr<FaceRecognizer> recognizer;
};
#endif

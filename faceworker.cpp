#include "faceworker.h"
#include "facealigner.h"
#include "facematcher.h"
#include "appconfig.h"
#include <QThread>
#include <QElapsedTimer>
#include <utility>
#include <stdexcept>

FaceWorker::FaceWorker(std::shared_ptr<LatestFrameBuffer> buffer, QObject* parent)
    : QObject(parent), buffer(std::move(buffer)) {}
FaceWorker::~FaceWorker() {
    // Worker 在线程结束时 deleteLater，两个上下文也在推理线程释放。
    recognizer.reset(); detector.reset();
}
void FaceWorker::shutdown() { // 队列槽在当前推理结束之后执行，不强杀NPU调用。
    recognizer.reset(); // 在创建模型的线程中释放特征模型资源。
    detector.reset(); // 同样释放检测模型上下文。
    QThread::currentThread()->quit(); // 清理完成后结束当前线程事件循环。
} // 析构时再次reset空指针也安全。
void FaceWorker::initialize() {
    if (buffer->isStopped() || QThread::currentThread()->isInterruptionRequested()) return;
    try {
        detector.reset(new FaceDetector(AppConfig::detectorPath().toLocal8Bit().constData()));
        if (!detector->isReady()) throw std::runtime_error("RetinaFace initialization failed");
        recognizer.reset(new FaceRecognizer(AppConfig::recognizerPath().toStdString()));
        emit initialized(true, QStringLiteral("人脸检测与识别模型已就绪"));
    } catch (const std::exception& e) {
        recognizer.reset(); detector.reset();
        emit initialized(false, QString::fromUtf8(e.what()));
    }
}
void FaceWorker::processFrame(quint64 generation,bool extractFeature) {
    FaceAnalysis analysis;
    LatestFrameBuffer::FramePacket packet;
    if (!buffer->isStopped() && !QThread::currentThread()->isInterruptionRequested()
        && buffer->readIfNew(lastFrameId, packet)) {
        QElapsedTimer total; total.start();
        try {
            if (!detector || !recognizer) throw std::runtime_error("Face models unavailable");
            analysis.detection = detector->detect(packet.frame);
            if (analysis.detection.status != 0) throw std::runtime_error("RetinaFace inference failed");
            const auto& faces = analysis.detection.faces;
            int nearest = -1;
            double largest = 0;
            for (int i=0; i<faces.count; ++i) {
                const auto& b=faces.object[i].box;
                const double area=static_cast<double>(b.right-b.left)*(b.bottom-b.top);
                if (b.right>b.left && b.bottom>b.top && area>largest) { largest=area; nearest=i; }
            }
            if (nearest>=0) {
                const auto& face=faces.object[nearest];
                analysis.targetBox = cv::Rect(cv::Point(face.box.left,face.box.top),
                                             cv::Point(face.box.right,face.box.bottom))
                                     & cv::Rect(0,0,packet.frame.cols,packet.frame.rows);
                bool inside=analysis.targetBox.width>=40 && analysis.targetBox.height>=40;
                std::vector<cv::Point2f> points;
                for (int i=0;i<5;++i) {
                    points.emplace_back(face.ponit[i].x,face.ponit[i].y);
                    inside=inside && face.ponit[i].x>=0 && face.ponit[i].x<packet.frame.cols
                                  && face.ponit[i].y>=0 && face.ponit[i].y<packet.frame.rows;
                }
                if (inside && extractFeature) {
                    QElapsedTimer timer; timer.start();
                    cv::Mat aligned;
                    if (!FaceAligner::align(packet.frame,points,aligned))
                        throw std::runtime_error("Face alignment failed");
                    analysis.alignmentMs=timer.nsecsElapsed()/1e6;
                    timer.restart();
                    analysis.feature=recognizer->extract(aligned);
                    if (!FaceMatcher::l2Normlize(analysis.feature))
                        throw std::runtime_error("Feature normalization failed");
                    analysis.recognitionMs=timer.nsecsElapsed()/1e6;
                }
            }
        } catch (const std::exception& e) {
            analysis.feature.clear();
            analysis.error=QString::fromUtf8(e.what());
        }
        analysis.totalMs=total.nsecsElapsed()/1e6;
        analysis.detection.frameId=packet.frameId;
        analysis.detection.capturedAtMs=packet.capturedAtMs;
        analysis.detection.sourceSize=packet.frame.size();
    }
    // 无新帧或异常也必须回应，解开 GUI 的 inferenceBusy。
    analysis.detection.rgb.release();
    emit resultReady(analysis,generation);
}

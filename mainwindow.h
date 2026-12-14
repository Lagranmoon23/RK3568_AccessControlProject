#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <memory>
#include <QThread>
#include <QPointer>
#include "faceworker.h"
#include "facedatabase.h"
#include "verificationgate.h"
#include "performancestats.h" // 统计状态在 GUI 线程汇总，不跨线程共享可变容器。
#include "performancetest.h" // 一键性能测试独立导出本轮报告。
#include "performancelog.h" // 将性能文件写入与统计计算分离，普通成员自动管理文件生命周期。

#include "facedetector.h"
#include "latestframebuffer.h"

class QCloseEvent; // 前置声明关闭事件，退出流程由窗口统一调度。
class QLabel;
class QStackedWidget;
class QTimer;
class QToolButton;
class PasswordPage;
class EnrollmentDialog;
class PersonDialog;
class RFIDWorker;
class AccessController;
class ServoWorker; // 前置声明，硬件实现只在源文件中引入。
class AccessRecordsDialog; // 记录窗口只在需要查看时创建，不改变主界面布局。

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr, bool startCamera = true);
    ~MainWindow();

protected: // 接管正常关闭，避免在析构函数里长时间阻塞界面。
    void closeEvent(QCloseEvent* event) override; // 工作线程结束后才允许窗口真正销毁。
private:
    void updateStartupControls(); // 根据模块就绪状态启用对应按钮。
    void beginShutdown(); // 幂等地停止新业务并通知工作线程清理。
    void finishShutdownIfReady(); // 非阻塞检查线程退出，完成后重新发起关闭。
    bool threadsStopped(); // 确认线程原生清理也结束，避免销毁运行中的QThread。
    friend class DoorLearningTests; // 集成测试通过真实 Worker 验证界面业务链路。
    void setupPages();
    void setupDatabase();
    void printRecentAccessRecords(); // 独立查询并打印最近记录，让构造函数只负责安排初始化顺序。
    void setupRecordsMenu(); // 在菜单栏提供记录入口，保留现有九宫格按钮。
    void openAccessRecords(); // 统一处理窗口复用、刷新和数据库可用性判断。
    void setupAccessController();
    void reloadPeople();
    void openEnrollment(const QString& number = QString());
    void openPeople();
    void setFaceStatus(const QString& message, bool success=false);
    void invalidateFaceResults();
    void handleRecognition(const FaceAnalysis& analysis);
    void authorize(const QString& number, const QString& name, const QString& method);
    bool faceProcessingNeeded() const;
    void setupRfidThread();
    void startCardOperation(int mode);
    void onCard(const QString& uid);
    void setupPreview();
    void setupFaceThread();
    void setupMainPage();
    void setupCameraThread();
    void setupPreviewTimer();
    void setupPerformanceTestButton(); // 底部增加一键测试入口，不改九宫格按钮。
    void togglePerformanceTest(); // 点击开始，测试中再次点击则提前结束。
    void updatePerformanceTest(); // 每秒记录条件、刷新倒计时并自动结束。
    void finishPerformanceTest(const QString& reason, bool notify); // 统一处理手动、自动和退出时导出。
    QString performanceTestConditions() const; // 报告记录当前工作模式和显示尺寸。
    void setupPerformanceTimer(); // 用独立一秒定时器汇总，摄像头无帧时也能报告零吞吐。

    QWidget* createActionPanel();
    void connectActionButton(QToolButton* button, const QString& name);
    void connectPasswordPage();

    void drawDetectionResults(cv::Mat& rgb, const FaceDetector::Result& result);
    void displayFrame(const cv::Mat& rgb);
    void refreshCameraFrame();
    void scheduleInference();

    Ui::MainWindow *ui;

    // 必须活到消费者线程退出之后；Worker 同时持有 shared_ptr。
    std::shared_ptr<LatestFrameBuffer> frameBuffer;
    quint64 guiLastFrameId = 0;
    cv::Mat previewBgrScratch; // GUI独占的预览尺寸缓冲，复用内存，不修改共享原帧。
    cv::Mat previewRgbScratch; // 只转换显示需要的像素，模型仍使用完整原始BGR帧。
    QTimer* previewTimer = nullptr;
    QTimer* performanceTimer = nullptr; // 只负责每秒汇总，不向工作线程发送额外采集请求。
    PerformanceStats performance; // 最近一分钟的有限计时样本与每秒计数。
    PerformanceTest performanceTest; // 本轮报告独立统计，不清空持续性能日志。
    QToolButton* performanceTestButton = nullptr; // 显示开始、结束和剩余时间。
    PerformanceLog performanceLog; // 每次运行独立保存UTF-8性能文本，退出时自动关闭。
    bool shutdownComplete = false; // 只有工作线程全部结束才允许正常关闭。
    bool cameraReady = false; // 区分请求启动与摄像头实际就绪。
    QTimer* shutdownTimer = nullptr; // 退出时检查线程状态，不阻塞GUI事件循环。
    qint64 shutdownStartedAt = 0; // 用单调时间判断清理是否耗时过长。
    bool closing = false; // 只在 GUI 线程使用，不需要 atomic
    bool cameraEnabled = true;
    bool autoExposureEnabled = true;
    QToolButton* exposureButton = nullptr;
    QString exposureStatusText;
    QString exposureTestDetails = QStringLiteral("尚无曝光测量"); // 测试报告复用已收到的AE数据，不额外读取设备。
    QRect meteringRegion;
    QSize meteringSourceSize;
    bool meteringFace = false;
    qint64 meteringUpdatedAt = 0;

    QThread cameraThread;
    QThread faceThread;
    QThread rfidThread;
    QThread servoThread; // 独立运行舵机文件操作及动作定时器。
    ServoWorker* servoWorker = nullptr; // 生命周期交给线程结束时的 deleteLater 管理。
    bool servoHardwareEnabled = false; // 区分定时舵机演示与离线模拟，日志不混写。
    RFIDWorker* rfidWorker = nullptr;
    int cardMode = 0; // 0=暂停，1=核验，2=绑定；仅 GUI 线程访问。
    QString cardPerson;
    qint64 cardDeadline = 0;
    qint64 cardCooldownUntil = 0;

    std::unique_ptr<FaceDatabase> database;
    std::vector<PersonRecord> peopleCache;
    std::vector<std::vector<float>> templates;
    std::vector<int> templatePeople;
    VerificationGate verificationGate;
    QPointer<EnrollmentDialog> enrollmentDialog;
    QPointer<PersonDialog> personDialog;
    QPointer<AccessRecordsDialog> accessRecordsDialog; // 窗口删除时自动置空，避免重复打开或悬空指针。
    qint64 enrollmentRequestedAt = 0;
    qint64 enrollmentDeadline = 0;
    qint64 statusHoldUntil = 0;
    QToolButton* faceVerifyButton = nullptr;
    double latestPipelineMs = 0;
    double latestRecognitionMs = 0;

    bool faceModelReady=false;

    bool inferenceBusy=false;
    quint64 inferenceLastFrameId=0;

    quint64 detectionGeneration=0;

    bool detectionEnabled = false;
    QLabel* preview = nullptr;
    QLabel* statusLabel = nullptr;
    QLabel* doorStateLabel = nullptr;
    AccessController* accessController = nullptr;
    QStackedWidget* stackedWidget = nullptr;
    QWidget* mainPage = nullptr;
    PasswordPage* passwordPage = nullptr;
    FaceDetector::Result latestResult;

private slots:
    void OnPasswordPageExit();
    void OnPasswordVerified();
    void OnPasswordChanged();
    void onFaceResult(const FaceAnalysis &analysis,quint64 generation);

signals:
    void requestWorkerShutdown(); // 各Worker在自己的线程内清理资源并退出事件循环。
    void requestInference(quint64 generation,bool extractFeature);
    // 三种核验结果统一送往 AccessController，不直接操作 PWM。
    void identityAuthorized(const QString& number, const QString& name, const QString& method);
    void requestCardReader(bool enabled);
    void requestAutoExposure(bool enabled);
    void requestMeteringRegion(const QRect& region,qint64 capturedAtMs,const QSize& sourceSize);
};

#endif // MAINWINDOW_H

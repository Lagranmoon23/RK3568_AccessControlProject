#include "mainwindow.h"
#include "./ui_mainwindow.h"
#include "passwordpage.h"
#include "cameraworker.h"
#include "faceworker.h"
#include "facematcher.h"
#include "persondialog.h"
#include "appconfig.h"
#include "rfidworker.h"
#include "accesscontroller.h"
#include "doorsimulator.h"
#include "servoworker.h" // GUI 只调度 Worker，不直接在构造函数写 PWM。
#include "accessrecordsdialog.h" // 记录展示由独立窗口负责，主窗口只负责打开与生命周期。
#include <QMessageBox> // 完成后直接显示报告路径和打开入口。
#include <QPushButton> // 使用消息框的打开日志与目录按钮。
#include <QDesktopServices> // 用户点击后调用桌面编辑器或文件管理器。
#include <QUrl> // 将本地日志路径转换为桌面服务支持的URL。
#include <QCloseEvent> // 正常退出先清理，再接受关闭事件。
#include <QMenuBar> // 在已有菜单栏添加记录入口，不调整九宫格控件。
#include <QMenu> // 创建记录菜单及操作项。
#include <QAction> // 将菜单点击连接到打开窗口的成员函数。

#include <QLabel>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QVBoxLayout>
#include <QSizePolicy>
#include <QStringList>
#include <QToolButton>
#include <QIcon>
#include <QSize>
#include <QImage>
#include <QPixmap>
#include <QDebug>
#include <QElapsedTimer> // 用单调高精度计时测量界面处理和模板匹配，不用日历时间计算耗时。
#include <QFileInfo> // 从已有数据库路径定位同级日志目录，遵循用户的数据目录配置。
#include <QStackedWidget>
#include <QTimer>
#include <QStatusBar>
#include <QInputDialog>
#include <exception>
#include <QSignalBlocker>
#include <opencv2/imgproc.hpp>
#include <algorithm>

MainWindow::MainWindow(QWidget *parent, bool startCamera)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , frameBuffer(std::make_shared<LatestFrameBuffer>())
{
    cameraEnabled=startCamera;
    ui->setupUi(this);


    // 原来的局部 Servo 诊断块已移除，改为独立线程长期持有硬件对象。
    setupPages();
    setupPreview();
    setupMainPage();
    connectPasswordPage();
    setupDatabase();
    printRecentAccessRecords(); // 数据库初始化后查询最近十条记录，只在启动时打印一次。
    setupRecordsMenu(); // 数据库就绪后建立通行记录窗口入口。
    setupAccessController();
    resize(1000, 600);

    setupFaceThread();

    if(startCamera) setupCameraThread();
    setupPreviewTimer();
    setupPerformanceTimer(); // 初始化完成后启用每秒汇总，不增加逐帧日志。
    setupRfidThread();
    setupPerformanceTestButton(); // 在资源初始化完成后接入一键测试UI，不自动开始测试。
    updateStartupControls(); // 初始禁用尚未准备好的模块，随后由就绪信号更新。
}

void MainWindow::setupDatabase()
{
    try {
        database.reset(new FaceDatabase(AppConfig::databasePath(),AppConfig::modelKey()));
        reloadPeople();
    } catch(const std::exception& e) {
        database.reset(); // 加载人员失败也视为数据库未就绪，避免留下非空但不可用对象。
        peopleCache.clear(); templates.clear(); templatePeople.clear(); // 不继续使用未完整加载的模板。
        setFaceStatus(QStringLiteral("人员数据库不可用：")+QString::fromUtf8(e.what()));
        qWarning()<<"Database:"<<e.what();
    }
}

void MainWindow::printRecentAccessRecords() // 查询展示逻辑单独封装，便于后续改成表格显示。
{ // 查询函数开始。
    if (!database) // 数据库初始化失败时不能解引用空指针。
        return; // 跳过查询，初始化失败原因已由 setupDatabase 输出。
    try // 查询可能抛出异常，需要在界面线程内处理。
    { // 正常查询流程开始。
        const auto records = database->recentAccessRecords(10); // 使用现有接口读取最近十条事件，按记录编号倒序返回。
        qDebug() << "记录数量：" << static_cast<int>(records.size()); // 显示查询数量，零条说明当前数据库还没有事件记录。
        for (const auto& record : records) // 使用常量引用遍历，避免逐条复制记录。
        { // 单条记录的展示开始。
            qDebug() << record.createdAt << record.number << record.name << record.method << record.event; // 打印时间、人员编号、姓名、核验方式及事件。
        } // 当前记录处理结束。
    } // 正常查询流程结束。
    catch (const std::exception& error) // 捕获数据库接口报告的错误，避免影响后续启动。
    { // 异常处理开始。
        qWarning() << "查询通行记录失败：" << error.what(); // 输出具体失败原因，供用户运行时定位。
    } // 异常处理结束。
} // 查询函数结束。

void MainWindow::setupRecordsMenu() // 菜单入口单独封装，保持构造函数清晰。
{ // 菜单初始化开始。
    auto* menu = menuBar()->addMenu(QStringLiteral("记录")); // 添加菜单，不替换已有主页面和按钮。
    auto* action = menu->addAction(QStringLiteral("通行记录")); // 提供明确的记录查询入口。
    action->setObjectName("showAccessRecords"); // 设置名字以便后续定位。
    connect(action, &QAction::triggered, this, &MainWindow::openAccessRecords); // 点击后在 GUI 线程打开记录窗口。
} // 菜单初始化结束。
void MainWindow::openAccessRecords() // 使用主线程已有数据库，不跨线程复用 SQLite 连接。
{ // 打开记录窗口开始。
    if (closing) return; // 退出过程中不创建新窗口。
    if (!database) { setFaceStatus("数据库不可用，无法查看通行记录"); return; } // 明确说明无法打开的原因。
    if (!accessRecordsDialog) accessRecordsDialog = new AccessRecordsDialog(*database, this); // 只创建一个窗口，父窗口管理其生命周期。
    else accessRecordsDialog->reload(); // 已经存在时更新记录，不重复建立窗口。
    accessRecordsDialog->show(); // 使用非模态窗口，主界面核验和读卡继续运行。
    accessRecordsDialog->raise(); // 再次打开时将已有窗口置前。
    accessRecordsDialog->activateWindow(); // 将键盘焦点交给记录窗口。
} // 打开记录窗口结束。

void MainWindow::setupAccessController()
{
    qRegisterMetaType<AccessRecord>("AccessRecord");
    qRegisterMetaType<AccessController::State>("AccessController::State");
    accessController = new AccessController(this);
    const QString mode = qEnvironmentVariable("DOORLEARNING_SERVO_MODE", "hardware"); // 正常运行默认接入真实 PWM。
    servoHardwareEnabled = cameraEnabled && mode == "hardware"; // 无摄像头的离线构造不操作硬件，方便软件实验。
    doorStateLabel = new QLabel(servoHardwareEnabled ? QStringLiteral("舵机：初始化中") : QStringLiteral("模拟门控：已关闭"), this); // 区分执行器类型。
    doorStateLabel->setObjectName("doorStateLabel");
    doorStateLabel->setToolTip(servoHardwareEnabled ? "连续旋转舵机，只有定时动作完成回报，没有角度或门位置反馈" : "离线模拟器，不访问 PWM"); // 不将逻辑状态冒充传感器数据。
    statusBar()->addPermanentWidget(doorStateLabel);

    connect(this, &MainWindow::identityAuthorized, accessController, &AccessController::requestAccess);
    if (servoHardwareEnabled) // 真实启动时使用独立舵机线程。
    { // 硬件分支开始。
        accessController->setActuatorReady(false); // 初始化完成前不接受开门请求。
        servoWorker = new ServoWorker(qEnvironmentVariable("DOORLEARNING_PWM_CHIP", "/sys/class/pwm/pwmchip0")); // 路径可覆盖，但资源类仍核对 PWM3 地址。
        servoWorker->moveToThread(&servoThread); // 将后续槽和子定时器放在舵机线程。
        connect(&servoThread, &QThread::started, servoWorker, &ServoWorker::initialize, Qt::QueuedConnection); // 线程启动后才初始化硬件。
        connect(accessController, &AccessController::requestOpen, servoWorker, &ServoWorker::open, Qt::QueuedConnection); // 开动作不占用 GUI。
        connect(accessController, &AccessController::requestClose, servoWorker, &ServoWorker::close, Qt::QueuedConnection); // 关动作同样异步执行。
        connect(accessController, &AccessController::requestStop, servoWorker, &ServoWorker::stop, Qt::QueuedConnection); // 超时或故障时中断运动。
        connect(servoWorker, &ServoWorker::opened, accessController, &AccessController::onOpened, Qt::QueuedConnection); // 回报本轮定时开动作完成。
        connect(servoWorker, &ServoWorker::closed, accessController, &AccessController::onClosed, Qt::QueuedConnection); // 回报定时关动作完成。
        connect(servoWorker, &ServoWorker::actuatorError, accessController, &AccessController::onActuatorError, Qt::QueuedConnection); // 写入失败进入控制器故障状态。
        connect(servoWorker, &ServoWorker::initialized, this, [this](bool success, const QString& message) { // 初始化结果返回 GUI。
            if (closing) return; // 退出期间忽略就绪消息。
            accessController->setActuatorReady(success); // 只有成功才允许接收核验请求。
            if (success) doorStateLabel->setText("舵机：就绪（逻辑关闭）"); // 初始化中位不等于知道真实门位置。
            else { accessController->actuatorUnavailable(message); doorStateLabel->setToolTip(message); setFaceStatus("舵机不可用：" + message); } // 错误保留在提示中，不静默退回模拟。
        }, Qt::QueuedConnection); // 始终在 GUI 中更新控件。
        connect(this, &MainWindow::requestWorkerShutdown, servoWorker, [this] { // 通过队列在硬件线程清理。
            servoWorker->shutdown(); // 优先取消动作并提交停止脉宽。
            QThread::currentThread()->quit(); // 资源释放后才退出事件循环。
        }, Qt::QueuedConnection); // GUI不再使用阻塞调用等待舵机。
        connect(&servoThread, &QThread::finished, servoWorker, &QObject::deleteLater); // 在正确线程释放硬件所有者。
        servoThread.start(); // 启动事件循环，首次只输出中位停止信号。
    } // 硬件分支结束。
    else // 软件实验保留可显式选择的模拟器。
    { // 模拟分支开始。
        auto* simulator = new DoorSimulator(200, this); // 不创建 Servo 对象，不访问 sysfs。
        connect(accessController, &AccessController::requestOpen, simulator, &DoorSimulator::open); // 模拟开动作回报。
        connect(accessController, &AccessController::requestClose, simulator, &DoorSimulator::close); // 模拟关动作回报。
        connect(simulator, &DoorSimulator::opened, accessController, &AccessController::onOpened); // 模拟状态流转。
        connect(simulator, &DoorSimulator::closed, accessController, &AccessController::onClosed); // 模拟关闭确认。
        if (mode != "hardware" && mode != "simulation") // 拼错的模式不能当作模拟成功。
            QTimer::singleShot(0, this, [this] { accessController->actuatorUnavailable("未知的舵机模式，请使用 hardware 或 simulation"); }); // 等公共日志与状态连接完成后再报告。
    } // 执行器连接结束。

    connect(accessController, &AccessController::stateChanged, this, [this](AccessController::State state) {
        if (closing) return;
        doorStateLabel->setText((servoHardwareEnabled ? QStringLiteral("定时门控：") : QStringLiteral("模拟门控：")) + AccessController::stateText(state)); // 硬件状态仍是逻辑状态。
    });
    connect(accessController, &AccessController::accessAccepted, this,
            [this](const QString&, const QString& name, const QString& method) {
        if (closing) return;
        statusHoldUntil = LatestFrameBuffer::monotonicMs() + 3000;
        setFaceStatus(method + "核验通过：" + name + (servoHardwareEnabled ? "（定时舵机演示）" : "（模拟开门）"), true); // 不声称精确转到某个角度。
    });
    connect(accessController, &AccessController::requestIgnored, this, [this](const QString& reason) {
        if (!closing) setFaceStatus("核验请求已忽略：" + reason);
    });
    connect(accessController, &AccessController::eventOccurred, this, [this](const AccessRecord& record) {
        try {
            if (!database) { qWarning() << "Access log unavailable: database not ready"; return; }
            auto entry = record;
            entry.actuator = servoHardwareEnabled ? "continuous_servo_timed" : "simulation"; // 区分真实 PWM 定时动作与纯软件回报。
            if (servoHardwareEnabled && (entry.event == "opened" || entry.event == "closed")) entry.detail += "；仅定时动作完成，无角度或门位置反馈"; // 保留结果边界。
            database->appendAccessRecord(entry);
        } catch (const std::exception& e) {
            qWarning() << "Access log write failed:" << e.what();
            if (!closing) statusBar()->showMessage(QStringLiteral("门控记录写入失败：") + e.what(), 5000);
        }
    });
}

void MainWindow::invalidateFaceResults()
{
    ++detectionGeneration;
    latestResult=FaceDetector::Result();
    verificationGate.reset();
    meteringRegion=QRect();
    emit requestMeteringRegion(QRect(),0,QSize());
}

void MainWindow::reloadPeople()
{
    if(!database) return;
    invalidateFaceResults();
    // 刷新失败时也不能继续授权已被删除或禁用的旧缓存。
    peopleCache.clear();templates.clear();templatePeople.clear();
    // 先构造新缓存，全部读取成功才替换；写入后立即使旧识别结果失效。
    auto people=database->people();
    std::vector<std::vector<float>> features;
    std::vector<int> indices;
    for(int i=0;i<static_cast<int>(people.size());++i)
        if(!people[i].feature.empty()) {features.push_back(people[i].feature);indices.push_back(i);}
    peopleCache=std::move(people); templates=std::move(features); templatePeople=std::move(indices);
}

bool MainWindow::faceProcessingNeeded() const
{
    return (autoExposureEnabled && cameraEnabled)
        || (stackedWidget->currentWidget()==mainPage && (detectionEnabled || !enrollmentDialog.isNull()));
}

void MainWindow::setFaceStatus(const QString& message,bool success)
{
    statusLabel->setText(message);
    statusLabel->setWordWrap(true);
    statusLabel->setStyleSheet(QString("font-size:24px;font-weight:bold;color:%1;")
                               .arg(success ? "green":"#666666"));
}

void MainWindow::openEnrollment(const QString& number)
{
    if (closing) return; // 正在退出时拒绝迟到的业务请求。
    if(!database || !faceModelReady) {setFaceStatus("数据库或人脸模型尚未就绪");return;}
    if(enrollmentDialog) {enrollmentDialog->raise();return;}
    startCardOperation(0);
    const PersonRecord* person=nullptr;
    for(const auto& p:peopleCache) if(p.number==number) person=&p;
    if(!number.isEmpty() && !person) {setFaceStatus("该人员已不存在");return;}
    enrollmentDialog=new EnrollmentDialog(person,this);
    enrollmentDialog->setWindowModality(Qt::WindowModal);
    invalidateFaceResults();
    connect(enrollmentDialog,&EnrollmentDialog::captureRequested,this,[this] {
        enrollmentRequestedAt=LatestFrameBuffer::monotonicMs();
        enrollmentDeadline=enrollmentRequestedAt+5000;
        invalidateFaceResults();
        enrollmentDialog->setMessage("正在等待点击之后的新帧，请保持正脸且画面中只有一人……",true);
    });
    connect(enrollmentDialog,&QDialog::finished,this,[this] {
        enrollmentRequestedAt=0;enrollmentDeadline=0;
        enrollmentDialog=nullptr;
        invalidateFaceResults();
    });
    enrollmentDialog->show();
}

void MainWindow::openPeople()
{
    if (closing) return; // 正在退出时拒绝迟到的业务请求。
    if(!database) {setFaceStatus("人员数据库不可用");return;}
    if(personDialog) {personDialog->raise();return;}
    startCardOperation(0);
    if(faceVerifyButton) faceVerifyButton->setChecked(false);
    personDialog=new PersonDialog(*database,this);
    personDialog->setWindowModality(Qt::WindowModal);
    connect(personDialog,&PersonDialog::databaseChanged,this,[this] {
        try {reloadPeople();} catch(const std::exception& e) {setFaceStatus(e.what());}
    });
    connect(personDialog,&PersonDialog::reenrollRequested,this,[this](const QString& number) {
        personDialog->close();openEnrollment(number);
    });
    personDialog->show();
}

void MainWindow::setupRfidThread()
{
    rfidWorker=new RFIDWorker;
    rfidWorker->moveToThread(&rfidThread);
    connect(this,&MainWindow::requestCardReader,rfidWorker,&RFIDWorker::setEnabled,Qt::QueuedConnection);
    connect(rfidWorker,&RFIDWorker::cardDetected,this,&MainWindow::onCard,Qt::QueuedConnection);
    connect(rfidWorker,&RFIDWorker::errorOccurred,this,[this](const QString& error) {
        startCardOperation(0);setFaceStatus("读卡器不可用："+error);
    });
    connect(this, &MainWindow::requestWorkerShutdown, rfidWorker, [this] { // 在SPI所属线程停止轮询。
        rfidWorker->setEnabled(false); // 停止定时器并关闭读卡器资源。
        QThread::currentThread()->quit(); // 清理后退出，不让资源留到GUI析构。
    }, Qt::QueuedConnection); // 不跨线程直接访问reader对象。
    connect(&rfidThread,&QThread::finished,rfidWorker,&QObject::deleteLater);
    rfidThread.start(); // 默认不打开 SPI，不假定硬件已经接好。
}

void MainWindow::startCardOperation(int mode)
{
    if (closing) return; // 正在退出时拒绝迟到的业务请求。
    if(!database && mode!=0) {setFaceStatus("人员数据库不可用");return;}
    if(mode==2) {
        QStringList choices;
        for(const auto& p:peopleCache) choices.append(p.number+" | "+p.name);
        if(choices.isEmpty()) {setFaceStatus("请先在人员管理中新增人员，再绑定卡片");return;}
        bool ok=false;
        const auto choice=QInputDialog::getItem(this,"添加卡片","选择绑定人员",choices,0,false,&ok);
        if(!ok) return;
        cardPerson=peopleCache[choices.indexOf(choice)].number;
        cardDeadline=LatestFrameBuffer::monotonicMs()+15000;
    }
    cardMode=mode;
    auto* button=findChild<QToolButton*>("actionButton3");
    if(button) {
        QSignalBlocker block(button);button->setChecked(mode==1);
        button->setText(mode==1 ? "暂停刷卡":"卡片验证");
    }
    emit requestCardReader(mode!=0);
    if(mode==1) setFaceStatus("请将卡片靠近读卡器");
    if(mode==2) setFaceStatus("等待绑定卡片（15 秒内刷卡）");
}

void MainWindow::onCard(const QString& uid)
{
    if(closing || !database || cardMode==0) return;
    const qint64 now=LatestFrameBuffer::monotonicMs();
    try {
        if(cardMode==2) {
            if(now>cardDeadline) {startCardOperation(0);setFaceStatus("卡片绑定超时");return;}
            database->addCard(cardPerson,uid);reloadPeople();
            startCardOperation(0);setFaceStatus("卡片绑定成功："+uid,true);return;
        }
        if(stackedWidget->currentWidget()!=mainPage || enrollmentDialog || personDialog) return;
        const auto number=database->personForCard(uid);
        if(number.isEmpty()) {setFaceStatus("卡片未注册或人员权限已禁用");return;}
        if(now<cardCooldownUntil) return;
        for(const auto& p:peopleCache) if(p.number==number) {
            cardCooldownUntil=now+3000;authorize(p.number,p.name,"卡片");break;
        }
    } catch(const std::exception& e) {
        if(cardMode==2) startCardOperation(0);
        setFaceStatus(QStringLiteral("卡片操作失败：")+e.what());
    }
}

void MainWindow::setupPages()
{
    stackedWidget = new QStackedWidget(this);
    setCentralWidget(stackedWidget);

    mainPage = new QWidget;
    passwordPage = new PasswordPage;
    stackedWidget->addWidget(mainPage);
    stackedWidget->addWidget(passwordPage);
    stackedWidget->setCurrentWidget(mainPage);
}

void MainWindow::setupPreview()
{
    preview = new QLabel(QStringLiteral("CameraPreview"), mainPage);
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet("background:#d3d7cf;");
    preview->setMinimumSize(160, 120);
    preview->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    preview->setScaledContents(false);
    preview->setFrameShape(QFrame::Box);
}

void MainWindow::setupFaceThread()
{
    qRegisterMetaType<FaceDetector::Result>("FaceDetector::Result");
    qRegisterMetaType<FaceAnalysis>("FaceAnalysis");

    FaceWorker* worker=new FaceWorker(frameBuffer);

    worker->moveToThread(&faceThread);

    connect(&faceThread,&QThread::started,worker,&FaceWorker::initialize,Qt::QueuedConnection);

    connect(worker,&FaceWorker::initialized,this,[this](bool success,const QString& message)
    {
        if (closing) return; // 退出时不重新启用按钮。
        faceModelReady=success;
        updateStartupControls(); // 模型初始化结果决定人脸功能是否可用。
        if(!success) {setFaceStatus(message);qWarning()<<message;}
    },
Qt::QueuedConnection);

    connect(this,&MainWindow::requestInference,worker,&FaceWorker::processFrame,Qt::QueuedConnection);

    connect(worker,&FaceWorker::resultReady,this,&MainWindow::onFaceResult,Qt::QueuedConnection);

    connect(this, &MainWindow::requestWorkerShutdown, worker, &FaceWorker::shutdown, Qt::QueuedConnection); // 当前推理完成后释放模型并退出。
    connect(&faceThread,&QThread::finished,worker,&QObject::deleteLater);

    faceThread.start();
}

void MainWindow::setupCameraThread()
{
    qRegisterMetaType<ExposureTelemetry>("ExposureTelemetry");
    CameraWorker* worker=new CameraWorker(frameBuffer);

    worker->moveToThread(&cameraThread);
    connect(worker, &CameraWorker::initialized, this, [this] { // 摄像头实际打开后才启用界面功能。
        if (closing) return; // 退出过程中忽略延迟到达的就绪通知。
        cameraReady = true; // 记录设备就绪，不只看启动请求。
        updateStartupControls(); // 与模型、数据库状态共同决定按钮可用性。
    }, Qt::QueuedConnection); // 控件只在GUI线程更新。
    connect(this, &MainWindow::requestWorkerShutdown, worker, [worker] { // 将采集清理排入摄像头线程。
        worker->stopCapture(); // 停止采集、恢复原曝光配置并关闭摄像头。
        QThread::currentThread()->quit(); // 清理资源后退出事件循环。
    }, Qt::QueuedConnection); // 同步read返回前不强行释放正在使用的相机。

    connect(worker,&CameraWorker::frameAvailable,this,&MainWindow::scheduleInference,Qt::QueuedConnection);
    connect(this,&MainWindow::requestAutoExposure,worker,&CameraWorker::setAutoExposureEnabled,Qt::QueuedConnection);
    connect(this,&MainWindow::requestMeteringRegion,worker,&CameraWorker::updateMeteringRegion,Qt::QueuedConnection);
    connect(worker,&CameraWorker::exposureUpdated,this,[this](const ExposureTelemetry& telemetry) {
        if(closing) return;
        exposureTestDetails = QString("曝光=%1 增益=%2 灰度=%3 平滑灰度=%4 高亮=%5% 暗部=%6% 有效测量=%7").arg(telemetry.exposure).arg(telemetry.gain).arg(telemetry.measurement.gray,0,'f',1).arg(telemetry.measurement.smoothedGray,0,'f',1).arg(telemetry.measurement.highlights*100,0,'f',1).arg(telemetry.measurement.shadows*100,0,'f',1).arg(telemetry.measurement.measured); // 日志同时保留曝光调整的观测值。
        if(autoExposureEnabled!=telemetry.enabled) {autoExposureEnabled=telemetry.enabled;invalidateFaceResults();}
        if(exposureButton) {
            QSignalBlocker block(exposureButton);exposureButton->setChecked(telemetry.enabled);
            exposureButton->setText(telemetry.enabled ? QString("自动曝光：开 (%1)").arg(telemetry.exposure):QString("自动曝光：关"));
            exposureButton->setToolTip(QString("测光：%1\n曝光：%2，固定增益：%3\n区域灰度：%4，平滑值：%5\n高亮：%6%，暗部：%7%\n曝光范围：%8～%9\n关闭或退出恢复启用前参数")
                .arg(telemetry.measurement.faceRegion ? "人脸":"中央")
                .arg(telemetry.exposure).arg(telemetry.gain).arg(telemetry.measurement.gray,0,'f',1)
                .arg(telemetry.measurement.smoothedGray,0,'f',1).arg(telemetry.measurement.highlights*100,0,'f',1)
                .arg(telemetry.measurement.shadows*100,0,'f',1).arg(telemetry.minimum).arg(telemetry.maximum));
        }
        meteringRegion=QRect(telemetry.measurement.region.x,telemetry.measurement.region.y,
                            telemetry.measurement.region.width,telemetry.measurement.region.height);
        meteringSourceSize=telemetry.sourceSize;meteringFace=telemetry.measurement.faceRegion;
        meteringUpdatedAt=telemetry.measuredAtMs;
        exposureStatusText=telemetry.enabled ? QString("%1AE 灰度%2 高亮%3%")
            .arg(meteringFace ? "人脸":"中央").arg(telemetry.measurement.smoothedGray,0,'f',0)
            .arg(telemetry.measurement.highlights*100,0,'f',0):QString("AE 已关闭");
        if(!telemetry.error.isEmpty()) setFaceStatus("自动曝光停止："+telemetry.error);
    },Qt::QueuedConnection);

    connect(&cameraThread,&QThread::started,worker,&CameraWorker::startCapture,Qt::QueuedConnection);

    connect(worker,&CameraWorker::errorOccurred,this,[this](const QString &message)
    {
        if (closing) return; // 退出过程中不覆盖等待清理的提示。
        cameraReady=false; // 运行期设备失败也撤销就绪状态。
        preview->setText(message);
        cameraEnabled=false;
        updateStartupControls(); // 禁用已经不可用的人脸操作。
        autoExposureEnabled=false;
        if(exposureButton) {
            QSignalBlocker block(exposureButton);exposureButton->setChecked(false);
            exposureButton->setEnabled(false);exposureButton->setText("自动曝光不可用");
        }
        if(faceVerifyButton) faceVerifyButton->setChecked(false);
        invalidateFaceResults();
        setFaceStatus(message);

        qWarning()<<message;
    },
    Qt::QueuedConnection);

    connect(&cameraThread,&QThread::finished,worker,&QObject::deleteLater);

    cameraThread.start();


}

void MainWindow::setupPreviewTimer()
{
    previewTimer = new QTimer(this);
    connect(previewTimer, &QTimer::timeout, this, &MainWindow::refreshCameraFrame);
    previewTimer->start(33);
}

void MainWindow::setupMainPage()
{
    auto* layout = new QHBoxLayout(mainPage);
    auto* panel = createActionPanel();

    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(16);

    auto* leftLayout = new QVBoxLayout;
    leftLayout->addWidget(preview, 2);
    statusLabel = new QLabel;
    statusLabel->setText(QStringLiteral("等待身份验证"));
    statusLabel->setAlignment(Qt::AlignCenter);
    statusLabel->setStyleSheet("font-size: 30px;" "font-weight: bold;" "color: gray;");
    leftLayout->addWidget(statusLabel, 1);
    layout->addLayout(leftLayout, 3);
    layout->addWidget(panel, 2);
    exposureButton=new QToolButton(this);
    exposureButton->setObjectName("autoExposureButton");
    exposureButton->setCheckable(true);exposureButton->setChecked(true);
    exposureButton->setText("自动曝光：开启");
    exposureButton->setToolTip("人脸区域测光；无人脸时使用中央区域。暂停核验不会关闭测光检测。");
    statusBar()->addPermanentWidget(exposureButton);
    connect(exposureButton,&QToolButton::toggled,this,[this](bool enabled) {
        autoExposureEnabled=enabled;invalidateFaceResults();
        exposureButton->setText(enabled ? "自动曝光：初始化":"自动曝光：关");
        emit requestAutoExposure(enabled);
    });
}

QWidget* MainWindow::createActionPanel()
{
    auto* panel = new QWidget;
    auto* grid = new QGridLayout(panel);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(20);

    const QStringList names = {
        QStringLiteral("人脸核验"), QStringLiteral("录入人脸"),
        QStringLiteral("删除人脸"), QStringLiteral("卡片验证"),
        QStringLiteral("添加卡片"), QStringLiteral("删除卡片"),
        QStringLiteral("密码验证"), QStringLiteral("修改密码"),
        QStringLiteral("退出界面")
    };
    const QStringList icons = {
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/人脸核身.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/人脸采集.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/user-unfollow-fill.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/RFID卡.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/刷卡.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/卡片删除.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/密码.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/密码采集.png"),
        QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/退出.png")
    };

    for (int i = 0; i < names.size(); ++i)
    {
        auto* button = new QToolButton;
        button->setObjectName(QString("actionButton%1").arg(i));
        button->setText(names[i]);
        button->setIcon(QIcon(icons[i]));
        button->setIconSize(QSize(100, 100));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setStyleSheet("font-size:14px;" "border-radius:8px;" "border: 1px solid #aaaaaa;");
        button->setFixedSize(120, 120);
        grid->addWidget(button, i / 3, i % 3);
        connectActionButton(button, names[i]);
    }
    return panel;
}

void MainWindow::connectActionButton(QToolButton* button, const QString& name)
{
    if (name == QStringLiteral("人脸核验"))
    {
        faceVerifyButton=button;
        button->setCheckable(true);
        button->setChecked(detectionEnabled);
        connect(button, &QToolButton::toggled, this, [this, button](bool checked) {
            detectionEnabled = checked;
            invalidateFaceResults();
            statusHoldUntil=0;
            setFaceStatus(checked ? "请正对摄像头，开始人脸核验":"人脸核验已暂停");
            button->setText(checked ? "停止核验" : "人脸核验");
        });
    }
    if(name==QStringLiteral("录入人脸"))
        connect(button,&QToolButton::clicked,this,[this]{openEnrollment();});
    if(name==QStringLiteral("删除人脸")) {
        button->setToolTip("人员管理：新增、修改权限、重新录入及删除");
        connect(button,&QToolButton::clicked,this,&MainWindow::openPeople);
    }
    if(name==QStringLiteral("卡片验证")) {
        button->setCheckable(true);
        connect(button,&QToolButton::toggled,this,[this](bool on){startCardOperation(on ? 1:0);});
    }
    if(name==QStringLiteral("添加卡片"))
        connect(button,&QToolButton::clicked,this,[this]{startCardOperation(2);});
    if(name==QStringLiteral("删除卡片"))
        connect(button,&QToolButton::clicked,this,[this] {
            if(!database) return;
            QStringList cards;
            for(const auto& p:peopleCache) for(const auto& uid:p.cards)
                cards.append(uid+" | "+p.number+" | "+p.name);
            if(cards.isEmpty()) {setFaceStatus("暂无已绑定卡片");return;}
            bool ok=false;
            const auto selected=QInputDialog::getItem(this,"删除卡片","选择卡片",cards,0,false,&ok);
            if(!ok) return;
            try {database->deleteCard(selected.section(" | ",0,0));reloadPeople();setFaceStatus("卡片已删除");}
            catch(const std::exception& e) {setFaceStatus(e.what());}
        });
    if (name == QStringLiteral("退出界面"))
    {
        connect(button, &QToolButton::clicked, this, &MainWindow::close);
    }
    if (name == QStringLiteral("密码验证"))
    {
        connect(button, &QToolButton::clicked, this, [this]() {
            if(faceVerifyButton) faceVerifyButton->setChecked(false);
            startCardOperation(0);
            passwordPage->startVerify();
            stackedWidget->setCurrentWidget(passwordPage);
        });
    }
    if (name == QStringLiteral("修改密码"))
    {
        connect(button, &QToolButton::clicked, this, [this]() {
            if(faceVerifyButton) faceVerifyButton->setChecked(false);
            startCardOperation(0);
            passwordPage->startChangePassword();
            stackedWidget->setCurrentWidget(passwordPage);
        });
    }
}

void MainWindow::connectPasswordPage()
{
    connect(passwordPage, &PasswordPage::exitRequested, this, &MainWindow::OnPasswordPageExit);
    connect(passwordPage, &PasswordPage::passwordVerified, this, &MainWindow::OnPasswordVerified);
    connect(passwordPage, &PasswordPage::passwordChanged, this, &MainWindow::OnPasswordChanged);
}

void MainWindow::setupPerformanceTestButton() // 底部增加独立测试入口，不改动九宫格功能。
{ // 按钮创建开始。
    performanceTestButton = new QToolButton(this); // 生命周期由主窗口管理。
    performanceTestButton->setObjectName("performanceTestButton"); // 便于在源码和界面检查中定位。
    performanceTestButton->setText("性能测试（60秒）"); // 明确默认测试时长。
    performanceTestButton->setToolTip("点击开始60秒测试，再次点击提前结束并导出。保持窗口大小、光照和工作模式一致；测试不改变AE或核验开关。"); // 操作说明不依赖控制台。
    statusBar()->addPermanentWidget(performanceTestButton); // 与现有AE按钮放在同一状态栏，不挤占九宫格位置。
    connect(performanceTestButton, &QToolButton::clicked, this, &MainWindow::togglePerformanceTest); // 槽只在GUI线程执行。
} // 按钮创建结束。
QString MainWindow::performanceTestConditions() const // 导出场景条件，方便解释不同报告的差别。
{ // 条件采集开始。
    quint64 cursor = 0; LatestFrameBuffer::FramePacket packet; // 独立游标，不推进预览或推理消费者进度。
    const bool hasFrame = frameBuffer->readIfNew(cursor, packet); // 只借用原帧引用读取尺寸，不克隆图像。
    QStringList values; // 分字段显示，不记录姓名、卡号或人脸图像。
    values << QString("AE=%1").arg(autoExposureEnabled ? "开" : "关"); // 记录软件自动曝光当前开关。
    values << exposureTestDetails; // 保存最近一次AE观测，曝光关闭时有效测量标记为0。
    values << QString("测光数据年龄=%1ms").arg(meteringUpdatedAt ? LatestFrameBuffer::monotonicMs()-meteringUpdatedAt : -1); // 区分新测量和保留的旧值。
    values << QString("人脸核验=%1").arg(detectionEnabled ? "开" : "关"); // 不自动替用户改变业务模式。
    values << QString("刷卡模式=%1").arg(cardMode); // 0暂停、1核验、2绑定。
    values << QString("人员数=%1").arg(static_cast<int>(peopleCache.size())); // 模板规模可能影响匹配耗时。
    values << QString("相机就绪=%1 模型就绪=%2").arg(cameraReady).arg(faceModelReady); // 没有初始化成功时也能在报告中看到原因线索。
    values << QString("页面=%1").arg(stackedWidget->currentWidget() == mainPage ? "主预览" : "密码"); // 隐藏预览时FPS归零有明确上下文。
    values << QString("窗口=%1x%2").arg(width()).arg(height()); // 比较GUI耗时必须保持窗口大小一致。
    values << QString("原图=%1x%2").arg(hasFrame ? packet.frame.cols : 0).arg(hasFrame ? packet.frame.rows : 0); // 原图分辨率不从预览图猜测。
    values << QString("预览=%1x%2").arg(previewRgbScratch.cols).arg(previewRgbScratch.rows); // 隐藏时表示最后一次提交尺寸。
    values << "相似度阈值=0.50"; // 保留当前业务阈值作为场景说明。
    return values.join(" | "); // 同一格式用于开始、每秒及结束记录。
} // 条件采集结束。
void MainWindow::togglePerformanceTest() // 同一按钮负责开始和手动结束。
{ // 按钮行为开始。
    if (closing) return; // 关闭过程中不创建新报告。
    if (performanceTest.active()) { finishPerformanceTest("手动提前结束", true); return; } // 第二次点击保存实际时长结果。
    try { // 数据目录不可用时仅影响测试，不中断门禁。
        const QString folder = QFileInfo(AppConfig::databasePath()).absolutePath() + "/performance-tests"; // 结果报告与持续日志分目录保存。
        const QString conditions = performanceTestConditions() + "\n检测模型：" + AppConfig::detectorPath() + "\n识别模型：" + AppConfig::recognizerPath(); // 开始时记录使用的模型路径，不重复计算权重哈希。
        if (!performanceTest.start(folder, conditions, LatestFrameBuffer::monotonicMs())) { QMessageBox::warning(this, "测试无法开始", performanceTest.errorString()); return; } // 文件成功建立后才启动倒计时。
        performanceTestButton->setText("结束测试（60秒）"); // 提示再次点击可以提前结束。
        performanceTestButton->setToolTip("测试进行中，结果将保存到：" + performanceTest.path()); // 无需去终端查找路径。
    } catch (const std::exception& error) { QMessageBox::warning(this, "测试无法开始", QString::fromUtf8(error.what())); } // 错误通过GUI显示。
} // 开始与手动结束逻辑结束。
void MainWindow::updatePerformanceTest() // 复用已有一秒定时器，不新建采集或推理线程。
{ // 定时更新开始。
    if (!performanceTest.active()) return; // 未开始测试时没有额外报告排序与写入。
    const qint64 now = LatestFrameBuffer::monotonicMs(); // 实际时间间隔可能略大于一秒。
    if (!performanceTest.tick(now, performanceTestConditions())) { // 文件错误立即停止记录并告知用户。
        performanceTestButton->setText("性能测试（60秒）"); // 允许用户修复空间或权限后重新开始。
        performanceTestButton->setToolTip("测试日志写入失败，部分文件：" + performanceTest.path()); // 已写入的部分保留。
        QMessageBox::warning(this, "测试日志写入失败", performanceTest.errorString() + "\n部分日志：" + performanceTest.path()); // 不虚报导出成功。
        return; // 失败时不再尝试写最终完成标记。
    } // 本秒写入成功。
    const qint64 elapsed = now - performanceTest.startedAt(); // 测试总时长不受日历时间调整影响。
    if (elapsed >= 60000) { finishPerformanceTest("60秒自动完成", true); return; } // 到时自动导出结果。
    performanceTestButton->setText(QString("结束测试（%1秒）").arg((60000-elapsed+999)/1000)); // 向上取整显示剩余秒数。
} // 定时更新结束。
void MainWindow::finishPerformanceTest(const QString& reason, bool notify) // 正常完成、提前结束和退出共用接口。
{ // 完成处理开始。
    if (!performanceTest.active()) return; // 重复调用不会重复导出。
    const bool saved = performanceTest.finish(reason, LatestFrameBuffer::monotonicMs(), performanceTestConditions()); // 文件中使用真实时长和本轮统计。
    if (performanceTestButton) { performanceTestButton->setText("性能测试（60秒）"); performanceTestButton->setToolTip("最近报告：" + performanceTest.path()); } // 恢复按钮并保留查找线索。
    if (!notify || closing) { if (!saved) qWarning() << performanceTest.errorString(); return; } // 退出时不阻碍资源清理。
    if (!saved) { QMessageBox::warning(this, "报告导出失败", performanceTest.errorString() + "\n部分文件：" + performanceTest.path()); return; } // 只在成功写入结束标记后显示完成。
    auto* message = new QMessageBox(QMessageBox::Information, "性能测试报告已导出", reason + "\n报告路径：" + performanceTest.path() + "\n可直接打开日志，或打开目录复制到电脑。", QMessageBox::NoButton, this); // 完成后不要求用户查控制台。
    message->setWindowModality(Qt::NonModal); // 完成提示不锁住主窗口，允许继续日常操作。
    message->setAttribute(Qt::WA_DeleteOnClose); // 提示框关闭后释放，避免多轮测试积累窗口。
    auto* openLog = message->addButton("打开日志", QMessageBox::ActionRole); // 使用开发板默认文本编辑器查看。
    auto* openFolder = message->addButton("打开目录", QMessageBox::ActionRole); // 便于复制、发送或归档报告。
    message->addButton("关闭", QMessageBox::RejectRole); // 用户也可以直接关闭提示继续门禁操作。
    const QString path = performanceTest.path(); // 捕获本轮路径，下一轮开始不会改变此提示的目标。
    connect(message, &QMessageBox::buttonClicked, this, [this, path, openLog, openFolder](QAbstractButton* clicked) { // 打开动作只由用户点击触发。
        if (closing) return; // 程序退出过程中不再启动外部编辑器。
        if (clicked != openLog && clicked != openFolder) return; // 关闭按钮没有额外动作。
        const QString target = clicked == openLog ? path : QFileInfo(path).absolutePath(); // 区分打开文件和打开目录。
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(target))) QMessageBox::warning(this, "无法打开", "报告已保存，请手动打开：" + target); // 默认程序缺失不影响报告保存。
    }); // 文件打开槽连接结束。
    message->show(); // 非阻塞提示，门禁工作线程和GUI事件循环继续运行。
} // 完成处理结束。

void MainWindow::setupPerformanceTimer() // 与预览定时器独立，停帧时仍能看见FPS下降。
{ // 性能汇总初始化开始。
    try { // 文件创建失败不能阻止门禁启动。
        const QString folder = QFileInfo(AppConfig::databasePath()).absolutePath() + "/performance"; // 性能日志与SQLite放在同一数据目录下，分子目录存放。
        if (performanceLog.open(folder)) qInfo().noquote() << "[PERF] 日志文件：" << performanceLog.path(); // 输出实际路径，用户无需猜测文件位置。
        else qWarning().noquote() << "[PERF] 无法创建日志文件：" << performanceLog.errorString(); // 失败时仍保留控制台性能统计。
    } catch (const std::exception& error) { qWarning() << "[PERF] 日志初始化失败：" << error.what(); } // 数据目录异常只影响文件日志。
    performance.takeReport(LatestFrameBuffer::monotonicMs()); // 建立起点，排除构造过程的时间。
    performanceTimer = new QTimer(this); // 父窗口管理定时器的释放。
    performanceTimer->setInterval(1000); // 一秒输出一行，不在每次采集或推理时刷屏。
    connect(performanceTimer, &QTimer::timeout, this, [this] { // 所有统计都留在GUI线程，无额外锁竞争。
        if (closing) return; // 退出时不再访问界面或输出统计。
        const auto report = performance.takeReport(LatestFrameBuffer::monotonicMs()); // 速率按实际间隔计算，分位数取最近六十秒。
        if (!report.isEmpty()) { // 控制台和文件使用同一条汇总，便于对照。
            const auto detailedReport = report + QString(" | preview_pixels=%1x%2").arg(previewRgbScratch.cols).arg(previewRgbScratch.rows); // 记录预览分辨率，比较耗时时需保持窗口大小一致。
            qInfo().noquote() << detailedReport; // 保留控制台输出，与文件使用相同统计。
            if (performanceLog.isOpen() && !performanceLog.append(detailedReport)) qWarning().noquote() << "[PERF]" << performanceLog.errorString(); // 写入失败只提示一次，不中断核验流程。
        } // 一秒性能汇总输出结束。
        updatePerformanceTest(); // 独立测试复用一秒调度，只新增数值统计和报告写入。
        statusBar()->showMessage(performance.summary() + QStringLiteral(" | 人员 %1 | 阈值 0.50 | ").arg(peopleCache.size()) + exposureStatusText); // 保留人员数量、阈值和曝光信息。
    }); // 汇总定时器连接结束。
    performanceTimer->start(); // 只启动GUI计时器，不改变摄像头或模型配置。
} // 性能汇总初始化结束。

void MainWindow::refreshCameraFrame()
{
    if (closing)
        return;

    LatestFrameBuffer::FramePacket packet;
    const QSize available = preview->contentsRect().size(); // 使用边框内部可用尺寸，保持等比完整显示。
    if (stackedWidget->currentWidget() == mainPage && preview->isVisible() // 密码页面遮住预览时跳过图像转换和提交。
        && available.width() > 0 && available.height() > 0 // 窗口暂时没有有效绘制区域时不处理空图像。
        && frameBuffer->readIfNew(guiLastFrameId, packet)) // 只取最新帧，不积压待显示图像。
    { // 新帧预览处理开始。
        QElapsedTimer guiTimer; guiTimer.start(); // 保留旧gui_submit口径，覆盖整条GUI图像处理路径。
        QElapsedTimer stageTimer; stageTimer.start(); // 细分缩放、颜色转换、叠框和pixmap提交，方便下一轮定位。
        const QSize source(packet.frame.cols, packet.frame.rows); // 保存原图尺寸用于坐标映射，不改变模型输入。
        const QSize fitted = source.scaled(available, Qt::KeepAspectRatio); // 与原Qt缩放保持同样的纵横比规则。
        const cv::Size target(std::max(1, fitted.width()), std::max(1, fitted.height())); // 极窄窗口也不传入零宽高。
        const bool shrinking = target.width < source.width() || target.height < source.height(); // 缩小与放大采用合适的插值方式。
        cv::resize(packet.frame, previewBgrScratch, target, 0, 0, shrinking ? cv::INTER_AREA : cv::INTER_LINEAR); // 先缩放BGR，避免后续对整张720p图做转换和叠框。
        const double resizeMs = stageTimer.nsecsElapsed() / 1e6; stageTimer.restart(); // 缩放单独记录，保留亚毫秒精度。
        cv::cvtColor(previewBgrScratch, previewRgbScratch, cv::COLOR_BGR2RGB); // 只转换预览尺寸，缓冲尺寸不变时OpenCV复用内存。
        const double colorMs = stageTimer.nsecsElapsed() / 1e6; stageTimer.restart(); // 颜色转换与缩放分开观察。
        cv::Mat& rgb = previewRgbScratch; // 后续绘制只修改GUI私有预览，不污染识别和曝光测量输入。
        const double sx = static_cast<double>(rgb.cols) / source.width(); // 横向比例使用实际缩放结果，避免整数取整引起偏移。
        const double sy = static_cast<double>(rgb.rows) / source.height(); // 纵向比例独立计算，适配等比缩放后的像素取整。
        const double textScale = std::min(sx, sy); // 文字与线宽保持接近原先整张图一起缩放的视觉尺寸。
        const auto mapPoint = [sx, sy](int x, int y) { return cv::Point(cvRound(x * sx), cvRound(y * sy)); }; // 把原图坐标映射到居中前的预览图坐标。
        const qint64 ageMs = LatestFrameBuffer::monotonicMs() - latestResult.capturedAtMs; // 继续使用原有500ms显示有效期。
        if ((detectionEnabled || enrollmentDialog) && latestResult.status == 0 // 核验或录入时才绘制检测结果。
            && latestResult.frameId != 0 && latestResult.frameId <= packet.frameId // 不叠加来自未来帧或未初始化的结果。
            && latestResult.sourceSize == packet.frame.size() // 坐标必须对应当前原图分辨率。
            && ageMs >= 0 && ageMs <= 500) // 不因界面优化延长旧框显示时间。
            drawDetectionResults(rgb, latestResult); // 函数内部把原图坐标映射到预览尺寸。
        const qint64 meterAge = LatestFrameBuffer::monotonicMs() - meteringUpdatedAt; // 测光区域同样限制显示时效。
        if (autoExposureEnabled && !meteringRegion.isEmpty() && meterAge >= 0 && meterAge <= 500 // 保留现有AE显示条件。
            && meteringSourceSize == source) { // 用原图尺寸核对测光区域来源，不能与缩小后的图比较。
            const cv::Scalar color = meteringFace ? cv::Scalar(0,220,0) : cv::Scalar(255,160,0); // 保留人脸绿框与中央橙框。
            cv::rectangle(rgb, mapPoint(meteringRegion.left(), meteringRegion.top()), mapPoint(meteringRegion.x() + meteringRegion.width(), meteringRegion.y() + meteringRegion.height()), color, std::max(1, cvRound(textScale))); // 测光框随预览缩放。
            cv::putText(rgb, meteringFace ? "AE face" : "AE center", mapPoint(meteringRegion.x(), std::max(15, meteringRegion.y()-5)), cv::FONT_HERSHEY_SIMPLEX, 0.5 * textScale, color, std::max(1, cvRound(textScale))); // 标注位置和字号同步缩放。
        } // 测光叠框结束，实际曝光算法完全保留。
        cv::putText(rgb, cv::format("Capture: %.2f ms", packet.captureMs), mapPoint(20,65), cv::FONT_HERSHEY_SIMPLEX, 0.8 * textScale, cv::Scalar(0,255,0), std::max(1, cvRound(2 * textScale))); // 仍显示采集耗时，文字不影响原帧。
        const double overlayMs = stageTimer.nsecsElapsed() / 1e6; stageTimer.restart(); // 记录所有叠框和文字绘制耗时。
        displayFrame(rgb); // 已经是目标尺寸，提交时不再做第二次平滑缩放。
        const double pixmapMs = stageTimer.nsecsElapsed() / 1e6; // 统计Qt图像转换和setPixmap调用，不包含实际paint或VNC传输。
        const double guiMs = guiTimer.nsecsElapsed() / 1e6; // 与优化前同一位置结束总计时，不能只比较某个变短的子步骤。
        const qint64 sampleAt = LatestFrameBuffer::monotonicMs(); // 使用与源帧相同的单调时钟。
        const auto recordPreview = [&](PerformanceStats& stats) { // 两个统计对象复用相同测量结果，不重复处理图像。
            stats.previewCompleted(); // 每个实际提交的新帧只计一次。
            stats.captureRead.add(packet.captureMs, sampleAt); // 只采样GUI读到的采集帧。
            stats.guiUpdate.add(guiMs, sampleAt); // 保留GUI总耗时口径。
            stats.guiResize.add(resizeMs, sampleAt); // 保存缩放阶段耗时。
            stats.guiColor.add(colorMs, sampleAt); // 保存颜色转换耗时。
            stats.guiOverlay.add(overlayMs, sampleAt); // 保存绘制耗时。
            stats.guiPixmap.add(pixmapMs, sampleAt); // 保存Qt提交耗时。
        }; // 此lambda只保存数值，不跨线程共享图像。
        recordPreview(performance); // 持续日志始终保留原有统计。
        if (auto* testStats = performanceTest.statsForFrame(packet.capturedAtMs)) recordPreview(*testStats); // 本轮只采集点击后产生的帧。
    } // 相机与推理线程不因预览隐藏或缩小而停止工作。

    // 不传图像。FaceWorker 自己读取最新帧，保持最多一个待完成的推理请求。
    if(enrollmentDeadline>0 && LatestFrameBuffer::monotonicMs()>enrollmentDeadline) {
        enrollmentDeadline=0;enrollmentRequestedAt=0;
        if(enrollmentDialog) enrollmentDialog->setMessage("采集超时：请确保只有一人、正脸且光线合适，再重试。");
    }
    if(cardMode==2 && LatestFrameBuffer::monotonicMs()>cardDeadline) {
        startCardOperation(0);setFaceStatus("等待卡片超时，请重试");
    }
    scheduleInference();
}

void MainWindow::scheduleInference()
{
    if(!closing && !frameBuffer->isStopped() && faceModelReady && faceProcessingNeeded()
        && !inferenceBusy) {
        // 不能用 GUI 的读取进度判断推理是否有新帧：两个消费者的进度相互独立。
        // 此处只借用最新帧的引用查看帧号，不深拷贝，也不把图像排入 Qt 事件队列。
        quint64 cursor=inferenceLastFrameId;
        LatestFrameBuffer::FramePacket latest;
        if(frameBuffer->readIfNew(cursor,latest)) {
            inferenceBusy=true;
            const bool extractFeature=stackedWidget->currentWidget()==mainPage
                && (detectionEnabled || enrollmentDialog);
            emit requestInference(detectionGeneration,extractFeature);
        }
    }
}

void MainWindow::onFaceResult(const FaceAnalysis &analysis, quint64 generation)
{
    inferenceBusy=false;
    if (!closing && analysis.detection.frameId != 0) { // 无新帧回报只解锁，不计入推理FPS。
        const qint64 sampleAt = LatestFrameBuffer::monotonicMs(); // 在结果刚到达GUI时测量帧处理年龄。
        const bool success = analysis.error.isEmpty() && analysis.detection.status == 0; // 失败任务单独计数，不混入成功耗时。
        const auto recordInference = [&](PerformanceStats& stats) { // 持续日志与本轮测试分别执行自己的预热判断。
            if (!stats.inferenceCompleted(success, !analysis.feature.empty())) return; // FPS计真实吞吐，预热或失败时不混入耗时样本。
            stats.detectorSdk.add(analysis.detection.inferenceMs, sampleAt); // SDK耗时不冒充纯NPU时间。
            stats.workerTotal.add(analysis.totalMs, sampleAt); // 总计不含GUI模板匹配和舵机动作。
            stats.resultAge.add(sampleAt-analysis.detection.capturedAtMs, sampleAt); // 源帧时间戳到GUI接收的年龄。
            if (!analysis.feature.empty()) { // 没有执行特征提取时不补零。
                stats.alignment.add(analysis.alignmentMs, sampleAt); // 保存实际对齐耗时。
                stats.feature.add(analysis.recognitionMs, sampleAt); // 保存实际提特征耗时。
            } // 特征阶段采样结束。
        }; // 此lambda不重复执行模型推理。
        recordInference(performance); // 常规滚动日志继续独立运行。
        if (auto* testStats = performanceTest.statsForFrame(analysis.detection.capturedAtMs)) recordInference(*testStats); // 不把测试前的在途任务混入本轮。
    } // 统计回报结束，不修改后面的代次和时效业务判断。
    // 独立记录 Worker 已消费的帧号，不能随业务代次清零，否则会空转读取旧帧。
    inferenceLastFrameId=std::max(inferenceLastFrameId,static_cast<quint64>(analysis.detection.frameId));
    // 不等待下一次 33ms 预览 tick。检查缓冲区是否有新帧，避免忙轮询。
    QTimer::singleShot(0,this,&MainWindow::scheduleInference);

    if(closing || frameBuffer->isStopped() || !faceProcessingNeeded() || generation!=detectionGeneration)
    {
        return;
    }

    const auto& result=analysis.detection;
    if (result.frameId == 0)
        return; // 无新帧，仅解锁；旧结果仍受到显示有效期限制。
    latestResult=result;
    latestPipelineMs=analysis.totalMs;latestRecognitionMs=analysis.recognitionMs;
    const qint64 age=LatestFrameBuffer::monotonicMs()-result.capturedAtMs;
    if(autoExposureEnabled) {
        const auto& box=analysis.targetBox;
        const QRect region=(result.status==0 && age>=0 && age<=500)
            ? QRect(box.x,box.y,box.width,box.height):QRect();
        emit requestMeteringRegion(region,result.capturedAtMs,QSize(result.sourceSize.width,result.sourceSize.height));
    }
    if(age<0 || age>1000) {verificationGate.reset();return;}
    if(enrollmentDialog) {
        if(enrollmentRequestedAt>0 && result.capturedAtMs>enrollmentRequestedAt
            && result.status==0 && result.faces.count==1 && !analysis.feature.empty()) {
            try {
                database->enroll(enrollmentDialog->number(),enrollmentDialog->personName(),
                    enrollmentDialog->permissionEnabled(),analysis.feature,enrollmentDialog->replacing());
                reloadPeople();
                setFaceStatus("人脸注册成功："+enrollmentDialog->personName(),true);
                enrollmentDialog->accept();
            } catch(const std::exception& e) {
                enrollmentRequestedAt=0;enrollmentDeadline=0;
                enrollmentDialog->setMessage(QStringLiteral("保存失败：")+e.what());
            }
        }
        return;
    }
    // AE 可独立运行检测，但暂停核验/切到密码页时不提特征、不匹配、不授权。
    if(detectionEnabled && stackedWidget->currentWidget()==mainPage) handleRecognition(analysis);
}

void MainWindow::handleRecognition(const FaceAnalysis& analysis)
{
    const qint64 now=LatestFrameBuffer::monotonicMs();
    if(!analysis.error.isEmpty() || analysis.detection.status!=0 || analysis.feature.empty()) {
        verificationGate.reset();
        if(now>=statusHoldUntil) setFaceStatus(analysis.error.isEmpty() ? "未检测到可用人脸，请正对摄像头":analysis.error);
        return;
    }
    double score=-1;
    QElapsedTimer matchTimer; matchTimer.start(); // 独立测量模板查找，不把界面提示或连续帧确认计入。
    const int best=FaceMatcher::findBestMatch(analysis.feature,templates,score);
    const double matchMs = matchTimer.nsecsElapsed()/1e6; // 使用毫秒保留小数，可观察模板数量增长的开销。
    if (performance.collectMatching()) performance.matching.add(matchMs, LatestFrameBuffer::monotonicMs()); // 保留常规日志预热规则。
    if (auto* testStats = performanceTest.statsForFrame(analysis.detection.capturedAtMs)) // 本轮过滤规则与推理计时一致。
        if (testStats->collectMatching()) testStats->matching.add(matchMs, LatestFrameBuffer::monotonicMs()); // 不重复比对，只保存同一测量值。
    if(best<0 || score<0.5) {
        verificationGate.reset();
        if(now>=statusHoldUntil) setFaceStatus(best<0 ? "尚无可用人脸模板，请先录入人员":QString("未知人员，相似度 %1").arg(score,0,'f',3));
        return;
    }
    const auto& person=peopleCache[templatePeople[best]];
    if(!person.enabled) {
        verificationGate.reset();
        if(now>=statusHoldUntil) setFaceStatus("权限已禁用："+person.name);
        return;
    }
    if(verificationGate.observe(person.number,analysis.detection.frameId,now,analysis.targetBox))
        authorize(person.number,person.name,"人脸");
    else if(now>=statusHoldUntil)
        setFaceStatus(QString("确认中：%1，相似度 %2").arg(person.name).arg(score,0,'f',3));
}

void MainWindow::authorize(const QString& number,const QString& name,const QString& method)
{
    if (closing) return; // 正在退出时拒绝迟到的业务请求。
    if (closing) return;
    // 三种方式都只提交核验结果，能否启动门控由统一控制器判断。
    emit identityAuthorized(number,name,method);
}

void MainWindow::drawDetectionResults(cv::Mat& rgb, const FaceDetector::Result& result) // 只在缩小后的GUI图像上绘制。
{ // 检测绘制开始。
    if (result.sourceSize.width <= 0 || result.sourceSize.height <= 0) return; // 没有原图尺寸时不能猜测坐标比例。
    const double sx = static_cast<double>(rgb.cols) / result.sourceSize.width; // 检测结果仍保留原图坐标。
    const double sy = static_cast<double>(rgb.rows) / result.sourceSize.height; // 独立处理宽高整数取整。
    const double scale = std::min(sx, sy); // 原图字号和线宽按预览比例缩放。
    const auto point = [sx, sy](int x, int y) { return cv::Point(cvRound(x * sx), cvRound(y * sy)); }; // 只转换绘制坐标，不修改模型结果。
    const auto& faces = result.faces; // 借用检测结构，避免复制整个人脸结果数组。
    int maxArea = 0, nearestIndex = -1; // 保留最大人脸高亮规则。
    for (int i = 0; i < faces.count; ++i) { // 在原图坐标下选择最大有效人脸。
        const auto& box = faces.object[i].box; // 直接使用已有检测框。
        const int width = box.right - box.left, height = box.bottom - box.top; // 原图尺寸不受窗口大小影响。
        if (width > 0 && height > 0 && width * height > maxArea) { maxArea = width * height; nearestIndex = i; } // 窗口缩小不能改变主目标选择。
    } // 最大框选择结束。
    cv::putText(rgb, cv::format("Inference: %.2f ms", result.inferenceMs), point(20,30), cv::FONT_HERSHEY_SIMPLEX, 0.8 * scale, cv::Scalar(0,255,0), std::max(1, cvRound(2 * scale))); // 保留检测耗时标注。
    for (int i = 0; i < faces.count; ++i) { // 所有人脸继续绘制，不仅显示主目标。
        const auto& face = faces.object[i]; // 常量引用确保不修改检测结果。
        const bool nearest = i == nearestIndex; // 最大框高亮，其余框置灰。
        const cv::Scalar color = nearest ? cv::Scalar(0,255,0) : cv::Scalar(150,150,150); // 保留原配色。
        cv::rectangle(rgb, point(face.box.left, face.box.top), point(face.box.right, face.box.bottom), color, std::max(1, cvRound((nearest ? 3 : 1) * scale))); // 按实际预览比例绘框。
        for (int j = 0; j < 5; ++j) // 五点与矩形使用完全相同的坐标映射。
            cv::circle(rgb, point(face.ponit[j].x, face.ponit[j].y), std::max(1, cvRound(3 * scale)), cv::Scalar(255,255,0), -1); // 缩小时半径至少一个像素。
        cv::putText(rgb, cv::format("Face %.2f", face.score), point(face.box.left, std::max(15, face.box.top-8)), cv::FONT_HERSHEY_SIMPLEX, 0.6 * scale, cv::Scalar(0,255,0), std::max(1, cvRound(2 * scale))); // 置信度文本仍跟随人脸框。
    } // 检测叠框结束。
} // 识别、对齐和AE使用的原图及坐标保持独立。
void MainWindow::displayFrame(const cv::Mat& rgb) // 只负责把已准备好的预览图交给Qt。
{ // Qt提交开始。
    QImage image(rgb.data, rgb.cols, rgb.rows, static_cast<int>(rgb.step), QImage::Format_RGB888); // 包装GUI私有RGB缓冲，尊重实际行步长。
    preview->setPixmap(QPixmap::fromImage(image)); // 去掉原先每帧pixmap.scaled的重复缩放，QLabel保留居中和边框。
} // 耗时仍只统计提交，不声称等于实际屏幕呈现时间。

void MainWindow::OnPasswordPageExit()
{
    stackedWidget->setCurrentWidget(mainPage);
}

void MainWindow::OnPasswordVerified()
{
    stackedWidget->setCurrentWidget(mainPage);
    authorize(QString(),QStringLiteral("密码用户"),QStringLiteral("密码"));
}

void MainWindow::OnPasswordChanged()
{
    stackedWidget->setCurrentWidget(mainPage);
    statusLabel->setText("密码修改成功");
    statusLabel->setStyleSheet("font-size: 30px;" "font-weight: bold;" "color: green");
}

void MainWindow::updateStartupControls() // 用真实就绪结果控制按钮，不靠固定延时。
{ // 启动状态更新开始。
    const bool faceReady = !closing && cameraReady && faceModelReady && database != nullptr; // 人脸功能需要三个模块都成功。
    for (int index = 0; index < 6; ++index) { // 原有九宫格布局保持不变。
        auto* button = findChild<QToolButton*>(QString("actionButton%1").arg(index)); // 使用现有按钮对象名定位。
        if (button) button->setEnabled(index < 2 ? faceReady : (!closing && database != nullptr)); // 人员和卡片管理只依赖数据库。
    } // 六个相关按钮更新完成，密码和退出功能保留。
    if (exposureButton) exposureButton->setEnabled(!closing && cameraReady); // 相机打开之后才允许切换曝光控制。
} // 模块失败仍保留具体错误提示，不覆盖成统一成功。
bool MainWindow::threadsStopped() // wait(0)只检查，不阻塞GUI。
{ // 原生线程退出后，线程局部对象析构也必须结束。
    const bool servoDone = servoThread.wait(0); // 从未启动的线程也算结束。
    const bool cameraDone = cameraThread.wait(0); // 单独检查，避免短路跳过其他线程。
    const bool faceDone = faceThread.wait(0); // 模型释放可能需要一定时间。
    const bool rfidDone = rfidThread.wait(0); // 等待SPI轮询结束并清理。
    return servoDone && cameraDone && faceDone && rfidDone; // 全部完成才销毁窗口。
} // 不把超时当作可以强制删除线程的依据。
void MainWindow::beginShutdown() // 正常关闭和析构兜底复用同一套停止请求。
{ // 退出调度开始。
    if (closing) return; // 重复点击退出不会重复释放资源。
    closing = true; // 首先阻止新授权、推理调度和迟到回调。
    finishPerformanceTest("程序退出，测试提前结束", false); // 保留已采集的部分报告，退出时不再弹完成窗口。
    if (performanceTestButton) performanceTestButton->setEnabled(false); // 退出过程中禁止重新开始测试。
    detectionEnabled = false; ++detectionGeneration; // 使在途人脸结果失效。
    if (previewTimer) previewTimer->stop(); // 不再提交预览和业务调度。
    if (performanceTimer) performanceTimer->stop(); // 退出期间不继续刷新状态栏。
    if (centralWidget()) centralWidget()->setEnabled(false); // 禁止退出过程中继续点击业务按钮。
    menuBar()->setEnabled(false); // 同时禁止打开新的管理窗口。
    if (accessRecordsDialog) delete accessRecordsDialog.data(); // 在数据库释放前关闭借用数据库的窗口。
    if (enrollmentDialog) enrollmentDialog->close(); // 结束录入，保留数据库直到工作线程结束。
    if (personDialog) personDialog->close(); // 不留下可继续操作的管理窗口。
    if (accessController) accessController->shutdown(); // 先停止接收授权并取消业务动作定时器。
    servoThread.requestInterruption(); // 请求停止，不把它误认为能打断系统调用。
    cameraThread.requestInterruption(); // 采集返回后检查停止标记。
    faceThread.requestInterruption(); // 未开始的推理请求不再执行。
    rfidThread.requestInterruption(); // 读卡轮询返回后停止。
    frameBuffer->stop(); // 唤醒所有等待帧的消费者，禁止继续发布。
    shutdownStartedAt = LatestFrameBuffer::monotonicMs(); // 使用单调时间计算退出等待时长。
    statusBar()->showMessage("正在退出：停止舵机、采集、推理和读卡线程……"); // 明确告知当前状态。
    emit requestWorkerShutdown(); // 每个Worker在线程内清理，然后主动quit。
} // 这里不调用wait，GUI继续处理退出回报与重绘。
void MainWindow::finishShutdownIfReady() // 由短周期定时器检查清理进度。
{ // 检查开始。
    if (!threadsStopped()) { // 底层read或NPU调用尚未返回时保持窗口存在。
        if (LatestFrameBuffer::monotonicMs() - shutdownStartedAt >= 8000) { // 八秒是提示阈值，不是强制销毁期限。
            QStringList pending; // 列出仍未退出的模块，便于定位卡在哪里。
            if (servoThread.isRunning()) pending << "舵机"; // 不把停止请求当成停止成功。
            if (cameraThread.isRunning()) pending << "摄像头"; // USB阻塞可能延长等待。
            if (faceThread.isRunning()) pending << "模型推理"; // 同步推理需自行返回。
            if (rfidThread.isRunning()) pending << "读卡器"; // SPI调用也需要结束。
            statusBar()->showMessage("退出清理耗时较长，仍在等待：" + pending.join("、")); // 保持GUI响应，不使用terminate。
        } // 超时只提示，不能销毁仍在运行的QThread。
        return; // 下次检查继续等待。
    } // 所有工作线程清理结束。
    shutdownComplete = true; // 允许下一次关闭事件通过。
    if (shutdownTimer) shutdownTimer->stop(); // 避免重复发起关闭。
    close(); // 再次触发closeEvent，随后由Qt正常销毁窗口。
} // 数据库、日志和UI成员在析构时按生命周期释放。
void MainWindow::closeEvent(QCloseEvent* event) // 右上角关闭与退出按钮使用同一流程。
{ // 正常退出入口。
    if (shutdownComplete) { event->accept(); return; } // 资源清理完成后才真正关闭。
    event->ignore(); // 第一次先保留窗口，让GUI可以处理清理过程。
    beginShutdown(); // 幂等地发送停止请求。
    if (!shutdownTimer) { // 仅退出时创建检查定时器。
        shutdownTimer = new QTimer(this); // 定时器归GUI所有。
        connect(shutdownTimer, &QTimer::timeout, this, &MainWindow::finishShutdownIfReady); // 不阻塞地检查线程结束。
        shutdownTimer->start(100); // 每100毫秒检查一次，不忙等。
    } // 重复关闭不会建立多个定时器。
} // 不在关闭事件中使用无限wait。
MainWindow::~MainWindow() // 正常退出已清理，直接析构仍保留资源安全兜底。
{ // 析构开始。
    beginShutdown(); // 程序直接销毁窗口时也通知各Worker释放资源。
    servoThread.wait(); // 兜底等待，禁止销毁运行中的线程；正常close路径已结束。
    cameraThread.wait(); // 不能用有限超时后继续析构代替安全清理。
    faceThread.wait(); // 模型上下文必须在线程结束前释放。
    rfidThread.wait(); // SPI资源同样由所属线程清理。
    delete ui; // 最后释放界面对象。
} // 数据库与日志普通成员自动析构。

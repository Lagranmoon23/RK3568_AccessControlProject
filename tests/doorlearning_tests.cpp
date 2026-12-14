#include <QtTest>
#include <QTemporaryDir>
#include <QLineEdit>
#include <QToolButton>
#include <QPushButton>
#include <QLabel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QFile>
#include <QStandardPaths>
#include <QSet>
#include <QTimer>
#include <QElapsedTimer>
#include <opencv2/imgcodecs.hpp>
#include <numeric>
#include <algorithm>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include "autoexposure.h"
#include "mainwindow.h"
#include "persondialog.h"
#include "facerecognizer.h"
#include "facematcher.h"
#include "facealigner.h"
#include "camera.h"
#include "appconfig.h"

class DoorLearningTests : public QObject {
    Q_OBJECT
private:
    std::unique_ptr<QTemporaryDir> data;
    cv::Mat fixture;
    Camera::ExposureState controls() {
        QFile device("/dev/video10");
        if(!device.open(QIODevice::ReadWrite)) throw std::runtime_error("Cannot query camera controls");
        auto get=[&](unsigned id) {
            v4l2_control value{};value.id=id;
            if(ioctl(device.handle(),VIDIOC_G_CTRL,&value)<0) throw std::runtime_error("Cannot read camera control");
            return value.value;
        };
        Camera::ExposureState value;value.mode=get(V4L2_CID_EXPOSURE_AUTO);
        value.exposure=get(V4L2_CID_EXPOSURE_ABSOLUTE);value.gain=get(V4L2_CID_GAIN);return value;
    }
    void feed(MainWindow& window,const cv::Mat& image,int count=1,int interval=100) {
        for(int i=0;i<count;++i) {
            window.frameBuffer->publish(image,1,LatestFrameBuffer::monotonicMs());
            QTest::qWait(interval);
        }
    }
private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        qputenv("DOORLEARNING_SERVO_MODE", "simulation"); // 软件回归禁止真实 PWM，避免已有测试意外驱动舵机。
        data.reset(new QTemporaryDir);QVERIFY(data->isValid());
        qputenv("DOORLEARNING_DATA_DIR",data->path().toUtf8());
        fixture=cv::imread(qEnvironmentVariable("DOORLEARNING_TEST_FRAME").toStdString());
        QVERIFY2(!fixture.empty(),"Set DOORLEARNING_TEST_FRAME to a real one-face image");
    }
    void matcherAndGate() {
        std::vector<float> a(512,0),b(512,0);a[0]=1;b[1]=1;
        double score=5;
        QCOMPARE(FaceMatcher::findBestMatch(a,{b,a},score),1);QVERIFY(qAbs(score-1)<1e-6);
        QCOMPARE(FaceMatcher::findBestMatch({}, {a},score),-1);
        VerificationGate gate;const cv::Rect box(10,10,100,100);
        QVERIFY(!gate.observe("a",1,1000,box));
        QVERIFY(!gate.observe("a",1,1010,box)); // 同一源帧不重复计数。
        QVERIFY(!gate.observe("a",2,1100,box));
        QVERIFY(gate.observe("a",3,1200,box));
        QVERIFY(!gate.observe("a",4,1300,box));
        QVERIFY(!gate.observe("a",5,1400,box));
        QVERIFY(!gate.observe("a",6,1500,box)); // 冷却内不再授权。
        gate.reset();
        QVERIFY(!gate.observe("a",7,4300,box));
        QVERIFY(!gate.observe("a",8,4400,box));
        QVERIFY(gate.observe("a",9,4500,box));
        gate.reset();
        QVERIFY(!gate.observe("a",10,8000,box));
        QVERIFY(!gate.observe("b",11,8100,box));
        QVERIFY(!gate.observe("b",12,8200,box));
        QVERIFY(gate.observe("b",13,8300,box));
        gate.reset();
        QVERIFY(!gate.observe("a",14,12000,box));
        QVERIFY(!gate.observe("a",15,13000,box)); // 间隔过大重计数。
        QVERIFY(!gate.observe("a",16,13100,cv::Rect(500,500,100,100)));
    }
    void sqliteCrudAndPersistence() {
        const QString path=data->path()+"/crud.sqlite";
        std::vector<float> unit(512,0);unit[0]=1;
        {
            FaceDatabase db(path,"test-model");
            db.enroll("001","测试人员",true,unit,false);
            db.addCard("001","AABBCCDD");
            auto people=db.people();QCOMPARE(people.size(),std::size_t(1));
            QCOMPARE(people[0].feature.size(),std::size_t(512));
            QVERIFY(people[0].feature==unit);QCOMPARE(db.personForCard("aabbccdd"),QString("001"));
            QVERIFY_EXCEPTION_THROWN(db.addPerson("001","重复编号",true),std::exception);
            QVERIFY_EXCEPTION_THROWN(db.addCard("001","AABBCCDD"),std::exception);
            QVERIFY_EXCEPTION_THROWN(db.addCard("absent","11223344"),std::exception);
            QVERIFY_EXCEPTION_THROWN(db.enroll("bad","错误特征",true,{},false),std::exception);
            QCOMPARE(db.people().size(),std::size_t(1)); // 事务已回滚。
            db.updatePerson("001","已修改",false);
            QVERIFY(db.personForCard("AABBCCDD").isEmpty());
        }
        {
            FaceDatabase db(path,"test-model");
            QCOMPARE(db.people()[0].name,QString("已修改"));
            QVERIFY(!db.people()[0].enabled);
            db.updatePerson("001","恢复权限",true);
            db.deleteFeature("001");QVERIFY(db.people()[0].feature.empty());
            db.saveFeature("001",unit);
        }
        {
            FaceDatabase changedModel(path,"another-model");
            QVERIFY(changedModel.people()[0].feature.empty());
        }
        {
            FaceDatabase db(path,"test-model");
            db.deletePerson("001");QVERIFY(db.people().empty());
            QVERIFY(db.personForCard("AABBCCDD").isEmpty()); // 外键级联删除。
        }
        QVERIFY_EXCEPTION_THROWN(FaceDatabase::decodeFeature(QByteArray(2047,'x')),std::exception);
    }
    void npuRepeatedInference() {
        QElapsedTimer timer;timer.start();
        FaceRecognizer recognizer(AppConfig::recognizerPath().toStdString());
        const double initMs=timer.nsecsElapsed()/1e6;
        QCOMPARE(recognizer.outputAttributes().n_elems,uint32_t(512));
        const cv::Mat aligned=cv::imread((QDir::homePath()+"/Desktop/aligned_face.png").toStdString());
        QVERIFY(aligned.size()==cv::Size(112,112));
        auto reference=recognizer.extract(aligned);QVERIFY(FaceMatcher::l2Normlize(reference));
        std::vector<double> times;double preprocess=0,postprocess=0;
        for(int i=0;i<60;++i) {
            auto feature=recognizer.extract(aligned);QVERIFY(FaceMatcher::l2Normlize(feature));
            double similarity=0;QVERIFY(FaceMatcher::consineSimilarity(reference,feature,similarity));
            QVERIFY(similarity>0.99999);
            if(i>=10) {const auto t=recognizer.lastTimings();times.push_back(t.inferenceMs);
                preprocess+=t.preprocessMs;postprocess+=t.postprocessMs;}
        }
        QVERIFY_EXCEPTION_THROWN(recognizer.extract(cv::Mat()),std::exception);
        QVERIFY_EXCEPTION_THROWN(recognizer.extract(cv::Mat(113,112,CV_8UC3)),std::exception);
        QVERIFY_EXCEPTION_THROWN(FaceRecognizer("/tmp/no-such-doorlearning-model.rknn"),std::exception);
        // 错误输入后仍可继续推理，确认资源没有被错误清理。
        QVERIFY(FaceMatcher::isValidFeature(recognizer.extract(aligned)));
        std::sort(times.begin(),times.end());
        QJsonObject report{{"initialization_ms",initMs},{"warmup",10},{"timed_runs",50},
            {"inference_median_ms",times[25]},{"inference_p95_ms",times[47]},
            {"mean_preprocess_ms",preprocess/50},{"mean_postprocess_ms",postprocess/50}};
        const QString folder=qEnvironmentVariable("DOORLEARNING_REPORT_DIR");
        if(!folder.isEmpty()) {
            QDir().mkpath(folder);QFile out(folder+"/npu.json");QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(QJsonDocument(report).toJson());
            QFile featureOut(folder+"/cpp_feature.bin");QVERIFY(featureOut.open(QIODevice::WriteOnly));
            featureOut.write(FaceDatabase::encodeFeature(reference));
        }
        qInfo().noquote()<<QJsonDocument(report).toJson(QJsonDocument::Compact);
    }
    void exposureFeedbackAlgorithm() {
        AutoExposure ae;ae.configure(1,5000,1);
        cv::Mat dark(120,160,CV_8UC3,cv::Scalar(10,10,10));
        auto m=ae.update(dark,cv::Rect(),100,1000);
        QVERIFY(m.measured);QVERIFY(!m.faceRegion);QCOMPARE(m.suggestedExposure,250);
        ae.applied(1000);
        QVERIFY(!ae.update(dark,cv::Rect(),250,1033).measured);
        QVERIFY(!ae.update(dark,cv::Rect(),250,1066).measured);
        QVERIFY(!ae.update(dark,cv::Rect(),250,1099).measured);
        m=ae.update(dark,cv::Rect(),250,1132);QCOMPARE(m.suggestedExposure,300);
        ae.reset();cv::Mat bright(120,160,CV_8UC3,cv::Scalar(255,255,255));
        m=ae.update(bright,cv::Rect(),100,2000);QCOMPARE(m.suggestedExposure,45);
        ae.reset();m=ae.update(bright,cv::Rect(),10,2200);QCOMPARE(m.suggestedExposure,10);
        ae.reset();cv::Mat normal(120,160,CV_8UC3,cv::Scalar(110,110,110));
        m=ae.update(normal,cv::Rect(),100,3000);QCOMPARE(m.suggestedExposure,100);
        normal.setTo(cv::Scalar(90,90,90));m=ae.update(normal,cv::Rect(),100,3100);
        QVERIFY(qAbs(m.smoothedGray-103.0)<1e-6);
        ae.reset();cv::Mat mixed=bright.clone();const cv::Rect face(5,5,50,60);
        mixed(face).setTo(cv::Scalar(105,105,105));
        m=ae.update(mixed,face,100,4000);QVERIFY(m.faceRegion);QCOMPARE(m.suggestedExposure,100);
        ae.reset();m=ae.update(mixed,cv::Rect(-1000,-1000,10,10),100,4200);
        QVERIFY(!m.faceRegion);QVERIFY(m.suggestedExposure<100);
        ae.configure(5,500,3);m=ae.update(dark,cv::Rect(),100,5000);
        QVERIFY((m.suggestedExposure-5)%3==0);QVERIFY(m.suggestedExposure<=300);
        QVERIFY_EXCEPTION_THROWN(ae.configure(500,1000,1000),std::exception);
    }
    void hardwareExposureAndRestore() {
        const auto before=controls();
        {
            Camera camera(10,1280,720,30);QVERIFY(camera.isOpened());
            auto state=camera.beginSoftwareExposure();QCOMPARE(state.mode,int(V4L2_EXPOSURE_MANUAL));
            const int testValue=before.exposure==50 ? 80:50;
            QCOMPARE(camera.setExposure(testValue),testValue);
            QCOMPARE(controls().gain,before.gain);
            QVERIFY(camera.endSoftwareExposure());
            auto restored=controls();QCOMPARE(restored.exposure,before.exposure);QCOMPARE(restored.mode,before.mode);
            camera.beginSoftwareExposure();camera.setExposure(testValue);
        } // 析构也必须恢复，不依赖显式 endSoftwareExposure。
        const auto restored=controls();QCOMPARE(restored.exposure,before.exposure);
        QCOMPARE(restored.mode,before.mode);QCOMPARE(restored.gain,before.gain);
    }
    void actualWorkerAndGuiWorkflow() {
        MainWindow window(nullptr,false);window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.faceModelReady,15000);
        QSignalSpy authorized(&window,&MainWindow::identityAuthorized);
        QSignalSpy metering(&window,&MainWindow::requestMeteringRegion);
        // 使用可控源帧验证“仅 AE 检测”路径：有真实人脸也不提取身份特征。
        window.cameraEnabled=true;
        feed(window,fixture,3,150);
        QVERIFY(window.latestResult.faces.count>0);QCOMPARE(window.latestRecognitionMs,0.0);
        QVERIFY(!metering.isEmpty());QVERIFY(metering.last().at(0).toRect().width()>0);
        QCOMPARE(authorized.count(),0);
        window.cameraEnabled=false;window.invalidateFaceResults();
        auto* registerButton=window.findChild<QToolButton*>("actionButton1");QVERIFY(registerButton);
        QTest::mouseClick(registerButton,Qt::LeftButton);
        QVERIFY(window.enrollmentDialog);
        auto* number=window.enrollmentDialog->findChild<QLineEdit*>("personNumber");
        auto* name=window.enrollmentDialog->findChild<QLineEdit*>("personName");
        number->setText("gui-001");name->setText("自动验证人员");
        feed(window,fixture,3,150);
        QVERIFY(window.database->people().empty()); // 未点击采集不能注册。
        QTest::mouseClick(window.enrollmentDialog->findChild<QPushButton*>("captureFace"),Qt::LeftButton);
        feed(window,cv::Mat::zeros(fixture.size(),CV_8UC3),2,150);
        QVERIFY(window.database->people().empty());
        window.enrollmentDeadline=LatestFrameBuffer::monotonicMs()-1;
        QTRY_VERIFY_WITH_TIMEOUT(window.enrollmentRequestedAt==0,1000);
        QVERIFY(window.enrollmentDialog->findChild<QLabel*>("enrollmentMessage")->text().contains("超时"));
        QTest::mouseClick(window.enrollmentDialog->findChild<QPushButton*>("captureFace"),Qt::LeftButton);
        QTest::qWait(20);
        for(int i=0;i<20 && window.enrollmentDialog;++i) feed(window,fixture,1,180);
        QVERIFY2(!window.enrollmentDialog,"Registration must finish with real detector/aligner/NPU outputs");
        QCOMPARE(window.database->people().size(),std::size_t(1));
        QTest::mouseClick(window.faceVerifyButton,Qt::LeftButton);
        for(int i=0;i<20 && authorized.count()==0;++i) feed(window,fixture,1,150);
        QCOMPARE(authorized.count(),1);
        QCOMPARE(authorized.at(0).at(0).toString(),QString("gui-001"));
        feed(window,fixture,6,150);QCOMPARE(authorized.count(),1); // 冷却。
        const quint64 oldGeneration=window.detectionGeneration;
        QTest::mouseClick(window.faceVerifyButton,Qt::LeftButton);
        QTest::qWait(200);QVERIFY(!window.detectionEnabled);
        FaceAnalysis delayed;
        delayed.feature=window.database->people()[0].feature;
        delayed.detection.frameId=window.guiLastFrameId;delayed.detection.capturedAtMs=LatestFrameBuffer::monotonicMs();
        window.onFaceResult(delayed,oldGeneration);QCOMPARE(authorized.count(),1);
        window.faceVerifyButton->setChecked(true);
        window.onFaceResult(delayed,oldGeneration);
        QVERIFY(window.latestResult.frameId==0); // 重新开启后也必须拒绝上一代请求的结果。
        window.faceVerifyButton->setChecked(false);
        feed(window,fixture,3,100);QCOMPARE(authorized.count(),1);
        // 未知人员、无人脸、权限拒绝、删除后拒绝均走真实推理结果。
        const cv::Mat other=cv::imread((QDir::homePath()+"/Desktop/project/step2_character/wangbaoqiang.jpg").toStdString());
        QVERIFY(!other.empty());
        QTest::qWait(2300);QTest::mouseClick(window.faceVerifyButton,Qt::LeftButton);
        feed(window,other,8,160);QCOMPARE(authorized.count(),1);
        feed(window,cv::Mat::zeros(fixture.size(),CV_8UC3),5,150);QCOMPARE(authorized.count(),1);
        window.database->updatePerson("gui-001","自动验证人员",false);window.reloadPeople();
        feed(window,fixture,7,150);QCOMPARE(authorized.count(),1);
        QVERIFY(window.statusLabel->text().contains("禁用"));
        window.database->updatePerson("gui-001","自动验证人员",true);window.reloadPeople();
        window.faceVerifyButton->setChecked(false);
        window.cardMode=2;window.cardPerson="gui-001";window.cardDeadline=LatestFrameBuffer::monotonicMs()+1000;
        window.onCard("11223344");QVERIFY(window.database->people()[0].cards.contains("11223344"));
        QCOMPARE(window.cardMode,0);
        window.cardMode=1;window.onCard("11223344");QCOMPARE(authorized.count(),2);
        QCOMPARE(authorized.at(1).at(2).toString(),QString("卡片"));
        window.onCard("11223344");QCOMPARE(authorized.count(),2);
        window.onCard("FFFFFFFF");QCOMPARE(authorized.count(),2);
        window.database->deleteFeature("gui-001");window.reloadPeople();
        window.faceVerifyButton->setChecked(true);feed(window,fixture,5,150);QCOMPARE(authorized.count(),2);
        window.faceVerifyButton->setChecked(false);
        window.openEnrollment("gui-001");QVERIFY(window.enrollmentDialog);
        QTest::mouseClick(window.enrollmentDialog->findChild<QPushButton*>("captureFace"),Qt::LeftButton);
        QTest::qWait(20);
        for(int i=0;i<20 && window.enrollmentDialog;++i) feed(window,fixture,1,180);
        QVERIFY(!window.enrollmentDialog);QVERIFY(!window.database->people()[0].feature.empty());
        window.openPeople();QVERIFY(window.personDialog);window.personDialog->close();
        const QString report=qEnvironmentVariable("DOORLEARNING_REPORT_DIR");
        if(!report.isEmpty()) {feed(window,fixture,1,100);QVERIFY(window.grab().save(report+"/gui.png"));}
        window.close(); // 析构等待线程退出，不允许 QThread running 警告。
    }
    void realCameraSmoke() {
        Camera camera(10,1280,720,30);QVERIFY(camera.isOpened());
        int nonblack=0;std::vector<double> times;
        for(int i=0;i<45;++i) {
            cv::Mat frame;QElapsedTimer timer;timer.start();QVERIFY(camera.read(frame));
            if(i>=5) times.push_back(timer.nsecsElapsed()/1e6);
            QCOMPARE(frame.cols,1280);QCOMPARE(frame.rows,720);
            const auto mean=cv::mean(frame);if(mean[0]+mean[1]+mean[2]>3) ++nonblack;
        }
        QVERIFY(nonblack>=40);std::sort(times.begin(),times.end());
        qInfo()<<"Camera read median ms"<<times[times.size()/2]<<"nonblack frames"<<nonblack;
    }
    void recordedFacePipelinePerformance() {
        MainWindow window(nullptr,false);window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.faceModelReady,15000);
        if(window.templates.empty()) {
            window.openEnrollment();QVERIFY(window.enrollmentDialog);
            window.enrollmentDialog->findChild<QLineEdit*>("personNumber")->setText("perf-001");
            window.enrollmentDialog->findChild<QLineEdit*>("personName")->setText("性能验证人员");
            QTest::mouseClick(window.enrollmentDialog->findChild<QPushButton*>("captureFace"),Qt::LeftButton);
            QTest::qWait(20);
            for(int i=0;i<20 && window.enrollmentDialog;++i) feed(window,fixture,1,150);
            QVERIFY(!window.enrollmentDialog);
        }
        QElapsedTimer elapsed;elapsed.start();qint64 firstAuthorization=-1;
        connect(&window,&MainWindow::identityAuthorized,&window,[&] {
            if(firstAuthorization<0) firstAuthorization=elapsed.elapsed();
        });
        window.faceVerifyButton->setChecked(true);
        QTimer publisher;publisher.setTimerType(Qt::PreciseTimer);
        int published=0;
        connect(&publisher,&QTimer::timeout,&window,[&] {
            window.frameBuffer->publish(fixture,0,LatestFrameBuffer::monotonicMs());
            ++published;window.scheduleInference();
        });
        publisher.start(33);
        std::vector<double> pipeline,recognition;quint64 last=0;
        while(elapsed.elapsed()<5000) {
            QTest::qWait(10);
            if(window.latestResult.frameId>0 && window.latestResult.frameId!=last && window.latestRecognitionMs>0) {
                last=window.latestResult.frameId;pipeline.push_back(window.latestPipelineMs);
                recognition.push_back(window.latestRecognitionMs);
            }
        }
        publisher.stop();QVERIFY(firstAuthorization>0);QVERIFY(!pipeline.empty());
        const double seconds=elapsed.nsecsElapsed()/1e9;
        std::sort(pipeline.begin(),pipeline.end());std::sort(recognition.begin(),recognition.end());
        QJsonObject report{{"scope","Recorded single-face replay with real RetinaFace/R50 NPU and GUI. Excludes sensor capture and does not test varied identities/poses."},
            {"duration_s",seconds},{"source_width",fixture.cols},{"source_height",fixture.rows},
            {"source_publish_fps",published/seconds},{"recognition_result_fps",pipeline.size()/seconds},
            {"first_authorization_ms",double(firstAuthorization)},
            {"pipeline_median_ms",pipeline[pipeline.size()/2]},
            {"pipeline_p95_ms",pipeline[std::size_t((pipeline.size()-1)*0.95)]},
            {"recognition_median_ms",recognition[recognition.size()/2]}};
        const auto folder=qEnvironmentVariable("DOORLEARNING_REPORT_DIR");
        if(!folder.isEmpty()) {QFile out(folder+"/recorded-pipeline.json");QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(QJsonDocument(report).toJson());}
        qInfo().noquote()<<QJsonDocument(report).toJson(QJsonDocument::Compact);
        window.close();
    }
    void liveThreadsAndShutdown() {
        const auto before=controls();
        {
        MainWindow window;window.show();
        QTRY_VERIFY_WITH_TIMEOUT(window.faceModelReady,15000);
        QTRY_VERIFY_WITH_TIMEOUT(window.guiLastFrameId>0,5000);
        QTRY_VERIFY_WITH_TIMEOUT(!window.meteringRegion.isEmpty(),5000);
        QVERIFY(window.autoExposureEnabled);QCOMPARE(controls().mode,int(V4L2_EXPOSURE_MANUAL));
        window.faceVerifyButton->setChecked(true);QTest::qWait(1200);
        QSet<quint64> previewFrames,detectionFrames;
        int framesWithFace=0,recognitionSamples=0;
        quint64 lastDetection=window.latestResult.frameId;
        std::vector<double> pipeline;
        QJsonArray exposureSamples;
        qint64 lastExposureSample=-1000;
        QElapsedTimer elapsed;elapsed.start();
        while(elapsed.elapsed()<5000) {
            QTest::qWait(10);
            if(elapsed.elapsed()-lastExposureSample>=200) {
                const auto state=controls();
                QVERIFY(state.exposure>=10 && state.exposure<=300);
                QCOMPARE(state.gain,before.gain);
                exposureSamples.append(QJsonObject{{"elapsed_ms",double(elapsed.elapsed())},
                    {"exposure",state.exposure},{"gain",state.gain},{"region_stats",window.exposureStatusText}});
                lastExposureSample=elapsed.elapsed();
            }
            previewFrames.insert(window.guiLastFrameId);
            if(window.latestResult.frameId!=lastDetection && window.latestResult.frameId>0) {
                lastDetection=window.latestResult.frameId;
                detectionFrames.insert(lastDetection);pipeline.push_back(window.latestPipelineMs);
                if(window.latestResult.faces.count>0) ++framesWithFace;
                if(window.latestRecognitionMs>0) ++recognitionSamples;
            }
        }
        QVERIFY2(previewFrames.size()>50,"Preview must continue while both models run");
        QVERIFY2(!detectionFrames.isEmpty(),"FaceWorker must return results from the live camera");
        const double seconds=elapsed.nsecsElapsed()/1e9;
        std::sort(pipeline.begin(),pipeline.end());
        QJsonObject report{{"duration_s",seconds},{"preview_fps",previewFrames.size()/seconds},
            {"ae_enabled_by_default",true},{"ae_samples",exposureSamples},
            {"detection_result_fps",detectionFrames.size()/seconds},
            {"frames_with_faces",framesWithFace},{"recognition_samples",recognitionSamples},
            {"pipeline_median_ms",pipeline[pipeline.size()/2]},
            {"pipeline_p95_ms",pipeline[std::size_t((pipeline.size()-1)*0.95)]},
            {"note","Live scene only. Recognition runs when a usable face is detected; pipeline varies with face presence."}};
        const auto folder=qEnvironmentVariable("DOORLEARNING_REPORT_DIR");
        if(!folder.isEmpty()) {
            QFile out(folder+"/live.json");QVERIFY(out.open(QIODevice::WriteOnly));out.write(QJsonDocument(report).toJson());
            QVERIFY(window.grab().save(folder+"/live-gui.png"));
        }
        qInfo().noquote()<<QJsonDocument(report).toJson(QJsonDocument::Compact);
        QTest::mouseClick(window.exposureButton,Qt::LeftButton);
        QTest::qWait(200);QVERIFY(!window.autoExposureEnabled);
        auto restored=controls();QCOMPARE(restored.mode,before.mode);QCOMPARE(restored.exposure,before.exposure);
        QCOMPARE(restored.gain,before.gain);
        QTest::mouseClick(window.exposureButton,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!window.meteringRegion.isEmpty(),5000);
        QVERIFY(window.autoExposureEnabled);
        window.close();
        }
        const auto after=controls();QCOMPARE(after.mode,before.mode);QCOMPARE(after.exposure,before.exposure);
        QCOMPARE(after.gain,before.gain);
    }
};
QTEST_MAIN(DoorLearningTests)
#include "doorlearning_tests.moc"

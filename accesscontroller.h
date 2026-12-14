#ifndef ACCESSCONTROLLER_H
#define ACCESSCONTROLLER_H

#include <QObject>
#include <QElapsedTimer>
#include "accessrecord.h"

class QTimer;

// 只协调已经通过核验的请求，不做人脸推理、SQL 写入或 PWM 输出。
// 本类和定时器由同一事件线程使用；未来舵机线程通过队列连接回报结果。
class AccessController : public QObject
{
    Q_OBJECT
public:
    enum class State { Closed, Opening, Open, Closing, Fault };
    Q_ENUM(State)

    struct Options {
        int holdOpenMs = 3000;
        int motionTimeoutMs = 3000;
        int cooldownMs = 3000;
    };

    explicit AccessController(QObject* parent = nullptr);
    AccessController(const Options& options, QObject* parent = nullptr);
    State state() const { return state_; }
    quint64 cycleId() const { return cycleId_; }
    QString sessionId() const { return sessionId_; }
    static QString stateText(State state);

public slots:
    void requestAccess(const QString& number, const QString& name, const QString& method);
    void onOpened(quint64 cycleId);
    void onClosed(quint64 cycleId);
    void onActuatorError(quint64 cycleId, const QString& reason);
    void retryClose();
    void shutdown();
    void setActuatorReady(bool ready); // 硬件初始化完成前拒绝新授权，不阻塞界面等待。
    void actuatorUnavailable(const QString& reason); // 初始化失败也能进入故障，不假装执行器可用。

signals:
    void stateChanged(AccessController::State state);
    void requestOpen(quint64 cycleId);
    void requestClose(quint64 cycleId);
    void requestStop(quint64 cycleId); // 故障时要求执行器中断运动，不冒充关门完成。
    void accessAccepted(const QString& number, const QString& name, const QString& method);
    void requestIgnored(const QString& reason);
    void eventOccurred(const AccessRecord& record);

private:
    void changeState(State state);
    void beginClosing();
    void fail(const QString& reason);
    void record(const QString& event, const QString& detail);
    void ignore(const QString& number, const QString& name, const QString& method, const QString& reason);

    Options options_;
    State state_ = State::Closed;
    quint64 cycleId_ = 0;
    QString sessionId_;
    QString number_, name_, method_;
    QTimer* holdTimer_;
    QTimer* motionTimer_;
    QElapsedTimer clock_;
    qint64 nextAllowedAt_ = 0;
    bool accepting_ = true;
    bool actuatorReady_ = true; // 模拟器默认就绪；硬件接入时由 GUI 先设为 false。
};
Q_DECLARE_METATYPE(AccessController::State)

#endif

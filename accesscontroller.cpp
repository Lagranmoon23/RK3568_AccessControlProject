#include "accesscontroller.h"
#include <QTimer>
#include <QUuid>
#include <QDateTime>
#include <stdexcept>

AccessController::AccessController(QObject* parent)
    : AccessController(Options(), parent)
{
}

AccessController::AccessController(const Options& options, QObject* parent)
    : QObject(parent), options_(options),
      sessionId_(QUuid::createUuid().toString(QUuid::WithoutBraces)),
      holdTimer_(new QTimer(this)), motionTimer_(new QTimer(this))
{
    if (options.holdOpenMs < 1 || options.motionTimeoutMs < 1 || options.cooldownMs < 0)
        throw std::invalid_argument("Invalid door controller timer options");

    clock_.start();
    holdTimer_->setSingleShot(true);
    motionTimer_->setSingleShot(true);
    holdTimer_->setTimerType(Qt::PreciseTimer);
    motionTimer_->setTimerType(Qt::PreciseTimer);
    connect(holdTimer_, &QTimer::timeout, this, &AccessController::beginClosing);
    connect(motionTimer_, &QTimer::timeout, this, [this] {
        if (state_ != State::Opening && state_ != State::Closing) return;
        fail(state_ == State::Opening ? QStringLiteral("等待开门确认超时")
                                     : QStringLiteral("等待关门确认超时"));
    });
}

QString AccessController::stateText(State state)
{
    switch (state) {
    case State::Closed: return QStringLiteral("已关闭");
    case State::Opening: return QStringLiteral("正在开门");
    case State::Open: return QStringLiteral("已打开，等待自动关门");
    case State::Closing: return QStringLiteral("正在关门");
    case State::Fault: return QStringLiteral("故障，门状态未确认");
    }
    return QStringLiteral("未知状态");
}

void AccessController::changeState(State state)
{
    if (state_ == state) return;
    state_ = state;
    emit stateChanged(state_);
}

void AccessController::record(const QString& event, const QString& detail)
{
    AccessRecord entry;
    entry.sessionId = sessionId_;
    entry.cycleId = cycleId_;
    entry.number = number_;
    entry.name = name_;
    entry.method = method_;
    entry.event = event;
    entry.detail = detail;
    entry.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    emit eventOccurred(entry);
}

void AccessController::ignore(const QString& number, const QString& name,
                              const QString& method, const QString& reason)
{
    AccessRecord entry;
    entry.sessionId = sessionId_;
    entry.cycleId = cycleId_;
    // 重复请求可能来自另一个人/另一种方式，不能写成正在通行的那个人。
    entry.number = number;
    entry.name = name;
    entry.method = method;
    entry.event = "ignored";
    entry.detail = reason;
    entry.createdAt = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    emit eventOccurred(entry);
    emit requestIgnored(reason);
}

void AccessController::requestAccess(const QString& number, const QString& name, const QString& method)
{
    if (!accepting_) { ignore(number, name, method, "控制器已停止"); return; }
    if (!actuatorReady_) { ignore(number, name, method, "舵机尚未就绪，请检查 PWM 初始化状态"); return; } // 不把请求提前排给未初始化硬件。
    const bool password = method == QStringLiteral("密码");
    const bool knownMethod = password || method == QStringLiteral("人脸") || method == QStringLiteral("卡片");
    if (!knownMethod || name.trimmed().isEmpty() || (!password && number.trimmed().isEmpty())) {
        ignore(number, name, method, "授权信息不完整"); return;
    }
    if (state_ != State::Closed) {
        ignore(number, name, method, state_ == State::Fault ? QStringLiteral("门控故障，需先确认关门")
                                                         : QStringLiteral("正在执行通行流程，忽略重复请求"));
        return;
    }
    if (clock_.elapsed() < nextAllowedAt_) {
        ignore(number, name, method, "统一授权冷却中"); return;
    }

    ++cycleId_;
    number_ = number;
    name_ = name;
    method_ = method;
    nextAllowedAt_ = clock_.elapsed() + options_.cooldownMs;
    // 先设置状态和超时，再发命令，兼容执行器同步或异步回报。
    changeState(State::Opening);
    motionTimer_->start(options_.motionTimeoutMs);
    record("accepted", "核验请求已接受，开始门控流程");
    emit accessAccepted(number_, name_, method_);
    emit requestOpen(cycleId_);
}

void AccessController::onOpened(quint64 cycleId)
{
    if (!accepting_ || cycleId != cycleId_ || state_ != State::Opening) return;
    motionTimer_->stop();
    changeState(State::Open);
    record("opened", "执行器已回报开门完成");
    holdTimer_->start(options_.holdOpenMs);
}

void AccessController::beginClosing()
{
    if (!accepting_ || state_ != State::Open) return;
    holdTimer_->stop();
    changeState(State::Closing);
    motionTimer_->start(options_.motionTimeoutMs);
    record("close_requested", "保持时间结束，开始关门");
    emit requestClose(cycleId_);
}

void AccessController::onClosed(quint64 cycleId)
{
    if (!accepting_ || cycleId != cycleId_ || state_ != State::Closing) return;
    motionTimer_->stop();
    changeState(State::Closed);
    record("closed", "执行器已回报关门完成");
}

void AccessController::fail(const QString& reason)
{
    holdTimer_->stop();
    motionTimer_->stop();
    changeState(State::Fault);
    record("fault", reason);
    emit requestStop(cycleId_); // 状态已变为故障，再通知舵机停止，迟到回报将被忽略。
}

void AccessController::onActuatorError(quint64 cycleId, const QString& reason)
{
    if (!accepting_ || cycleId != cycleId_ || state_ == State::Closed || state_ == State::Fault) return;
    fail(reason.isEmpty() ? QStringLiteral("执行器报告故障") : reason);
}

void AccessController::retryClose()
{
    if (!accepting_ || !actuatorReady_ || state_ != State::Fault) return; // 未就绪时不发送恢复动作。
    ++cycleId_; // 使之前遗留的开门/关门回报失效。
    changeState(State::Closing);
    motionTimer_->start(options_.motionTimeoutMs);
    record("close_requested", "故障恢复：重新请求关门");
    emit requestClose(cycleId_);
}

void AccessController::setActuatorReady(bool ready) // 只修改可接收授权的条件。
{ // 函数开始。
    actuatorReady_ = ready; // 不因此自动开门或假定故障已经恢复。
} // 函数结束。

void AccessController::actuatorUnavailable(const QString& reason) // 处理无动作代次的初始化故障。
{ // 函数开始。
    if (!accepting_) return; // 退出过程中不重新启动状态处理。
    actuatorReady_ = false; // 后续所有核验请求都被阻止。
    fail(reason.isEmpty() ? QStringLiteral("舵机初始化失败") : reason); // 显示并记录真实原因。
} // 函数结束。

void AccessController::shutdown()
{
    if (!accepting_) return;
    accepting_ = false;
    holdTimer_->stop();
    motionTimer_->stop();
    if (state_ != State::Closed && state_ != State::Fault)
        fail("控制器停止，未收到本次关门完成确认");
}

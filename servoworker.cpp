#include "servoworker.h" // 引入 Worker 声明。
#include <QTimer> // 使用非阻塞动作计时。
#include <QDebug> // 输出停止失败诊断。
#include <exception> // 捕获资源创建中的异常，避免穿过 Qt 事件循环。
namespace // 限制演示动作参数的作用域。
{ // 参数区域开始。
const int ForwardRunMs = 500; // 顺转500ms起步，用户必须按空载结果校准，不代表90度。
const int ReverseRunMs = 500; // 逆转500ms起步，负载不同可能需要独立校准。
const int NeutralSettleMs = 100; // 中位输出保持100ms，约五个50Hz脉冲后再回报。
} // 参数区域结束。
ServoWorker::ServoWorker(const QString& chipPath, QObject* parent) // GUI 线程只创建轻量对象。
    : QObject(parent), chipPath_(chipPath) // 保存路径，暂不创建硬件对象和定时器。
{ // 构造函数开始。
} // 资源在 initialize 槽中获取。
ServoWorker::~ServoWorker() // 对象应在舵机线程中销毁。
{ // 析构函数开始。
    shutdown(); // 与正常退出共用停止流程，重复调用也安全。
} // QObject 随后销毁其子定时器。
void ServoWorker::initialize() // 由 QThread::started 队列调用。
{ // 函数开始。
    if (shuttingDown_) return; // 退出后不重新获取硬件。
    if (ready_) { emit initialized(true, QString()); return; } // 重复初始化不替换已就绪对象。
    if (ForwardRunMs < 1 || ForwardRunMs > 2000 || ReverseRunMs < 1 || ReverseRunMs > 2000 || NeutralSettleMs < 20 || NeutralSettleMs > 500) // 拒绝负时间和超过控制器超时预算的校准值。
    { // 时长配置错误处理开始。
        emit initialized(false, "旋转时长必须为1～2000ms，中位等待必须为20～500ms"); // 参数不合法时不接管 PWM。
        return; // 避免错误定时器使运动无法正常结束。
    } // 时长配置检查结束。
    try // 将异常转为状态消息。
    { // 初始化流程开始。
        servo_.reset(new Servo(chipPath_)); // 在舵机线程内创建资源所有者。
        if (!servo_->initialize()) // 只配置并输出中位，不调用旋转接口。
        { // 初始化失败处理开始。
            const QString error = servo_->lastError(); // 在销毁前保存具体错误。
            servo_.reset(); // 析构会在可能已接管时再次尝试停止。
            emit initialized(false, error); // 提示路径、权限或极性错误，不静默切回模拟器。
            return; // 不允许随后运动。
        } // 硬件初始化检查结束。
        if (!motionTimer_) // 避免重复创建定时器。
        { // 定时器创建开始。
            motionTimer_ = new QTimer(this); // 子对象随 Worker 归属当前线程。
            settleTimer_ = new QTimer(this); // 中位等待也在当前线程执行。
            motionTimer_->setSingleShot(true); // 每条运动指令只结束一次。
            settleTimer_->setSingleShot(true); // 每个中位等待只回报一次。
            motionTimer_->setTimerType(Qt::PreciseTimer); // 尽量减少粗粒度定时提前触发。
            settleTimer_->setTimerType(Qt::PreciseTimer); // 保持停止脉冲等待时间。
            connect(motionTimer_, &QTimer::timeout, this, &ServoWorker::finishMovement); // 运动到时先停止。
            connect(settleTimer_, &QTimer::timeout, this, &ServoWorker::finishSettling); // 停止等待后再确认。
        } // 定时器创建结束。
        ready_ = true; // 此后接受动作请求。
        emit initialized(true, QString()); // 通知 GUI 可以启用统一授权。
    } // 初始化流程结束。
    catch (const std::exception& e) // 不让异常逃出槽函数。
    { // 异常处理开始。
        ready_ = false; servo_.reset(); // 清除可用状态并释放资源。
        emit initialized(false, QString::fromUtf8(e.what())); // 将错误交给 GUI 显示。
    } // 异常处理结束。
} // 初始化槽结束。
void ServoWorker::open(quint64 cycleId) // 接收控制器的开门动作请求。
{ // 函数开始。
    beginAction(cycleId, true); // true 选择顺转参考值。
} // 函数结束。
void ServoWorker::close(quint64 cycleId) // 接收关门动作请求。
{ // 函数开始。
    beginAction(cycleId, false); // false 选择逆转参考值。
} // 函数结束。
void ServoWorker::beginAction(quint64 cycleId, bool opening) // 共用动作启动逻辑。
{ // 函数开始。
    if (shuttingDown_) return; // 退出后不处理新的运动请求。
    if (!ready_ || !servo_) { emit actuatorError(cycleId, "舵机未就绪，请检查初始化错误"); return; } // 不在失败状态下运动。
    if (cycleId < cycleId_ || (cycleId == cycleId_ && (opening || !opening_))) return; // 忽略过期和重复动作；允许同一代次的开后关。
    if (phase_ != Phase::Idle) // 控制器正常情况下不会并发下发动作。
    { // 重叠动作处理开始。
        stop(cycleId_); // 先尝试停止旧动作，不让两条运动指令叠加。
        emit actuatorError(cycleId, "上一条舵机动作尚未结束"); // 让当前控制器进入故障状态。
        return; // 不启动第二个动作。
    } // 重叠动作检查结束。
    cycleId_ = cycleId; opening_ = opening; // 保存回报所需的代次与方向。
    phase_ = Phase::Moving; // 标记已经进入运动流程。
    const bool ok = opening ? servo_->rotateForward() : servo_->rotateReverse(); // 下发对应脉宽。
    if (!ok) { fail(servo_->lastError()); return; } // 写入失败立即尝试中位停止。
    motionTimer_->start(opening ? ForwardRunMs : ReverseRunMs); // 不 sleep，事件循环仍能处理停止请求。
} // 动作启动结束。
void ServoWorker::finishMovement() // 运动定时结束后执行。
{ // 函数开始。
    if (shuttingDown_ || phase_ != Phase::Moving) return; // 忽略已经取消的动作。
    if (!servo_->stop()) { fail(servo_->lastError()); return; } // 先发送中位脉冲，失败不能回报成功。
    phase_ = Phase::Settling; // 进入停止信号等待阶段。
    settleTimer_->start(NeutralSettleMs); // 等待若干个中位脉冲实际输出。
} // 运动结束处理完成。
void ServoWorker::finishSettling() // 中位等待结束后执行。
{ // 函数开始。
    if (shuttingDown_ || phase_ != Phase::Settling) return; // 取消后的计时不产生完成回报。
    phase_ = Phase::Idle; // 先进入空闲，兼容控制器接收回报后继续下发命令。
    if (opening_) emit opened(cycleId_); else emit closed(cycleId_); // 只确认定时动作完成，不确认实际门位置。
} // 完成回报结束。
void ServoWorker::fail(const QString& reason) // 处理运动中的错误。
{ // 函数开始。
    if (motionTimer_) motionTimer_->stop(); // 取消后续旋转定时。
    if (settleTimer_) settleTimer_->stop(); // 取消成功回报定时。
    QString detail = reason; // 保存原始错误，防止停止操作覆盖它。
    if (servo_ && !servo_->stop()) { detail += "；停止失败：" + servo_->lastError(); ready_ = false; } // 报告无法停止，不伪造成功。
    phase_ = Phase::Idle; // 清除待回报阶段。
    emit actuatorError(cycleId_, detail); // 控制器按代次接收故障。
} // 错误处理结束。
void ServoWorker::stop(quint64 cycleId) // 处理控制器故障时的中断请求。
{ // 函数开始。
    if (cycleId != cycleId_) return; // 不让旧停止消息中断新动作。
    if (motionTimer_) motionTimer_->stop(); // 停止运动计时。
    if (settleTimer_) settleTimer_->stop(); // 不再发送动作完成回报。
    phase_ = Phase::Idle; // 当前动作已经被中断。
    if (servo_ && !servo_->stop()) { ready_ = false; emit actuatorError(cycleId_, servo_->lastError()); } // 停止失败必须上报。
} // 不发送 closed，因为中断不等于已经关门。
void ServoWorker::shutdown() // 正常退出时由 GUI 阻塞队列调用。
{ // 函数开始。
    if (shuttingDown_) return; // 防止显式停止与析构重复清理。
    shuttingDown_ = true; // 此后拒绝任何排队动作。
    if (motionTimer_) motionTimer_->stop(); // 取消运动定时。
    if (settleTimer_) settleTimer_->stop(); // 取消成功回报。
    phase_ = Phase::Idle; ready_ = false; // 清除可运动状态。
    if (servo_ && !servo_->stop()) qWarning() << "Servo shutdown failed:" << servo_->lastError(); // 正常退出也检查停止是否提交。
    servo_.reset(); // 在舵机线程中销毁资源，中位输出保留在内核中。
} // 不保证进程被强杀时能执行此函数。

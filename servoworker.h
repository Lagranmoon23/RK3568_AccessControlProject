#ifndef SERVOWORKER_H // 防止重复包含。
#define SERVOWORKER_H // 定义保护标记。
#include <QObject> // 提供跨线程信号与槽。
#include <memory> // 使用 unique_ptr 独占 Servo 对象。
#include "servo.h" // 引入普通 PWM 资源类。
class QTimer; // 定时器在源文件中使用完整定义。
class ServoWorker : public QObject // 将硬件写入和动作计时放在独立线程中。
{ // 类定义开始。
    Q_OBJECT // 启用 Qt 信号槽元对象支持。
public: // 公共生命周期接口。
    explicit ServoWorker(const QString& chipPath, QObject* parent = nullptr); // 构造时不访问 PWM。
    ~ServoWorker() override; // 销毁前尝试停止并释放资源。
public slots: // 由队列连接在舵机线程执行。
    void initialize(); // 启动时只输出中位信号。
    void open(quint64 cycleId); // 顺转一段时间后停止，回报逻辑打开完成。
    void close(quint64 cycleId); // 逆转一段时间后停止，回报逻辑关闭完成。
    void stop(quint64 cycleId); // 中断当前动作，不冒充关门完成。
    void shutdown(); // 停止计时和运动，供退出时同步调用。
signals: // 只回报逻辑动作，不虚构物理传感器反馈。
    void initialized(bool success, const QString& message); // 告知界面是否可接收核验请求。
    void opened(quint64 cycleId); // 定时顺转和中位等待结束。
    void closed(quint64 cycleId); // 定时逆转和中位等待结束。
    void actuatorError(quint64 cycleId, const QString& reason); // 向控制器回报本轮故障。
private: // 内部动作管理。
    enum class Phase { Idle, Moving, Settling }; // 区分空闲、旋转和中位信号等待。
    void beginAction(quint64 cycleId, bool opening); // 合并开关动作的公共流程。
    void finishMovement(); // 到时发送中位信号。
    void finishSettling(); // 等待若干个中位脉冲后回报动作完成。
    void fail(const QString& reason); // 取消计时并尝试停止，再报告错误。
    QString chipPath_; // 保存控制器路径，初始化时才使用。
    std::unique_ptr<Servo> servo_; // 独占 PWM 资源对象，禁止线程外直接访问。
    QTimer* motionTimer_ = nullptr; // 旋转时间定时器，在线程内创建。
    QTimer* settleTimer_ = nullptr; // 中位脉冲等待定时器，在线程内创建。
    Phase phase_ = Phase::Idle; // 当前动作阶段。
    quint64 cycleId_ = 0; // 当前或最近处理的动作代次。
    bool opening_ = false; // 保存动作方向，完成时发出正确回报。
    bool ready_ = false; // 初始化成功后才允许运动。
    bool shuttingDown_ = false; // 退出后拒绝后续排队请求。
}; // 类定义结束。
#endif // 结束头文件保护。

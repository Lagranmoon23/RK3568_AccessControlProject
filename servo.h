#ifndef SERVO_H // 防止重复包含头文件。
#define SERVO_H // 定义头文件保护标记。
#include <QString> // 使用 Qt 字符串保存 sysfs 路径和错误信息。
class Servo // 普通资源类，只管理 PWM，不操作界面或动作定时器。
{ // 类定义开始。
public: // 公开硬件操作接口。
    explicit Servo(const QString& pwmChipPath); // 构造只保存路径，不擅自驱动硬件。
    ~Servo(); // 正常销毁时尝试发送中位停止信号。
    Servo(const Servo&) = delete; // 禁止复制，避免重复管理同一路输出。
    Servo& operator=(const Servo&) = delete; // 禁止复制赋值，保护资源所有权。
    Servo(Servo&&) = delete; // 禁止移动，保持硬件管理对象地址和生命周期明确。
    Servo& operator=(Servo&&) = delete; // 禁止移动赋值，避免替换正在工作的资源。
    bool initialize(); // 配置并开启中位输出，不在初始化时旋转。
    bool configureNeutral(); // 准备正常极性、50Hz和中位脉宽，不主动开启关闭着的输出。
    bool setEnabled(bool enabled); // 开关输出，关闭输出不能代替停止指令。
    bool setPulseWidth(qint64 pulseNs); // 设置允许范围内的脉宽，并确保输出开启。
    bool rotateForward(); // 发送顺转参考脉宽，不在这里等待。
    bool rotateReverse(); // 发送逆转参考脉宽，不在这里等待。
    bool stop(); // 发送中位脉冲，不能据此声称已获得实际转速反馈。
    bool readState(QString& period, QString& dutyCycle, QString& enabled) const; // 读取实际参数。
    QString lastError() const { return lastError_; } // 让 Worker 取得具体错误并通知界面。
private: // 隐藏文件操作细节。
    bool readParameter(const QString& name, QString& value) const; // 统一读取参数及记录错误。
    bool writeParameter(const QString& name, const QString& value); // 统一写入及检查 flush。
    bool fail(const QString& message) const; // 保存错误并返回 false，减少重复处理。
    QString chipPath_; // 控制器目录，如 /sys/class/pwm/pwmchip0。
    QString channelPath_; // 内部通道目录，如 pwmchip0/pwm0。
    mutable QString lastError_; // 允许只读诊断函数记录最近错误，不改变硬件配置。
    bool initialized_ = false; // 成功接管后，析构才负责发送停止信号。
}; // 类定义结束。
#endif // 结束头文件保护。

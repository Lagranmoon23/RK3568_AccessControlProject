#include "servo.h" // 引入对应类声明。
#include <QFile> // 提供 sysfs 文件读写。
#include <QFileInfo> // 核对 PWM 控制器的实际设备地址。
#include <QDir> // 检查绝对路径及通道目录。
#include <QDebug> // 提供析构停止失败时的诊断信息。
namespace // 将这只舵机的参数限制在当前源文件中。
{ // 参数区域开始。
const qint64 PeriodNs = 20000000; // 20ms周期，对应50Hz。
const qint64 NeutralNs = 1500000; // 1.5ms中位停止参考值，来自此前同一只舵机的记录。
const qint64 ForwardNs = 1300000; // 1.3ms顺转参考值，实物方向仍由用户确认。
const qint64 ReverseNs = 1700000; // 1.7ms逆转参考值，不表示某个角度。
} // 参数区域结束。
Servo::Servo(const QString& pwmChipPath) // 构造阶段不访问硬件。
    : chipPath_(QDir::cleanPath(pwmChipPath)), channelPath_(chipPath_ + "/pwm0") // 整理并保存两个目录。
{ // 构造函数体开始。
} // 没有初始化副作用。
Servo::~Servo() // 正常释放时尝试停止，而不取消导出通道。
{ // 析构函数开始。
    if (initialized_ && !stop()) qWarning() << "Servo cleanup failed:" << lastError_; // 失败必须报告，不能假装已停止。
} // 保留中位输出，使内核继续发送停止参考脉冲。
bool Servo::fail(const QString& message) const // 统一保存错误。
{ // 函数开始。
    lastError_ = message; // 保留上下文供调用方显示。
    return false; // 直接作为失败返回值使用。
} // 函数结束。
bool Servo::readParameter(const QString& name, QString& value) const // 读取参数，不写硬件。
{ // 函数开始。
    value.clear(); // 防止失败后误用旧值。
    const QString path = channelPath_ + "/" + name; // 拼出参数路径。
    QFile file(path); // 局部对象负责关闭文件。
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return fail(path + ": " + file.errorString()); // 报告打开错误。
    const QByteArray data = file.readAll(); // 参数很短，可一次读完。
    if (file.error() != QFile::NoError) return fail(path + ": " + file.errorString()); // 检查读取过程。
    value = QString::fromLatin1(data).trimmed(); // 去掉末尾换行。
    if (value.isEmpty()) return fail(path + ": empty value"); // 不接受空参数。
    return true; // 读取成功。
} // 文件自动关闭。
bool Servo::writeParameter(const QString& name, const QString& value) // 写入一个参数。
{ // 函数开始。
    const QString path = channelPath_ + "/" + name; // 保存完整路径便于定位问题。
    QFile file(path); // 创建局部文件对象。
    if (!file.open(QIODevice::WriteOnly)) return fail(path + ": " + file.errorString()); // 不使用追加模式。
    const QByteArray bytes = value.toLatin1(); // 将数字文本转为字节。
    if (file.write(bytes) != bytes.size()) return fail(path + ": " + file.errorString()); // 检查完整写入。
    if (!file.flush()) return fail(path + ": " + file.errorString()); // 确认实际提交到驱动，而非只写 Qt 缓冲区。
    return true; // 写入完成。
} // 文件自动关闭。
bool Servo::readState(QString& period, QString& dutyCycle, QString& enabled) const // 读取主要状态。
{ // 函数开始。
    period.clear(); dutyCycle.clear(); enabled.clear(); // 统一清除上次数据。
    return readParameter("period", period) && readParameter("duty_cycle", dutyCycle) && readParameter("enable", enabled); // 全部成功才返回 true。
} // 失败时调用方忽略所有输出。
bool Servo::configureNeutral() // 为这只连续旋转舵机准备中位信号。
{ // 函数开始。
    lastError_.clear(); // 开始新操作时清除旧错误。
    if (!QDir::isAbsolutePath(chipPath_) || !QDir(channelPath_).exists()) return fail("PWM channel not exported: " + channelPath_); // 不自动导出或更改权限。
    const QString device = QFileInfo(chipPath_ + "/device").canonicalFilePath(); // 解析设备链接，避免 pwmchip 编号变化后控制错设备。
    if (!device.endsWith("/fdd70030.pwm")) return fail("Expected Pin12 PWM3 (fdd70030.pwm), got: " + device); // 本模块只用于已确认的 Pin12。
    QString periodText, dutyText, enabled, polarity; // 接收当前硬件配置。
    if (!readState(periodText, dutyText, enabled) || !readParameter("polarity", polarity)) return false; // 状态未知时不继续。
    bool periodOk = false, dutyOk = false; // 分别检查文本转换。
    const qint64 oldPeriod = periodText.toLongLong(&periodOk); // 将周期转为纳秒整数。
    const qint64 oldDuty = dutyText.toLongLong(&dutyOk); // 将脉宽转为纳秒整数。
    if (!periodOk || !dutyOk || oldPeriod < 0 || oldDuty < 0 || oldDuty > oldPeriod) return fail("Invalid PWM period/duty state"); // 拒绝无效参数。
    if (polarity != "normal") return fail("PWM polarity must be normal"); // 不擅自翻转已有信号极性。
    if (enabled == "1") // 已输出时不直接修改周期。
    { // 已启用处理开始。
        if (oldPeriod != PeriodNs) return fail("Active PWM period differs from 20ms"); // 未知活动信号需要人工处理。
        return writeParameter("duty_cycle", QString::number(NeutralNs)); // 周期正确时直接切换中位，支持重复启动。
    } // 已启用处理结束。
    if (enabled != "0") return fail("Invalid PWM enable value"); // 接口只接受0或1。
    if (oldDuty > PeriodNs && !writeParameter("duty_cycle", "0")) return false; // 先处理大于新周期的旧脉宽。
    return writeParameter("period", QString::number(PeriodNs)) && writeParameter("duty_cycle", QString::number(NeutralNs)); // 先周期、后脉宽，仍不启用输出。
} // 参数配置结束。
bool Servo::initialize() // 成功后输出中位脉冲。
{ // 函数开始。
    if (!configureNeutral()) return false; // 配置失败则不启用输出。
    initialized_ = true; // 此后即使启用失败，析构也会尝试发送中位。
    return writeParameter("enable", "1"); // 最后开启已经准备好的信号。
} // 初始化结束。
bool Servo::setEnabled(bool enabled) // 保留用户已有的开关接口。
{ // 函数开始。
    if (enabled && !initialized_) return fail("Initialize Servo before enabling output"); // 禁止跳过初始化。
    return writeParameter("enable", enabled ? "1" : "0"); // 关闭输出不作为运动停止接口。
} // 函数结束。
bool Servo::setPulseWidth(qint64 pulseNs) // 设置脉宽并确保信号开启。
{ // 函数开始。
    if (!initialized_) return fail("Servo is not initialized"); // 阻止未初始化的运动指令。
    if (pulseNs < 1300000 || pulseNs > 1700000) return fail("Pulse must be within 1300000..1700000ns"); // 范围独立于方向命名，允许校准时互换顺逆转参考值。
    return writeParameter("duty_cycle", QString::number(pulseNs)) && writeParameter("enable", "1"); // 先设置脉宽，再开启输出。
} // 返回只表示参数提交成功，不表示运动已经完成。
bool Servo::rotateForward() // 发送顺转参考脉宽。
{ // 函数开始。
    return setPulseWidth(ForwardNs); // 动作持续时间由 Worker 决定。
} // 函数结束。
bool Servo::rotateReverse() // 发送逆转参考脉宽。
{ // 函数开始。
    return setPulseWidth(ReverseNs); // 不通过该数值声称转到90度。
} // 函数结束。
bool Servo::stop() // 发送停止参考信号。
{ // 函数开始。
    return setPulseWidth(NeutralNs); // 保持中位 PWM 输出，避免停止脉冲尚未送达就被切断。
} // 不提供实际转速或门位置反馈。

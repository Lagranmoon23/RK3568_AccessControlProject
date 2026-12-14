#ifndef DOORSIMULATOR_H
#define DOORSIMULATOR_H

#include <QObject>

// 仅演示状态流转，不访问 GPIO/PWM，不代表物理门已经动作。
// 接入 ServoWorker 时，只替换此对象的信号连接，控制器保持不变。
class DoorSimulator : public QObject
{
    Q_OBJECT
public:
    explicit DoorSimulator(int motionMs = 200, QObject* parent = nullptr);
public slots:
    void open(quint64 cycleId);
    void close(quint64 cycleId);
signals:
    void opened(quint64 cycleId);
    void closed(quint64 cycleId);
private:
    int motionMs_;
};
#endif

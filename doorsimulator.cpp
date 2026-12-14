#include "doorsimulator.h"
#include <QTimer>
#include <stdexcept>

DoorSimulator::DoorSimulator(int motionMs, QObject* parent)
    : QObject(parent), motionMs_(motionMs)
{
    if (motionMs < 1) throw std::invalid_argument("Invalid simulated door motion time");
}

void DoorSimulator::open(quint64 cycleId)
{
    QTimer::singleShot(motionMs_, this, [this, cycleId] { emit opened(cycleId); });
}

void DoorSimulator::close(quint64 cycleId)
{
    QTimer::singleShot(motionMs_, this, [this, cycleId] { emit closed(cycleId); });
}

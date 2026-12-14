#include "rfidworker.h"
#include "latestframebuffer.h"
#include <QThread>
#include <exception>
void RFIDWorker::setEnabled(bool enabled) {
    if(!enabled) {if(timer_) timer_->stop();reader_.reset();lastUid_.clear();return;}
    if(QThread::currentThread()->isInterruptionRequested()) return;
    try {
        if(!reader_) reader_.reset(new RFIDReader(qEnvironmentVariable("DOORLEARNING_RFID_DEVICE","/dev/spidev3.0")));
        if(!timer_) {timer_=new QTimer(this);connect(timer_,&QTimer::timeout,this,&RFIDWorker::poll);}
        timer_->start(150);
    } catch(const std::exception& e) {setEnabled(false);emit errorOccurred(QString::fromUtf8(e.what()));}
}
void RFIDWorker::poll() {
    if(QThread::currentThread()->isInterruptionRequested()) {setEnabled(false);return;}
    try {
        const auto uid=reader_->readUid();const auto now=LatestFrameBuffer::monotonicMs();
        if(uid.isEmpty()) {if(now-lastSeen_>800) lastUid_.clear();return;}
        const bool fresh=uid!=lastUid_;lastUid_=uid;lastSeen_=now;
        if(fresh) emit cardDetected(uid); // 卡不移开就不重复触发。
    } catch(const std::exception& e) {setEnabled(false);emit errorOccurred(QString::fromUtf8(e.what()));}
}

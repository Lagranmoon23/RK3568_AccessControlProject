#ifndef RFIDWORKER_H
#define RFIDWORKER_H
#include <QObject>
#include <QTimer>
#include <memory>
#include "rfidreader.h"
class RFIDWorker : public QObject {
    Q_OBJECT
public:
    explicit RFIDWorker(QObject* parent=nullptr):QObject(parent) {}
public slots:
    void setEnabled(bool enabled);
signals:
    void cardDetected(const QString& uid);
    void errorOccurred(const QString& error);
private:
    void poll();
    std::unique_ptr<RFIDReader> reader_;
    QTimer* timer_=nullptr;
    QString lastUid_;
    qint64 lastSeen_=0;
};
#endif

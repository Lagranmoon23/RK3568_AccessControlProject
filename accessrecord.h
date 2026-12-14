#ifndef ACCESSRECORD_H
#define ACCESSRECORD_H

#include <QString>
#include <QMetaType>

// 记录人员信息快照：以后删除人员，也不会抹掉已发生的门控事件。
struct AccessRecord {
    qint64 id = 0;
    QString sessionId;
    quint64 cycleId = 0;
    QString number;
    QString name;
    QString method;
    QString event;
    QString actuator = QStringLiteral("unspecified");
    QString detail;
    QString createdAt;
};
Q_DECLARE_METATYPE(AccessRecord)

#endif

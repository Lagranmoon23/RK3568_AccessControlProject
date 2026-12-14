#ifndef FACEDATABASE_H
#define FACEDATABASE_H
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QThread>
#include <vector>
#include "accessrecord.h"

struct PersonRecord {
    QString number;
    QString name;
    bool enabled = true;
    QString createdAt;
    QString modelKey;
    std::vector<float> feature;
    QStringList cards;
};

// 由创建它的线程独占使用。GUI 持有本类，Worker 不接触数据库连接。
class FaceDatabase {
public:
    FaceDatabase(const QString& path, const QString& modelKey);
    ~FaceDatabase();
    FaceDatabase(const FaceDatabase&) = delete;
    FaceDatabase& operator=(const FaceDatabase&) = delete;
    std::vector<PersonRecord> people() const;
    void addPerson(const QString& number, const QString& name, bool enabled);
    void updatePerson(const QString& number, const QString& name, bool enabled);
    void saveFeature(const QString& number, const std::vector<float>& feature);
    void enroll(const QString& number, const QString& name, bool enabled,
                const std::vector<float>& feature, bool replace);
    void deleteFeature(const QString& number);
    void deletePerson(const QString& number);
    void addCard(const QString& number, const QString& uid);
    void deleteCard(const QString& uid);
    QString personForCard(const QString& uid) const;
    void appendAccessRecord(const AccessRecord& record);
    std::vector<AccessRecord> recentAccessRecords(int limit = 100) const;
    const QString& modelKey() const { return modelKey_; }
    static QByteArray encodeFeature(const std::vector<float>& feature);
    static std::vector<float> decodeFeature(const QByteArray& bytes);
private:
    void checkThread() const;
    QSqlDatabase db_;
    QString connectionName_;
    QString modelKey_;
    Qt::HANDLE owner_;
};
#endif

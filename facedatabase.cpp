#include "facedatabase.h"
#include "facematcher.h"
#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#include <QDataStream>
#include <QUuid>
#include <QThread>
#include <QRegularExpression>
#include <utility>
#include <stdexcept>

namespace {
void run(QSqlQuery& query) {
    if (!query.exec()) throw std::runtime_error(query.lastError().text().toStdString());
}
void changed(QSqlQuery& query) {
    run(query);
    if (query.numRowsAffected() != 1) throw std::runtime_error("Record not found");
}
void validInfo(const QString& number, const QString& name) {
    if (number.trimmed().isEmpty() || name.trimmed().isEmpty()
        || number.size() > 64 || name.size() > 100)
        throw std::invalid_argument("Person number/name is empty or too long");
}
void requireUnit(const std::vector<float>& feature) {
    double similarity = 0;
    if (!FaceMatcher::consineSimilarity(feature, feature, similarity))
        throw std::invalid_argument("Expected 512 finite L2-normalized feature values");
}
}

FaceDatabase::FaceDatabase(const QString& path, const QString& modelKey)
    : connectionName_(QUuid::createUuid().toString()), modelKey_(modelKey),
      owner_(QThread::currentThreadId())
{
    db_ = QSqlDatabase::addDatabase("QSQLITE", connectionName_);
    db_.setDatabaseName(path);
    try {
        if (!db_.open()) throw std::runtime_error(db_.lastError().text().toStdString());
        QSqlQuery q(db_);
        if (!q.exec("PRAGMA foreign_keys=ON")) throw std::runtime_error(q.lastError().text().toStdString());
        if (!db_.transaction()) throw std::runtime_error(db_.lastError().text().toStdString());
        const QStringList statements = {
            "CREATE TABLE IF NOT EXISTS people (number TEXT PRIMARY KEY, name TEXT NOT NULL, "
            "enabled INTEGER NOT NULL DEFAULT 1 CHECK(enabled IN(0,1)), feature BLOB, model_key TEXT, "
            "created_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')), "
            "updated_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')))",
            "CREATE TABLE IF NOT EXISTS cards (uid TEXT PRIMARY KEY, person_number TEXT NOT NULL "
            "REFERENCES people(number) ON DELETE CASCADE, "
            "created_at TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')))",
            // 不对人员编号建立删除级联：历史记录需要保留姓名与编号快照。
            "CREATE TABLE IF NOT EXISTS access_records (id INTEGER PRIMARY KEY AUTOINCREMENT, "
            "session_id TEXT NOT NULL, cycle_id INTEGER NOT NULL, person_number TEXT, "
            "person_name TEXT, method TEXT NOT NULL, event TEXT NOT NULL, actuator TEXT NOT NULL, "
            "detail TEXT, created_at TEXT NOT NULL)"
        };
        for (const auto& sql : statements)
            if (!q.exec(sql)) throw std::runtime_error(q.lastError().text().toStdString());
        if (!db_.commit()) throw std::runtime_error(db_.lastError().text().toStdString());
    } catch (...) {
        db_.rollback(); db_.close(); db_ = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName_);
        throw;
    }
}
FaceDatabase::~FaceDatabase() {
    db_.close(); db_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName_);
}
void FaceDatabase::checkThread() const {
    if (owner_ != QThread::currentThreadId()) throw std::logic_error("SQLite connection used by wrong thread");
}
QByteArray FaceDatabase::encodeFeature(const std::vector<float>& feature) {
    requireUnit(feature);
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    for (float value : feature) stream << value;
    if (stream.status() != QDataStream::Ok) throw std::runtime_error("Feature serialization failed");
    return bytes;
}
std::vector<float> FaceDatabase::decodeFeature(const QByteArray& bytes) {
    if (bytes.size() != static_cast<int>(FaceMatcher::FeatureDim * sizeof(float)))
        throw std::runtime_error("Invalid feature BLOB length");
    QDataStream stream(bytes);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
    std::vector<float> feature(FaceMatcher::FeatureDim);
    for (float& value : feature) stream >> value;
    if (stream.status() != QDataStream::Ok) throw std::runtime_error("Feature deserialization failed");
    requireUnit(feature);
    return feature;
}
std::vector<PersonRecord> FaceDatabase::people() const {
    checkThread();
    QSqlQuery q(db_);
    q.prepare("SELECT number,name,enabled,created_at,feature,model_key FROM people ORDER BY number");
    run(q);
    std::vector<PersonRecord> result;
    while (q.next()) {
        PersonRecord p;
        p.number=q.value(0).toString(); p.name=q.value(1).toString(); p.enabled=q.value(2).toBool();
        p.createdAt=q.value(3).toString(); p.modelKey=q.value(5).toString();
        // 换模型后只保留人员信息，旧模型特征不进入匹配缓存。
        if (!q.value(4).isNull() && p.modelKey == modelKey_)
            p.feature=decodeFeature(q.value(4).toByteArray());
        QSqlQuery cards(db_);
        cards.prepare("SELECT uid FROM cards WHERE person_number=? ORDER BY uid");
        cards.addBindValue(p.number); run(cards);
        while (cards.next()) p.cards.append(cards.value(0).toString());
        result.push_back(std::move(p));
    }
    return result;
}
void FaceDatabase::addPerson(const QString& number,const QString& name,bool enabled) {
    checkThread(); validInfo(number,name);
    QSqlQuery q(db_); q.prepare("INSERT INTO people(number,name,enabled) VALUES(?,?,?)");
    q.addBindValue(number.trimmed()); q.addBindValue(name.trimmed()); q.addBindValue(enabled); run(q);
}
void FaceDatabase::updatePerson(const QString& number,const QString& name,bool enabled) {
    checkThread(); validInfo(number,name);
    QSqlQuery q(db_); q.prepare("UPDATE people SET name=?,enabled=?,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE number=?");
    q.addBindValue(name.trimmed()); q.addBindValue(enabled); q.addBindValue(number); changed(q);
}
void FaceDatabase::saveFeature(const QString& number,const std::vector<float>& feature) {
    checkThread();
    QSqlQuery q(db_); q.prepare("UPDATE people SET feature=?,model_key=?,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE number=?");
    q.addBindValue(encodeFeature(feature)); q.addBindValue(modelKey_); q.addBindValue(number); changed(q);
}
void FaceDatabase::deleteFeature(const QString& number) {
    checkThread(); QSqlQuery q(db_);
    q.prepare("UPDATE people SET feature=NULL,model_key=NULL,updated_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE number=?");
    q.addBindValue(number); changed(q);
}
void FaceDatabase::enroll(const QString& number,const QString& name,bool enabled,
                          const std::vector<float>& feature,bool replace) {
    checkThread();
    // 人员信息和特征作为一个事务提交，不留下只有半条注册信息的记录。
    if (!db_.transaction()) throw std::runtime_error(db_.lastError().text().toStdString());
    try {
        if (replace) updatePerson(number,name,enabled);
        else addPerson(number,name,enabled);
        saveFeature(number.trimmed(),feature);
        if (!db_.commit()) throw std::runtime_error(db_.lastError().text().toStdString());
    } catch (...) { db_.rollback(); throw; }
}
void FaceDatabase::deletePerson(const QString& number) {
    checkThread(); QSqlQuery q(db_); q.prepare("DELETE FROM people WHERE number=?");
    q.addBindValue(number); changed(q);
}
void FaceDatabase::addCard(const QString& number,const QString& uid) {
    checkThread();
    static const QRegularExpression validUid("^(?:[0-9A-F]{8}|[0-9A-F]{14}|[0-9A-F]{20})$");
    if (!validUid.match(uid.toUpper()).hasMatch()) throw std::invalid_argument("Expected a 4/7/10-byte hexadecimal UID");
    QSqlQuery q(db_); q.prepare("INSERT INTO cards(uid,person_number) VALUES(?,?)");
    q.addBindValue(uid.toUpper()); q.addBindValue(number); run(q);
}
void FaceDatabase::deleteCard(const QString& uid) {
    checkThread(); QSqlQuery q(db_); q.prepare("DELETE FROM cards WHERE uid=?");
    q.addBindValue(uid.toUpper()); changed(q);
}
QString FaceDatabase::personForCard(const QString& uid) const {
    checkThread(); QSqlQuery q(db_);
    q.prepare("SELECT p.number FROM people p JOIN cards c ON c.person_number=p.number WHERE c.uid=? AND p.enabled=1");
    q.addBindValue(uid.toUpper()); run(q);
    return q.next() ? q.value(0).toString() : QString();
}

void FaceDatabase::appendAccessRecord(const AccessRecord& record) {
    checkThread();
    if (record.sessionId.isEmpty() || record.event.isEmpty() || record.createdAt.isEmpty()
        || record.actuator.isEmpty()) throw std::invalid_argument("Incomplete access record");
    QSqlQuery q(db_);
    q.prepare("INSERT INTO access_records(session_id,cycle_id,person_number,person_name,method,event,actuator,detail,created_at) "
              "VALUES(?,?,?,?,?,?,?,?,?)");
    q.addBindValue(record.sessionId); q.addBindValue(QVariant::fromValue<qulonglong>(record.cycleId));
    q.addBindValue(record.number); q.addBindValue(record.name);
    q.addBindValue(record.method.isNull() ? QStringLiteral("") : record.method);
    q.addBindValue(record.event); q.addBindValue(record.actuator); q.addBindValue(record.detail);
    q.addBindValue(record.createdAt); run(q);
}

std::vector<AccessRecord> FaceDatabase::recentAccessRecords(int limit) const {
    checkThread();
    if (limit < 1 || limit > 1000) throw std::invalid_argument("Record limit must be 1..1000");
    QSqlQuery q(db_);
    q.prepare("SELECT id,session_id,cycle_id,person_number,person_name,method,event,actuator,detail,created_at "
              "FROM access_records ORDER BY id DESC LIMIT ?");
    q.addBindValue(limit); run(q);
    std::vector<AccessRecord> records;
    while (q.next()) {
        AccessRecord r;
        r.id=q.value(0).toLongLong(); r.sessionId=q.value(1).toString(); r.cycleId=q.value(2).toULongLong();
        r.number=q.value(3).toString(); r.name=q.value(4).toString(); r.method=q.value(5).toString();
        r.event=q.value(6).toString(); r.actuator=q.value(7).toString(); r.detail=q.value(8).toString();
        r.createdAt=q.value(9).toString(); records.push_back(std::move(r));
    }
    return records;
}

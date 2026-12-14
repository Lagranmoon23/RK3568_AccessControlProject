#ifndef APPCONFIG_H
#define APPCONFIG_H
#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <QStandardPaths>
#include <QString>
#include <stdexcept>

// 保留现有默认路径，允许测试/换用户时通过环境变量指定实际路径。
namespace AppConfig {
inline QString detectorPath() {
    return qEnvironmentVariable("DOORLEARNING_DETECTOR", QDir::homePath()
        + "/Desktop/rknn_model_zoo_gitee/install/retinaface_live/model/RetinaFace.rknn");
}
inline QString recognizerPath() {
    return qEnvironmentVariable("DOORLEARNING_RECOGNIZER", QDir::homePath()
        + "/Desktop/project/step2_character/w600k_r50_int8.rknn");
}
inline QString databasePath() {
    const QString folder = qEnvironmentVariable("DOORLEARNING_DATA_DIR",
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    if (!QDir().mkpath(folder)) throw std::runtime_error("Cannot create data directory");
    return folder + "/doorlearning.sqlite";
}
inline QString modelKey() {
    QFile file(recognizerPath());
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read recognizer model");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) throw std::runtime_error("Cannot hash recognizer model");
    // 即使文件名相同，换了权重也不能混用旧特征。
    return "rgb112-l2-v1:" + QString::fromLatin1(hash.result().toHex());
}
}
#endif

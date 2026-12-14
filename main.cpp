#include "mainwindow.h" // 引入主窗口，业务仍由原有模块承担。
#include <QApplication> // 创建GUI应用和主事件循环。
#include <QLockFile> // 用文件锁防止重复启动抢占摄像头和PWM。
#include <QStandardPaths> // 为当前用户选择稳定的数据目录。
#include <QDir> // 创建锁文件所在目录。
#include <QMessageBox> // 启动失败时给桌面用户明确提示。
int main(int argc, char *argv[]) // 桌面快捷方式和Qt Creator共用此入口。
{ // 程序入口开始。
    QApplication app(argc, argv); // 必须在创建窗口或消息框前构造。
    QCoreApplication::setApplicationName("DoorLearning"); // 保持现有数据目录名称，不创建另一份人员数据库。
    const QString folder = qEnvironmentVariable("DOORLEARNING_DATA_DIR", QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)); // 与数据库使用同一目录配置。
    if (!QDir().mkpath(folder)) { // 无法创建数据目录时不继续启动硬件。
        QMessageBox::critical(nullptr, "启动失败", "无法创建数据目录：" + folder); // 给出用户可以检查的路径。
        return 1; // 返回非零状态，方便快捷启动记录故障。
    } // 数据目录可用后建立锁文件。
    QLockFile instanceLock(folder + "/DoorLearning.lock"); // 生命周期覆盖整个窗口及工作线程。
    instanceLock.setStaleLockTime(0); // 长时间运行不能仅因锁的年龄被误判为失效，仍检查死亡进程。
    if (!instanceLock.tryLock(0)) { // 不等待另一个实例，避免重复抢占硬件。
        const bool occupied = instanceLock.error() == QLockFile::LockFailedError; // 区分已运行和锁文件权限错误。
        QMessageBox::warning(nullptr, "无法启动", occupied ? "DoorLearning已在运行，请切换到已有窗口。" : "无法建立程序锁，请检查目录权限：" + folder); // 明确失败原因。
        return 1; // 失败时不初始化任何工作线程。
    } // 锁对象在窗口销毁后才释放。
    MainWindow window; // 创建界面，按模块就绪信号启用功能。
    window.show(); // 显示现有布局。
    return app.exec(); // 正常关闭先等待工作线程完成清理。
} // 先析构window，再释放instanceLock，最后析构app。

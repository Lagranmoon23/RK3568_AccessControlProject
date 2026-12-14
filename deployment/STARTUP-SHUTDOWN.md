# 启动与退出流程

本次修改不改变九宫格布局、模型路径、数据库位置和PasswordPage功能。

## 启动

main.cpp先建立用户数据目录与QLockFile实例锁，再创建MainWindow。锁保留到工作线程及窗口释放之后。重复启动给出提示，不再次打开摄像头或PWM。死亡进程的锁由Qt判断，长时间运行不会仅因锁年龄失效。
MainWindow根据摄像头实际initialized信号、人脸模型initialized结果、数据库完整加载结果更新按钮。只有相机、模型和数据库就绪才开放人脸核验及录入；人员与卡片管理依赖数据库；密码页面保留原有行为。舵机就绪仍由AccessController单独判断，未就绪不能授权动作。RFID继续按需打开，不要求启动时有卡。
数据库构造成功但人员加载失败时清空资源和模板，不能把非空指针视为已就绪。

## 正常退出

关闭按钮及右上角关闭统一进入closeEvent。第一次暂缓关闭，停止新业务、预览及统计；请求控制器停止动作；关闭管理窗口；停止帧缓冲区并唤醒等待者。
requestWorkerShutdown队列通知各Worker在所属线程释放资源：舵机停止并释放、摄像头停止并恢复原曝光参数、模型释放、RFID停止轮询并关闭SPI。清理后各线程主动quit。
GUI每100毫秒非阻塞检查wait(0)，线程全部结束后才接受关闭。超过8秒显示仍在等待的模块，不terminate、不销毁运行中的线程。关闭期间不重新启用按钮或处理迟到授权。直接析构窗口仍保留等待线程的兜底，因此正常应用退出应使用close，而非绕过关闭流程直接销毁。
同步camera.read或RKNN调用无法由quit强制打断；本修改使正常关闭等待时界面保持响应，不能保证异常驱动调用一定按时返回，也不保证断电或强杀时执行清理。

## 桌面入口

覆盖/home/vncuser/Desktop/face_live.desktop，名称仍为人脸门禁，启动deployment/launch-doorlearning。
构建产物固定为/home/vncuser/Desktop/AnfangUI/build-DoorLearning-Desktop-Debug/DoorLearning，可在脚本中调整binary。
脚本不编译、不sudo运行、不改变模型或PWM参数。未构建或源码比程序新时弹窗要求先构建。
启动控制台日志：~/.local/share/DoorLearning/startup/launch-时间-PID.txt；DOORLEARNING_DATA_DIR可覆盖其父目录。性能专用文件仍在performance子目录。
这是双击启动入口，不添加登录自动运行或新的开机服务。原硬件权限和PWM开机服务需要单独按deployment/README.md准备，本次不修改系统服务。

## 用户构建和运行检查

1. 在Qt Creator构建DoorLearning；本次仅增加现有源文件的接口，不需要新增CMake源文件列表。
2. 双击原来的人脸门禁图标，确认启动的是DoorLearning，按钮随模块就绪启用。
3. 再次双击时提示已运行，不产生第二个硬件实例。
4. 正在预览、识别或舵机动作时点击退出：显示正在退出，资源清理结束后窗口关闭。
5. 立即重新启动，确认相机及读卡器能再次打开。启动失败可查看startup日志；性能文件仍单独保留。
6. 重启系统后检查硬件权限；快捷方式不会代替系统准备服务。

本次没有执行构建、摄像头测试或舵机动作测试，由用户完成。

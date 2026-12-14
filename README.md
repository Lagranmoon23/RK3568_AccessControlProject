# DoorLearning | RK3568 视觉门禁 Demo

基于 C++、Qt 5 和 Linux 的板端门禁演示。项目将摄像头采集、预览和人脸推理分开，通过最新帧缓冲传递图像。RKNN Runtime 运行 RetinaFace 和 InsightFace R50 INT8。应用支持人脸、RFID 和密码核验，使用 SQLite 管理人员和通行记录，并通过 PWM 控制演示舵机。

## 源码导航

- `cameraworker.cpp`、`latestframebuffer.cpp` 和 `faceworker.cpp` 串联图像采集、帧分发与推理。
- `verificationgate.h` 和 `accesscontroller.cpp` 负责连续识别确认与门控状态。
- `rfidreader.cpp`、`servoworker.cpp` 和 `facedatabase.cpp` 负责外设访问和数据存储。
- `tests/` 包含板端集成测试和模型评估程序，`deployment/` 包含开发板部署说明。

## 构建与运行

目标平台为 RK3568 Linux ARM64。需要 CMake、C++ 编译器、Qt 5（Widgets、Network、Sql）、OpenCV，以及与板端 Runtime 匹配的 RKNN Model Zoo。板端集成测试额外需要 Qt Test。现有 CMakeLists.txt 的 `RKNN_ZOO` 指向原开发板目录，移植时先改为本机已安装的目录。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j2
```

运行前通过 `DOORLEARNING_DETECTOR` 和 `DOORLEARNING_RECOGNIZER` 指定已合法获取、与项目预处理匹配的 RKNN 模型。原演示使用的界面图标也来自外部目录，使用前请核对来源、授权和路径。外设权限与启动方式见 [deployment](deployment/README.md)。

## 发布范围

这里保留应用源码和测试代码。模型权重、外部图标、测试素材、人员数据库、人脸模板和板端日志由使用者另行准备。公开发布前请核对参考工程及第三方资源的许可，并标注来源。此项目用于演示。

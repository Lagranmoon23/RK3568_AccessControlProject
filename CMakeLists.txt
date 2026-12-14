cmake_minimum_required(VERSION 3.5)

project(DoorLearning LANGUAGES CXX)

set(RKNN_ZOO "/home/vncuser/Desktop/rknn_model_zoo_gitee")
set(RETINAFACE_DIR ${RKNN_ZOO}/examples/RetinaFace/cpp)
set(TARGET_SOC rk356x)
enable_language(C)

add_subdirectory(
    ${RKNN_ZOO}/3rdparty
    ${CMAKE_CURRENT_BINARY_DIR}/rknn_3rdparty
    EXCLUDE_FROM_ALL
)

add_subdirectory(
    ${RKNN_ZOO}/utils
    ${CMAKE_CURRENT_BINARY_DIR}/rknn_utils
    EXCLUDE_FROM_ALL
)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# QtCreator supports the following variables for Android, which are identical to qmake Android variables.
# Check http://doc.qt.io/qt-5/deployment-android.html for more information.
# They need to be set before the find_package(Qt5 ...) call.

#if(ANDROID)
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
#    if (ANDROID_ABI STREQUAL "armeabi-v7a")
#        set(ANDROID_EXTRA_LIBS
#            ${CMAKE_CURRENT_SOURCE_DIR}/path/to/libcrypto.so
#            ${CMAKE_CURRENT_SOURCE_DIR}/path/to/libssl.so)
#    endif()
#endif()

find_package(Qt5 REQUIRED COMPONENTS Widgets Network Sql)
find_package(OpenCV REQUIRED)

if(ANDROID)
  add_library(DoorLearning SHARED
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
  )
else()
  add_executable(DoorLearning
    main.cpp
    mainwindow.cpp
    mainwindow.h
    mainwindow.ui
    passwordpage.cpp
    passwordpage.h
  )
endif()


target_link_libraries(DoorLearning PRIVATE Qt5::Widgets Qt5::Network Qt5::Sql)
target_include_directories(${PROJECT_NAME} PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(${PROJECT_NAME} PRIVATE ${OpenCV_LIBS})
target_sources(${PROJECT_NAME} PRIVATE
    latestframebuffer.cpp
    latestframebuffer.h
    camera.cpp
    camera.h
    autoexposure.cpp
    autoexposure.h
    facedetector.cpp
    facedetector.h
    cameraworker.cpp
    cameraworker.h
    faceworker.cpp
    faceworker.h
    facealigner.cpp
    facealigner.h
    facematcher.cpp
    facematcher.h
    facerecognizer.cpp
    facerecognizer.h
    appconfig.h
    accessrecord.h
    accesscontroller.cpp
    accesscontroller.h
    doorsimulator.cpp
    doorsimulator.h
    facedatabase.cpp
    facedatabase.h
    persondialog.cpp
    persondialog.h
    accessrecordsdialog.cpp # 编译独立的只读通行记录窗口。
    accessrecordsdialog.h # 将记录窗口接口加入项目，便于 Qt Creator 浏览。
    verificationgate.h
    performancestats.h # 加入独立的有限窗口统计工具，方便在Qt Creator中阅读。
    performancetest.cpp # 编译独立的一轮性能测试记录器，不新增工作线程。
    performancetest.h # 将测试生命周期与按钮界面职责分开。
    performancelog.cpp # 编译UTF-8性能文本写入实现。
    performancelog.h # 文件资源与性能统计职责分开，便于后续维护。
    rfidreader.cpp
    rfidreader.h
    rfidworker.cpp
    rfidworker.h
    servo.h
    servo.cpp
    servoworker.cpp # 编译舵机动作计时与线程槽实现。
    servoworker.h # 交给 AUTOMOC 生成 Worker 信号槽元数据。
    ${RETINAFACE_DIR}/rknpu2/retinaface.cc
)
target_include_directories(${PROJECT_NAME} PRIVATE
    ${RETINAFACE_DIR}
    ${LIBRKNNRT_INCLUDES}
    ${RKNN_ZOO}/utils
)
find_package(Threads REQUIRED)

target_link_libraries(${PROJECT_NAME} PRIVATE
    fileutils
    imageutils
    ${LIBRKNNRT}
    Threads::Threads
    dl
)

set_property(TARGET DoorLearning APPEND_STRING PROPERTY LINK_FLAGS "-Wl,--exclude-libs=libturbojpeg.a")

# 日常 Qt Creator 构建不强制生成测试程序。
option(DOORLEARNING_BUILD_TESTS "Build on-board integration tests" OFF)
if(DOORLEARNING_BUILD_TESTS)
    enable_testing()
    find_package(Qt5 REQUIRED COMPONENTS Test)
    get_target_property(APP_SOURCES DoorLearning SOURCES)
    list(REMOVE_ITEM APP_SOURCES main.cpp)
    add_executable(DoorLearningTests tests/doorlearning_tests.cpp ${APP_SOURCES})
    target_include_directories(DoorLearningTests PRIVATE ${OpenCV_INCLUDE_DIRS}
        ${RETINAFACE_DIR} ${LIBRKNNRT_INCLUDES} ${RKNN_ZOO}/utils)
    target_link_libraries(DoorLearningTests PRIVATE Qt5::Widgets Qt5::Network Qt5::Sql Qt5::Test
        ${OpenCV_LIBS} fileutils imageutils ${LIBRKNNRT} Threads::Threads dl)
    set_property(TARGET DoorLearningTests APPEND_STRING PROPERTY LINK_FLAGS "-Wl,--exclude-libs=libturbojpeg.a")
    add_test(NAME DoorLearningTests COMMAND DoorLearningTests)
    set_tests_properties(DoorLearningTests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240)
    add_executable(DoorLearningEvaluate tests/evaluate_faces.cpp facerecognizer.cpp facematcher.cpp)
    target_include_directories(DoorLearningEvaluate PRIVATE ${OpenCV_INCLUDE_DIRS} ${LIBRKNNRT_INCLUDES})
    target_link_libraries(DoorLearningEvaluate PRIVATE Qt5::Core ${OpenCV_LIBS} ${LIBRKNNRT})
endif()

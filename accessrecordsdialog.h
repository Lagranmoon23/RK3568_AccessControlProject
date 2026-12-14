#ifndef ACCESSRECORDSDIALOG_H // 防止头文件被重复包含。
#define ACCESSRECORDSDIALOG_H // 定义本文件的包含保护。
#include <QDialog> // 使用 Qt 对话框承载记录表格。
class FaceDatabase; // 只引用已有数据库，不在窗口中创建新的连接。
class QTableWidget; // 头文件只保存指针，具体控件定义在源文件包含。
class QLabel; // 用文字提示查询数量和错误。
class AccessRecordsDialog : public QDialog // 将记录展示独立封装，避免 MainWindow 堆积表格代码。
{ // 记录窗口类开始。
public: // 对外提供创建和刷新接口。
    explicit AccessRecordsDialog(FaceDatabase& database, QWidget* parent = nullptr); // 借用主线程数据库，父窗口管理生命周期。
    void reload(); // 每次打开或点击刷新时读取最近一百条事件。
private: // 表格和数据库引用由窗口内部管理。
    FaceDatabase& database_; // 非拥有引用；MainWindow 必须在释放数据库前关闭本窗口。
    QTableWidget* table_ = nullptr; // 表格条目由 Qt 自动释放，不手动删除。
    QLabel* message_ = nullptr; // 显示查询状态，不反复弹出错误对话框。
}; // 记录窗口类结束。
#endif // 结束头文件包含保护。

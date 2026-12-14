#ifndef PERSONDIALOG_H
#define PERSONDIALOG_H
#include <QDialog>
#include "facedatabase.h"
class QTableWidget;
class QLineEdit;
class QCheckBox;
class QLabel;
class QPushButton;

// 注册对话框只收集信息；实时帧及数据库提交仍由 MainWindow 调度。
class EnrollmentDialog : public QDialog {
    Q_OBJECT
public:
    explicit EnrollmentDialog(const PersonRecord* person, QWidget* parent=nullptr);
    QString number() const;
    QString personName() const;
    bool permissionEnabled() const;
    bool replacing() const { return replacing_; }
    void setMessage(const QString& text, bool busy=false);
signals:
    void captureRequested();
private:
    QLineEdit* number_;
    QLineEdit* name_;
    QCheckBox* enabled_;
    QLabel* message_;
    QPushButton* capture_;
    bool replacing_;
};

class PersonDialog : public QDialog {
    Q_OBJECT
public:
    explicit PersonDialog(FaceDatabase& database, QWidget* parent=nullptr);
    void reload();
signals:
    void databaseChanged();
    void reenrollRequested(const QString& number);
private:
    void edit(bool create);
    void remove(bool wholePerson);
    QString selectedNumber() const;
    FaceDatabase& db_;
    QTableWidget* table_;
    std::vector<PersonRecord> people_;
};
#endif

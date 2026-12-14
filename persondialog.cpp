#include "persondialog.h"
#include <QTableWidget>
#include <QHeaderView>
#include <QFormLayout>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <exception>
#include <functional>

EnrollmentDialog::EnrollmentDialog(const PersonRecord* person,QWidget* parent)
    : QDialog(parent), replacing_(person!=nullptr) {
    setObjectName("enrollmentDialog");
    setWindowTitle(person ? QStringLiteral("重新录入人脸") : QStringLiteral("录入人脸"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto* form=new QFormLayout;
    number_=new QLineEdit; number_->setObjectName("personNumber"); number_->setMaxLength(64);
    name_=new QLineEdit; name_->setObjectName("personName"); name_->setMaxLength(100);
    enabled_=new QCheckBox(QStringLiteral("允许身份核验")); enabled_->setChecked(true);
    if (person) { number_->setText(person->number); number_->setReadOnly(true);
        name_->setText(person->name); enabled_->setChecked(person->enabled); }
    form->addRow(QStringLiteral("人员编号"),number_); form->addRow(QStringLiteral("姓名"),name_);
    form->addRow(enabled_);
    message_=new QLabel(QStringLiteral("正对摄像头，确保画面中只有一张人脸，再点击采集。"));
    message_->setWordWrap(true); message_->setObjectName("enrollmentMessage");
    capture_=new QPushButton(QStringLiteral("采集并保存")); capture_->setObjectName("captureFace");
    auto* close=new QPushButton(QStringLiteral("取消"));
    auto* buttons=new QHBoxLayout; buttons->addWidget(capture_); buttons->addWidget(close);
    auto* layout=new QVBoxLayout(this); layout->addLayout(form); layout->addWidget(message_); layout->addLayout(buttons);
    connect(capture_,&QPushButton::clicked,this,[this] {
        if (number().isEmpty() || personName().isEmpty()) { setMessage(QStringLiteral("请填写编号和姓名")); return; }
        emit captureRequested();
    });
    connect(close,&QPushButton::clicked,this,&QDialog::reject);
    resize(420,220);
}
QString EnrollmentDialog::number() const { return number_->text().trimmed(); }
QString EnrollmentDialog::personName() const { return name_->text().trimmed(); }
bool EnrollmentDialog::permissionEnabled() const { return enabled_->isChecked(); }
void EnrollmentDialog::setMessage(const QString& text,bool busy) {
    message_->setText(text); capture_->setEnabled(!busy);
    number_->setEnabled(!busy); name_->setEnabled(!busy); enabled_->setEnabled(!busy);
}

PersonDialog::PersonDialog(FaceDatabase& database,QWidget* parent):QDialog(parent),db_(database) {
    setObjectName("personDialog"); setWindowTitle(QStringLiteral("人员与人脸管理"));
    setAttribute(Qt::WA_DeleteOnClose);
    auto* layout=new QVBoxLayout(this);
    table_=new QTableWidget(0,6); table_->setObjectName("peopleTable");
    table_->setHorizontalHeaderLabels({"编号","姓名","权限","人脸","卡片 UID","注册时间"});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    layout->addWidget(table_);
    auto* buttons=new QHBoxLayout;
    auto add=[this,buttons](const QString& text,const std::function<void()>& action) {
        auto* b=new QPushButton(text); buttons->addWidget(b); connect(b,&QPushButton::clicked,this,action);
    };
    add("新增人员",[this]{edit(true);}); add("修改信息/权限",[this]{edit(false);});
    add("重新录入人脸",[this]{const auto n=selectedNumber(); if(!n.isEmpty()) emit reenrollRequested(n);});
    add("删除人脸",[this]{remove(false);}); add("删除人员",[this]{remove(true);});
    add("关闭",[this]{close();});
    layout->addLayout(buttons); resize(860,380); reload();
}
QString PersonDialog::selectedNumber() const {
    const int row=table_->currentRow();
    return row>=0 && row<static_cast<int>(people_.size()) ? people_[row].number : QString();
}
void PersonDialog::reload() {
    try {
        people_=db_.people(); table_->setRowCount(static_cast<int>(people_.size()));
        for (int i=0;i<static_cast<int>(people_.size());++i) {
            const auto& p=people_[i];
            const QStringList values={p.number,p.name,p.enabled ? "允许":"禁用",
                !p.feature.empty() ? "已录入" : (p.modelKey.isEmpty() ? "未录入":"模型已变，需重录"),
                p.cards.join(", "),p.createdAt};
            for (int c=0;c<values.size();++c) table_->setItem(i,c,new QTableWidgetItem(values[c]));
        }
    } catch(const std::exception& e) { QMessageBox::warning(this,"数据库错误",e.what()); }
}
void PersonDialog::edit(bool create) {
    const QString selected=selectedNumber();
    if (!create && selected.isEmpty()) return;
    QDialog dialog(this); dialog.setWindowTitle(create ? "新增人员":"修改人员");
    QFormLayout form(&dialog); QLineEdit number,name; QCheckBox enabled("允许身份核验"); enabled.setChecked(true);
    if (!create) for (const auto& p:people_) if (p.number==selected) {
        number.setText(p.number); name.setText(p.name); enabled.setChecked(p.enabled); }
    number.setReadOnly(!create); number.setMaxLength(64); name.setMaxLength(100);
    form.addRow("编号",&number); form.addRow("姓名",&name); form.addRow(&enabled);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons); connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[&] {
        try {
            if (create) db_.addPerson(number.text(),name.text(),enabled.isChecked());
            else db_.updatePerson(selected,name.text(),enabled.isChecked());
            dialog.accept();
        } catch(const std::exception& e) { QMessageBox::warning(&dialog,"保存失败",e.what()); }
    });
    if(dialog.exec()==QDialog::Accepted) {reload();emit databaseChanged();}
}
void PersonDialog::remove(bool wholePerson) {
    const auto number=selectedNumber(); if(number.isEmpty()) return;
    const QString prompt=wholePerson ? "删除该人员及其人脸、全部卡片绑定？":"仅删除该人员的人脸特征？";
    if(QMessageBox::question(this,"确认删除",prompt)!=QMessageBox::Yes) return;
    try {
        if(wholePerson) db_.deletePerson(number); else db_.deleteFeature(number);
        reload();emit databaseChanged();
    } catch(const std::exception& e) { QMessageBox::warning(this,"删除失败",e.what()); }
}

#ifndef PASSWORDPAGE_H
#define PASSWORDPAGE_H

#include <QObject>
#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QVector>
#include <QString>
#include <QByteArray>

class PasswordPage : public QWidget
{
    Q_OBJECT
public:
    explicit PasswordPage(QWidget *parent = nullptr);

    void shuffleDigits(); 

    void startVerify();

    void startChangePassword();

signals:
    //自定义信号
    void exitRequested();

    void passwordVerified();

    void passwordChanged();
private:
    QLabel* titleLabel=nullptr;

    QLineEdit* passwordEdit=nullptr;

    QVector<QPushButton*>digitButtons;

    QPushButton* exitButton=nullptr;

    QPushButton* verifyButton=nullptr;

    QString inputPassword;

    QString passwordFilePath() const;

    QPushButton* deleteButton=nullptr;

    QByteArray passwordSalt;

    QByteArray passwordHash;

    QByteArray generateSalt() const;

    QByteArray derivePassword(const QString &password,const QByteArray &salt) const;

    bool savePassword(const QString &password);

    bool loadPassword();

    bool matchesPassword(const QString &password) const;

    bool passwordReady=false;

    void deleteLastDigit();

    void verifyPassword();

    //有限状态机定义
    enum class State
    {
        Verify,
        OldPassword,
        NewPassword,
        ConfirmPassword
    };

    State currentState=State::Verify;

    QString newPassword;
};

#endif // PASSWORDPAGE_H

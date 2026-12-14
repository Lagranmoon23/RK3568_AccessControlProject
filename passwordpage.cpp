#include "passwordpage.h"
#include <QVBoxLayout>
#include <QGridLayout>
#include <QPushButton>
#include <algorithm>
#include <random>
#include <QVariant>
#include <QHBoxLayout>
#include <QStandardPaths>
#include <QDir>
#include <QDebug>
#include <QtNetwork/qpassworddigestor.h>
#include <QCryptographicHash>
#include <QByteArray>
#include <QFile>
#include <QSaveFile>
#include <QRandomGenerator>


//键盘ICONS
const QStringList icons={
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字0.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字1.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字2.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字3.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字4.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字5.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字6.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字7.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字8.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/数字9.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/验证.png"),
            QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/退出(1).png"),

};

//表盘打乱函数
void PasswordPage::shuffleDigits()
{
    QVector<int> digits={
        0,1,2,3,4,5,6,7,8,9
    };

    static std::mt19937 generator(std::random_device{}()); //random_device获得随机种子,mt19937生成伪随机数

    std::shuffle(digits.begin(),digits.end(),generator); //随机排序函数

    for(int i=0;i<digitButtons.size();++i)
    {   
        int digit=digits[i];//绑定数字属性
        // 尺寸、字体和文字在构造时设定；打乱时只更新图标和数字属性。
        digitButtons[i]->setIcon(QIcon(icons[digits[i]]));
        digitButtons[i]->setProperty("digit",digit);

    }

    inputPassword.clear();

    passwordEdit->clear();

    passwordEdit->setPlaceholderText(QStringLiteral("请输入密码"));


}

//密码校验函数,状态机实现
void PasswordPage::verifyPassword()
{
    if(!passwordReady)
    {
        inputPassword.clear();

        passwordEdit->clear();

        passwordEdit->setPlaceholderText(QStringLiteral("密码数据加载失败"));

        return;
    }

    switch(currentState)
    {
        //密码验证状态
        case State::Verify:
        {
            if(matchesPassword(inputPassword))
            {
                inputPassword.clear();
                passwordEdit->clear();

                emit passwordVerified();
            }
            else
            {
                inputPassword.clear();
                passwordEdit->clear();

                passwordEdit->setPlaceholderText(QStringLiteral("密码错误，请重新输入"));
            }

            break;
        }

        //验证原密码状态
        case State::OldPassword:
        {
            if(matchesPassword(inputPassword))
            {   
                currentState=State::NewPassword; //再次点击密码校验后才会进入该状态，只改变状态量

                shuffleDigits();

                passwordEdit->setPlaceholderText("请输入新的密码");
            }
            else
            {
                inputPassword.clear();
                passwordEdit->clear();

                passwordEdit->setPlaceholderText(QStringLiteral("原密码错误"));
            }

            break;
        }

        //输入新密码状态
        case State::NewPassword:
        {
            if(inputPassword.length()==6)
            {

                newPassword=inputPassword;

                currentState=State::ConfirmPassword;

                shuffleDigits();

                passwordEdit->setPlaceholderText(QStringLiteral("请再次输入新密码"));
            }
            else
            {
                inputPassword.clear();
                passwordEdit->clear();

                passwordEdit->setPlaceholderText(QStringLiteral("请输入6位密码"));
            }

            break;
        }

        //确认新密码状态
        case State::ConfirmPassword:
        {
            if (inputPassword == newPassword)
            {
                if (savePassword(newPassword))
                {
                    newPassword.clear();

                    inputPassword.clear();

                    passwordEdit->clear();

                    emit passwordChanged();
                }
                else
                {
                    inputPassword.clear();

                    passwordEdit->clear();

                    passwordEdit->setPlaceholderText(
                        QStringLiteral("保存失败，请再次确认密码")
                    );
                }
            }
            else
            {
                newPassword.clear();

                currentState = State::NewPassword;

                shuffleDigits();

                passwordEdit->setPlaceholderText(
                    QStringLiteral("两次密码不一致，请重新设置")
                );
            }

            break;
        }
    }
}

void PasswordPage::deleteLastDigit()
{
    if(inputPassword.isEmpty())
    {
        return;
    }
    
    inputPassword.chop(1);

    passwordEdit->setText(inputPassword);
}

void PasswordPage::startVerify()
{
    currentState=State::Verify;

    titleLabel->setText(QStringLiteral("密码验证"));

    newPassword.clear();

    shuffleDigits();

    passwordEdit->setPlaceholderText(QStringLiteral("请输入密码"));
}

void PasswordPage::startChangePassword()
{
    currentState=State::OldPassword;

    titleLabel->setText(QStringLiteral("修改密码"));

    newPassword.clear();

    shuffleDigits();

    passwordEdit->setPlaceholderText(QStringLiteral("请输入原密码"));
}


QString PasswordPage::passwordFilePath() const
{
    QString dir=QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    if(dir.isEmpty())
    {
        return QString();
    }

    if(!QDir().mkpath(dir))
    {
        return QString();
    }

    return QDir(dir).filePath("password.dat");
}

//随机盐值生成函数
QByteArray PasswordPage::generateSalt() const
{
    QByteArray salt(16,'\0'); //创建长度16字节的字节数组，每个字节初始化为0

    for(int i=0;i<salt.size();++i)
    {
        salt[i]=static_cast<char>(QRandomGenerator::system()->generate() & 0xFF);
    }

    return salt;
}

//密码派生函数
QByteArray PasswordPage::derivePassword(const QString &password,const QByteArray &salt) const
{
    return QPasswordDigestor::deriveKeyPbkdf2(QCryptographicHash::Sha256,
        password.toUtf8(),
        salt,
        10000,
        32
    );
}

//密码保存函数
bool PasswordPage::savePassword(const QString &password)
{
    QString path=passwordFilePath();

    if(path.isEmpty())
    {
        return false;
    }

    QByteArray salt=generateSalt();

    QByteArray hash=derivePassword(password,salt);

    if(hash.size()!=32)
    {
        return false;
    }

    QByteArray data=salt+hash;

    QSaveFile file(path);
    
    if(!file.open(QIODevice::WriteOnly))
    {
        qWarning()<<"文件打开失败:"<<file.errorString();
        return false;
    }

    qint64 written=file.write(data);


    if(written!=data.size())
    {
        file.cancelWriting();
        return false;
    }

    if(!file.commit())
    {
        qWarning()<<"文件提交失败:"<<file.errorString();
        return false;
    }

    passwordSalt=salt;

    passwordHash=hash;

    return true;

}

//密码读取函数
bool PasswordPage::loadPassword()
{
    QString path = passwordFilePath();


    if (path.isEmpty())
    {
        qWarning() << "错误：文件路径为空";
        return false;
    }

    QFile file(path);


    if (!file.exists())
    {

        bool ret = savePassword(
            QStringLiteral("123456")
        );


        return ret;
    }

    if (!file.open(QIODevice::ReadOnly))
    {
        qWarning() << "错误：文件打开失败"
                 << file.errorString();

        return false;
    }


    QByteArray data = file.readAll();

    file.close();


    if (data.size() != 48)
    {
        qWarning() << "错误：文件长度不正确";
        return false;
    }

    passwordSalt = data.left(16);

    passwordHash = data.mid(16, 32);



    return true;
}

//密码验证函数
bool PasswordPage::matchesPassword(const QString &password) const
{
    if(!passwordReady)
    {
        return false;
    }

    QByteArray hash=derivePassword(password,passwordSalt);

    return hash==passwordHash;
}

PasswordPage::PasswordPage(QWidget *parent) : QWidget(parent)
{   
    //键盘外层布局
    QVBoxLayout* outerLayout=new QVBoxLayout(this);

    QWidget* keypadPanel=new QWidget(this);

    keypadPanel->setFixedWidth(500);

    outerLayout->addWidget(keypadPanel,0,Qt::AlignCenter);

    QVBoxLayout* mainLayout=new QVBoxLayout(keypadPanel);

    mainLayout->setContentsMargins(10,10,10,10);

    mainLayout->setSpacing(10);

    //创建标题
    titleLabel=new QLabel(QStringLiteral("密码验证"),this);

    titleLabel->setAlignment(Qt::AlignCenter);

    titleLabel->setStyleSheet("font-size: 32px;""font-weight: bold");

    mainLayout->addWidget(titleLabel);

    passwordEdit=new QLineEdit(this);
    passwordEdit->setEchoMode(QLineEdit::Password); //设置掩码形式显示
    passwordEdit->setReadOnly(true);
    passwordEdit->setStyleSheet("font-size: 30px");

    QHBoxLayout* inputLayout=new QHBoxLayout;

    passwordEdit->setFixedHeight(45);

    deleteButton=new QPushButton(this);

    deleteButton->setText("");

    deleteButton->setIcon(QIcon(QStringLiteral("/home/vncuser/Desktop/intelligent-door-lock-project-master/Software/SmartLock/icon/backpaceIcon.png")));
    deleteButton->setFixedSize(80,45);

    deleteButton->setStyleSheet("font-size: 28px;");

    inputLayout->setSpacing(10);

    inputLayout->addWidget(passwordEdit,1);

    inputLayout->addWidget(deleteButton);

    mainLayout->addLayout(inputLayout);

    connect(deleteButton,&QPushButton::clicked,this,&PasswordPage::deleteLastDigit);


    //创建数字键盘布局
    QGridLayout* grid=new QGridLayout;

    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    grid->setContentsMargins(0,0,0,0);

    for(int i=0;i<10;++i)
    {
        QPushButton* button=new QPushButton(QString::number(i),this);
        button->setStyleSheet("font-size: 32px");
        button->setIcon(QIcon(icons[i]));
        button->setText("");
        button->setProperty("digit",i); //QObject类的动态属性绑定实现QPushButton去掉标签文字但能持有数字属性
        button->setIconSize(QSize(45,45));
        button->setFixedSize(80,65);
        digitButtons.append(button);

        grid->addWidget(button,i/3,i%3);

        //绑定数字按钮点击事件
        connect(button,&QPushButton::clicked,this,[this,button]()
    {
        if(inputPassword.length()>=6)
        {
            return;
        }

        int digit=button->property("digit").toInt(); //提取数字属性
        inputPassword.append(QString::number(digit));
        passwordEdit->setText(inputPassword);
    });

    }



    verifyButton=new QPushButton(QStringLiteral(""),this);
    verifyButton->setFixedSize(80,65);
    verifyButton->setIconSize(QSize(45,45));
    verifyButton->setIcon(QIcon(icons[10]));
    connect(verifyButton,&QPushButton::clicked,this,&PasswordPage::verifyPassword);

    exitButton=new QPushButton(QStringLiteral(""),this);
    exitButton->setFixedSize(80,65);
    exitButton->setIconSize(QSize(45,45));
    exitButton->setIcon(QIcon(icons[11]));
    connect(exitButton,&QPushButton::clicked,this,[this]()
    {
        inputPassword.clear();
        passwordEdit->clear();
        emit exitRequested();
        newPassword.clear();
    });

    grid->addWidget(verifyButton,3,1);
    grid->addWidget(exitButton,3,2);

    mainLayout->addLayout(grid);
    mainLayout->setAlignment(grid,Qt::AlignHCenter);

    passwordReady=loadPassword();

    if (!passwordReady)
    {
        qWarning()<<"密码数据加载失败";
    }
}

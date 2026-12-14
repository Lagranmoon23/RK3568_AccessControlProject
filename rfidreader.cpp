#include "rfidreader.h"
#include <linux/spi/spidev.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdexcept>
#include <cstring>
#include <cerrno> // 显式声明 errno，用于报告 Linux 接口调用失败的原因。
#include <QDebug> // 通过 Qt Creator 的应用程序输出观察读卡失败阶段。
#include <chrono>
#include <thread>

void RFIDReader::setSelected(bool selected) { // 当前板卡用 LED 类接口控制 GPIO4_C4，而不是硬件片选。
    const char* value=selected ? "0\n" : "255\n"; // 低电平选中，高电平释放；数值沿用旧项目接线约定。
    const size_t length=selected ? 2 : 4; // 按实际字符串长度写入，不发送末尾的空字符。
    if(::lseek(chipSelectFd_,0,SEEK_SET)<0 || ::write(chipSelectFd_,value,length)!=static_cast<ssize_t>(length)) // 每次写前回到 sysfs 属性起点。
        throw std::runtime_error("RC522 chip select write failed: "+std::string(std::strerror(errno))); // 将片选错误交给工作线程显示。
} // 片选写入结束。
void RFIDReader::transfer(uint8_t* tx,uint8_t* rx) { // 每次寄存器访问包含地址和数据两个字节。
    spi_ioc_transfer tr{}; // 清零结构体，避免未使用字段携带随机值。
    tr.tx_buf=reinterpret_cast<uintptr_t>(tx); // 指定待发送的地址和数据缓冲区。
    tr.rx_buf=reinterpret_cast<uintptr_t>(rx); // 指定接收缓冲区以读取寄存器回应。
    tr.len=2; // 两个字节在同一次传输中完成，期间保持片选有效。
    tr.speed_hz=1000000; // 使用旧项目的 1 MHz 通信速度。
    tr.bits_per_word=8; // 按八位字节传输。
    try { // 出现通信错误时也尝试释放片选。
        setSelected(true); // 先拉低 Pin 27，让 RC522 接收本次命令。
        if(ioctl(fd_,SPI_IOC_MESSAGE(1),&tr)!=2) // 同步传输完成后，才允许拉高片选。
            throw std::runtime_error("RC522 SPI transfer failed: "+std::string(std::strerror(errno))); // 保留通信失败原因。
        setSelected(false); // 两字节传输结束，拉高片选结束本次访问。
    } catch(...) { // 无论片选还是 SPI 失败，都进入清理路径。
        try {setSelected(false);} catch(...) {} // 尽力释放片选，同时保留第一次异常。
        throw; // 由已有 RFIDWorker 错误处理暂停读卡并提示用户。
    } // 本次传输的异常处理结束。
} // 寄存器传输结束。
RFIDReader::RFIDReader(const QString& device) {
    fd_=::open(device.toLocal8Bit().constData(),O_RDWR|O_CLOEXEC);
    if(fd_<0) throw std::runtime_error("Cannot open RFID SPI device: "+std::string(std::strerror(errno)));
    try {
        chipSelectFd_=::open("/sys/class/leds/gpio4c4/brightness",O_WRONLY|O_CLOEXEC); // 打开旧项目 Pin 27 的片选控制接口。
        if(chipSelectFd_<0) // 无权限或接口不存在时及时停止初始化。
            throw std::runtime_error("Cannot open RC522 chip select: "+std::string(std::strerror(errno))); // 明确指出故障发生在片选接口。
        setSelected(false); // 配置 SPI 和读取版本前，先确保模块处于未选中状态。
        uint8_t mode=SPI_MODE_0,bits=8;uint32_t speed=1000000;
        if(ioctl(fd_,SPI_IOC_WR_MODE,&mode)<0 || ioctl(fd_,SPI_IOC_WR_BITS_PER_WORD,&bits)<0
            || ioctl(fd_,SPI_IOC_WR_MAX_SPEED_HZ,&speed)<0) throw std::runtime_error("RC522 SPI configuration failed");
        const uint8_t version=readRegister(0x37);
        qInfo().nospace()<<"RC522 version: 0x"<<QString::number(version,16); // 打印实读版本，确认 SPI 和片选基本通信。
        if(version!=0x90 && version!=0x91 && version!=0x92 && version!=0x88)
            throw std::runtime_error("RC522 not responding: check module, SPI and RST wiring");
        writeRegister(0x01,0x0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        writeRegister(0x2a,0x8d);writeRegister(0x2b,0x3e);
        writeRegister(0x2c,0);writeRegister(0x2d,30);
        writeRegister(0x11,0x3d);writeRegister(0x15,0x40);
        writeRegister(0x26,0x7f); // 保留原有接收增益，本次只修正接收协议配置。
        writeRegister(0x13,0x00); // RxModeReg：106 kBd、ISO14443-A 帧格式、关闭自动接收 CRC；ATQA 不带 CRC，SELECT 的 CRC 由现有代码检查。
        writeRegister(0x14,readRegister(0x14)|0x03);
        std::this_thread::sleep_for(std::chrono::milliseconds(10)); // 沿用旧驱动开天线后的短暂稳定时间。
        qInfo()<<"RC522 RxModeReg:"<<static_cast<unsigned>(readRegister(0x13)); // 预期为零，确认修正后的接收模式确实写入。
    } catch(...) { // 构造失败时析构函数不会执行，因此在这里释放已经打开的资源。
        if(chipSelectFd_>=0) {try {setSelected(false);} catch(...) {} ::close(chipSelectFd_);chipSelectFd_=-1;} // 尽力拉高片选并关闭 GPIO 接口。
        ::close(fd_);fd_=-1; // 关闭已经打开的 SPI 接口，避免初始化失败后泄漏。
        throw; // 继续向工作线程报告原始错误。
    } // 初始化失败清理结束。
}
RFIDReader::~RFIDReader() { // RAII：暂停读卡或退出时自动释放接口。
    if(chipSelectFd_>=0) {try {setSelected(false);} catch(...) {} ::close(chipSelectFd_);} // 析构不能抛异常，尽力取消片选后关闭接口。
    if(fd_>=0) ::close(fd_); // 关闭 SPI 文件描述符。
} // 读卡器资源释放结束。
uint8_t RFIDReader::readRegister(uint8_t reg) {
    uint8_t tx[2]={static_cast<uint8_t>(((reg<<1)&0x7e)|0x80),0},rx[2]={0,0};
    transfer(tx,rx);return rx[1]; // 使用带片选管理的传输函数，第二个接收字节为寄存器值。
}
void RFIDReader::writeRegister(uint8_t reg,uint8_t value) {
    uint8_t tx[2]={static_cast<uint8_t>((reg<<1)&0x7e),value},rx[2]={0,0}; // 组织写寄存器地址及待写入数值。
    transfer(tx,rx); // 写寄存器同样必须在一次低有效片选期间完成。
}
std::vector<uint8_t> RFIDReader::exchange(const std::vector<uint8_t>& data,int validBits) {
    if(data.empty() || data.size()>64) throw std::invalid_argument("Invalid RC522 packet");
    writeRegister(0x01,0);writeRegister(0x04,0x7f);writeRegister(0x0a,0x80);
    writeRegister(0x0d,static_cast<uint8_t>(validBits));
    for(uint8_t b:data) writeRegister(0x09,b);
    writeRegister(0x01,0x0c);writeRegister(0x0d,static_cast<uint8_t>(validBits|0x80));
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(60);
    bool received=false;
    while(std::chrono::steady_clock::now()<deadline) {
        const auto irq=readRegister(0x04);
        if(irq&0x20) {received=true;break;}
        if(irq&0x01) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    writeRegister(0x0d,static_cast<uint8_t>(validBits));
    const unsigned error=readRegister(0x06); // 在本次交换结束时保存错误状态，避免只看到后续状态。
    const unsigned count=readRegister(0x0a)&0x7f; // FIFO 是芯片接收缓冲区，字节数说明实际收到了多少数据。
    if(diagnosticAttempts_>0 && diagnosticAttempts_<=5 && data.size()==1) // 只记录前五轮寻卡交换，不逐次打印所有寄存器操作。
        qInfo()<<"RC522 receive:"<<received<<"FIFO bytes:"<<count<<"error:"<<error; // 接收完成但 FIFO 为零时，不能视为有效卡片回应。
    if(!received || (error&0x1b)) return {}; // 保留既有错误判断，仅将状态采集移到返回之前。
    if(count>64) return {};
    std::vector<uint8_t> reply(count);
    for(auto& b:reply) b=readRegister(0x09);
    return reply;
}
std::vector<uint8_t> RFIDReader::crc(const std::vector<uint8_t>& data) {
    // ISO14443-A CRC，初值 0x6363，用于 SELECT 命令。
    uint16_t value=0x6363;
    for(uint8_t byte:data) {
        uint8_t x=static_cast<uint8_t>(byte^(value&0xff));x^=static_cast<uint8_t>(x<<4);
        value=static_cast<uint16_t>((value>>8)^(static_cast<uint16_t>(x)<<8)
                                  ^(static_cast<uint16_t>(x)<<3)^(x>>4));
    }
    return {static_cast<uint8_t>(value),static_cast<uint8_t>(value>>8)};
}
QString RFIDReader::readUid() {
    const bool diagnostic=diagnosticAttempts_<5; // 只打印启用后的前五轮，避免每 150 毫秒永久输出。
    if(diagnostic) ++diagnosticAttempts_; // 前五轮依次编号，便于关联寻卡日志。
    else diagnosticAttempts_=6; // 后续保持为六，关闭 exchange 中的前五轮日志。
    const auto atqa=exchange({0x52},7); // WUPA 寻卡，正常的 ATQA 回应应为两个字节。
    if(diagnostic) qInfo()<<"RC522 poll"<<diagnosticAttempts_<<"ATQA bytes:"<<static_cast<int>(atqa.size())<<"ErrorReg:"<<readRegister(0x06)<<"ComIrqReg:"<<readRegister(0x04); // 记录有无回应及芯片错误、中断状态。
    if(atqa.size()!=2) return {}; // 未收到完整寻卡回应时，不继续尝试读取 UID。
    std::vector<uint8_t> uid;
    for(uint8_t select:{uint8_t(0x93),uint8_t(0x95),uint8_t(0x97)}) {
        const auto reply=exchange({select,0x20});
        if(diagnostic) qInfo()<<"RC522 anticollision level:"<<select<<"bytes:"<<static_cast<int>(reply.size()); // 五字节回应表示收到了本级 UID 数据和校验字节。
        if(reply.size()!=5 || (reply[0]^reply[1]^reply[2]^reply[3])!=reply[4]) return {};
        std::vector<uint8_t> command={select,0x70};command.insert(command.end(),reply.begin(),reply.end());
        const auto check=crc(command);command.insert(command.end(),check.begin(),check.end());
        const auto sak=exchange(command);
        if(diagnostic) qInfo()<<"RC522 SELECT bytes:"<<static_cast<int>(sak.size()); // 选卡回应正常为三个字节，便于定位后续校验失败。
        if(sak.size()!=3) return {};
        const auto sakCrc=crc({sak[0]});
        if(sak[1]!=sakCrc[0] || sak[2]!=sakCrc[1]) return {};
        const bool cascade=(sak[0]&0x04)!=0;
        if(cascade && reply[0]!=0x88) return {};
        uid.insert(uid.end(),reply.begin()+(cascade?1:0),reply.begin()+4);
        if(!cascade) {
            if(uid.size()!=4 && uid.size()!=7 && uid.size()!=10) return {};
            QByteArray bytes(reinterpret_cast<const char*>(uid.data()),static_cast<int>(uid.size()));
            std::vector<uint8_t> halt={0x50,0x00};const auto haltCrc=crc(halt);
            halt.insert(halt.end(),haltCrc.begin(),haltCrc.end());
            exchange(halt); // HALT 正常情况下不回复；下一轮用 WUPA 唤醒。
            return QString::fromLatin1(bytes.toHex().toUpper());
        }
    }
    return {};
}

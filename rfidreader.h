#ifndef RFIDREADER_H
#define RFIDREADER_H
#include <QString>
#include <cstdint>
#include <vector>

// RC522 SPI 读 UID；不存数据库、不控制舵机。RST 引脚需由接线保持有效高电平。
class RFIDReader {
public:
    explicit RFIDReader(const QString& device);
    ~RFIDReader();
    RFIDReader(const RFIDReader&)=delete;
    RFIDReader& operator=(const RFIDReader&)=delete;
    QString readUid(); // 无卡返回空串；通信失败抛异常。
private:
    void setSelected(bool selected); // 控制 Pin 27 的低有效片选，选中后模块才接收 SPI 数据。
    void transfer(uint8_t* tx,uint8_t* rx); // 把片选与一次完整的寄存器传输绑定起来。
    uint8_t readRegister(uint8_t reg);
    void writeRegister(uint8_t reg,uint8_t value);
    std::vector<uint8_t> exchange(const std::vector<uint8_t>& data,int validBits=0);
    std::vector<uint8_t> crc(const std::vector<uint8_t>& data);
    int fd_=-1;
    int chipSelectFd_=-1; // 保存片选接口，随读卡器对象释放，避免每次通信都重新打开。
    unsigned diagnosticAttempts_=0; // 每次启用只记录前五次寻卡，避免持续刷屏影响界面观察。
};
#endif

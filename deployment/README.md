# 通行记录窗口与设备权限配置

本次只写入和同步源码、部署文件，没有执行构建、门禁程序、安装脚本或重启测试。

## 一、通行记录窗口

在 Qt Creator 重新构建 DoorLearning；本次新增源文件已加入 CMakeLists.txt。

运行后，从菜单栏选择“记录 → 通行记录”。窗口首次打开会读取最近 100 条事件，新的在上面；点“刷新”重新查询。
表格只读，不修改数据库；没有记录时显示零条，不当作错误。
时间从数据库中的 UTC 转换成开发板当前时区，开发板时区设置错误也会影响显示。
窗口采用非模态 show()，主界面、人脸核验和刷卡继续工作，重复点击菜单复用同一个窗口。
关闭主窗口时会先释放记录窗口，再释放它借用的数据库资源。

通过标准：
1. 菜单可以打开记录窗口，能看到与原启动日志对应的人员和事件。
2. 表格不可编辑，最多显示 100 行，新事件在上面。
3. 完成一次核验后点击刷新，可看到该流程新增的事件。
4. 关闭再打开、重复点菜单和退出主程序，不出现重复窗口或数据库对象失效。

一轮门控可能有 accepted、opened、close_requested、closed 多条事件；行数不是通行人数或次数。
连续旋转舵机的 opened/closed 只能说明定时动作回报，不能说明实际门位置。
原始事件码可通过事件列的悬停提示查看；流程编号需要结合会话编号区分不同启动。

## 二、为什么新增权限配置

当前 vncuser 已在 video 组。新配置把需要的设备接口设为 root:video、0660：
- root 保留所有权；video 组具有读写权限；其他用户不开放访问。
- SPI 节点 /dev/spidev3.0 由独立 udev 规则在创建时配置。
- gpio4c4/brightness 和 PWM3 的 period、duty_cycle、enable 属于 sysfs，使用权限脚本配置。
- PWM3 根据 fdd70030.pwm 硬件地址查找，避免误操作其他控制器。

开发板已有 rk3568-servo-pwm.service，会导出通道、设置 normal 极性和中位输出。
本次不覆盖、不启动、不重启该服务。新服务在开机时排在它之后，只补齐权限。
旧服务负责的初始化会在正常开机时照常执行；新脚本自身不写 period、duty_cycle、enable 或 GPIO 值。
应用当前仍默认使用 /sys/class/pwm/pwmchip0；若以后编号改变，需同步设置 DOORLEARNING_PWM_CHIP。

## 三、用户执行的一次性安装

需要写入 /etc 和 /usr/local，必须用管理员权限；输入的是开发板 vncuser 的 sudo 密码。
在开发板终端执行，建议先正常退出门禁程序，便于独立观察安装结果。

```bash
cd /home/vncuser/Desktop/AnfangUI/DoorLearning # 进入本次同步的实际项目目录。
sudo bash deployment/install-device-permissions.sh # 安装规则和服务，立即配置现有节点权限，并启用下次开机执行。
```

成功标准：最后显示“安装完成：已启用下次开机权限配置。”，并输出实际备份目录。
如果旧 PWM 初始化服务未启用、组不存在或命令失败，脚本会退出并报告原因，不能视为安装成功。
安装不会启动 Qt，也不会启动或重启旧舵机初始化服务；不会自动重启系统。

## 四、立即检查与重启验收

```bash
systemctl is-enabled doorlearning-device-permissions.service # 安装成功后应为 enabled，表示下次开机会启动。
ls -l /dev/spidev3.0 /sys/class/leds/gpio4c4/brightness /sys/class/pwm/pwmchip0/pwm0/period /sys/class/pwm/pwmchip0/pwm0/duty_cycle /sys/class/pwm/pwmchip0/pwm0/enable # 五行应为 root video，权限中所有者和组都包含 rw。
```

SPI 权限预期以 crw-rw---- 开头；四个 sysfs 属性预期以 -rw-rw---- 开头。
所有者变成 root 是预期行为，vncuser 通过 video 组获得访问，不需要再次 chown 成 vncuser。
安装仅 enable、未 start，新服务在首次重启前显示 inactive (dead) 不等于安装失败。

用户自行选择重启时机，重启会断开 SSH/VNC；重新连接后执行：

```bash
systemctl status doorlearning-device-permissions.service --no-pager # 重启后预期为 active (exited) 且退出码为 SUCCESS。
ls -l /dev/spidev3.0 /sys/class/leds/gpio4c4/brightness /sys/class/pwm/pwmchip0/pwm0/period /sys/class/pwm/pwmchip0/pwm0/duty_cycle /sys/class/pwm/pwmchip0/pwm0/enable # 确认重启后仍是 root:video 且组可读写。
```

这两项通过后，再以普通 vncuser 启动项目，分别验证刷卡和舵机初始化，不执行手动 chmod/chown。
服务状态成功只说明权限配置完成，不证明硬件通信或舵机动作已经验证。

失败时查看具体日志：

```bash
journalctl -u doorlearning-device-permissions.service -b --no-pager # 查看本次开机权限服务报错，不修改设备状态。
systemctl status rk3568-servo-pwm.service --no-pager # 如果 PWM 节点缺失，先查看原初始化服务状态。
```

## 五、文件职责与调用关系

- accessrecordsdialog.h/.cpp：窗口、只读表格、刷新、时间与事件显示转换。
- MainWindow：增加菜单入口并管理窗口生命周期，继续借用 GUI 线程已有的 FaceDatabase。
- FaceDatabase：复用 recentAccessRecords(100)，不改表结构、不新增连接。
- deployment/99-z-doorlearning.rules：设备创建时应用所需权限。
- deployment/doorlearning-device-permissions：只查找目标并 chown/chmod，开机时有限等待设备。
- deployment/doorlearning-device-permissions.service：每次启动时补齐 sysfs 权限。
- deployment/install-device-permissions.sh：备份同名旧配置、安装、重载配置并启用服务。

新增 C++ 代码逐行注释；shell 每条命令带中文说明；udev/systemd 使用前置注释，避免把注释误解析为参数值。
本轮不增加日期筛选、分页、CSV 导出、推流或其他硬件控制。

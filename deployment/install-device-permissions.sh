#!/bin/bash
set -euo pipefail # 安装失败立即停止，避免报告不完整安装为成功。
if [ "$(id -u)" -ne 0 ]; then # 系统目录和服务配置需要管理员身份。
    echo "请执行：sudo bash deployment/install-device-permissions.sh" >&2 # 给出从项目根目录执行的命令。
    exit 1 # 不尝试绕过管理员权限。
fi # 管理员检查结束。
source_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)" # 按脚本所在目录寻找配置，不依赖终端当前目录。
for file in doorlearning-device-permissions 99-z-doorlearning.rules doorlearning-device-permissions.service; do # 安装前检查三个必需文件。
    [ -f "$source_dir/$file" ] || { echo "缺少安装文件：$file" >&2; exit 1; } # 文件不完整时停止，避免覆盖旧配置。
done # 源文件完整性检查结束。
getent group video >/dev/null # 使用已有设备访问组，不在安装时创建额外账号或组。
if ! id -nG vncuser | tr ' ' '\n' | grep -qx video; then # 确认普通运行账号已经属于 video 组。
    echo "vncuser 尚未加入 video 组，请先配置组成员并重新登录。" >&2 # 不隐式变更账号权限。
    exit 1 # 用户组不符合预期时停止安装。
fi # 用户组检查结束。
if ! systemctl is-enabled --quiet rk3568-servo-pwm.service; then # 新权限服务不负责导出通道，依赖已有启用的初始化服务。
    echo "请先确认旧 rk3568-servo-pwm.service 已启用；本脚本不会启动或改写它。" >&2 # 避免意外恢复旧硬件输出。
    exit 1 # 前置条件不满足时不安装半成品方案。
fi # 已有开机服务检查结束。
backup_dir="$(mktemp -d /var/tmp/doorlearning-permissions-backup.XXXXXX)" # 每次安装创建唯一备份目录，保留已有同名配置。
for target in /usr/local/sbin/doorlearning-device-permissions /etc/udev/rules.d/99-z-doorlearning.rules /etc/systemd/system/doorlearning-device-permissions.service; do # 只备份本方案拥有的三个目标。
    if [ -e "$target" ]; then cp -p -- "$target" "$backup_dir/$(basename -- "$target")"; fi # 再次安装时保留上一次版本。
done # 旧配置备份结束。
install -o root -g root -m 0755 "$source_dir/doorlearning-device-permissions" /usr/local/sbin/doorlearning-device-permissions # 安装只有管理员可修改的权限脚本。
install -o root -g root -m 0644 "$source_dir/99-z-doorlearning.rules" /etc/udev/rules.d/99-z-doorlearning.rules # 安装独立 udev 规则，不覆盖厂商已有规则。
install -o root -g root -m 0644 "$source_dir/doorlearning-device-permissions.service" /etc/systemd/system/doorlearning-device-permissions.service # 增加开机权限服务，保留旧 PWM 初始化服务。
systemctl daemon-reload # 让 systemd 读取新服务定义，不启动硬件服务。
udevadm control --reload-rules # 让后续设备事件使用新规则，不主动触发设备事件。
systemctl enable doorlearning-device-permissions.service # 仅启用下一次开机自动运行，不使用 --now 启动服务。
/usr/local/sbin/doorlearning-device-permissions --existing # 立即补齐当前已存在节点的权限，不改变曝光、GPIO 电平或 PWM 输出。
echo "安装完成：已启用下次开机权限配置。" # 明确当前完成的是安装与启用，重启验证由用户进行。
echo "已有配置备份：$backup_dir" # 提供实际备份目录便于维护。
echo "请自行重启后检查服务为 active (exited)，五个接口为 root:video 且组权限可读写。" # 给出下一步验收标准。

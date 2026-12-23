"""Install the initial OTA application and bootloader on a new STM32H750 board."""
import argparse
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zlib

from hex_to_bin import read_hex
from ota_upload import OtaError, Reporter, decode_label
from ota_version import boot_layout, sram_reset_vector, validate_version
from restore_bootloader import FLASH_SIZE, flash_bootloader, validate_bootloader, wait_for_application


PROVISION_BASE = 0x24060000
GDB_PORT = 2331
MANIFEST = struct.Struct('<IIIII32s32sI')


def validate_slot(slot):
    layout = boot_layout()
    if len(slot) < MANIFEST.size:
        raise ValueError('ota_app.slot 缺少镜像头')
    magic, base, length, crc, fmt, label, digest, header_crc = MANIFEST.unpack_from(slot)
    image = slot[MANIFEST.size:]
    if (magic != layout['BOOT_IMAGE_MAGIC'] or base != layout['BOOT_APP_BASE'] or
            fmt != layout['BOOT_MANIFEST_V2'] or length != len(image) or
            crc != zlib.crc32(image) or header_crc != zlib.crc32(slot[:MANIFEST.size - 4]) or
            digest != hashlib.sha256(image).digest()):
        raise ValueError('ota_app.slot 镜像头或数据校验失败，请重新构建')
    entry = sram_reset_vector(image, layout) & ~1
    return base, entry, (validate_version(decode_label(label)), digest)


def install_initial_slot(gdb, server, work, app_base, entry):
    # Stop at the SRAM application entry only after the provisioner writes and reads back slot 0.
    commands = '''set pagination off
set confirm off
set remotetimeout 6
file provision.axf
target remote 127.0.0.1:{port}
monitor reset
dump binary memory internal-before.bin 0x08000000 0x08020000
load provision.hex
restore ota_app.slot binary {app:#x}
set $sp = *(unsigned int *){ram:#x}
set $pc = (*(unsigned int *){reset:#x}) & ~1
set $xpsr = 0x01000000
hbreak Boot_Fail
hbreak *{entry:#x}
continue
printf "BOOT STATE = %u, PC = %#x, VTOR = %#x\\n", g_bootState, $pc, *(unsigned int *)0xe000ed08
if g_bootState != 5 || $pc != {entry:#x} || *(unsigned int *)0xe000ed08 != {app:#x}
  monitor reset
  detach
  quit 1
end
delete breakpoints
detach
quit
'''.format(port=GDB_PORT, app=app_base, ram=PROVISION_BASE, reset=PROVISION_BASE + 4, entry=entry)
    (work / 'provision.gdb').write_text(commands, encoding='ascii')
    server_args = [str(server.resolve()), '-device', 'STM32H750VB', '-if', 'SWD', '-speed', '1000',
                   '-port', str(GDB_PORT), '-localhostonly', '1', '-nogui', '-singlerun', '-vd']
    log = work / 'gdb-server.log'
    with log.open('wb') as output, subprocess.Popen(
            server_args, cwd=str(work), stdin=subprocess.DEVNULL, stdout=output,
            stderr=subprocess.STDOUT) as process:
        try:
            deadline = time.monotonic() + 15
            while True:
                if process.poll() is not None or time.monotonic() >= deadline:
                    raise OtaError('J-Link GDB Server 未就绪，请检查 SWD、目标板供电和端口 2331')
                if b'Waiting for GDB connection' in log.read_bytes():
                    break
                time.sleep(0.1)
            command = [str(gdb.resolve()), '-nx', '-batch', '-x', 'provision.gdb']
            returncode = subprocess.call(command, cwd=str(work), stdin=subprocess.DEVNULL,
                                         stdout=sys.stderr, stderr=subprocess.STDOUT, timeout=120)
            if returncode:
                raise OtaError('第一版应用未通过 W25Q128JV 写入或启动验证，请查看升级日志')
        finally:
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            print(log.read_text(encoding='utf-8', errors='replace'), file=sys.stderr, flush=True)


def provision(args, report):
    build = args.build
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        for relative in ('bootloader/bootloader.hex', 'provision/provision.hex',
                         'provision/provision.axf', 'ota_app/ota_app.slot'):
            source = build / relative
            shutil.copyfile(str(source), str(work / source.name))

        boot = work / 'bootloader.hex'
        validate_bootloader(boot)
        address, loader = read_hex(work / 'provision.hex')
        if address != PROVISION_BASE or not 8 <= len(loader) <= FLASH_SIZE:
            raise ValueError('provision.hex 必须是链接在 0x24060000 的 SRAM 安装程序')
        app_base, entry, expected = validate_slot((work / 'ota_app.slot').read_bytes())

        backup_root = build / 'provision-backups'
        backup_root.mkdir(parents=True, exist_ok=True)
        backup_dir = Path(tempfile.mkdtemp(prefix='board-', dir=str(backup_root)))
        backup = work / 'internal-before.bin'
        report.message('正在备份片内 Flash，并写入第一版应用 {}…'.format(expected[0]))
        try:
            install_initial_slot(args.gdb, args.server, work, app_base, entry)
        finally:
            if backup.is_file() and backup.stat().st_size == FLASH_SIZE:
                shutil.move(str(backup), str(backup_dir / backup.name))
                print('片内 Flash 备份：{}'.format(backup_dir / backup.name), file=sys.stderr, flush=True)
            else:
                backup_dir.rmdir()
        if not (backup_dir / backup.name).is_file():
            raise OtaError('片内 Flash 备份不完整，已停止安装')

        report.message('第一版应用已写入并读回校验，正在查询临时启动后的版本…')
        try:
            wait_for_application(args, expected)
        except OtaError as error:
            raise OtaError('第一版应用已写入，尚未烧录片内 Bootloader。{}'.format(error)) from error

        report.message('已确认第一版应用，正在烧录片内 Bootloader…')
        flash_bootloader(args.jlink, boot, report)
        try:
            report.device(*wait_for_application(args, expected))
        except OtaError as error:
            raise OtaError('片内 Bootloader 已烧录并校验。{}'.format(error)) from error
        report.message('新板 OTA 安装完成，复位后已确认运行 {}'.format(expected[0]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('jlink', 'server', 'gdb', 'build'):
        parser.add_argument(name, type=Path)
    parser.add_argument('ip')
    parser.add_argument('port', type=int)
    args = parser.parse_args()
    report = Reporter(True)
    try:
        provision(args, report)
    except (OSError, ValueError, OtaError, subprocess.TimeoutExpired) as error:
        report.message('新板 OTA 安装未完成：{}'.format(error), error=True)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())

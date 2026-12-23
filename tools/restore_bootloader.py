"""Restore the H750 internal bootloader through J-Link, then query the OTA app."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time

from hex_to_bin import read_hex
from ota_upload import Client, OtaError, Reporter, check_model, connect


FLASH_START = 0x08000000
FLASH_SIZE = 0x20000
DEVICE_MODEL = 'STM32H750VBT6'
BOOT_TIMEOUT = 30


def validate_bootloader(source):
    base, image = read_hex(source)
    if base != FLASH_START or not 8 <= len(image) <= FLASH_SIZE:
        raise ValueError('Bootloader HEX 必须位于 H750 的片内 Flash 区间 0x08000000–0x0801FFFF')
    _, reset = struct.unpack_from('<II', image)
    if not reset & 1 or not base <= (reset & ~1) < base + len(image):
        raise ValueError('Bootloader HEX 的复位向量无效')


def flash_bootloader(jlink, source, report):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        firmware = work / 'bootloader.hex'
        firmware.write_bytes(source.read_bytes())
        validate_bootloader(firmware)

        # LoadFile verifies the programmed data before the next command runs.
        (work / 'restore.jlink').write_text(
            'r\nhalt\nloadfile bootloader.hex\nr\ngo\nexit\n', encoding='ascii')
        command = [str(jlink.resolve()), '-Device', 'STM32H750VB', '-If', 'SWD',
                   '-Speed', '1000', '-AutoConnect', '1', '-NoGui', '1',
                   '-ExitOnError', '1', '-CommandFile', 'restore.jlink']
        result = subprocess.run(command, cwd=directory, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        output = result.stdout.decode('utf-8', errors='replace')
        for line in output.splitlines():
            print(line, file=sys.stderr, flush=True)
        if result.returncode or 'J-Link>go' not in output or 'Script processing completed.' not in output:
            raise ValueError('J-Link 未完成烧录、校验和复位，请查看升级日志')
    report.message('Bootloader 已烧录并校验，正在查询复位后的 OTA 应用…')


def wait_for_application(args, expected=None):
    deadline = time.monotonic() + BOOT_TIMEOUT
    detail = ''
    while time.monotonic() < deadline:
        timeout = min(2.0, max(0.001, deadline - time.monotonic()))
        try:
            with connect(args, timeout) as sock:
                model, version, state, digest = Client(sock).info()
            check_model(model, DEVICE_MODEL)
            if expected is None and version and state in (2, 3):
                return model, version, state, digest
            if expected is not None and state == 2 and (version, digest) == expected:
                return model, version, state, digest
            detail = '收到板端回复，状态为 {}，版本为 {}，SHA-256 为 {}'.format(state, version, digest.hex())
        except (OSError, OtaError, ValueError, struct.error) as error:
            detail = str(error)
        time.sleep(min(0.5, max(0.0, deadline - time.monotonic())))
    if detail:
        print(detail, file=sys.stderr, flush=True)
    raise OtaError('TCP 未确认应用启动。请检查 IP、网线及外部镜像')


def query_boot(args, report):
    model, version, state, digest = wait_for_application(args)
    report.device(model, version, state, digest)
    if state == 3:
        report.message('Bootloader 已恢复，板端报告回滚，当前运行 {}'.format(version))
    else:
        report.message('Bootloader 已恢复，板端已确认运行 {}'.format(version))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('jlink', type=Path)
    parser.add_argument('firmware', type=Path)
    parser.add_argument('ip')
    parser.add_argument('port', type=int)
    args = parser.parse_args()
    report = Reporter(True)
    try:
        flash_bootloader(args.jlink, args.firmware, report)
    except subprocess.TimeoutExpired:
        report.message('J-Link 操作超时，烧录结果待确认', error=True)
        return 1
    except (OSError, ValueError) as error:
        report.message('Bootloader 恢复失败：{}'.format(error), error=True)
        return 1

    try:
        query_boot(args, report)
    except OtaError as error:
        report.message('Bootloader 已烧录并校验，{}'.format(error), error=True)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())

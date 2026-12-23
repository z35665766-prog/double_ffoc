"""Shared timestamp and build metadata handling for OTA tools."""
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import re
import struct


VERSION_FORMAT = '%Y-%m-%d %H:%M'
BEIJING = timezone(timedelta(hours=8))


def build_version():
    return datetime.now(BEIJING).strftime(VERSION_FORMAT)


def file_version(file):
    return datetime.fromtimestamp(file.stat().st_mtime, BEIJING).strftime(VERSION_FORMAT)


def validate_version(version):
    try:
        canonical = datetime.strptime(version, VERSION_FORMAT).strftime(VERSION_FORMAT)
    except ValueError:
        canonical = ''
    if len(version) != 16 or canonical != version:
        raise ValueError('版本格式应为 YYYY-MM-DD HH:mm')
    return version


def version_path(image):
    return image.with_suffix(image.suffix + '.version.json')


def boot_layout():
    path = Path(__file__).resolve().parents[1] / 'Bootloader' / 'boot_layout.h'
    return {name: int(value, 16) for name, value in
            re.findall(r'^#define\s+(BOOT_\w+)\s+(0x[0-9A-Fa-f]+)U', path.read_text(), re.M)}


def sram_reset_vector(image, layout):
    if not 8 <= len(image) <= layout['BOOT_APP_CODE_MAX']:
        raise ValueError('镜像大小超出 SRAM 应用范围')
    stack, reset = struct.unpack_from('<II', image)
    base = layout['BOOT_APP_BASE']
    if (stack & 7 or not layout['BOOT_APP_STACK_MIN'] < stack <= layout['BOOT_APP_STACK_MAX'] or
            not reset & 1 or not base <= (reset & ~1) < base + len(image)):
        raise ValueError('镜像启动向量不匹配（复位地址 0x{:08X}），请选择 SRAM 版 ota_app.bin'.format(reset))
    return reset


def image_version(image, digest, supplied):
    metadata_path = version_path(image)
    if metadata_path.is_file():
        metadata = json.loads(metadata_path.read_text(encoding='utf-8'))
        if (not isinstance(metadata, dict) or not isinstance(metadata.get('version'), str) or
                metadata.get('sha256') != digest.hex()):
            raise ValueError('版本记录与 BIN 不匹配，请重新构建或选择配套文件')
        recorded = validate_version(metadata['version'])
        if supplied and supplied != recorded:
            raise ValueError('指定版本与固件的构建版本不一致')
        return recorded
    return validate_version(supplied) if supplied else file_version(image)

"""Convert Intel HEX to a flat firmware image, starting at the first data address."""
import argparse
import binascii
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
from ota_version import file_version, version_path


MAX_IMAGE_SIZE = 16 * 1024 * 1024
CONTROL_LENGTH = {1: 0, 2: 2, 3: 4, 4: 2, 5: 4}


def read_hex(source):
    base = 0
    segmented = False
    eof = False
    segments = []
    with source.open(encoding='ascii') as stream:
        for number, row in enumerate(stream, 1):
            row = row.strip()
            if not row:
                continue
            if eof or not row.startswith(':') or len(row) > 521:
                raise ValueError('第 {} 行的 HEX 记录无效'.format(number))
            try:
                record = binascii.unhexlify(row[1:])
            except (ValueError, binascii.Error):
                raise ValueError('第 {} 行包含非法十六进制数据'.format(number))
            if len(record) < 5 or len(record) != record[0] + 5 or sum(record) & 0xff:
                raise ValueError('第 {} 行的记录长度或校验和错误'.format(number))

            offset = int.from_bytes(record[1:3], 'big')
            kind = record[3]
            data = record[4:-1]
            if kind == 0:
                if segmented and offset + len(data) > 0x10000:
                    # Segmented addresses wrap the 16-bit offset within the segment.
                    split = 0x10000 - offset
                    segments.append((base + offset, data[:split]))
                    segments.append((base, data[split:]))
                elif base + offset + len(data) > 0x100000000:
                    raise ValueError('第 {} 行超出 32 位地址范围'.format(number))
                elif data:
                    segments.append((base + offset, data))
                continue

            if CONTROL_LENGTH.get(kind) != len(data) or offset != 0:
                raise ValueError('第 {} 行的 HEX 控制记录无效'.format(number))
            if kind == 1:
                eof = True
            elif kind in (2, 4):
                segmented = kind == 2
                base = int.from_bytes(data, 'big') << (4 if segmented else 16)
            # Start-address records do not contribute data bytes to BIN.

    if not eof or not segments:
        raise ValueError('HEX 缺少结束记录或不含可导出的数据')
    segments.sort(key=lambda segment: segment[0])
    first = segments[0][0]
    size = max(address + len(data) for address, data in segments) - first
    if size > MAX_IMAGE_SIZE:
        raise ValueError('HEX 地址跨度超过 16 MiB，无法导出为当前工具支持的单个 BIN')
    image = bytearray(b'\xff') * size
    written_end = 0
    for address, data in segments:
        start = address - first
        end = start + len(data)
        overlap = min(end, written_end) - start
        if overlap > 0 and image[start:start + overlap] != data[:overlap]:
            raise ValueError('地址 0x{:08X} 存在冲突的数据记录'.format(address))
        image[start:end] = data
        written_end = max(written_end, end)
    return first, image


def save_bin(destination, image, overwrite):
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=str(destination.parent), delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(image)
        if overwrite:
            os.replace(str(temporary), str(destination))
        elif os.name == 'nt':
            # Windows rename refuses to replace an existing destination.
            os.rename(str(temporary), str(destination))
        else:
            os.link(str(temporary), str(destination))
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()


def main():
    parser = argparse.ArgumentParser(description='将 Intel HEX 导出为 BIN')
    parser.add_argument('source', type=Path, help='Intel HEX 源文件')
    parser.add_argument('destination', type=Path, help='BIN 输出路径')
    parser.add_argument('--overwrite', action='store_true', help='替换已有 BIN 文件')
    parser.add_argument('--json', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()

    try:
        if args.source.suffix.lower() != '.hex' or args.destination.suffix.lower() != '.bin':
            raise ValueError('请选择 .hex 源文件和 .bin 输出路径')
        if args.destination.exists() and args.source.samefile(args.destination):
            raise ValueError('输出路径指向源文件')
        companion = version_path(args.destination)
        if not args.overwrite and companion.exists():
            raise FileExistsError('已有同名版本记录，请选择另一个输出文件名')
        base, image = read_hex(args.source)
        version = file_version(args.source)
        metadata = {'version': version, 'sha256': hashlib.sha256(image).hexdigest(),
                    'source': 'hex_mtime'}
        save_bin(args.destination, image, args.overwrite)
        save_bin(companion, (json.dumps(metadata) + '\n').encode('utf-8'), args.overwrite)
    except (OSError, ValueError) as error:
        message = '导出失败：{}'.format(error)
        if args.json:
            print(json.dumps({'event': 'error', 'text': message}))
        else:
            print(message, file=sys.stderr)
        return 1

    message = '已导出 {}，{} 字节，版本 {}，原始数据起始地址 0x{:08X}'.format(
        args.destination, len(image), version, base)
    if args.json:
        print(json.dumps({'event': 'message', 'text': message}))
    else:
        print(message)
    return 0


if __name__ == '__main__':
    sys.exit(main())

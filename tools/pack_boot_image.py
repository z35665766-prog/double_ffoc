"""Package the SRAM-linked binary for the debugger-based first installation."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib
from ota_version import boot_layout, build_version, sram_reset_vector, validate_version, version_path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--version', default=build_version())
    args = parser.parse_args()
    values = boot_layout()
    app_base = values['BOOT_APP_BASE']
    image = args.source.read_bytes()
    try:
        reset = sram_reset_vector(image, values)
        version = validate_version(args.version)
    except ValueError as error:
        parser.error(str(error))
    crc = zlib.crc32(image) & 0xffffffff
    digest = hashlib.sha256(image).digest()
    header = struct.pack('<IIIII32s32s', values['BOOT_IMAGE_MAGIC'], app_base, len(image), crc,
                         values['BOOT_MANIFEST_V2'], version.encode('ascii'), digest)
    args.destination.write_bytes(header + struct.pack('<I', zlib.crc32(header) & 0xffffffff) + image)
    version_path(args.source).write_text(json.dumps({'version': version, 'sha256': digest.hex()}) + '\n',
                                         encoding='utf-8')
    print('SRAM application {} (UTC+08:00): {} bytes, reset 0x{:08X}, CRC32 {:08X}'.format(
        version, len(image), reset, crc))


if __name__ == '__main__':
    main()

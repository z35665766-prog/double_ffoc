"""TCP OTA client for the W5500 framed protocol. Python 3 standard library only."""
import argparse
import hashlib
import json
from pathlib import Path
import socket
import struct
import sys
import time

from net_check import pack, tcp_frame
from ota_version import boot_layout, image_version, sram_reset_vector


INFO, BEGIN, DATA, FINISH, REBOOT, FLAGS, LIST, SELECT, ABORT = range(0x10, 0x19)
DEVICE_INFO = struct.Struct('!32s32sB32s')
MANIFEST = struct.Struct('!32s32sI32s')
OFFSET = struct.Struct('!I')
STATE = struct.Struct('!6B3I')
SLOT = struct.Struct('!BBI32s32s')
SLOT_COUNT = 10
CHUNK_SIZE = 128
BOOT_STATES = ('idle', 'pending', 'confirmed', 'rolled back')
ERRORS = {1: '命令或参数无效', 2: '设备忙或电机输出未关闭', 3: 'Flash 读写失败',
          4: '镜像校验或 SRAM 启动向量检查失败', 5: '没有可写空槽或可淘汰的历史版本',
          6: '包偏移和板端进度不一致', 7: '相同的分钟版本已对应另一份镜像'}


class OtaError(Exception):
    """A device rejected a request or returned an inconsistent reply."""


class Reporter:
    """Emit terminal output or line-delimited JSON for the Windows UI."""

    def __init__(self, json_output):
        self.json_output = json_output

    def message(self, text, error=False):
        if self.json_output:
            print(json.dumps({'event': 'error' if error else 'message', 'text': text}), flush=True)
        else:
            print(text, file=sys.stderr if error else sys.stdout, flush=True)

    def device(self, model, version, state, digest):
        if self.json_output:
            print(json.dumps({'event': 'device', 'model': model, 'version': version,
                              'state': BOOT_STATES[state], 'sha256': digest.hex()}), flush=True)
        else:
            self.message('型号 {}，运行版本 {}，状态 {}，镜像 SHA-256 {}'.format(
                model, version or '未知', BOOT_STATES[state], digest.hex()))

    def progress(self, confirmed, total):
        if self.json_output:
            print(json.dumps({'event': 'progress', 'confirmed': confirmed, 'total': total}), flush=True)
        else:
            print('\r已确认写入 {}/{} 字节 ({:.1%})'.format(confirmed, total, confirmed / total),
                  end='\n' if confirmed == total else '', flush=True)

    def details(self, event, **fields):
        if self.json_output:
            print(json.dumps(dict(event=event, **fields)), flush=True)
        elif event == 'flags':
            self.message('启动阶段 {phase}；运行槽 {active}；上一槽 {previous}；候选槽 {candidate}；'
                         '原因 {reason}；标志 0x{flags:02X}；复位寄存器 0x{reset:08X}；'
                         '写入 {offset}/{total}'.format(**fields))
        else:
            self.message('槽 {slot}：{version}，{size} 字节，标志 0x{flags:02X}'.format(**fields))


def encode_label(label):
    if not 1 <= len(label) <= 31 or any(not ' ' <= char <= '~' for char in label):
        raise OtaError('型号和版本必须是 1～31 个可打印 ASCII 字符')
    return label.encode('ascii')


def decode_label(field):
    label = field.rstrip(b'\0').decode('ascii')
    if label:
        encode_label(label)
    return label


class Client:
    def __init__(self, sock):
        self.sock = sock
        self.sequence = 0

    def request(self, command, payload=b''):
        self.sequence = (self.sequence + 1) & 0xffff
        self.sock.sendall(pack(command, self.sequence, payload))
        try:
            kind, sequence, reply = tcp_frame(self.sock)
        except RuntimeError as error:
            # net_check.exact signals EOF with RuntimeError.
            raise ConnectionError(str(error)) from error
        if sequence != self.sequence:
            raise OtaError('设备应答的序号不匹配')
        if kind == 0xff and reply == b'\x01':
            raise OtaError('板端固件不支持 OTA 命令，请先安装支持 OTA 的板端固件')
        if kind != (command | 0x80) or not reply:
            raise OtaError('设备返回了无效的 OTA 应答')
        if reply[0] != 0:
            raise OtaError('命令 0x{:02X}：{}（状态码 {}）'.format(
                command, ERRORS.get(reply[0], '设备拒绝请求'), reply[0]))
        return reply[1:]

    def info(self):
        model, version, state, digest = DEVICE_INFO.unpack(self.request(INFO))
        if state >= len(BOOT_STATES):
            raise OtaError('设备返回了未知的启动状态')
        return decode_label(model), decode_label(version), state, digest

    def expect_empty(self, command, payload=b''):
        if self.request(command, payload):
            raise OtaError('设备返回了多余的 OTA 应答数据')

    def slot(self, index):
        actual, flags, size, version, digest = SLOT.unpack(self.request(LIST, bytes([index])))
        if actual != index:
            raise OtaError('设备返回了不同的槽编号')
        return flags, size, decode_label(version), digest


def connect(args, timeout=None):
    return socket.create_connection((args.ip, args.port),
                                    args.timeout if timeout is None else timeout)


def check_model(actual, expected):
    if actual != expected:
        raise OtaError('设备型号不匹配，期望 {}，收到 {}'.format(expected, actual))


def send_image(client, manifest, image, digest, report):
    (offset,) = OFFSET.unpack(client.request(BEGIN, manifest))
    total = len(image)
    if offset > total or (offset != total and offset % CHUNK_SIZE):
        raise OtaError('设备返回了无效的续传偏移 {}'.format(offset))
    report.message('从 {}/{} 字节开始上传'.format(offset, total))
    if report.json_output:
        report.progress(offset, total)
    while offset < total:
        chunk = image[offset:offset + CHUNK_SIZE]
        (acknowledged,) = OFFSET.unpack(client.request(DATA, OFFSET.pack(offset) + chunk))
        if acknowledged != offset + len(chunk):
            raise OtaError('设备确认的写入偏移与已发送的数据不一致')
        offset = acknowledged
        report.progress(offset, total)
    # A full history needs a sector-by-sector copy after the integrity check.
    timeout = client.sock.gettimeout()
    client.sock.settimeout(max(timeout or 0, 90.0))
    try:
        client.expect_empty(FINISH, digest)
    finally:
        client.sock.settimeout(timeout)
    report.message('设备已校验完整镜像')


def wait_for_boot(args, digest, report):
    deadline = time.monotonic() + args.boot_timeout
    while time.monotonic() < deadline:
        timeout = min(args.timeout, max(0.001, deadline - time.monotonic()))
        try:
            with connect(args, timeout) as sock:
                model, version, state, active_digest = Client(sock).info()
        except OSError:
            pass
        else:
            check_model(model, args.model)
            if state == 3:
                raise OtaError('板端报告新固件启动失败，已回退')
            if state == 2 and version == args.version and active_digest == digest:
                if report.json_output:
                    report.device(model, version, state, active_digest)
                report.message('升级成功，设备已确认运行 {} ({})'.format(version, model))
                return
        time.sleep(min(0.5, max(0.0, deadline - time.monotonic())))
    raise OtaError('等待设备确认新固件启动超时，请查询设备状态')


def upload(args, report):
    if args.image.suffix.lower() != '.bin':
        raise OtaError('请选择供板端引导程序加载的 .bin 镜像')
    model = encode_label(args.model)
    image = args.image.read_bytes()
    sram_reset_vector(image, boot_layout())
    digest = hashlib.sha256(image).digest()
    args.version = image_version(args.image, digest, args.version)
    version = encode_label(args.version)
    manifest = MANIFEST.pack(model, version, len(image), digest)
    report.message('目标 {}:{}，型号 {}，版本 {}'.format(args.ip, args.port, args.model, args.version))
    report.message('镜像 {}，{} 字节，SHA-256 {}'.format(args.image.name, len(image), digest.hex()))

    for attempt in range(args.retries + 1):
        try:
            with connect(args) as sock:
                client = Client(sock)
                current_model, current_version, state, current_digest = client.info()
                check_model(current_model, args.model)
                if report.json_output:
                    report.device(current_model, current_version, state, current_digest)
                else:
                    report.message('当前版本 {}，状态 {}'.format(current_version or '未知', BOOT_STATES[state]))
                if state == 2 and current_version == args.version and current_digest == digest:
                    report.message('设备已确认运行相同镜像')
                    return
                send_image(client, manifest, image, digest, report)
                try:
                    client.expect_empty(REBOOT, digest)
                except OSError:
                    report.message('重启请求的应答未收到，将查询重启后的设备状态')
        except OSError as error:
            if attempt == args.retries:
                raise
            report.message('TCP 连接中断，尝试续传 {}/{} ({})'.format(
                attempt + 1, args.retries, error))
            time.sleep(0.5)
        else:
            break
    wait_for_boot(args, digest, report)


def list_firmware(args, report):
    with connect(args) as sock:
        client = Client(sock)
        report.device(*client.info())
        phase, active, previous, candidate, reason, flags, reset, offset, total = STATE.unpack(client.request(FLAGS))
        report.details('flags', phase=phase, active=active, previous=previous,
                       candidate=candidate, reason=reason, flags=flags, reset=reset,
                       offset=offset, total=total)
        for index in range(SLOT_COUNT):
            flags, size, version, digest = client.slot(index)
            report.details('slot', slot=index, flags=flags, size=size,
                           version=version or '空闲', sha256=digest.hex())


def rollback(args, report):
    with connect(args) as sock:
        client = Client(sock)
        model, _, _, _ = client.info()
        check_model(model, args.model)
        flags, _, args.version, digest = client.slot(args.slot)
        if not flags & 1 or flags & (2 | 32):
            raise OtaError('该槽为空、已在运行或不支持远程切换')
        report.message('请求试运行槽 {} 的历史版本 {}'.format(args.slot, args.version))
        try:
            client.expect_empty(SELECT, bytes([args.slot]))
        except OSError:
            report.message('切换应答未收到，将查询复位后的运行版本')
    wait_for_boot(args, digest, report)


def main():
    parser = argparse.ArgumentParser(description='W5500 TCP 固件上传工具')
    parser.add_argument('--ip', default='192.168.1.50', help='板端 IP，默认 192.168.1.50')
    parser.add_argument('--port', type=int, default=5001, help='板端 TCP 端口，默认 5001')
    parser.add_argument('--timeout', type=float, default=20.0, help='连接及请求超时，单位秒')
    parser.add_argument('--json', action='store_true', help=argparse.SUPPRESS)
    commands = parser.add_subparsers(dest='command')
    commands.add_parser('info', help='查询设备型号、版本和启动状态')
    commands.add_parser('list', help='查看十个固件槽及 OTA 标志')
    commands.add_parser('abort', help='取消未激活的下载')
    change = commands.add_parser('rollback', help='选择历史槽并等待试运行确认')
    change.add_argument('slot', type=int, choices=range(SLOT_COUNT))
    change.add_argument('--model', default='STM32H750VBT6')
    change.add_argument('--boot-timeout', type=float, default=60.0)
    send = commands.add_parser('upload', help='上传并确认新固件启动')
    send.add_argument('image', type=Path, help='供板端引导程序加载的 .bin 镜像')
    send.add_argument('--model', default='STM32H750VBT6', help='升级目标型号')
    send.add_argument('--version', help='YYYY-MM-DD HH:mm，无构建版本记录时必填')
    send.add_argument('--retries', type=int, default=3, help='断线后最大续传次数')
    send.add_argument('--boot-timeout', type=float, default=60.0, help='等待启动确认的秒数')
    args = parser.parse_args()
    if args.command is None:
        parser.error('请选择 info 或 upload')
    if not 1 <= args.port <= 65535 or not 0 < args.timeout < float('inf'):
        parser.error('端口或请求超时无效')
    if args.command == 'upload' and (
            args.retries < 0 or not 0 < args.boot_timeout < float('inf')):
        parser.error('续传次数或启动超时无效')
    if args.command == 'rollback' and not 0 < args.boot_timeout < float('inf'):
        parser.error('启动超时无效')

    report = Reporter(args.json)
    try:
        if args.command == 'info':
            with connect(args) as sock:
                model, version, state, digest = Client(sock).info()
            report.device(model, version, state, digest)
        elif args.command == 'upload':
            upload(args, report)
        elif args.command == 'list':
            list_firmware(args, report)
        elif args.command == 'rollback':
            rollback(args, report)
        else:
            with connect(args) as sock:
                Client(sock).expect_empty(ABORT)
            report.message('下载已取消，已保存的版本仍在固件槽中')
    except (OtaError, OSError, ValueError, struct.error) as error:
        report.message('OTA 失败：{}'.format(error), error=True)
        return 1
    except KeyboardInterrupt:
        print('\n用户已中断', file=sys.stderr)
        return 130
    return 0


if __name__ == '__main__':
    sys.exit(main())

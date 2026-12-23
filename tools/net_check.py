"""PC smoke test for the W5500 protocol (Python 3, standard library only)."""
import argparse
import socket
import struct
import time

HEADER = struct.Struct('!2sBBHH')


def pack(kind, sequence, payload=b''):
    if len(payload) > 256:
        raise ValueError('payload exceeds 256 bytes')
    return HEADER.pack(b'\xaa\x55', 1, kind, sequence, len(payload)) + payload


def unpack(frame):
    if len(frame) < HEADER.size:
        raise ValueError('short header')
    magic, version, kind, sequence, length = HEADER.unpack(frame[:8])
    if magic != b'\xaa\x55' or version != 1 or length > 256 or len(frame) != 8 + length:
        raise ValueError('invalid frame')
    return kind, sequence, frame[8:]


def exact(sock, count):
    data = b''
    while len(data) < count:
        part = sock.recv(count - len(data))
        if not part:
            raise RuntimeError('TCP connection closed')
        data += part
    return data


def tcp_frame(sock):
    header = exact(sock, 8)
    length = HEADER.unpack(header)[4]
    if length > 256:
        raise ValueError('invalid payload length')
    return unpack(header + exact(sock, length))


def check_tcp(ip, port):
    with socket.create_connection((ip, port), timeout=3) as sock:
        sock.settimeout(3)
        request = pack(1, 10, b'hello W5500')
        sock.sendall(request[:3])
        time.sleep(0.05)
        sock.sendall(request[3:])
        assert tcp_frame(sock) == (0x81, 10, b'hello W5500')
        sock.sendall(pack(1, 11, b'one') + pack(1, 12, b'two'))
        assert tcp_frame(sock) == (0x81, 11, b'one')
        assert tcp_frame(sock) == (0x81, 12, b'two')
        sock.sendall(pack(2, 13))
        kind, sequence, status = tcp_frame(sock)
        assert (kind, sequence, len(status)) == (0x82, 13, 30)
        print('TCP echo, split/combined frames and status passed:', status.hex())


def check_udp(ip, port):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(3)
        sock.connect((ip, port))
        sock.send(pack(1, 20, b'hello UDP'))
        assert unpack(sock.recv(2048)) == (0x81, 20, b'hello UDP')
        sock.send(pack(2, 21))
        kind, sequence, status = unpack(sock.recv(2048))
        assert (kind, sequence, len(status)) == (0x82, 21, 30)
        print('UDP echo and status passed:', status.hex())


def self_test():
    for payload in (b'', b'hello', bytes(range(256))):
        assert unpack(pack(1, 65535, payload)) == (1, 65535, payload)
    for bad in (b'', pack(1, 1)[:-1], b'\x00' * 8, pack(1, 2) + b'bad'):
        try:
            unpack(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('invalid packet accepted')
    print('PC protocol codec self-test passed (no hardware involved)')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--ip', default='192.168.1.50')
    parser.add_argument('--udp-port', type=int, default=5000)
    parser.add_argument('--tcp-port', type=int, default=5001)
    parser.add_argument('--protocol', choices=('udp', 'tcp', 'both'), default='both')
    parser.add_argument('--self-test', action='store_true')
    args = parser.parse_args()
    if args.self_test:
        self_test()
    else:
        if args.protocol in ('udp', 'both'):
            check_udp(args.ip, args.udp_port)
        if args.protocol in ('tcp', 'both'):
            check_tcp(args.ip, args.tcp_port)

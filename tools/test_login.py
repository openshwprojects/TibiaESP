#!/usr/bin/env python3
"""Fake Tibia 7.72 client: performs one login and prints what the server said.

Usage:
    test_login.py [host] [account] [password] [--otserv-key] [--version N]

Defaults: host 192.168.0.213, account 1234, password 1234, CipSoft key,
protocol version 772. Builds the exact packet a real client sends (RSA with
the public key compiled into Tibia.exe), then decrypts the XTEA reply.
"""
import random
import socket
import struct
import sys

E = 65537
N_CIPSOFT = int(
    "142996239624163995200701773828988955507954033454661532174705160829347375827760388829672133862046006741453928458538592179906264509724520840657286865659265687630979195970404721891201847792002125535401292779123937207447574596692788513647179235335529307251350570728407373705564708871762033017096809910315212883967"
)
N_OTSERV = int(
    "109120132967399429278860960508995541528237502902798129123468757937266291492576446330739696001110603907230888610072655818825358503429057592827629436413108566029093628212635953836686562675849720620786279431090218017681061521755056710823876476444260558147179707119674283982419152118103759076030616683978566631413"
)
MASK = 0xFFFFFFFF
DELTA = 0x9E3779B9


def xtea_decrypt(buf, key):
    out = bytearray()
    r_keys = []
    s = (DELTA * 32) & MASK
    for _ in range(32):
        k_hi = (s + key[(s >> 11) & 3]) & MASK
        s = (s - DELTA) & MASK
        k_lo = (s + key[s & 3]) & MASK
        r_keys.append((k_hi, k_lo))
    n_bytes = len(buf) - (len(buf) & 7)
    for v0, v1 in struct.iter_unpack("<II", memoryview(buf)[:n_bytes]):
        for k_hi, k_lo in r_keys:
            v1 = (v1 - (((((v0 << 4) & MASK) ^ (v0 >> 5)) + v0) ^ k_hi)) & MASK
            v0 = (v0 - (((((v1 << 4) & MASK) ^ (v1 >> 5)) + v1) ^ k_lo)) & MASK
        out += struct.pack("<II", v0, v1)
    return bytes(out)


def build_login_packet(account, password, key, modulus, version):
    block = b"\x00" + struct.pack("<4I", *key) + struct.pack("<I", account)
    block += struct.pack("<H", len(password)) + password.encode("latin-1")
    block += bytes(random.randrange(256) for _ in range(128 - len(block)))
    cipher = pow(int.from_bytes(block, "big"), E, modulus).to_bytes(128, "big")
    payload = b"\x01" + struct.pack("<HH", 2, version) + b"\x00" * 12 + cipher
    return struct.pack("<H", len(payload)) + payload


def recv_exact(sock, n):
    data = b""
    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise ConnectionError("server closed the connection after %d of %d bytes" % (len(data), n))
        data += chunk
    return data


def read_string(buf, pos):
    n = struct.unpack_from("<H", buf, pos)[0]
    return buf[pos + 2:pos + 2 + n].decode("latin-1"), pos + 2 + n


def main(argv):
    flags = [a for a in argv[1:] if a.startswith("--")]
    args = [a for a in argv[1:] if not a.startswith("--")]
    version = 772
    if "--version" in argv:
        version = int(argv[argv.index("--version") + 1])
        args = [a for a in args if a != str(version)]
    host = args[0] if len(args) > 0 else "192.168.0.213"
    account = int(args[1]) if len(args) > 1 else 1234
    password = args[2] if len(args) > 2 else "1234"
    modulus = N_OTSERV if "--otserv-key" in flags else N_CIPSOFT

    key = [random.getrandbits(32) for _ in range(4)]
    packet = build_login_packet(account, password, key, modulus, version)

    print("connecting to %s:7171 as account %d (protocol %d)" % (host, account, version))
    with socket.create_connection((host, 7171), timeout=5) as sock:
        sock.sendall(packet)
        (total,) = struct.unpack("<H", recv_exact(sock, 2))
        data = recv_exact(sock, total)

    plain = xtea_decrypt(data, key)
    (inner_len,) = struct.unpack_from("<H", plain, 0)
    body = plain[2:2 + inner_len]
    print("reply: %d bytes on the wire, %d bytes of payload" % (total, inner_len))

    pos = 0
    while pos < len(body):
        opcode = body[pos]
        pos += 1
        if opcode == 0x0A:
            msg, pos = read_string(body, pos)
            print("  login error: %s" % msg)
        elif opcode == 0x14:
            motd, pos = read_string(body, pos)
            number, _, text = motd.partition("\n")
            print("  motd #%s: %s" % (number, text))
        elif opcode == 0x64:
            count = body[pos]
            pos += 1
            print("  character list (%d):" % count)
            for _ in range(count):
                name, pos = read_string(body, pos)
                world, pos = read_string(body, pos)
                ip = ".".join(str(b) for b in body[pos:pos + 4])
                (port,) = struct.unpack_from("<H", body, pos + 4)
                pos += 6
                print("    %-20s %-12s %s:%d" % (name, world, ip, port))
            (premium,) = struct.unpack_from("<H", body, pos)
            pos += 2
            print("  premium days: %d" % premium)
        else:
            print("  unknown opcode 0x%02X, stopping" % opcode)
            break
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

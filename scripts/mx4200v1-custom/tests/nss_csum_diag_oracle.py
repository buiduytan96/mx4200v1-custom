#!/usr/bin/env python3
"""Independent synthetic fixture/oracle for the NSS N2H checksum diagnostic.

Builds Ethernet/IPv4/IPv6/TCP frames from scratch with plain Python byte
arithmetic and RFC 1071 checksums, then emits a C fixture header. No packets
are transmitted; addresses are documentation examples only.
"""
import sys

ETH_HLEN = 14
PORT_SRC = 40000
PORT_DST = 8080
V4_SRC = bytes([198, 51, 100, 10])
V4_DST = bytes([203, 0, 113, 20])
V6_SRC = bytes.fromhex("20010db8000000000000000000000010")
V6_DST = bytes.fromhex("20010db8000000000000000000000020")
PAYLOAD = b"SYNTHETIC-TCP-PAYLOAD-0123456789"


def csum16(data: bytes) -> int:
    if len(data) & 1:
        data = data + b"\x00"
    total = 0
    for i in range(0, len(data), 2):
        total += (data[i] << 8) | data[i + 1]
        total = (total & 0xffff) + (total >> 16)
    return (~total) & 0xffff


def p16(v: int) -> bytes:
    return v.to_bytes(2, "big")


def p32(v: int) -> bytes:
    return v.to_bytes(4, "big")


def eth(payload: bytes, ethertype: int) -> bytes:
    dst = bytes.fromhex("02005e100002")
    src = bytes.fromhex("02005e100001")
    return dst + src + p16(ethertype) + payload


def tcp_segment(payload: bytes, doff: int = 5, check: int = 0) -> bytes:
    opts = b""
    if doff > 5:
        opts = b"\x01" * ((doff - 5) * 4)
    hdr = (p16(PORT_SRC) + p16(PORT_DST) + p32(0x10203040) +
           p32(0x50607080) + bytes([(doff << 4), 0x10]) +
           p16(0x4000) + p16(check) + p16(0))
    return hdr + opts + payload


def tcp_bytes(payload: bytes, family: int, doff: int = 5,
              corrupt: bool = False) -> bytes:
    segment = bytearray(tcp_segment(payload, doff, 0))
    tcp_len = len(segment)
    if family == 4:
        pseudo = V4_SRC + V4_DST + b"\x00\x06" + p16(tcp_len)
    else:
        pseudo = V6_SRC + V6_DST + p32(tcp_len) + b"\x00\x00\x00\x06"
    check = csum16(pseudo + bytes(segment))
    if check == 0:
        check = 0xffff
    segment[16:18] = p16(check)
    if corrupt:
        segment[-1] ^= 0x01
    return bytes(segment)


def ipv4_packet(tcp: bytes, proto: int = 6, ihl: int = 5,
                frag_off: int = 0, bad_version: int = 4,
                tot_delta: int = 0) -> bytes:
    opts = b"\x01" * ((ihl - 5) * 4)
    total_len = ihl * 4 + len(tcp) + tot_delta
    hdr0 = bytes([((bad_version & 0xf) << 4) | ihl, 0]) + p16(total_len) + \
        p16(0x1234) + p16(frag_off) + bytes([64, proto]) + p16(0) + \
        V4_SRC + V4_DST + opts
    chk = csum16(hdr0)
    hdr = hdr0[:10] + p16(chk) + hdr0[12:]
    return hdr + tcp


def ipv6_packet(tcp: bytes, next_header: int = 6, pay_delta: int = 0,
                bad_version: int = 6) -> bytes:
    hdr = bytes([(bad_version << 4), 0, 0, 0]) + \
        p16(len(tcp) + pay_delta) + bytes([next_header, 64]) + V6_SRC + V6_DST
    return hdr + tcp


def frame_v4(tcp: bytes, **kw) -> bytes:
    return eth(ipv4_packet(tcp, **kw), 0x0800)


def frame_v6(tcp: bytes, **kw) -> bytes:
    return eth(ipv6_packet(tcp, **kw), 0x86dd)


def good_tcp4(payload=PAYLOAD, doff=5) -> bytes:
    return tcp_bytes(payload, 4, doff)


def good_tcp6(payload=PAYLOAD, doff=5) -> bytes:
    return tcp_bytes(payload, 6, doff)


def bad_tcp4() -> bytes:
    return tcp_bytes(PAYLOAD, 4, 5, corrupt=True)


def bad_tcp6() -> bytes:
    return tcp_bytes(PAYLOAD, 6, 5, corrupt=True)


def fixtures():
    out = []
    add = out.append
    # Eligible IPv4/IPv6, valid and bad software checksum, verdict set/clear.
    add(("ipv4_good_set", frame_v4(good_tcp4()), 0x0002, "FX_MATCH"))
    add(("ipv4_good_clear", frame_v4(good_tcp4()), 0x0000, "FX_FN"))
    add(("ipv4_bad_set", frame_v4(bad_tcp4()), 0x0002, "FX_FP"))
    add(("ipv4_bad_clear", frame_v4(bad_tcp4()), 0x0001, "FX_MATCH"))
    add(("ipv4_good_unknown_bits", frame_v4(good_tcp4()), 0x4003, "FX_MATCH"))
    add(("ipv4_clear_unknown_bits", frame_v4(good_tcp4()), 0x8004, "FX_FN"))
    add(("ipv6_good_set", frame_v6(good_tcp6()), 0x0002, "FX_MATCH"))
    add(("ipv6_good_clear", frame_v6(good_tcp6()), 0x0000, "FX_FN"))
    add(("ipv6_bad_set", frame_v6(bad_tcp6()), 0x0002, "FX_FP"))
    add(("ipv6_bad_clear", frame_v6(bad_tcp6()), 0x0000, "FX_MATCH"))
    add(("ipv6_good_unknown_bits", frame_v6(good_tcp6()), 0x401A, "FX_MATCH"))
    # TCP options are part of the checksum and allowed.
    add(("ipv4_tcp_options_good_set", frame_v4(good_tcp4(doff=6)), 0x0002, "FX_MATCH"))
    add(("ipv6_tcp_options_bad_set", frame_v6(tcp_bytes(PAYLOAD, 6, 6, corrupt=True)), 0x0003, "FX_FP"))
    # Fail-closed exclusions.
    add(("ipv4_ip_options_set", frame_v4(good_tcp4(), ihl=6), 0x0002, "FX_SKIP_IP_OPTIONS"))
    add(("ipv4_fragment_set", frame_v4(good_tcp4(), frag_off=0x2000), 0x0002, "FX_SKIP_FRAGMENT"))
    add(("ipv4_udp_like", frame_v4(b"\x00" * 12, proto=17), 0x0002, "FX_SKIP_PROTOCOL"))
    add(("ipv4_gre_tunnel", frame_v4(b"\x00" * 12, proto=47), 0x0002, "FX_SKIP_PROTOCOL"))
    add(("ipv4_totlen_mismatch", frame_v4(good_tcp4(), tot_delta=1), 0x0002, "FX_SKIP_LENGTH"))
    add(("ipv4_short", eth(b"\x45" * 10, 0x0800), 0x0002, "FX_SKIP_SHORT"))
    add(("ipv4_short_l4", eth(ipv4_packet(b"")[:20], 0x0800), 0x0002, "FX_SKIP_SHORT"))
    th_short = bytearray(tcp_segment(PAYLOAD, 5, 0))
    th_short[12] = 0x40
    add(("ipv4_tcp_doff_short", frame_v4(bytes(th_short)), 0x0002, "FX_SKIP_SHORT"))
    th_past = bytearray(tcp_segment(PAYLOAD, 5, 0))
    th_past[12] = 0xf0
    add(("ipv4_tcp_doff_past_len", frame_v4(bytes(th_past)), 0x0002, "FX_SKIP_SHORT"))
    add(("ipv6_short", eth(b"\x60" * 20, 0x86dd), 0x0002, "FX_SKIP_SHORT"))
    add(("ipv6_hopopts", frame_v6(good_tcp6(), next_header=0), 0x0002, "FX_SKIP_IP_OPTIONS"))
    add(("ipv6_fragment", frame_v6(good_tcp6(), next_header=44), 0x0002, "FX_SKIP_FRAGMENT"))
    add(("ipv6_payloadlen_mismatch", frame_v6(good_tcp6(), pay_delta=1), 0x0002, "FX_SKIP_LENGTH"))
    add(("ipv6_udp_like", frame_v6(b"\x00" * 12, next_header=17), 0x0002, "FX_SKIP_PROTOCOL"))
    add(("arp_frame", eth(b"\x00" * 28, 0x0806), 0x0002, "FX_SKIP_PROTOCOL"))
    add(("vlan_frame", eth(b"\x00\x01" + ipv4_packet(good_tcp4()), 0x8100), 0x0002, "FX_SKIP_VLAN_TUNNEL"))
    add(("ipv4_bad_version", frame_v4(good_tcp4(), bad_version=6), 0x0002, "FX_SKIP_PROTOCOL"))
    add(("ipv6_bad_version", frame_v6(good_tcp6(), bad_version=4), 0x0002, "FX_SKIP_PROTOCOL"))
    return out


def emit(src_path: str):
    fx = fixtures()
    lines = ["/* generated by nss_csum_diag_oracle.py; synthetic fixtures only */", ""]
    for name, frame, _flags, _expect in fx:
        arr = ",".join(f"0x{b:02x}" for b in frame)
        lines.append(f"static const unsigned char fx_{name}[] = {{ {arr} }};")
    lines.append("")
    lines.append("struct nss_csum_diag_fixture {")
    lines.append("\tconst char *name;")
    lines.append("\tconst unsigned char *frame;")
    lines.append("\tunsigned int len;")
    lines.append("\tunsigned short flags;")
    lines.append("\tint expect;")
    lines.append("};")
    lines.append("static const struct nss_csum_diag_fixture nss_csum_diag_fixtures[] = {")
    for name, _frame, flags, expect in fx:
        lines.append(f'\t{{ "{name}", fx_{name}, sizeof(fx_{name}), 0x{flags:04x}, {expect} }},')
    lines.append("};")
    lines.append(f"#define NSS_CSUM_DIAG_FIXTURE_COUNT {len(fx)}")
    lines.append("")
    with open(src_path, "w", encoding="utf-8", newline="\n") as fh:
        fh.write("\n".join(lines))
    print(f"NSS-CSUM-OBS ORACLE OK: fixtures={len(fx)} synthetic IPv4/IPv6/TCP valid/bad/excluded")


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: nss_csum_diag_oracle.py <out.h>")
    emit(sys.argv[1])


if __name__ == "__main__":
    main()

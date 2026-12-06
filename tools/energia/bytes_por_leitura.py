"""Bytes per reading for each transport (RF16), from a capture made on the PC, standard library only.

Reads a pcapng file (pktmon: `pktmon etl2pcap capture.etl -o capture.pcapng`) or a classic pcap, keeps the
IPv4 packets to or from the node, and groups them by the server port, which identifies the transport:

    1884 mqtt://   8084 ws://   5683 coap://   5684 coaps://

For each transport it prints the packets and bytes in each direction, counted three ways: IP packet
(what the radio carries above the Wi-Fi MAC), TCP/UDP payload, and the share of each per reading when
the number of readings delivered in the capture is given (from the server log).

pktmon records a packet once per component it crosses: identical IP packets seen again within 1 s
are counted once (the IP header, with its ID and checksum, makes copies of one packet identical).

    python tools/energia/bytes_por_leitura.py capture.pcapng [node_ip] [transport=readings ...]
    python tools/energia/bytes_por_leitura.py rf16.pcapng 172.20.10.2 mqtt=5 ws=5 coap=5 coaps=5
"""
import struct
import sys
from collections import defaultdict

PORTS = {1884: "mqtt", 8084: "ws", 5683: "coap", 5684: "coaps"}


def packets(path):
    """Yields (timestamp_s, linktype, frame bytes) from a pcapng or pcap file."""
    data = open(path, "rb").read()
    magic = data[:4]
    if magic in (b"\xd4\xc3\xb2\xa1", b"\x4d\x3c\xb2\xa1"):  # classic pcap, little-endian
        nano = magic == b"\x4d\x3c\xb2\xa1"
        linktype = struct.unpack_from("<I", data, 20)[0]
        off = 24
        while off + 16 <= len(data):
            sec, frac, incl, _ = struct.unpack_from("<IIII", data, off)
            yield sec + frac / (1e9 if nano else 1e6), linktype, data[off + 16:off + 16 + incl]
            off += 16 + incl
        return
    if magic != b"\x0a\x0d\x0d\x0a":
        raise SystemExit("not a pcap/pcapng file")
    off, ifaces = 0, []
    while off + 12 <= len(data):
        btype, blen = struct.unpack_from("<II", data, off)
        if blen < 12:
            break
        body = data[off + 8:off + blen - 4]
        if btype == 0x0A0D0D0A:  # section header: interfaces are numbered again
            ifaces = []
        elif btype == 1:  # interface description
            linktype = struct.unpack_from("<H", body, 0)[0]
            tsres = 1e-6
            o = 8
            while o + 4 <= len(body):
                code, ln = struct.unpack_from("<HH", body, o)
                if code == 0:
                    break
                if code == 9 and ln >= 1:  # if_tsresol
                    v = body[o + 4]
                    tsres = 2.0 ** -(v & 0x7F) if v & 0x80 else 10.0 ** -v
                o += 4 + ((ln + 3) & ~3)
            ifaces.append((linktype, tsres))
        elif btype == 6:  # enhanced packet
            iface, hi, lo, cap, _ = struct.unpack_from("<IIIII", body, 0)
            linktype, tsres = ifaces[iface] if iface < len(ifaces) else (1, 1e-6)
            yield ((hi << 32) | lo) * tsres, linktype, body[20:20 + cap]
        off += blen


def ipv4(linktype, frame):
    """Returns the IPv4 packet inside a frame, or None."""
    if linktype == 101:  # raw IP
        return frame if frame[:1] and frame[0] >> 4 == 4 else None
    if linktype != 1 or len(frame) < 14:  # Ethernet (pktmon shows Wi-Fi as Ethernet)
        return None
    etype, off = struct.unpack_from(">H", frame, 12)[0], 14
    while etype in (0x8100, 0x88A8) and len(frame) >= off + 4:  # VLAN tags
        etype, off = struct.unpack_from(">H", frame, off + 2)[0], off + 4
    return frame[off:] if etype == 0x0800 else None


def main():
    path = sys.argv[1]
    node = sys.argv[2] if len(sys.argv) > 2 and "=" not in sys.argv[2] else "172.20.10.2"
    readings = {a.split("=")[0]: int(a.split("=")[1]) for a in sys.argv[2:] if "=" in a}
    node_b = bytes(int(x) for x in node.split("."))
    stats = defaultdict(lambda: defaultdict(int))
    first, last = {}, {}
    seen = {}
    sizes = defaultdict(lambda: defaultdict(int))
    dups = 0
    for ts, lt, frame in packets(path):
        ip = ipv4(lt, frame)
        if ip is None or len(ip) < 20:
            continue
        ihl = (ip[0] & 0x0F) * 4
        total = struct.unpack_from(">H", ip, 2)[0]
        key = bytes(ip[:total])
        if key in seen and ts - seen[key] < 1.0:
            dups += 1
            continue
        seen[key] = ts
        proto, src, dst = ip[9], ip[12:16], ip[16:20]
        if node_b not in (src, dst) or proto not in (6, 17) or len(ip) < ihl + 4:
            continue
        sport, dport = struct.unpack_from(">HH", ip, ihl)
        up = src == node_b
        transport = PORTS.get(dport if up else sport)
        if transport is None:
            continue
        l4 = ((ip[ihl + 12] >> 4) * 4) if proto == 6 else 8
        payload = max(0, total - ihl - l4)
        d = "up" if up else "down"
        s = stats[transport]
        s[d + "_pkts"] += 1
        s[d + "_ip"] += total
        s[d + "_payload"] += payload
        sizes[transport + " " + d][total] += 1
        first.setdefault(transport, ts)
        last[transport] = ts
    if not stats:
        raise SystemExit(f"no packets to/from {node} on ports {sorted(PORTS)}")
    print(f"capture {path}, node {node}, duplicate copies dropped: {dups}")
    print(f"{'transport':9} {'dir':4} {'pkts':>6} {'IP bytes':>9} {'payload':>8} {'readings':>8} "
          f"{'IP/reading':>10} {'payload/reading':>15}")
    for t in ("mqtt", "ws", "coap", "coaps"):
        if t not in stats:
            continue
        s, n = stats[t], readings.get(t)
        for d in ("up", "down"):
            per_ip = f"{s[d + '_ip'] / n:.0f}" if n else "-"
            per_pl = f"{s[d + '_payload'] / n:.0f}" if n else "-"
            print(f"{t:9} {d:4} {s[d + '_pkts']:>6} {s[d + '_ip']:>9} {s[d + '_payload']:>8} "
                  f"{n if n else '-':>8} {per_ip:>10} {per_pl:>15}")
        print(f"{'':9} span {last[t] - first[t]:.1f} s")
        for d in ("up", "down"):
            h = sizes[t + " " + d]
            print(f"{'':9} {d} IP sizes (B x count): " + ", ".join(f"{k}x{h[k]}" for k in sorted(h)))


if __name__ == "__main__":
    main()

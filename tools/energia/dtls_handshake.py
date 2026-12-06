"""DTLS handshakes of coaps:// in a capture (RF16), standard library only.

For each client port of the node talking to UDP 5684, prints the cipher suites offered in the
ClientHello, the one chosen in the ServerHello, and the packets and IP bytes of the handshake (records
of epoch 0, ChangeCipherSpec and Finished, until the first application data from the node).

    python tools/energia/dtls_handshake.py capture.pcapng
"""
import sys, struct
sys.path.insert(0, __import__("os").path.dirname(__file__))
from bytes_por_leitura import packets, ipv4
NAMES = {0xC038:"TLS_ECDHE_PSK_WITH_AES_256_CBC_SHA384",0x00A8:"TLS_PSK_WITH_AES_128_GCM_SHA256",0x00A9:"TLS_PSK_WITH_AES_256_GCM_SHA384",0x00AE:"TLS_PSK_WITH_AES_128_CBC_SHA256",
 0x00AF:"TLS_PSK_WITH_AES_256_CBC_SHA384",0xC0A4:"TLS_PSK_WITH_AES_128_CCM",0xC0A5:"TLS_PSK_WITH_AES_256_CCM",
 0xC0A8:"TLS_PSK_WITH_AES_128_CCM_8",0xC0A9:"TLS_PSK_WITH_AES_256_CCM_8",0x008C:"TLS_PSK_WITH_AES_128_CBC_SHA",0x008D:"TLS_PSK_WITH_AES_256_CBC_SHA"}
node = bytes([172,20,10,2]); seen = {}; hs = {}
for ts, lt, f in packets(sys.argv[1]):
    ip = ipv4(lt, f)
    if not ip or ip[9] != 17: continue
    tot = struct.unpack_from(">H", ip, 2)[0]; k = bytes(ip[:tot])
    if k in seen and ts - seen[k] < 1: continue
    seen[k] = ts
    ihl = (ip[0]&15)*4; sp, dp = struct.unpack_from(">HH", ip, ihl)
    up = ip[12:16] == node
    if 5684 not in (sp, dp): continue
    cport = sp if up else dp; d = ip[ihl+8:tot]; o = 0
    while o + 13 <= len(d):
        ct, ep = d[o], struct.unpack_from(">H", d, o+3)[0]; ln = struct.unpack_from(">H", d, o+11)[0]
        body = d[o+13:o+13+ln]
        h = hs.setdefault(cport, {"up":0,"down":0,"pk":0,"done":False,"t":ts})
        if ct == 22 and ep == 0 and body[0] in (1,2):
            b = body[12:]
            if body[0] == 1:
                sl = b[34]; p = 35+sl; cl = b[p]; p += 1+cl
                n = struct.unpack_from(">H", b, p)[0]
                h["offer"] = [NAMES.get(x, hex(x)) for x in struct.unpack_from(">%dH" % (n//2), b, p+2)]
            else:
                sl = b[34]; c = struct.unpack_from(">H", b, 35+sl)[0]; h["chosen"] = NAMES.get(c, hex(c))
        if ct == 23 and up and ep > 0: h["done"] = True
        o += 13 + ln
    if not h["done"] and (ct in (20,21,22) or ep == 0):
        h["up" if up else "down"] += tot; h["pk"] += 1
for p, h in hs.items():  # node client port -> handshake
    if "chosen" in h:
        print(f"client port {p}: handshake {h['pk']} packets, IP {h['up']} B up / {h['down']} B down; chosen {h['chosen']}")
        print("   offered:", ", ".join(h.get("offer", [])))

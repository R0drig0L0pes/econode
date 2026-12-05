"""Plain CoAP server for the RF16 transport comparison (coap://, no DTLS).

Answers every POST from the node with 2.04 Changed and logs, per request: PC time (Unix and local),
client address, message type and ID, payload size and the reading's seq. The CoAP ping (empty CON) is
answered with RST by the library, as the firmware expects.

    pip install aiocoap
    python tools/energia/servidor_coap_medicao.py [address] [port] [log_file]

On Windows the library cannot bind to the any-address: give the PC's address on the hotspot
(default 172.20.10.3).

Node URI: coap://<PC address>:5683/econode/1031/telemetry
"""
import asyncio
import json
import sys
import time

import aiocoap
import aiocoap.resource as resource

HOST = sys.argv[1] if len(sys.argv) > 1 else "172.20.10.3"
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 5683
LOG = open(sys.argv[3], "a", encoding="utf-8") if len(sys.argv) > 3 else None


def log(line):
    t = time.time()
    out = f"{t:.3f} {time.strftime('%H:%M:%S', time.localtime(t))} {line}"
    print(out, flush=True)
    if LOG:
        LOG.write(out + "\n")
        LOG.flush()


class Telemetry(resource.Resource):
    async def render_post(self, request):
        seq = "-"
        try:
            seq = json.loads(request.payload.decode()).get("seq", "-")
        except (ValueError, UnicodeDecodeError, AttributeError):
            pass
        log(f"POST from {request.remote.hostinfo} {request.mtype} mid={request.mid} "
            f"payload={len(request.payload)} B seq={seq}")
        return aiocoap.Message(code=aiocoap.CHANGED)


async def main():
    site = resource.Site()
    site.add_resource(["econode", "1031", "telemetry"], Telemetry())
    await aiocoap.Context.create_server_context(site, bind=(HOST, PORT))
    log(f"coap server on UDP {HOST}:{PORT}, resource /econode/1031/telemetry")
    await asyncio.get_running_loop().create_future()


if __name__ == "__main__":
    asyncio.run(main())

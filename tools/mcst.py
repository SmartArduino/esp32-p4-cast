"""The sender's side of the LAN mirror protocol (see main/mirror_proto.h)."""
import json
import socket
import struct

TCP_PORT, UDP_PORT = 7237, 7238
HELLO, HELLO_ACK, CONFIG, KEY, FRAME, REQUEST_KEY, PING, PONG, STOP = range(1, 10)
SHOWN = 0x40


def discover(seconds=2.0, target="255.255.255.255"):
    """Returns what the receivers on the network say about themselves."""
    found = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        s.settimeout(0.4)
        for _ in range(max(1, int(seconds / 0.4))):
            s.sendto(b"MYCAST_DISCOVER_V1", (target, UDP_PORT))
            try:
                while True:
                    data, address = s.recvfrom(2048)
                    answer = json.loads(data)
                    answer["ip"] = answer.get("ip") or address[0]
                    found[answer.get("id") or address[0]] = answer
            except (TimeoutError, ValueError):
                pass
            if found:
                break
    return list(found.values())


class Sender:
    def __init__(self, host, port=TCP_PORT, name="PC", codec="h264", width=400, height=864, fps=30, version=1):
        self.socket = socket.create_connection((host, port), timeout=5)
        self.socket.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        hello = {"ver": version, "clientName": name, "codec": codec, "width": width, "height": height, "fps": fps, "rotation": 0}
        self.send(HELLO, json.dumps(hello, ensure_ascii=False).encode())
        kind, _, payload = self.receive()
        if kind != HELLO_ACK:
            raise ConnectionError("no answer to the greeting")
        self.answer = json.loads(payload)
        if not self.answer.get("accepted"):
            raise ConnectionRefusedError(self.answer.get("reason", "refused"))
        self.socket.settimeout(15)

    def send(self, kind, payload=b"", pts=0):
        self.socket.sendall(struct.pack(">4sBBHIQ", b"MCST", kind, 0, 0, len(payload), pts) + payload)

    def _exactly(self, count):
        data = b""
        while len(data) < count:
            part = self.socket.recv(count - len(data))
            if not part:
                raise ConnectionError("the receiver closed the connection")
            data += part
        return data

    def receive(self):
        magic, kind, _, _, length, pts = struct.unpack(">4sBBHIQ", self._exactly(20))
        if magic != b"MCST":
            raise ConnectionError("not the mirror protocol")
        return kind, pts, self._exactly(length)

    def close(self):
        try:
            self.send(STOP)
        except OSError:
            pass
        self.socket.close()

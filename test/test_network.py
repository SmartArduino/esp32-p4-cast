"""Plays a phone, a PC and a DLNA app against the real server code."""
import asyncio
import os
import queue
import re
import socket
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import cast_screen  # noqa: E402
import mcst  # noqa: E402
from PIL import Image  # noqa: E402

checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"FAILED: {what}")


def own_address():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("192.0.2.1", 9))         # sends nothing, only picks the interface
        return s.getsockname()[0]


class Device:
    def __init__(self, program, ip):
        self.process = subprocess.Popen([program, ip], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.lines = queue.Queue()
        threading.Thread(target=lambda: [self.lines.put(line.rstrip("\n")) for line in self.process.stdout], daemon=True).start()
        self.expect("ready")
        time.sleep(0.3)

    def next(self, timeout=5):
        try:
            return self.lines.get(timeout=timeout)
        except queue.Empty:
            return None

    def expect(self, text, timeout=5):
        line = self.next(timeout)
        check(line is not None and line.startswith(text), f"expected {text!r}, got {line!r}")
        return line

    def quiet(self):
        check(self.lines.empty(), f"unexpected {list(self.lines.queue)}")


def access_units(data):
    """Splits an Annex B file the way a phone's encoder hands it over."""
    starts = [m.start() for m in re.finditer(rb"\x00?\x00\x00\x01", data)] + [len(data)]
    config, units = b"", []
    for a, b in zip(starts, starts[1:]):
        nal = data[a:b]
        kind = nal[nal.index(1) + 1] & 31
        if kind in (7, 8):
            config += nal
        elif kind in (1, 5):
            units.append((kind == 5, nal))
    return config, units


def mirror(device, ip):
    found = mcst.discover(target=ip)
    check(len(found) == 1 and found[0]["name"] == "P4 投屏" and found[0]["port"] == 7237 and found[0]["ip"] == ip, f"discovery {found}")
    check(found[0]["maxW"] == found[0]["maxH"] == 400 and found[0]["codecs"] == "h264", "limits in the discovery answer")

    config, units = access_units((ROOT / "test/fixtures/phone_base.h264").read_bytes())
    check(len(units) == 15 and units[0][0], "sample")
    phone = mcst.Sender(ip, name="小米 15", width=400, height=864)
    check(phone.answer == {"ver": 1, "accepted": True, "maxW": 400, "maxH": 400, "maxFps": 30, "syncDelayMs": 0}, f"answer {phone.answer}")
    device.expect("begin 小米 15 0 400x864@30")
    phone.send(mcst.CONFIG, config)
    device.expect(f"config {len(config)} {zlib.adler32(config):08x}")
    phone.send(mcst.FRAME, units[1][1], 5)              # before any key frame
    device.expect("frame")
    check(phone.receive() == (mcst.REQUEST_KEY, 0, b""), "asks for a key frame")
    for i, (key, unit) in enumerate(units):
        phone.send(mcst.KEY if key else mcst.FRAME, unit, i * 66000)
    for key, unit in units:
        device.expect(f"{'key' if key else 'frame'} {len(unit)} {zlib.adler32(unit):08x}")
    phone.send(0x23, b"from a later version")           # unknown, to be skipped
    phone.send(mcst.PING, pts=123456789)
    check(phone.receive() == (mcst.PONG, 123456789, b""), "ping")
    large = bytes(range(256)) * 4096                    # one megabyte in one picture
    phone.send(mcst.KEY, large)
    device.expect(f"key {len(large)} {zlib.adler32(large):08x}", 10)

    # Connections that are not senders leave the picture alone.
    with socket.create_connection((ip, 7237)) as stray:
        stray.sendall(b"GET / HTTP/1.1\r\nHost: x\r\n\r\n")
        try:
            check(stray.recv(100) == b"", "stray connection is closed")
        except ConnectionResetError:
            pass
    try:
        mcst.Sender(ip, name="old", codec="hevc")
        check(False, "HEVC must be refused")
    except ConnectionRefusedError as e:
        check(str(e) == "codec", "reason")
    try:
        mcst.Sender(ip, name="new", version=2)
        check(False, "version 2 must be refused")
    except ConnectionRefusedError as e:
        check(str(e) == "version", "reason")
    device.quiet()

    # Whoever comes last is shown. The one before is told.
    pc = mcst.Sender(ip, name="PC", codec="mjpeg", width=854, height=480)
    device.expect("end")
    device.expect("begin PC 1 854x480@30")
    check(phone.receive()[0] == mcst.STOP, "the first sender is stopped")
    for i in range(20):
        pc.send(mcst.KEY, b"\xff\xd8" + bytes(1000 + i), i)
        check(pc.receive() == (mcst.SHOWN, i, b""), "picture is acknowledged")
        device.expect(f"key {1002 + i}")
    pc.close()
    device.expect("end")
    # The script for computers, with a made-up screen that changes for a while.
    frames = iter(range(1000))

    def grab():
        return Image.new("RGB", (1920, 1080), (min(next(frames), 30) * 8, 90, 160))

    script = cast_screen.connect(["127.0.0.99", ip], name="script", width=848, height=480, fps=50)
    device.expect("begin script 1 848x480@50")
    shown = cast_screen.run(script, grab, fps=50, quality=75, seconds=3)
    script.close()
    pictures = 0
    while (line := device.next()) != "end":
        check(line.startswith("key "), line)
        pictures += 1
    check(pictures == 31 and shown == 30, f"{pictures} different pictures, {shown} seen back")
    check(cast_screen.size_for(1080, 1920) == (480, 848) and cast_screen.size_for(2560, 1440) == (848, 480), "sizes")

    try:
        mcst.Sender(ip, name="unwanted")
        check(False, "must be refused")
    except ConnectionRefusedError as e:
        check(str(e) == "busy", "reason")
    device.expect("begin unwanted")
    # A phone that loses its network in the middle of a picture.
    lost = mcst.Sender(ip, name="lost")
    device.expect("begin lost")
    lost.socket.sendall(b"MCST\4\0\0\0\0\1\0\0" + bytes(100))
    lost.socket.close()
    device.expect("end")
    device.quiet()


def raw(ip, request):
    with socket.create_connection((ip, 49152), timeout=5) as s:
        s.sendall(request)
        answer = b""
        while part := s.recv(65536):
            answer += part
    return answer.decode()


async def dlna(device, ip):
    from async_upnp_client.aiohttp import AiohttpNotifyServer, AiohttpRequester
    from async_upnp_client.client_factory import UpnpFactory
    from async_upnp_client.profiles.dlna import DmrDevice, TransportState
    from async_upnp_client.search import async_search

    found = []

    async def on_found(headers):
        found.append(headers)

    await async_search(on_found, timeout=2, search_target="urn:schemas-upnp-org:device:MediaRenderer:1", source=(ip, 0))
    mine = [h for h in found if ip in h["LOCATION"]]
    check(len(mine) >= 1, f"SSDP search, got {found}")
    check(mine[0]["LOCATION"] == f"http://{ip}:49152/description.xml", "location")

    requester = AiohttpRequester()
    server = AiohttpNotifyServer(requester, source=(ip, 0))
    await server.async_start_server()
    # Strict checking: every description and answer has to follow the standard.
    upnp = await UpnpFactory(requester, non_strict=False).async_create_device(mine[0]["LOCATION"])
    check(upnp.friendly_name == "P4 投屏" and upnp.udn == "uuid:4d696e69-0000-4000-8000-a1b2c3d4e5f6", "description")
    dmr = DmrDevice(upnp, server.event_handler)
    events = []
    dmr.on_event = lambda service, variables: events.append((service.service_id.split(":")[-1], {v.name: v.value for v in variables}))
    await dmr.async_subscribe_services(auto_resubscribe=False)
    await asyncio.sleep(1)
    check(dmr.transport_state == TransportState.NO_MEDIA_PRESENT and dmr.volume_level == 0.5, f"first events {events}")
    check("http-get:*:audio/mpeg:*" in dmr.sink_protocol_info, "formats")
    for able in ("has_play_media", "has_pause", "has_stop", "has_seek_rel_time", "has_volume_level", "has_volume_mute"):
        check(getattr(dmr, able), able)

    song = f"http://{ip}:8000/m/%E5%A4%9C.mp3?a=1&b=2"
    meta = await dmr.construct_play_media_metadata(song, "夜曲 & <风>", override_mime_type="audio/mpeg",
                                                   override_upnp_class="object.item.audioItem.musicTrack", meta_data={"artist": "某人"})
    await dmr.async_set_transport_uri(song, "夜曲", meta)
    await dmr.async_play()
    line = device.expect("play 1 ")
    check(line == f"play 1 {song} | 夜曲 & <风> | 某人", line)
    await asyncio.sleep(1)
    await dmr.async_update()
    check(dmr.transport_state == TransportState.PLAYING and dmr.current_track_uri == song, "playing")
    check(dmr.media_title == "夜曲 & <风>" and 0 <= dmr.media_position <= 3, f"position {dmr.media_position} {dmr.media_title}")
    await dmr.async_pause()
    device.expect("pause 1")
    await asyncio.sleep(0.8)
    check(dmr.transport_state == TransportState.PAUSED_PLAYBACK, "pause is announced")
    await dmr.async_play()
    device.expect("pause 0")
    from datetime import timedelta
    await dmr.async_seek_rel_time(timedelta(seconds=61))
    device.expect("seek 61000")
    await dmr.async_set_volume_level(0.3)
    device.expect("volume 30")
    await dmr.async_mute_volume(True)
    device.expect("mute 1")
    await asyncio.sleep(0.8)
    check(dmr.volume_level == 0.3 and dmr.is_volume_muted, "volume is announced")
    await dmr.async_stop()
    device.expect("stop")
    photo = f"http://{ip}:8000/IMG_1.JPG"
    await dmr.async_set_transport_uri(photo, "IMG_1")
    await dmr.async_play()
    device.expect(f"play 2 {photo}")
    from async_upnp_client.exceptions import UpnpActionError
    try:
        film = await dmr.construct_play_media_metadata("http://h/f.mp4", "电影", override_mime_type="video/mp4",
                                                       override_upnp_class="object.item.videoItem")
        await dmr.async_set_transport_uri("http://h/f.mp4", "电影", film)
        check(False, "video must be refused")
    except UpnpActionError as e:
        check(e.error_code == 714, f"error {e.error_code}")
    device.expect("refused 电影")
    await dmr.async_unsubscribe_services()
    await server.async_stop_server()

    # Things a well-behaved app does not do.
    base = f"HTTP/1.1\r\nHOST: {ip}:49152\r\n"
    check(raw(ip, f"GET /nothing {base}\r\n".encode()).startswith("HTTP/1.1 404"), "404")
    check(raw(ip, f"POST /AVTransport/control {base}CONTENT-LENGTH: 99999999\r\n\r\n".encode()).startswith("HTTP/1.1 413"), "413")
    answer = raw(ip, f"POST /AVTransport/control {base}SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#Fly\"\r\n\r\n".encode())
    check(answer.startswith("HTTP/1.1 500") and "<errorCode>401</errorCode>" in answer, "unknown action")
    answer = raw(ip, f"SUBSCRIBE /AVTransport/event {base}NT: upnp:event\r\nCALLBACK: <http://192.0.2.77/x>\r\n\r\n".encode())
    check(answer.startswith("HTTP/1.1 412"), "events only go to whoever asked")
    answer = raw(ip, f"SUBSCRIBE /AVTransport/event {base}SID: uuid:nobody\r\n\r\n".encode())
    check(answer.startswith("HTTP/1.1 412"), "unknown subscription")
    body = ('<u:SetAVTransportURI><InstanceID>7</InstanceID></u:SetAVTransportURI>').encode()
    head = f"POST /AVTransport/control {base}SOAPACTION: \"urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI\"\r\n"
    check("<errorCode>718</errorCode>" in raw(ip, head.encode() + f"CONTENT-LENGTH: {len(body)}\r\n\r\n".encode() + body), "instance")
    with socket.create_connection((ip, 49152)) as idle:     # says nothing, the others still get through
        check(raw(ip, f"GET /description.xml {base}\r\n".encode()).startswith("HTTP/1.1 200"), "other clients")
        idle.close()


def main():
    ip = os.environ.get("CAST_IP") or own_address()
    device = Device(sys.argv[1], ip)
    mirror(device, ip)
    print(f"mirror: passed ({checks} checks so far)")
    asyncio.run(dlna(device, ip))
    check(device.process.poll() is None, "still running")
    device.process.stdin.close()
    check(device.process.wait(5) == 0, "clean exit")
    print(f"network: {checks} checks passed")


main()

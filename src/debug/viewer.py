#!/usr/bin/env python3
"""View the Pi 4 debug core's Ethernet framebuffer on a Linux host."""
import argparse
import os
import socket
import struct
import sys
from pathlib import Path

ETHERTYPE = 0x88B5
WIDTH, HEIGHT = 640, 480
CHUNK = 1440
FRAME_BYTES = WIDTH * HEIGHT * 3
HEADER = struct.Struct("!4sIIHHIH")
CHUNKS = FRAME_BYTES // CHUNK


class Frames:
    def __init__(self):
        self.stream = None
        self.sequence = None

    def feed(self, packet):
        start = 14 + HEADER.size
        if len(packet) != start + CHUNK or packet[12:14] != b'\x88\xb5':
            return None
        magic, session, frame, width, height, offset, size = HEADER.unpack_from(packet, 14)
        if (magic, width, height, size) != (b'COS1', WIDTH, HEIGHT, CHUNK):
            return None
        if offset % CHUNK or offset >= FRAME_BYTES:
            return None

        stream = (packet[6:12], session)
        if stream != self.stream:
            self.stream = stream
            self.sequence = None
        if self.sequence != frame:
            if self.sequence is not None and (frame - self.sequence) % (1 << 32) >= (1 << 31):
                return None
            self.sequence = frame
            self.image = bytearray(FRAME_BYTES)
            self.received = set()

        if offset in self.received:
            return None
        self.image[offset:offset + CHUNK] = packet[start:]
        self.received.add(offset)
        if len(self.received) == CHUNKS:
            return bytes(self.image)
        return None


def ethernet(interface):
    with socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(ETHERTYPE)) as sock:
        sock.bind((interface, ETHERTYPE))
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 * FRAME_BYTES)
        sock.settimeout(0.5)
        while True:
            try:
                yield sock.recv(2048)
            except TimeoutError:
                continue


def pcap(stream):
    def read_exact(size):
        data = stream.read(size)
        while len(data) < size:
            chunk = stream.read(size - len(data))
            if not chunk:
                break
            data += chunk
        return data

    header = read_exact(24)
    endian = {b'\xd4\xc3\xb2\xa1': '<', b'\x4d\x3c\xb2\xa1': '<',
              b'\xa1\xb2\xc3\xd4': '>', b'\xa1\xb2\x3c\x4d': '>'}.get(header[:4])
    if len(header) != 24 or endian is None or struct.unpack_from(endian + 'I', header, 20)[0] != 1:
        raise ValueError('Expected Ethernet pcap input')
    while record := read_exact(16):
        if len(record) != 16:
            raise ValueError('Truncated pcap record')
        size = struct.unpack_from(endian + 'I', record, 8)[0]
        if size > 65535:
            raise ValueError('Invalid pcap packet length')
        packet = read_exact(size)
        if len(packet) != size:
            raise ValueError('Truncated pcap packet')
        yield packet


def complete_frames(packets):
    frames = Frames()
    for packet in packets:
        frame = frames.feed(packet)
        if frame is not None:
            yield frame


def stdin_packets():
    # Keep a blocking pipe read in the capture thread from locking buffered
    # stdin as the GUI exits during a reboot or link outage.
    with os.fdopen(os.dup(sys.stdin.fileno()), 'rb', buffering=0) as stream:
        yield from pcap(stream)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--interface', help='direct Ethernet interface (requires CAP_NET_RAW)')
    source.add_argument('--pcap', action='store_true', help='read Ethernet pcap from stdin')
    parser.add_argument('--snapshot', type=Path, help='save one complete frame as PPM and exit')
    parser.add_argument('--serial-port', help='Pico USB tty path (auto-detected by default)')
    args = parser.parse_args()
    packets = ethernet(args.interface) if args.interface else stdin_packets()
    frames = complete_frames(packets)
    try:
        if args.snapshot:
            frame = next(frames, None)
            if frame is None:
                raise ValueError('No complete framebuffer received')
            args.snapshot.write_bytes(f'P6\n{WIDTH} {HEIGHT}\n255\n'.encode() + frame)
        else:
            try:
                from window import show
            except ImportError as error:
                raise OSError('Install python3-gi, python3-gi-cairo, and gir1.2-gtk-3.0 for the debug window') from error
            show(frames, WIDTH, HEIGHT, args.serial_port)
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError) as error:
        print(f'viewer: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())

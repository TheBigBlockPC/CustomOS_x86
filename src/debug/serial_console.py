import argparse
import os
import select
import signal
import sys
import termios
import tty
from contextlib import contextmanager

from pico_serial import PicoSerial

@contextmanager
def raw_terminal(fd):
    settings = termios.tcgetattr(fd)
    try:
        tty.setraw(fd, termios.TCSANOW)
        yield
    finally:
        termios.tcsetattr(fd, termios.TCSANOW, settings)


def session(terminal, serial, reset):
    port = serial.fd
    with raw_terminal(terminal):
        settings = termios.tcgetattr(terminal)
        settings[3] |= termios.ISIG
        settings[6][termios.VINTR] = b'\x03'
        disabled = bytes([os.fpathconf(terminal, 'PC_VDISABLE')])
        settings[6][termios.VQUIT] = settings[6][termios.VSUSP] = disabled
        termios.tcsetattr(terminal, termios.TCSANOW, settings)
        if reset:
            serial.reset()

        pending = bytearray()
        while True:
            capacity = 4096 - len(pending)
            inputs = [terminal, port] if capacity else [port]
            readable, writable, _ = select.select(inputs, [port] if pending else [], [])
            if terminal in readable:
                keys = os.read(terminal, capacity)
                if not keys:
                    return
                pending.extend(keys)
            if port in readable:
                data = os.read(port, 4096)
                if not data:
                    raise OSError('Pico serial port disconnected')
                sys.stdout.buffer.write(data)
                sys.stdout.buffer.flush()
            if port in writable:
                del pending[:os.write(port, pending)]


def interrupted(_signum, _frame):
    raise KeyboardInterrupt


parser = argparse.ArgumentParser(prog='serial.sh', description='Reset the Pi through the Pico and open its UART shell.')
parser.add_argument('port', nargs='?', default=os.environ.get('PICO_PORT'), help='Pico USB tty device')
parser.add_argument('--no-reset', action='store_true', help='open the UART for the first boot without pulsing reset')
args = parser.parse_args()
signal.signal(signal.SIGHUP, interrupted)
signal.signal(signal.SIGTERM, interrupted)
try:
    terminal = os.open('/dev/tty', os.O_RDWR | os.O_NOCTTY)
    try:
        serial = PicoSerial(args.port)
        try:
            print(f'{serial.path} at 115200 baud. Press Ctrl+C to exit.', file=sys.stderr, flush=True)
            session(terminal, serial, reset=not args.no_reset)
        finally:
            serial.close()
    finally:
        os.close(terminal)
except KeyboardInterrupt:
    pass
except OSError as error:
    print(f'serial.sh: {error}', file=sys.stderr)
    sys.exit(1)

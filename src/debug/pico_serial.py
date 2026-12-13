"""Linux USB serial transport for the CustomOS Pico bridge."""
import fcntl
import glob
import os
import termios
import tty

# Linux tty ioctl values from asm-generic/ioctls.h. Python exposes neither.
TIOCSBRK = 0x5427
TIOCCBRK = 0x5428


def bridge_port():
    ports = sorted(glob.glob('/dev/serial/by-id/usb-Raspberry_Pi_CustomOS_Pico_Bridge_*-if00'))
    if len(ports) == 1:
        return ports[0]
    if not ports:
        raise OSError('CustomOS Pico bridge not found. Flash its UF2 or specify the device path.')
    raise OSError('Multiple CustomOS Pico bridges found. Specify the device path.')


class PicoSerial:
    def __init__(self, path=None):
        self.path = path or os.environ.get('PICO_PORT') or bridge_port()
        self.fd = os.open(self.path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.ioctl(self.fd, termios.TIOCEXCL)
            self.original = termios.tcgetattr(self.fd)
            tty.setraw(self.fd, termios.TCSANOW)
            settings = termios.tcgetattr(self.fd)
            settings[2] &= ~(termios.CRTSCTS | termios.CSTOPB | termios.HUPCL)
            settings[2] |= termios.CLOCAL | termios.CREAD
            settings[4] = settings[5] = termios.B115200
            termios.tcsetattr(self.fd, termios.TCSANOW, settings)
        except BaseException:
            self.close()
            raise

    def reset(self):
        termios.tcflush(self.fd, termios.TCIOFLUSH)
        # The Pico converts the start of USB CDC BREAK into a fixed pulse.
        fcntl.ioctl(self.fd, TIOCSBRK)
        fcntl.ioctl(self.fd, TIOCCBRK)

    def close(self):
        try:
            if hasattr(self, 'original'):
                termios.tcsetattr(self.fd, termios.TCSANOW, self.original)
        except OSError:
            pass  # The device may already have disconnected.
        finally:
            os.close(self.fd)

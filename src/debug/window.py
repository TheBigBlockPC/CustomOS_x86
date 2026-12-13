"""GTK framebuffer and Pico serial window."""
import codecs
import os
import threading

import gi
gi.require_foreign('cairo')
import cairo
gi.require_version('Gtk', '3.0')
gi.require_version('Gdk', '3.0')
gi.require_version('GdkPixbuf', '2.0')
from gi.repository import Gdk, GdkPixbuf, GLib, Gtk, Pango

from pico_serial import PicoSerial


class DebugWindow(Gtk.Window):
    def __init__(self, frames, width, height, port):
        super().__init__(title='CustomOS Pi Debug')
        self.set_default_size(width + 24, height + 235)
        self.size = width, height
        self.port = port
        self.serial = None
        self.pending = bytearray()
        self.decoder = codecs.getincrementaldecoder('utf-8')(errors='replace')
        self.lock = threading.Lock()
        self.latest = None
        self.capture_error = None

        layout = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, margin=12)
        self.add(layout)
        toolbar = Gtk.Box(spacing=8)
        layout.pack_start(toolbar, False, False, 0)
        self.reset = Gtk.Button(label='Reset Pi')
        self.reset.connect('clicked', self.reset_pi)
        toolbar.pack_start(self.reset, False, False, 0)
        connect = Gtk.Button(label='Connect Serial')
        connect.connect('clicked', self.connect_serial)
        toolbar.pack_start(connect, False, False, 0)
        self.status = Gtk.Label(xalign=0)
        self.status.set_ellipsize(Pango.EllipsizeMode.END)
        toolbar.pack_start(self.status, True, True, 0)

        self.pixbuf = None
        self.image = Gtk.DrawingArea()
        self.image.set_size_request(160, 120)
        self.image.connect('draw', self.draw_frame)
        layout.pack_start(self.image, True, True, 0)
        self.video_status = Gtk.Label(label='Waiting for Ethernet framebuffer', xalign=0)
        layout.pack_start(self.video_status, False, False, 0)
        self.log = Gtk.TextView(editable=False, cursor_visible=False, monospace=True)
        self.log.set_wrap_mode(Gtk.WrapMode.CHAR)
        scroll = Gtk.ScrolledWindow(min_content_height=140)
        scroll.add(self.log)
        layout.pack_start(scroll, False, True, 0)
        self.connect('key-press-event', self.key_pressed)
        self.connect('destroy', self.shutdown)
        self.connect_serial()
        self.show_all()
        self.log.grab_focus()
        GLib.timeout_add(16, self.update)
        threading.Thread(target=self.receive, args=(frames,), daemon=True).start()

    def draw_frame(self, area, context):
        available_width = area.get_allocated_width()
        available_height = area.get_allocated_height()
        context.set_source_rgb(0, 0, 0)
        context.paint()
        if self.pixbuf is None:
            return
        width, height = self.size
        scale = min(available_width / width, available_height / height)
        context.translate((available_width - width * scale) / 2,
                          (available_height - height * scale) / 2)
        context.scale(scale, scale)
        Gdk.cairo_set_source_pixbuf(context, self.pixbuf, 0, 0)
        context.get_source().set_filter(cairo.FILTER_NEAREST)
        context.rectangle(0, 0, width, height)
        context.fill()

    def receive(self, frames):
        try:
            for frame in frames:
                with self.lock:
                    self.latest = frame
        except (OSError, ValueError) as error:
            self.capture_error = f'Ethernet capture: {error}'
        else:
            self.capture_error = 'Ethernet capture ended'

    def set_disconnected(self, message):
        if self.serial is not None:
            self.serial.close()
            self.serial = None
        self.pending.clear()
        self.reset.set_sensitive(False)
        self.status.set_text(message)

    def connect_serial(self, _button=None):
        if self.serial is None:
            try:
                self.serial = PicoSerial(self.port)
            except OSError as error:
                self.set_disconnected(f'Serial: {error}')
                return
        self.decoder.reset()
        self.reset.set_sensitive(True)
        self.status.set_text('Pico connected at 115200 baud')
        self.log.grab_focus()

    def reset_pi(self, _button):
        if self.serial is None:
            return
        try:
            self.pending.clear()
            self.serial.reset()
            self.status.set_text('Reset requested through the Pico')
            self.log.grab_focus()
        except OSError as error:
            self.set_disconnected(f'Serial reset: {error}')

    def key_pressed(self, _window, event):
        if self.serial is None:
            return False
        key = event.keyval
        name = Gdk.keyval_name(key)
        special = {
            'Return': b'\r', 'KP_Enter': b'\r', 'BackSpace': b'\x7f',
            'Escape': b'\x1b', 'Tab': b'\t', 'Delete': b'\x1b[3~',
            'Up': b'\x1b[A', 'Down': b'\x1b[B', 'Right': b'\x1b[C', 'Left': b'\x1b[D',
            'Home': b'\x1b[H', 'End': b'\x1b[F',
        }
        codepoint = Gdk.keyval_to_unicode(key)
        if event.state & Gdk.ModifierType.CONTROL_MASK and 64 <= codepoint <= 127:
            data = bytes([codepoint & 31])
        elif name in special:
            if name in ('Return', 'KP_Enter') and isinstance(self.get_focus(), Gtk.Button):
                return False
            data = special[name]
        elif codepoint and chr(codepoint).isprintable() and not (
            event.state & (Gdk.ModifierType.CONTROL_MASK | Gdk.ModifierType.MOD1_MASK)
        ):
            data = chr(codepoint).encode()
        else:
            return False
        if len(self.pending) + len(data) <= 4096:
            self.pending.extend(data)
        return True

    def update(self):
        with self.lock:
            frame, self.latest = self.latest, None
        if frame is not None:
            width, height = self.size
            self.pixbuf = GdkPixbuf.Pixbuf.new_from_bytes(
                GLib.Bytes.new(frame), GdkPixbuf.Colorspace.RGB, False,
                8, width, height, width * 3)
            self.image.queue_draw()
            self.video_status.set_text('Live framebuffer')
        if self.capture_error:
            self.video_status.set_text(self.capture_error)

        if self.serial is not None:
            try:
                if self.pending:
                    try:
                        del self.pending[:os.write(self.serial.fd, self.pending)]
                    except BlockingIOError:
                        pass
                try:
                    data = os.read(self.serial.fd, 8192)
                except BlockingIOError:
                    return True
                if not data:
                    self.set_disconnected('Pico disconnected')
                    return True
                buffer = self.log.get_buffer()
                buffer.insert(buffer.get_end_iter(), self.decoder.decode(data).replace('\r', ''))
                excess = buffer.get_char_count() - 65536
                if excess > 0:
                    buffer.delete(buffer.get_start_iter(), buffer.get_iter_at_offset(excess))
                self.log.scroll_to_iter(buffer.get_end_iter(), 0, False, 0, 0)
            except OSError as error:
                self.set_disconnected(f'Serial: {error}')
        return True

    def shutdown(self, _window):
        self.set_disconnected('')
        Gtk.main_quit()


def show(frames, width, height, port):
    if not Gtk.init_check()[0]:
        raise OSError('GTK could not open the desktop display')
    DebugWindow(frames, width, height, port)
    Gtk.main()

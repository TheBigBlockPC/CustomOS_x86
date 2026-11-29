"""Compare the demo's QEMU scanout to the packaged RGB888 source."""
import time


def wait_for_pixels(capture, screenshot, raw, dimensions, timeout):
    rgb = raw.read_bytes()
    values = dict(line.split()[1:] for line in dimensions.read_text().splitlines())
    source_width = int(values['PIXELS_WIDTH'])
    source_height = int(values['PIXELS_HEIGHT'])
    assert len(rgb) == source_width * source_height * 3

    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        capture(str(screenshot))
        magic, resolution, levels, scanout = screenshot.read_bytes().split(b'\n', 3)
        assert magic == b'P6' and levels == b'255'
        screen_width, screen_height = map(int, resolution.split())
        width, height = screen_width, screen_height
        if width * source_height > height * source_width:
            width = height * source_width // source_height
        else:
            height = width * source_height // source_width
        left, top = (screen_width - width) // 2, (screen_height - height) // 2

        matches = 0
        samples = []
        for column, row in ((1, 1), (4, 1), (7, 1), (2, 3), (6, 4), (1, 7), (4, 7), (7, 7)):
            x, y = width * column // 8, height * row // 8
            source_x, source_y = x * source_width // width, y * source_height // height
            source = (source_y * source_width + source_x) * 3
            target = ((top + y) * screen_width + left + x) * 3
            observed, expected = scanout[target:target + 3], rgb[source:source + 3]
            matches += observed == expected
            samples.append((left + x, top + y, observed.hex(), expected.hex()))
        # One sample may be covered by the blinking shell cursor.
        if matches >= 7:
            return
        time.sleep(0.1)
    raise AssertionError(f'RGB scanout differs from {raw.name} at {screen_width}x{screen_height}: {samples}')

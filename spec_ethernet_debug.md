add a ethernet debug interface in the debug core

do **NOT** add a ethernet driver to the main OS.

split off the debug code into a seperate folder /src/debug

the debug core should forward the framebuffer over ethernet to the host system.

there should be a app on host to watch the debug output

use a custom ethertype for the debug interface.

the FB should match the one from the pi
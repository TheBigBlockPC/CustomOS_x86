#!/usr/bin/env bash
set -euo pipefail

if [[ ${1:-} == --help || ${1:-} == -h ]]; then
  echo 'Usage: sudo ./host_kernel.sh <direct-Ethernet-interface>'
  echo 'Set 192.168.77.1/24 on the interface. The server follows address changes as the link comes up.'
  echo 'See docs/raspberry-pi.md for setup. Run ./build_rpi.sh to publish updates.'
  exit 0
fi
if (( $# != 1 )); then
  echo 'Usage: sudo ./host_kernel.sh <direct-Ethernet-interface>' >&2
  exit 2
fi

interface=$1
address=192.168.77.1
boot="$(cd -- "$(dirname -- "$0")" && pwd)/build/rpi/boot"
for tool in ip dnsmasq; do
  command -v "$tool" >/dev/null || { echo "Missing host tool: $tool" >&2; exit 1; }
done
ip link show dev "$interface" >/dev/null
for file in kernel8.img config.txt start4.elf fixup4.dat bcm2711-rpi-4-b.dtb overlays/disable-bt.dtbo; do
  [[ -s $boot/$file ]] || { echo "Missing $boot/$file. Run ./build_rpi.sh first." >&2; exit 1; }
done
if (( EUID != 0 )); then
  echo 'Run with sudo so dnsmasq can bind DHCP and TFTP ports.' >&2
  exit 1
fi
if ! ip -o -4 addr show dev "$interface" | awk -v prefix="$address/24" '$4 == prefix { found = 1 } END { exit !found }'; then
  echo "$interface has no $address/24 yet. DHCP and TFTP wait for the static address (see docs/raspberry-pi.md)." >&2
fi
if [[ $(cat "/sys/class/net/$interface/carrier" 2>/dev/null || true) != 1 ]]; then
  echo "$interface has no Ethernet carrier. Check the Pi's built-in Ethernet jack, cable, and power." >&2
fi

# Use the checkout owner's access when launched via sudo. The TFTP root may
# be below a home directory that dnsmasq's default nobody user cannot traverse.
tftp_user=${SUDO_USER:-$(stat -c %U -- "$boot")}
if [[ $tftp_user == root ]]; then tftp_user=nobody; fi
echo "Starting DHCP and TFTP for $boot on $interface ($address). Rebuilds are picked up automatically."
exec dnsmasq --conf-file=/dev/null --keep-in-foreground --port=0 \
  --user="$tftp_user" --pid-file= --leasefile-ro \
  --interface="$interface" --except-interface=lo --bind-dynamic \
  --dhcp-range=192.168.77.2,192.168.77.20,255.255.255.0,12h \
  --dhcp-option=option:router --dhcp-option=option:dns-server \
  --dhcp-boot="start4.elf,,$address" '--pxe-service=0,Raspberry Pi Boot' \
  --enable-tftp="$interface" --tftp-root="$boot" --log-dhcp

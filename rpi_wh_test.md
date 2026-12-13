a raspberry pi pico is connected to this computer, wirte some wirmware to make it a UART with a reset request signal:

Pico GPIO	Pi 4 physical pin	Function
GP0 (TX)	Pin 10 (GPIO15)	Send UART commands
GP1 (RX)	Pin 8 (GPIO14)	Receive kernel logs
GP2	Pin 11 (GPIO17)	Request hardware reset
GND	Pin 6 (GND)	Common ground

create scripts to host the kernel image using ethernet which is directly attached.

create a script that i can reset the pi using the hardware reset request and immediately get into a serial session that i can exit with crtl + c.

the kernel will ramin single core and stay on core 0 but core 3 gets a bit of RAM reserved and listons for the reset signal.

there scripts should be:
*   host_kernel.sh (hosts the current kernel image and can remain in the background and will always host the newest image)
*   serial.sh (resets the pi and opens a serial shell)

write the pi pico firmware for that and modify and build the raspberry pi version of the OS
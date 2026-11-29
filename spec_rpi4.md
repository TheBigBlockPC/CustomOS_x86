port this OS to raspberry pi 4,

add a .sh script to buiuld the image for the pi4, update the drivers for the pi and add the ARM aassembly. the normal build scripts should still build the x86 version while the raspberry pi build scripts build the version for the pi, use flags to mark the raspberry pi code. write a fitting mootloader. the system **MUST** ehave identical and contain all the features and architectual choices just with the ARM equialent and consider the way the raspberry pi does cacheing because unlike x86 caches need to be enabled.

try to keep the code that isn't platform dependent mostly as is but that'S mistly things like the console renderer, filesystem and ELF loader.

make the performance good and add a driver for the SD card that hooks into the block storage system
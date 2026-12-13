for ONLY the raspberry pi platform create a I2C lcd driver and a I2C driver to go alongside it but no mount needed for it:
the mount is:
/dev/lcd/text (the byte offset says where the text ends up and the length is the transferred length)
/dev/lcd/cgram (the byte offset is the location in cgram but it behaves like a file)

remember how those LCDs do the row ordering, the fs endopoint souldn't need to mess with that for those 20x4 LCDs

create a user space demo to show off the custom characters and text positioning 
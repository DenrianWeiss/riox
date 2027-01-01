# riox(1)

Remote window manager for Windows, Linux and macOS, name is inspired by plan9's rio window manager.

## SYNOPSIS

`riox` is a program that allows accessing remote window on your another computer, and sharing notifications, sound and pasteboard. It sends window content via openh264 or pyrowave.

### USAGE

You need to start `riox` on both of your sharing source/sink device, and start the pairing process, during which a 6-digit pin is shown, and you should verify the pins are matched before sharing. You can control which device can sync notification, act as source/sink device for windows, or which window does not shown in other device.

### SECURITY

Although `riox` encrypts its traffic sent via `srvx`, it assumes the sink device is trusted, like any other remote desktop app does.

## SEE ALSO

[srvx](https://github.com/DenrianWeiss/srvx) is the underlying transport layer for this project.


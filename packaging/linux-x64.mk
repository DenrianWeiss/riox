# Native Qt and wayland-scanner already generated the architecture-neutral sources.
modules := gio-unix-2.0 xcomposite xtst x11 libportal libpipewire-0.3 gstreamer-app-1.0 gstreamer-video-1.0 opus flac libpulse-simple xkbcommon pixman-1 wayland-server wayland-client libzstd openh264
qt := Qt6Widgets Qt6Network Qt6Concurrent
flags := --sysroot=$(TOOLS) -O3 -DNDEBUG -fPIC -pthread -I../srvx/include -I../riox/media -I../riox/src -I../virtual -I$(SYS)/usr/include/wlroots-0.19 -I$(SYS)/usr/include/x86_64-linux-gnu $(shell pkg-config --cflags $(modules)) -I$(SYS)/usr/include
libs := -Wl,-rpath-link,$(lib):$(lib)/pulseaudio:$(lib)/libproxy -Wl,--as-needed $(shell pkg-config --libs $(modules))
core := core.o gst_decode.o codecs.o h264.o session.o side.o clipboard.o audio.o sync_linux.o srvxc.o
VPATH := ../riox/src:../riox/media:../srvx/client:../virtual/.qt/rcc
all: Riox riox-portal.so riox-virtual.so rioxd riox-clipboard riox-icons
%.o: %.cpp
	$(CXX) $(flags) -std=c++17 -c $< -o $@
%.o: %.c
	$(CC) $(flags) -c $< -o $@
daemonlinux.o: ../riox/media/linux.cpp
gui.o: ../riox/apps/linux.cpp
clip.o: ../riox/apps/clipboard.cpp
icons.o: ../riox/apps/linux_icons.cpp
daemonlinux.o gui.o clip.o icons.o:
	$(CXX) $(flags) -std=c++17 -c $< -o $@
virt.o: ../riox/media/virtual.c
	$(CC) $(flags) -c $< -o $@
virt.o virtual.o daemonlinux.o main.o gui.o: flags+=-DRIOX_VIRTUAL
gui.o qrc_riox_icon.o clip.o icons.o: flags+=$(shell pkg-config --cflags $(qt))
libcore.a: $(core)
	x86_64-linux-gnu-ar rcs $@ $^
notice.o: ../riox/apps/notifications/sync.cpp
	$(CXX) $(flags) -std=c++17 -c $< -o $@
Riox: notice.o gui.o qrc_riox_icon.o libcore.a
riox-clipboard: clip.o libcore.a
riox-icons: icons.o
Riox riox-clipboard riox-icons: libs+=$(shell pkg-config --libs $(qt))
portal.o: flags+=-DRIOX_KDE_CAPTURE
plasma-window-management-protocol.o: ../virtual/plasma-window-management-protocol.c
zkde-screencast-unstable-v1-protocol.o: ../virtual/zkde-screencast-unstable-v1-protocol.c
plasma-window-management-protocol.o zkde-screencast-unstable-v1-protocol.o:
	$(CC) $(flags) -c $< -o $@
rioxd: main.o appdirs.o linux.o daemonlinux.o libcore.a
rioxd: libs+=-rdynamic -ldl
riox-portal.so: portal.o gnome_capture.o kde_capture.o plasma-window-management-protocol.o zkde-screencast-unstable-v1-protocol.o
riox-virtual.so: virt.o virtual.o
riox-virtual.so: libs+=-lwlroots-0.19 -Wl,--disable-new-dtags,-rpath,'$$ORIGIN/../lib'
riox-virtual.so riox-portal.so: libs+=-shared
Riox riox-clipboard rioxd riox-icons riox-virtual.so riox-portal.so:
	$(CXX) --sysroot=$(TOOLS) -pthread $^ $(libs) -o $@

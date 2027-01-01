//go:build windows

// Run as a logged-in user. This test only publishes its own synthetic target.
package main

import (
	"context"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"syscall"
	"time"
	"unsafe"
)

func must(err error) {
	if err != nil {
		panic(err)
	}
}
func main() {
	root, err := filepath.Abs(os.Args[1])
	must(err)
	tmp, err := os.MkdirTemp("", "riox-test-")
	must(err)
	defer os.RemoveAll(tmp)
	binaries := []string{"riox/build-win/Riox.exe", "riox/build-win/riox_target.exe", "riox/build-win/codec_test.exe", "riox/build-win/audio_test.exe", "riox/build-win/media_probe.exe", "riox/build-win/rioxd.exe", "srvx/build/win64/srvxctl.exe", "srvx/build/srvxd-arm64.exe"}
	if len(os.Args) == 5 {
		binaries = []string{"riox/build-win/real_test.exe", "srvx/build/win64/srvxctl.exe", "srvx/build/srvxd-arm64.exe"}
	}
	for _, f := range binaries {
		src, e := os.Open(filepath.Join(root, f))
		must(e)
		dst, e := os.Create(filepath.Join(tmp, filepath.Base(f)))
		must(e)
		_, e = io.Copy(dst, src)
		must(e)
		must(dst.Close())
		src.Close()
	}
	ctx, cancel := context.WithTimeout(context.Background(), 105*time.Second)
	defer cancel()
	var running []*exec.Cmd
	defer func() {
		for i := len(running) - 1; i >= 0; i-- {
			p := running[i]
			err := p.Process.Kill()
			p.Wait()
			if err != nil {
				fmt.Printf("%s exited %#x\n", filepath.Base(p.Path), uint32(p.ProcessState.ExitCode()))
			}
		}
	}()
	proc := func(name string, args ...string) *exec.Cmd {
		cmd := exec.CommandContext(ctx, filepath.Join(tmp, name+".exe"), args...)
		cmd.Dir = tmp
		cmd.Stderr = os.Stderr
		cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: name != "riox_target" && name != "Riox"}
		return cmd
	}
	start := func(name string, args ...string) {
		cmd := proc(name, args...)
		cmd.Stdout = os.Stdout
		must(cmd.Start())
		running = append(running, cmd)
	}
	call := func(name string, args ...string) string {
		out, err := proc(name, args...).Output()
		fmt.Print(string(out))
		must(err)
		return strings.TrimSpace(string(out))
	}
	os.Setenv("RIOX_DEBUG", "1")
	if len(os.Args) != 5 {
		call("codec_test")
		call("audio_test")
	}
	pipe := `\\.\pipe\` + filepath.Base(tmp)
	must(os.WriteFile(filepath.Join(tmp, "empty.toml"), nil, 0600))
	if len(os.Args) >= 3 {
		dir := filepath.Join(root, "riox", "build-win", os.Args[2])
		conn, e := net.Dial("udp4", "10.211.55.2:9000")
		must(e)
		ip := conn.LocalAddr().(*net.UDPAddr).IP.String()
		conn.Close()
		if !strings.HasPrefix(ip, "10.211.55.") {
			panic("unexpected subnet")
		}
		port := fmt.Sprint(40000 + time.Now().UnixNano()%8000)
		must(os.WriteFile(filepath.Join(dir, "listener"), []byte(filepath.Base(tmp)+" "+port+"\n"), 0600))
		for i := 0; i < 100; i++ {
			if _, e := os.Stat(filepath.Join(dir, "launch")); e == nil {
				break
			}
			time.Sleep(200 * time.Millisecond)
		}
		start("srvxd-arm64", "--config", "empty.toml", "--data-dir", "A", "--endpoint", pipe+"A", "--name", "Windows", "--no-discovery", "--allow-multiple", "--listen", ip+":"+port)
		os.Setenv("SRVX_ENDPOINT", pipe+"A")
		time.Sleep(time.Second)
		inv, e := os.ReadFile(filepath.Join(dir, "invite"))
		must(e)
		call("srvxctl", "join", strings.TrimSpace(string(inv)))
		var remote, id string
		for _, line := range strings.Split(call("srvxctl", "devices"), "\n") {
			parts := strings.Fields(line)
			if len(parts) < 4 {
				continue
			}
			if parts[3] == "self" {
				id = parts[0]
			} else {
				remote = parts[0]
			}
		}
		if len(id) != 64 || len(remote) != 64 {
			panic("pairing failed")
		}
		must(os.WriteFile(filepath.Join(dir, "peer"), []byte(id), 0600))
		for i := 0; i < 100; i++ {
			if _, e := os.Stat(filepath.Join(dir, "ready")); e == nil {
				break
			}
			time.Sleep(200 * time.Millisecond)
		}
		if len(os.Args) == 5 {
			label := os.Args[3]
			os.Setenv("TMP", tmp)
			os.Setenv("TEMP", tmp)
			if os.Args[4] == "view" {
				call("real_test", "view", remote, label, tmp)
				return
			}
			html, e := os.ReadFile(filepath.Join(root, "riox", "tests", "real.html"))
			must(e)
			page := filepath.Join(tmp, "window.html")
			must(os.WriteFile(page, []byte(strings.ReplaceAll(string(html), "LABEL", label)), 0600))
			edge := exec.CommandContext(ctx, "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", "--no-first-run", "--no-default-browser-check", "--disable-background-networking", "--disable-sync", "--user-data-dir="+filepath.Join(tmp, "profile"), "--window-size=840,590", "--new-window", "file:///"+filepath.ToSlash(page))
			must(edge.Start())
			running = append(running, edge)
			start("real_test", "host", remote, label, tmp)
			for i := 0; i < 350; i++ {
				if _, err := os.Stat(filepath.Join(dir, "done")); err == nil {
					return
				}
				time.Sleep(200 * time.Millisecond)
			}
			panic("real test timeout")
		}
		if _, err := os.Stat(filepath.Join(dir, "virtual-viewer")); err == nil {
			if _, e := os.Stat(filepath.Join(dir, "audio")); e == nil {
				call("media_probe", remote, "audio")
			}
			call("media_probe", remote, "full")
			call("media_probe", remote)
			return
		}
		if _, err := os.Stat(filepath.Join(dir, "source-only")); err != nil {
			call("media_probe", remote)
		}
		start("riox_target")
		time.Sleep(time.Second)
		start("rioxd", "share", "--trust", remote, "--publish", filepath.Join(tmp, "riox_target.exe"), "--codec", "h264")
		time.Sleep(time.Second)
		must(os.WriteFile(filepath.Join(dir, "source"), []byte(id), 0600))
		for i := 0; i < 120; i++ {
			if _, e := os.Stat(filepath.Join(dir, "done")); e == nil {
				return
			}
			time.Sleep(200 * time.Millisecond)
		}
		panic("guest timeout")
	}
	for _, n := range []string{"A", "B"} {
		start("srvxd-arm64", "--config", "empty.toml", "--data-dir", n, "--endpoint", pipe+n, "--name", n, "--no-discovery", "--allow-multiple", "--listen", "127.0.0.1:0")
	}
	time.Sleep(time.Second)
	os.Setenv("SRVX_ENDPOINT", pipe+"A")
	a := strings.Split(call("srvxctl", "init"), "\t")[1]
	inv, err := proc("srvxctl", "invite").Output()
	must(err)
	os.Setenv("SRVX_ENDPOINT", pipe+"B")
	call("srvxctl", "join", strings.TrimSpace(string(inv)))
	var b string
	for _, line := range strings.Split(call("srvxctl", "devices"), "\n") {
		if strings.HasSuffix(strings.TrimSpace(line), "self") {
			b = strings.Split(line, "\t")[0]
		}
	}
	if b == "" {
		panic("no device")
	}
	app := filepath.Join(tmp, "riox_target.exe")
	appdir := filepath.Join(tmp, "Apps")
	must(os.Mkdir(appdir, 0700))
	must(os.Link(filepath.Join(tmp, "codec_test.exe"), filepath.Join(appdir, "Test.exe")))
	must(os.WriteFile(filepath.Join(appdir, "ignored.txt"), nil, 0600))
	start("rioxd", "serve", "--trust", a, "--app-dir", appdir)
	time.Sleep(time.Second)
	os.Setenv("SRVX_ENDPOINT", pipe+"A")
	folder := strings.Split(call("rioxd", "browse", b), "\t")[0]
	files := strings.Split(call("rioxd", "browse", b, folder), "\t")
	if len(files) != 2 || files[1] != "Test.exe" {
		panic("browser entries")
	}
	call("rioxd", "open-entry", b, files[0])
	fmt.Println("Windows browser OK")
	os.Setenv("SRVX_ENDPOINT", pipe+"B")
	start("riox_target")
	time.Sleep(1500 * time.Millisecond)
	call("rioxd", "windows", "--publish", app)
	start("rioxd", "share", "--trust", a, "--publish", app, "--codec", "h264")
	time.Sleep(time.Second)
	os.Setenv("SRVX_ENDPOINT", pipe+"A")
	start("Riox")
	gui := running[len(running)-1]
	u := syscall.NewLazyDLL("user32.dll")
	ownWindow := func(class string) uintptr {
		name, e := syscall.UTF16PtrFromString(class)
		must(e)
		for j := 0; j < 60; j++ {
			var pid uint32
			h, _, _ := u.NewProc("FindWindowW").Call(uintptr(unsafe.Pointer(name)), 0)
			u.NewProc("GetWindowThreadProcessId").Call(h, uintptr(unsafe.Pointer(&pid)))
			if h != 0 && int(pid) == gui.Process.Pid {
				return h
			}
			time.Sleep(time.Millisecond * 150)
		}
		panic("missing test window " + class)
	}
	manager := ownWindow("CirnoboxRiox")
	time.Sleep(2 * time.Second)
	post := u.NewProc("PostMessageW")
	post.Call(manager, 0x111, 107, 0)
	view := ownWindow("CirnoboxRioxView")
	time.Sleep(1200 * time.Millisecond)
	var title [256]uint16
	u.NewProc("GetWindowTextW").Call(view, uintptr(unsafe.Pointer(&title[0])), 256)
	if !strings.HasPrefix(syscall.UTF16ToString(title[:]), "RioxTest") {
		panic("bad title")
	}
	fmt.Println("Win32 fusion OK")
	post.Call(manager, 0x10, 0, 0)
	time.Sleep(400 * time.Millisecond)
	shown := func(h uintptr) bool { v, _, _ := u.NewProc("IsWindowVisible").Call(h); return v != 0 }
	if shown(manager) || !shown(view) {
		panic("tray close did not retain fusion")
	}
	post.Call(manager, 0x111, 112, 0)
	quick := ownWindow("CirnoboxRioxLauncher")
	time.Sleep(400 * time.Millisecond)
	if !shown(quick) {
		panic("missing launcher")
	}
	fmt.Println("Tray and launcher OK")
	post.Call(view, 0x111, 1, 0)
	time.Sleep(300 * time.Millisecond)
	post.Call(manager, 0x111, 109, 0)
	must(gui.Wait())
	running = running[:len(running)-1]
	call("media_probe", b)
}

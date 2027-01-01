package main

import "C"
import (
	"net"
	"os"
	"path/filepath"
	"srvx"
	"sync"
)

var mu sync.Mutex
var node *srvx.Node

//export StartRioxNode
func StartRioxNode(path, name, ip *C.char) C.int {
	mu.Lock()
	defer mu.Unlock()
	if node != nil {
		return 0
	}
	base := C.GoString(path)
	os.Setenv("HOME", base)
	os.Setenv("TMPDIR", base)
	n, err := srvx.New(srvx.Config{DataDir: filepath.Join(base, "network"), Endpoint: filepath.Join(base, "node.sock"), Name: C.GoString(name), PreferPairPort: true, AdvertiseIP: net.ParseIP(C.GoString(ip))})
	if err != nil {
		return 1
	}
	if err = n.Start(); err != nil {
		n.Close()
		return 2
	}
	node = n
	return 0
}
func main() {}

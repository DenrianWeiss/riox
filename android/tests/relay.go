// Run with an isolated data directory. The Android emulator routes 10.0.2.2
// to host loopback. The reverse leg must use the dedicated ADB forward.
package main

import (
	"context"
	"fmt"
	"log"
	"net"
	"os"
	"os/signal"
	"path/filepath"
	"srvx"
)

func main() {
	if len(os.Args) != 2 {
		log.Fatal("usage: relay TEST_DIRECTORY")
	}
	d, err := filepath.Abs(os.Args[1])
	if err != nil {
		log.Fatal(err)
	}
	n, err := srvx.New(srvx.Config{
		DataDir:          filepath.Join(d, "node"),
		Endpoint:         filepath.Join(d, "host.sock"),
		Listen:           "127.0.0.1:48536",
		Advertise:        "10.0.2.2:48536",
		Name:             "RioxLab",
		DisableQUIC:      true,
		DisableDiscovery: true,
		Dial: func(ctx context.Context, _ string) (net.Conn, error) {
			return (&net.Dialer{}).DialContext(ctx, "tcp", "127.0.0.1:48537")
		},
	})
	if err != nil {
		log.Fatal(err)
	}
	if err = n.Start(); err != nil {
		log.Fatal(err)
	}
	defer n.Close()
	ctx, cancel := signal.NotifyContext(context.Background(), os.Interrupt)
	defer cancel()
	fmt.Println("ready")
	<-ctx.Done()
}

package main

import (
	"context"
	"crypto/tls"
	"crypto/x509"
	"fmt"
	"io"
	"net/http"
	"os"
	"sync/atomic"
	"time"

	"github.com/quic-go/quic-go"
	"github.com/quic-go/quic-go/http3"
)

func main() {
	if len(os.Args) < 3 {
		panic("expected a trust anchor and at least one URL")
	}
	pem, err := os.ReadFile(os.Args[1])
	if err != nil {
		panic(err)
	}
	roots := x509.NewCertPool()
	if !roots.AppendCertsFromPEM(pem) {
		panic("invalid test trust anchor")
	}
	var connections atomic.Int32
	transport := &http3.Transport{
		TLSClientConfig: &tls.Config{RootCAs: roots},
		Dial: func(ctx context.Context, address string, tlsConfig *tls.Config, config *quic.Config) (*quic.Conn, error) {
			connections.Add(1)
			return quic.DialAddrEarly(ctx, address, tlsConfig, config)
		},
	}
	defer transport.Close()
	client := http.Client{Transport: transport, Timeout: 5 * time.Second}
	for _, address := range os.Args[2:] {
		response, err := client.Get(address)
		if err != nil {
			panic(err)
		}
		body, err := io.ReadAll(response.Body)
		response.Body.Close()
		if err != nil || response.StatusCode != 200 || response.ProtoMajor != 3 {
			panic(fmt.Sprintf("unexpected response: %s %s %v", response.Proto, response.Status, err))
		}
		fmt.Printf("%s %d %s\n", response.Proto, response.StatusCode, body)
	}
	if connections.Load() != 1 {
		panic(fmt.Sprintf("expected one QUIC connection, opened %d", connections.Load()))
	}
}

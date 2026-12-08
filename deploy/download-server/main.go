package main

import (
	"flag"
	"io"
	"log"
	"net/http"
	"os"
	"time"
)

const filename = "cloudflared-fips-linux-amd64"

func main() {
	listen := flag.String("listen", "127.0.0.1:8090", "HTTP listen address")
	path := flag.String("file", filename, "path to the file to serve")
	flag.Parse()

	file, err := os.Open(*path)
	if err != nil {
		log.Fatal(err)
	}
	info, err := file.Stat()
	if err != nil {
		log.Fatal(err)
	}
	if !info.Mode().IsRegular() {
		log.Fatalf("%s is not a regular file", *path)
	}

	mux := http.NewServeMux()
	mux.HandleFunc("GET /"+filename, func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Disposition", `attachment; filename="`+filename+`"`)
		// SectionReader keeps each request's offset independent.
		content := io.NewSectionReader(file, 0, info.Size())
		http.ServeContent(w, r, filename, info.ModTime(), content)
	})
	server := &http.Server{
		Addr:              *listen,
		Handler:           mux,
		ReadHeaderTimeout: 5 * time.Second,
		IdleTimeout:       60 * time.Second,
	}
	log.Printf("Serving /%s on %s", filename, *listen)
	log.Fatal(server.ListenAndServe())
}

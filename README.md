# Multithreaded-HTTP-1.1-Server
A small multithreaded HTTP/1.1 static file server written in C++17 with POSIX sockets, built to practice network programming.

## Features
GET and HEAD, basic MIME types
One thread per connection, capped at 64
Socket timeouts and a request header size limit
Path traversal protection

### Build and run
Needs Linux, macOS or WSL, with a C++17 compiler and make.

```
  sh
  make
  ./server 8080 public
  curl -i http://localhost:8080/
```

#### Limitations

No TLS, keep-alive, request bodies or URL decoding. The timeout applies per read, so slow clients can hold threads. It listens on localhost only and is not for production.

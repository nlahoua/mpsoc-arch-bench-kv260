#!/usr/bin/env python3
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
"""Temporary localhost HTTP/HTTPS proxy for SSH reverse-tunneled apt-get on KV260.

Listens ONLY on 127.0.0.1:18080 and supports HTTP GET/HEAD and CONNECT tunneling
using only Python stdlib modules so we never modify Windows ICS or network settings.
"""
from __future__ import annotations

import argparse
import select
import socket
import socketserver
import sys
import urllib.parse


def _relay(a: socket.socket, b: socket.socket) -> None:
    sockets = [a, b]
    while True:
        try:
            r, _, _ = select.select(sockets, [], [], 30.0)
        except OSError:
            break
        if not r:
            continue
        for s in r:
            try:
                data = s.recv(65536)
            except OSError:
                return
            if not data:
                return
            dst = b if s is a else a
            try:
                dst.sendall(data)
            except OSError:
                return


class ProxyHandler(socketserver.BaseRequestHandler):
    def handle(self) -> None:
        self.request.settimeout(30.0)
        buf = b""
        while b"\r\n\r\n" not in buf and len(buf) < 65536:
            chunk = self.request.recv(4096)
            if not chunk:
                return
            buf += chunk

        header_end = buf.find(b"\r\n\r\n")
        if header_end < 0:
            return
        head = buf[:header_end].decode("iso-8859-1", errors="replace")
        rest = buf[header_end + 4 :]
        lines = head.split("\r\n")
        if not lines:
            return
        parts = lines[0].split()
        if len(parts) < 3:
            return
        method, target, version = parts[0], parts[1], parts[2]

        upstream: socket.socket | None = None
        try:
            if method.upper() == "CONNECT":
                host, _, port_s = target.rpartition(":")
                if not host:
                    host, port = target, 443
                else:
                    host = host.strip("[]")
                    port = int(port_s)
                upstream = socket.create_connection((host, port), timeout=20.0)
                self.request.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
                _relay(self.request, upstream)
            else:
                parsed = urllib.parse.urlsplit(target)
                if not parsed.hostname:
                    self.request.sendall(b"HTTP/1.1 400 Bad Request\r\n\r\n")
                    return
                host = parsed.hostname
                port = parsed.port or (443 if parsed.scheme == "https" else 80)
                path = urllib.parse.urlunsplit(("", "", parsed.path or "/", parsed.query, ""))
                upstream = socket.create_connection((host, port), timeout=20.0)
                out_lines = [f"{method} {path} {version}"]
                for line in lines[1:]:
                    if line.lower().startswith("proxy-connection:"):
                        continue
                    out_lines.append(line)
                upstream.sendall(("\r\n".join(out_lines) + "\r\n\r\n").encode("iso-8859-1") + rest)
                _relay(self.request, upstream)
        except Exception as exc:
            try:
                msg = f"HTTP/1.1 502 Bad Gateway\r\nContent-Type: text/plain\r\n\r\n{exc}\n".encode()
                self.request.sendall(msg)
            except OSError:
                pass
        finally:
            if upstream is not None:
                try:
                    upstream.close()
                except OSError:
                    pass


class ThreadedTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=18080)
    args = ap.parse_args()
    with ThreadedTCPServer(("127.0.0.1", args.port), ProxyHandler) as srv:
        print(f"[host_http_proxy] Listening on 127.0.0.1:{args.port}", flush=True)
        srv.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

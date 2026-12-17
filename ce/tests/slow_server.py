#!/usr/bin/env python3
"""Serve local slow-link and memory fixtures for the pElinks Frond checks."""

import argparse
import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import time


BODY_LIMIT = 512 * 1024


def page(title, content):
    return (f"<!doctype html><meta charset=utf-8><title>{title}</title>"
            f"<h1>{title}</h1>{content}").encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def begin_page(self, length, encoding=None):
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(length))
        self.send_header("Connection", "close")
        if encoding:
            self.send_header("Content-Encoding", encoding)
        self.end_headers()
        self.close_connection = True

    def send_page(self, body, encoding=None):
        self.begin_page(len(body), encoding)
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/":
            self.send_page(page("Slow Link Checks", """
                <p><a href="/slow">Slow page</a></p>
                <p><a href="/drop">Interrupted transfer</a></p>
                <p><a href="/large">Large response</a></p>
                <p><a href="/large-gzip">Large gzip response</a></p>
                <p><a href="/render-limit">Many rendered lines</a></p>
                <p><a href="/long-text">Long UTF-8 line</a></p>
                <p><a href="/repeat">Reload check</a></p>
            """))
        elif self.path == "/slow":
            body = page("Slow Transfer Complete", "<p>2 KiB per second</p>" * 850)
            self.begin_page(len(body))
            for offset in range(0, len(body), 512):
                try:
                    self.wfile.write(body[offset:offset + 512])
                except (BrokenPipeError, ConnectionResetError):
                    self.log_message("client closed slow transfer after %d bytes", offset)
                    return
                time.sleep(0.25)
        elif self.path == "/drop":
            self.begin_page(4096)
            self.wfile.write(b"<title>Incomplete page</title>")
        elif self.path == "/large":
            # The advertised size alone should be enough to refuse the page.
            self.begin_page(BODY_LIMIT + 1)
        elif self.path == "/large-gzip":
            body = page("Oversize After Inflating", "x" * BODY_LIMIT)
            self.send_page(gzip.compress(body), "gzip")
        elif self.path == "/render-limit":
            # A small source with enough lines to stress the rendered document.
            body = page("Many Rendered Lines", "<p>" + "Line<br>" * 2100 + "</p>")
            self.send_page(gzip.compress(body), "gzip")
        elif self.path == "/long-text":
            self.send_page(page("Long UTF-8 Line",
                                "<p>The café at the edge of the trail serves hot chocolate "
                                "and fresh bread all year, even when it is −17 °C outside.</p>"))
        elif self.path == "/repeat":
            visit = self.server.visit + 1
            self.server.visit = visit
            self.send_page(page(f"Reload {visit}",
                                '<p><a href="/repeat">Reload check</a></p>'))
        else:
            self.send_error(404)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=0)
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), Handler) as server:
        server.visit = 0
        print(server.server_port, flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()

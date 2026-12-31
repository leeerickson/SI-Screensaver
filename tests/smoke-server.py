"""Pages for windows-smoke.ps1: python smoke-server.py PORT"""
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PAGE = "<!doctype html><title>{0}</title><body style='background:{1};color:#fff;font:90px sans-serif'>{0}{2}"
PAGES = {
    "/one": PAGE.format("Page one", "#1b7f4b", ""),
    "/two": PAGE.format("Page two", "#1f4fa8", ""),
    # Not "complete" until the 8 second image answers.
    "/slow": PAGE.format("Slow page", "#8a4b12", "<img src=/wait8>"),
    # Loads normally, then locks up like a runaway script.
    "/freeze": PAGE.format("Freezing page", "#7a1f6b",
                           "<script>setTimeout(()=>{for(;;);},4000)</script>"),
}


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/wait8":
            time.sleep(8)
        body = PAGES.get(self.path)
        self.send_response(200 if body else 404)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        try:
            self.wfile.write((body or "").encode())
        except OSError:
            pass

    def log_message(self, *args):
        pass


ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()

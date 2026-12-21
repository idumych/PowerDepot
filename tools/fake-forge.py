#!/usr/bin/env python3
"""fake-forge.py: a tiny stand-in for Forgejo/Gitea's releases API, for PowerUp's tests.

Serves one project (default test/hello) whose "latest release" is the highest version
among the NAME-VERSION-REV-ARCH.hpkg (or NAME_VERSION-REV_ARCH.deb) files in --packages (rescanned on every request,
so dropping in a newer file publishes a new release), or the version given with --version.

  GET /api/v1/repos/OWNER/REPO/releases/latest      release JSON (Forgejo's shape)
  GET /api/v1/repos/OWNER/REPO/releases/tags/TAG    the same for its tag (v<version>)
  GET /OWNER/REPO/releases/latest                   303 to /OWNER/REPO/releases/tag/TAG,
                                                    as Forgejo's web pages answer
  GET /OWNER/REPO/releases/download/TAG/FILE        the asset
  GET /OWNER/REPO                                   a small HTML page (html_url)

Asset URLs use the Host header the client sent. One line per request goes to stdout:
"METHOD PATH STATUS". Unknown repos and paths get 404. Python 3 stdlib only.

  python3 tools/fake-forge.py [--port 8765] [--bind 0.0.0.0] [--packages tests/fixture]
                              [--repo test/hello] [--version 1.0.0] [--all] [--fail-api 403]

--fail-api CODE answers every API request with CODE (a rate limit, say); the web
redirect and the downloads still work.
"""
import argparse, json, os, re, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import unquote, urlsplit

HERE = os.path.dirname(os.path.abspath(__file__))
PKGS = (re.compile(r"^(.+)-([^-]+)-(\d+)-([A-Za-z0-9_]+)\.hpkg$"),
        re.compile(r"^([^_]+)_([^_-]+)-(\d+)_([A-Za-z0-9]+)\.deb$"))


def package(name):
    """The match of a package file name (.hpkg or .deb), or None: group 2 is the version."""
    return next((m for m in (p.match(name) for p in PKGS) if m), None)


def vkey(v):
    """Sort key for a version such as 1.0.10 or 2.1~beta1: numbers compare as numbers."""
    return [(0, int(p), "") if p.isdigit() else (1, 0, p) for p in re.split(r"[.~_]", v)]


def release(args):
    """Return (version, [file names]) for the current release, or None."""
    found = {}
    for f in sorted(os.listdir(args.packages)):
        m = package(f)
        if m:
            found.setdefault(m.group(2), []).append(f)
    if not found:
        return None
    v = args.version or max(found, key=vkey)
    if args.all:  # one release of every package, as xine's holds xine and xine_lib
        return (v, sorted(f for files in found.values() for f in files))
    return (v, found[v]) if v in found else None


class Handler(BaseHTTPRequestHandler):
    server_version = "fake-forge/1"

    def log_request(self, code="-", size="-"):
        print(f"{self.command} {self.path} {code}", flush=True)

    def log_message(self, fmt, *a):  # errors only; requests are logged by log_request
        pass

    def send(self, code, body, ctype="application/json", head=False):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if not head:
            self.wfile.write(body)

    def do_HEAD(self):
        self.do_GET(head=True)

    def do_GET(self, head=False):
        a = self.server.args
        path = unquote(urlsplit(self.path).path).rstrip("/")
        base = "http://" + (self.headers.get("Host") or f"127.0.0.1:{a.port}")
        repo = "/" + a.repo
        rel = release(a)
        notfound = json.dumps({"message": "Not Found"}).encode()

        if path.startswith("/api/") and a.fail_api:
            return self.send(a.fail_api, json.dumps({"message": "refused"}).encode(), head=head)

        if path == f"{repo}/releases/latest":
            if not rel:
                return self.send(404, notfound, head=head)
            self.send_response(303)
            self.send_header("Location", f"{base}{repo}/releases/tag/v{rel[0]}")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        tagged = path.startswith(f"/api/v1/repos{repo}/releases/tags/")
        if path == f"/api/v1/repos{repo}/releases/latest" or tagged:
            if not rel or (tagged and path.rsplit("/", 1)[1] != "v" + rel[0]):
                return self.send(404, notfound, head=head)
            v, files = rel
            tag = "v" + v
            when = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(
                max(os.path.getmtime(os.path.join(a.packages, f)) for f in files)))
            body = {
                "id": 1, "tag_name": tag, "name": tag, "body": f"Release {v}",
                "draft": False, "prerelease": False,
                "created_at": when, "published_at": when,
                "html_url": f"{base}{repo}/releases/tag/{tag}",
                "url": f"{base}/api/v1/repos{repo}/releases/1",
                "assets": [{
                    "id": i + 1, "name": f,
                    "size": os.path.getsize(os.path.join(a.packages, f)),
                    "browser_download_url": f"{base}{repo}/releases/download/{tag}/{f}",
                } for i, f in enumerate(files)],
            }
            return self.send(200, json.dumps(body, indent=1).encode(), head=head)

        m = re.fullmatch(re.escape(repo) + r"/releases/download/([^/]+)/([^/]+)", path)
        if m and rel and m.group(2) in os.listdir(a.packages) and package(m.group(2)):
            with open(os.path.join(a.packages, m.group(2)), "rb") as fh:
                return self.send(200, fh.read(), "application/octet-stream", head)

        if path == repo or path.startswith(repo + "/releases/tag/"):
            v = rel[0] if rel else "none"
            return self.send(200, f"<html><body><h1>{a.repo}</h1><p>Latest: {v}</p></body></html>"
                             .encode(), "text/html", head)

        self.send(404, notfound, head=head)


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--port", type=int, default=8765)
    p.add_argument("--bind", default="0.0.0.0")
    p.add_argument("--packages", default=os.path.join(HERE, "..", "tests", "fixture"))
    p.add_argument("--repo", default="test/hello")
    p.add_argument("--version", help="serve this version instead of the highest")
    p.add_argument("--all", action="store_true",
                   help="put every package in the release, whatever its version (tagged --version)")
    p.add_argument("--fail-api", type=int, default=0, metavar="CODE",
                   help="answer every API request with this HTTP status")
    args = p.parse_args()
    args.packages = os.path.abspath(args.packages)
    args.repo = args.repo.strip("/")
    srv = ThreadingHTTPServer((args.bind, args.port), Handler)
    srv.args = args
    print(f"fake-forge: {args.repo} from {args.packages} on {args.bind}:{args.port}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    sys.exit(main())

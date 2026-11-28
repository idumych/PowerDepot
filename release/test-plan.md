# Test plan: PowerUp

## Fixtures

`tools/fake-forge.py` on the host: a fake Forgejo server that answers the release API
for the project `test/hello` and serves the test package `hello` as its release
asset (`hello-<version>-1-<arch>.hpkg`, an .hpkg for the guest's architecture). It
starts with release 1.0.0; the update check switches it to 1.0.1 (see the script's
header for how: an option or a request to it). It logs one line per request,
including `GET <path>` for every download.

Start it on the host, with its log in the evidence folder:

    python3 tools/fake-forge.py --port 8765 > dist/V/evidence/{p}-fixture.log 2>&1 &

The guest reaches it at `http://<host LAN IP>:8765/test/hello`, where the host's LAN IP
is `ip route get 1.1.1.1 | grep -oP 'src \K\S+'`. Check it from the host first:
`curl http://<host LAN IP>:8765/api/v1/repos/test/hello/releases/latest` returns the
release and the log shows the request.

## Fresh state

Before launching: `pkgman uninstall -y hello` (if installed), delete
`~/config/settings/PowerUp`.

## Feature checks

### add-app
Steps: click "Add…"; in the Add window type `http://<host LAN IP>:8765/test/hello` in
"Project address"; click "Add".
PASS when: the list of apps shows "hello" with the latest release, 1.0.0, and an
"Install" button is enabled for it.

### install
Steps: select "hello" in the list; click "Install"; wait until the row's state stops
changing (at most 60 s).
PASS when: OCR of PowerUp's window shows "Up to date" on the "hello" row
(`{p}-screen.txt`), `/boot/system/packages` has `hello-1.0.0-*.hpkg`, and the fixture
log has a `GET` for the `.hpkg` (`{p}-fixture.log`).

### update
Steps: switch the fixture to release 1.0.1; click "Check for updates"; wait for the
notification "updates available" and for the "hello" row to offer "Update"; click
"Update all" (or select "hello" and click "Update"); wait at most 60 s.
PASS when: `pkgman search -i -D hello` or `ls /boot/system/packages | grep hello`,
saved to `{p}-pkgman.txt`, shows hello 1.0.1, and OCR of the window shows "Up to date"
again. The fixture log has a second `.hpkg` `GET`, for 1.0.1.

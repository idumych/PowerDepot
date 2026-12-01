# Test plan: Power Depot

## Fixtures

- **The system's repositories.** Haiku R1/beta6 ships with HaikuPorts configured; the guest
  needs network access to HaikuPorts and to depot.haiku-os.org (HaikuDepotServer).
- **A fake forge.** `tools/fake-forge.py` on the host answers Forgejo's release API for the
  project `test/hello` and serves the test package `hello` (`tests/fixture/`) as its release
  asset. Its latest release is the newest `hello-*.hpkg` in its package folder, so start it
  with only 1.0.0 there; copying `hello-1.0.1-1-<arch>.hpkg` in publishes 1.0.1. It logs one
  line per request, including `GET <path>` for every download:

      mkdir -p /tmp/pd-forge && cp tests/fixture/hello-1.0.0-1-x86_64.hpkg /tmp/pd-forge/
      python3 tools/fake-forge.py --port 8765 --packages /tmp/pd-forge > dist/V/evidence/{p}-fixture.log 2>&1 &

  The guest reaches it at `http://<host LAN IP>:8765/test/hello`.

## Fresh state

Before launching: `pkgman uninstall -y hello` and `pkgman uninstall -y 2048` (if installed),
delete `~/config/settings/PowerDepot` and `~/config/settings/PowerUp`. With
`~/config/cache/PowerDepot` deleted too, the first start downloads HaikuDepotServer's data
(about 6 MB).

## Feature checks

### catalog
Steps: start Power Depot; wait until the subtitle stops saying "loading" (at most 2 min).
PASS when: OCR of the window (`{p}-screen.txt`) shows the subtitle "N packages · M apps",
the list shows HaikuPorts apps with their titles (e.g. "0 A.D."), and selecting one shows its
rating or screenshot in the detail view.

### install-repo
Steps: type `2048` in Search; select the row "2048"; click Install; wait until its Status reads
"Installed" (at most 2 min).
PASS when: `pkgman search -i 2048`, saved to `{p}-pkgman.txt`, lists 2048 as installed, and
the row shows "Installed".

### uninstall
Steps: with 2048 selected, click Uninstall; the confirmation lists "2048" and nothing else;
click Uninstall in it; wait until the row no longer shows "Installed".
PASS when: `pkgman search -i 2048` saved to `{p}-uninstalled.txt` says
"No matching packages found."

### forge-update
Steps: File ▸ Add app from a forge…; type `http://<host LAN IP>:8765/test/hello`; wait for the
preview "hello 1.0.0"; add and install it; check `hello` 1.0.0 is installed. Copy
`hello-1.0.1-1-<arch>.hpkg` into the fixture folder, choose File ▸ Check for updates (Alt+R),
select hello and click Update.
PASS when: `ls /boot/system/packages | grep hello`, saved to `{p}-forge.txt`, shows
`hello-1.0.1-1`, and the fixture log has a `GET` for `hello-1.0.1-1-*.hpkg`.

## arm64 (Renku's arm64 nightly, emulated)

The same plan. Checks that need HTTPS (catalog, install-repo, uninstall) may be
`CHECK <name> N/A <why>` when the guest's clock or network makes HTTPS impossible.
forge-update uses the plain-HTTP fake forge with `hello-*-arm64.hpkg` packages (build them
with `tests/fixture/make-hello.sh`, architecture changed to arm64).

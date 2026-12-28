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

### system-update
Steps: on a guest whose `haiku` package is older than its repository's (a Renku nightly a
few days old), start Power Depot and wait for the catalog. The header says "… system update
available" and Update all is enabled. Click Update all; the confirmation, titled "Update the
system?", lists the `haiku` package's update. Click Update; when it finishes, the alert
offers Later and Restart. Click Later.
PASS when: `pkgman search -i -D haiku`, saved to `{p}-system.txt`, shows `haiku` at the
repository's version, and the header no longer mentions a system update.

### held-update
Steps: on a guest where `echo n | pkgman update` says "Nothing to do." although a repository
has a newer version of an installed package (pd-renku-arm64: perl 5.42.2-1 installed,
RenkuOSPorts has 5.44.0-1, held back because texinfo needs libperl 5.42.2), start Power
Depot and wait for the catalog. Show ▸ Updates doesn't list it; with Show ▸ Installed,
search for it and select it.
PASS when: the header says "Everything is up to date" (or counts only other updates), Update
all is disabled when nothing else is updatable, the package's row says "Update held back",
its details say "… held back by another package" and Install is disabled; screenshot
`{p}-held.png`. N/A on a guest with no held-back package (say which).

### vendor-change
Steps: on a guest where a package is installed from one vendor and a repository has a
newer version from another (pd-renku64: basilisk 52.9.0-3, vendor "Basilisk for Haiku
(unofficial community port)"; Spritz Depot's repository has 52.9.0-4, vendor "Spritz
Depot": `pkgman update basilisk` says "Nothing to do."), select it in Power Depot: it shows
"Update available". Click Update; the log shows the package file downloaded from the
repository, then pkgman's plan "upgrade package basilisk-52.9.0-3 to 52.9.0-4 from local
file". The confirmation always appears, says which vendor's package replaces which, and has
Cancel as its default button; click Update in it. Update all shows the same window.
PASS when: `ls /boot/system/packages | grep basilisk`, saved to `{p}-vendor.txt`, shows
`basilisk-52.9.0-4`, and the row no longer says "Update available". N/A on a guest with no
such package (say which).

### forge-update
Steps: File ▸ Add app from a forge…; type `http://<host LAN IP>:8765/test/hello`; wait for the
preview "hello 1.0.0"; add and install it; check `hello` 1.0.0 is installed. Copy
`hello-1.0.1-1-<arch>.hpkg` into the fixture folder, choose File ▸ Check for updates (Alt+R),
select hello and click Update.
PASS when: `ls /boot/system/packages | grep hello`, saved to `{p}-forge.txt`, shows
`hello-1.0.1-1`, and the fixture log has a `GET` for `hello-1.0.1-1-*.hpkg`.

### forge-companion
Fixture: the release from `tests/fixture/make-hello-needs.sh hpkg <arch>` (`deb <arch>` on
V\OS, built in the guest, which has `dpkg-deb`) in its own folder: hello 1.0.2, which needs a
library only that release has (`hello_lib` / `libhello1`), the library, and a devel package
nothing needs. After forge-update, stop the fake forge and start it on the same port with
that folder as one release:

    python3 tools/fake-forge.py --port 8765 --packages /tmp/pd-forge-needs --version 1.0.2 --all >> dist/V/evidence/{p}-fixture.log 2>&1 &

Steps: File ▸ Check for updates; select hello (1.0.2 available) and click Update; confirm.
PASS when: `ls /boot/system/packages | grep hello` (`dpkg-query -W hello libhello1
libhello-dev` on V\OS), saved to `{p}-companion.txt`, shows hello 1.0.2 and the library
1.0.0 installed and the devel package not; the fixture log has a `GET` for the library and
none for the devel package; the log window says "hello needs …, from the same release."

## arm64 (Renku's arm64 nightly, emulated)

The same plan. Checks that need HTTPS (catalog, install-repo, uninstall) may be
`CHECK <name> N/A <why>` when the guest's clock or network makes HTTPS impossible.
forge-update uses the plain-HTTP fake forge with `hello-*-arm64.hpkg` packages (build them
with `tests/fixture/make-hello.sh`, architecture changed to arm64).

## Renku OS x86_64

The x86_64 `.hpkg` installs on Renku too: the same plan on a Renku OS x86_64 nightly, with
Renku's own repositories in place of HaikuPorts (catalog: Renku's packages; install-repo and
uninstall: a small Renku package such as `2048` or `ed`).

## VitruvianOS (`.deb`, amd64 and arm64)

On V\OS Power Depot lists V\OS's own repository (repo.v-os.dev) with the Store's titles,
categories and icons, and apps from forge releases (no HaikuDepotServer). The same checks:
`install-repo` installs BeOhms (`beohms`, a small app) from V\OS's repository the way Renku
installs 2048. Start
Power Depot from the desktop's Terminal: started over SSH it has no session, and pkexec then
finds no password window. The test account's throwaway password answers V\OS's password
window. Evidence files are the same names, from `dpkg-query -W` in place of pkgman.

Fixtures: the fake forge with `.deb`s (`tests/fixture/make-hello-deb.sh ARCH`):

    mkdir -p /tmp/pd-forge && cp tests/fixture/hello_1.0.0-1_<arch>.deb /tmp/pd-forge/
    python3 tools/fake-forge.py --port 8765 --packages /tmp/pd-forge > dist/V/evidence/vos-fixture.log 2>&1 &

Fresh state: `sudo apt-get remove -y hello beohms` (if installed); delete
`~/config/settings/PowerDepot` and `~/config/cache/PowerDepot`.

### catalog
Steps: start Power Depot; wait until the forge apps have their versions (at most 2 min).
PASS when: OCR of the window (`vos-screen.txt`) shows "N packages · M apps", V\OS's
repository apps (e.g. "artpaint", source "VitruvianOS (stable-nightly)") with their icons,
and the default forge apps (e.g. "PowerPaint") with their versions.

### install-repo
Steps: type `beohms` in Search; select it; click Install; answer the password window; wait
until its Status reads "Installed".
PASS when: `dpkg-query -W beohms`, saved to `vos-pkgman.txt`, shows a version, and the
row shows "Installed".

### uninstall
Steps: with BeOhms selected, click Uninstall; the confirmation lists "beohms" and
nothing else; click Uninstall in it; answer V\OS's package-manager password window.
PASS when: `dpkg-query -W beohms` saved to `vos-uninstalled.txt` says
"no packages found matching beohms".

### forge-update
Steps: File ▸ Add app from a forge…; type `http://<host LAN IP>:8765/test/hello`; add and
install it; answer the password window; check `hello` 1.0.0 is installed
(`dpkg-query -W hello`). Copy `hello_1.0.1-1_<arch>.deb` into the fixture folder, press
Ctrl+R (Check for updates), select hello and click Update; answer the password window.
PASS when: `dpkg-query -W hello`, saved to `vos-forge.txt`, shows `1.0.1-1`, and the
fixture log has a `GET` for `hello_1.0.1-1_*.deb`.

## install-log (every platform)

Steps: after install-repo, choose File ▸ Show log (Alt+L on Renku, Ctrl+L on V\OS).
PASS when: OCR of the log window, saved to `{p}-log.txt`, shows the install command
(`$ pkgman install …` on Renku, `$ pkexec /usr/libexec/vos-apt-helper install beohms` on
V\OS) followed by its output.

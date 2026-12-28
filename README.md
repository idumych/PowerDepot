# Power Depot

![PowerDepot: Every app, one window. Screenshots of the installed packages with updates, an app followed on GitHub, the featured games and the main window on Haiku](docs/hero.png)

Finds, installs and updates apps on Haiku and Renku OS, from the system's package
repositories and from developers' own releases on GitHub, GitLab and Codeberg, and
updates the system itself. It does the jobs of HaikuDepot and SoftwareUpdater, and it
replaces PowerUp. On VitruvianOS (V\OS, a BeOS-like OS based on Linux) it installs and
updates apps from V\OS's own repository and from those releases.

> **[Download Power Depot 1.0.0](https://github.com/idumych/PowerDepot/releases/tag/v1.0.0)**
> for Renku OS (`pkgman install ./powerdepot-1.0.0-1-x86_64.hpkg`, or `-arm64.hpkg` on
> arm64) and VitruvianOS 0.7
> (`sudo apt install ./powerdepot_1.0.0-1_amd64.deb`, or `_arm64.deb`).
>
> On Renku OS, PowerDepot is also in [Spritz Depot](https://spritzdepot.desktoponfire.com/app/io.github.idumych.powerdepot), which installs it and follows new releases.

![Power Depot's window: apps from HaikuPorts and Spritz Depot with their icons, 0 A.D. selected, showing its rating, size, category and a screenshot](docs/screenshots/haiku-main-window.png)

## What it does

- **One list of everything:** every package in the repositories `pkgman` uses,
  with the titles, descriptions, icons, screenshots, ratings and categories
  [HaikuDepotServer](https://depot.haiku-os.org) has for them, plus the apps you
  follow on code forges. Each row shows who made it (the forge project's owner, else
  the package's copyright holder) and when its newest version came out.
- **Search and filters:** the list filters as you type. Show picks Featured, Apps,
  All packages, Installed or Updates; the category menu narrows it further. The
  sort, column widths, filters and window size are remembered.
- **Details:** the selected package's icon, rating, version, size, repository and
  categories, its description, and its screenshots (◀ ▶ steps through them).
- **Install, update, uninstall and open** with a click: `pkgman` does the work, one
  package at a time, and the row shows how it's going. Open starts the app from its
  Deskbar entry, like HaikuDepot's Open.
- **Updates:** the header counts the apps that can be updated and says when a system
  update is available (`haiku`, compilers, libraries). Update all updates the apps and,
  on Haiku and Renku, the whole system, as SoftwareUpdater does (`pkgman update`); it
  lists every change for you to confirm first. When the `haiku` package was updated,
  Power Depot offers to restart. On V\OS, system updates stay with V\OS's own updater.
  Power Depot sends a notification when apps or the system can be updated. File ▸
  Check for updates (Alt+R) refreshes the repositories and checks the forge apps again.
- **The log:** File ▸ Show log (Alt+L; Ctrl+L on V\OS) shows what `pkgman` (apt on V\OS)
  and the downloads print while Power Depot installs, updates, uninstalls and refreshes,
  as it happens.
- **Apps from forges** (PowerUp's job): add a project's address, for example
  `https://github.com/idumych/PowerVM`, with File ▸ Add app from a forge…, or search
  GitHub, GitLab and Codeberg for apps made for Haiku and Renku with File ▸ Find apps
  on forges…. Power Depot reads the project's latest release, picks the `.hpkg` for
  this computer's architecture and installs it, together with any other package in
  the same release that it needs (xine's `xine_lib`). The author's Renku apps (the Power
  apps, plus Envoi, Basilisk, VLC Reborn, xine, Gobe Productive, Folio, Sheath, BeSame,
  be-ivpn, Testomatic and Awase) are listed from the start, together under
  Show ▸ Power apps; one you remove stays removed.

![Featured games, with 2048 selected: its rating, size and a screenshot](docs/screenshots/haiku-featured-games.png)

![Installed packages, with the ones that can be updated marked, and BePDF selected with its Open and Uninstall buttons](docs/screenshots/haiku-installed.png)

![PowerMix, an app followed on GitHub and not installed yet: its own icon from its release package and the screenshots from its README](docs/screenshots/haiku-forge-app.png)

![Folio from Spritz Depot's repository, with its icon, description, category and screenshots from Spritz Depot](docs/screenshots/haiku-spritz-depot-app.png)

![Power Depot on VitruvianOS: the Power apps from their GitHub releases, PowerPaint selected and installed, with its icon and the screenshots from its README](docs/screenshots/vos-forge-apps.png)

*On VitruvianOS 0.7: apps from forge releases, installed through apt. V\OS's own
repository's apps (ArtPaint, BePDF, Vision…) are listed with them.*

![Power Depot 0.4.0 on VitruvianOS 0.7: the apps in V\OS's own repository with the Store's icons, ArtPaint selected with its version, size, repository and category](docs/screenshots/vos-repository-app.png)

*VitruvianOS 0.7: V\OS's own repository, with the Store's icons and categories.*

![Power Depot 0.4.0 on Renku OS: 2048 installed from HaikuPorts, with the log window showing pkgman's output as it ran](docs/screenshots/renku-install-log.png)

*Renku OS: File ▸ Show log while 2048 installs.*

## Replacing PowerUp

Installing Power Depot removes PowerUp (its package says `replaces powerup`). On its
first start Power Depot takes over PowerUp's list of apps, including the ones you
removed, from `~/config/settings/PowerUp`.

## Where the data comes from

| What | From |
|---|---|
| Packages, versions, what's installed | the package kit: the repositories `pkgman` is set up with |
| Titles, descriptions, icons, screenshots, ratings, categories | HaikuDepotServer's public data, the files HaikuDepot downloads, kept in `~/config/cache/PowerDepot` and fetched again once a day |
| On VitruvianOS: packages, versions, what's installed | apt's package lists for V\OS's own repository (repo.v-os.dev, told by its Release file's origin), and dpkg |
| On VitruvianOS: titles, icons and categories of V\OS's apps | the Store's catalog that V\OS ships (`/system/data/store/catalog.json`), the icons it names fetched once into `~/config/cache/PowerDepot/store` |
| Apps from forges | the GitHub, GitLab and Forgejo/Gitea release APIs (on GitHub and Forgejo only when the release page's redirect names a new tag); each app's icon from its release package (read without installing it, once per release) and its screenshots from its README (fetched once a day), kept in `~/config/cache/PowerDepot/forge` |
| Titles, descriptions, icons, screenshots and categories of [Spritz Depot](https://spritzdepot.desktoponfire.com)'s packages | Spritz Depot's repository page and its apps' cichétos, kept in `~/config/cache/PowerDepot/spritz` and fetched again once a day |

HaikuDepotServer only knows the repositories it lists (HaikuPorts, BeSly, FatElk and a
few more). Packages from other repositories, Renku's own for example, show with the
package kit's name, summary and description, the package's own icon once it's
installed, and no screenshots or ratings; Power Depot tells their apps from libraries
and tools by the `app:` names their packages provide. Spritz Depot's repository (`spritz-depot-x86_64` on Renku) is the
exception: its packages get their texts, icons, screenshots and categories from Spritz
Depot itself. A package from another repository gets them only when HaikuDepotServer
doesn't know it and its homepage is the same project.

Spritz Depot's repository keeps its own copies of its apps' packages and is rebuilt
now and then, so right after a developer releases it can still serve the version
before. For the Spritz Depot apps you have installed, and the one you select, Power
Depot looks up the forge's latest release (the release page's redirect, or the
releases feed for apps that take prereleases: not the forge's API; kept for 6 hours).
When it's newer, the app shows the newer version and installing or updating it takes
the package from the release (one API call to list its files); when that fails, it
installs Spritz Depot's copy and says why.

A forge app and a repository package can have the same package name without being the
same project (the package's homepage tells). Then both are listed, the installed one
shows as installed, and installing the other asks you to uninstall the installed one
first: only one package of a name can be installed.

## Needs

Renku OS, x86_64 or arm64 (the x86_64 package may also run on Haiku R1/beta6), with `curl` (the package installs it).

VitruvianOS 0.7, amd64 or arm64. There Power Depot lists and installs the packages in
V\OS's own repository and apps from forge releases that ship a `.deb`. Debian's
packages are left to V\OS's Store. apt installs them through V\OS's package helper, and
V\OS asks for your password in its own window, also for File ▸ Check for updates (which
runs `apt-get update`).

## Build

On Haiku or Renku with `gcc` and the system headers (`haiku_devel`):

    make            # ./PowerDepot
    make test       # host-side tests of the portable core (any OS, needs zlib)

On VitruvianOS 0.7 with `vos-dev` and `vos-buildtools` (`pkg-config vos`), the same
`make`; elsewhere, `. <sdk>/env.sh` from `tools/vos-sdk/make-sdk.sh` first, and
`sh packaging/build-deb.sh` builds the `.deb` (the release ones are built in CI, `deb.yml`).

The release `.hpkg`s, x86_64 and arm64, are cross-built in CI on Linux against Renku's
own packages (`hpkg.yml`): by hand, `sh tools/haiku-cross/make-sysroot.sh x86_64 <dir>`
(or `arm64`), `. <dir>/env.sh`, then `sh packaging/build-hpkg-cross.sh`.

The portable core (`src/core`: HaikuDepotServer's data, gzip and tar, the merged
catalog and its filters, forge releases) has no Haiku headers and is tested on the
host; `src/app` is the Haiku interface, with `src/app/PackagesVos.cpp` reading dpkg's
database in place of the package kit on V\OS.

## Status

[Version 1.0.0](https://github.com/idumych/PowerDepot/releases/tag/v1.0.0): packages for Renku OS (x86_64, arm64) and VitruvianOS 0.7 (amd64, arm64). New in 1.0.0: on Haiku and Renku, Update all also updates the system, as SoftwareUpdater does, and offers a restart when the `haiku` package was updated. The x86_64 package may also install on Haiku R1/beta6, but 1.0.0 isn't tested there.

| Platform | State |
|---|---|
| Haiku R1/beta6, x86_64 | Not tested since 0.2.0, which passed the same checks as Renku there |
| Renku OS, x86_64 | 1.0.0 tested in QEMU on Renku's x86_64 nightly: the catalog with HaikuDepotServer's data, installing and uninstalling 2048 from HaikuPorts, a system update with Update all (on an earlier 1.0.0 build), an update from another vendor's repository, a test app installed and updated from a fake Forgejo server, an update that needs a library from the same release, and the log. The VM's IPv6 was worked around for a Renku bug (RenkuOS/Source#1594) that stops pkgman from downloading from HaikuPorts |
| Renku OS, arm64 | 1.0.0 tested on the Renku arm64 nightly in emulated QEMU (see the release notes for what ran) |
| VitruvianOS 0.7, amd64 | 1.0.0 tested in QEMU on a V\OS 0.7.0 nightly (0.7.0+git302): V\OS's repository with the Store's icons, installing and uninstalling BeOhms from it (V\OS's password window), a test app installed and updated from a fake Forgejo server, an update that needs a library from the same release, and the log |
| VitruvianOS 0.7, arm64 | 1.0.0 tested on a V\OS 0.7.0 nightly (0.7.0+git302) in emulated arm64 QEMU (see the release notes for what ran) |

## Licence

MIT

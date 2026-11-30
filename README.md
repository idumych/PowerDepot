# PowerUp

Installs and updates apps on Haiku and Renku OS straight from their releases on a
code forge, like Obtainium does on Android.

Add a project's address, for example `https://github.com/idumych/PowerVM`. PowerUp
reads the project's latest release through the forge's API, picks the `.hpkg` asset
for this computer's architecture (x86_64 or arm64) and installs it with
`pkgman install -y`. It checks every project when it starts, sends a notification
when newer releases are out, and updates the selected app (with a progress bar in its
Status column while it downloads) or all of them. The list's columns (name, installed
and latest version, status, forge, project) sort by a click on their title, and the
sort, widths and order are remembered. The Add app window shows the latest release as
you type the address, and fills it in when a project's address is on the clipboard.
Open starts an installed app, like HaikuDepot's Open button; double-clicking a row
does too, or shows the release page when there's nothing to open.

The list starts with the Power apps (PowerUp itself, Powergram, PowerDesk, Power
Theme, PowerVM, PowerSnitch, PowerMix, PowerPaint and PowerPlay), added but not
installed. One you remove stays removed; adding it again by hand brings it back.

Find apps (File ▸ Find apps…) searches GitHub, GitLab.com and Codeberg and shows only
projects made for Haiku or Renku OS, judged by their topics, owner and description, so
haiku poems, the JAX library and the Renku data science platform stay out. Pick one to
see its latest release, then add it. GitHub allows ten searches a minute without an
account, and each search uses two.

![PowerUp's main window: the Power apps sorted by name, PowerSnitch up to date and Power Theme with an update available](docs/screenshots/renku-main-window.png)

![The Add app window with an address taken from the clipboard, previewing PowerMix's latest release](docs/screenshots/renku-add-app.png)

![Find apps: a search for "paint" showing only paint programs made for Haiku, with PowerPaint's latest release previewed](docs/screenshots/renku-find-apps.png)

*Screenshots from Renku OS with Power Theme's Renku Light theme.*

## Sources

| Forge | Addresses |
|---|---|
| GitHub | `https://github.com/<owner>/<repo>` |
| GitLab | `https://gitlab.com/<group>/<project>` and self-hosted GitLab |
| Forgejo / Gitea | Codeberg (`https://codeberg.org/<owner>/<repo>`) and any other Forgejo or Gitea server |

A release must have a `.hpkg` asset for the architecture; PowerUp doesn't build from
source.

## Needs

Haiku R1/beta6 or Renku OS, x86_64 or arm64, with `curl` (the package installs it).
Installed versions are read through the package kit (libpackage).

PowerUp is for Haiku and Renku only: installing `.hpkg` packages makes no sense on
VitruvianOS (V\OS, a BeOS-like OS based on Linux) or on Linux, which have their own
updaters (apt, the distribution's package manager). So there's no `.deb` and no
AppImage.

## Build

On Haiku or Renku with `gcc` and the system headers (`haiku_devel`):

    make            # ./PowerUp
    make test       # host-side tests (any OS)

## Status

| Platform | State |
|---|---|
| Haiku R1/beta6, x86_64 | 0.3.0 package tested in QEMU: the Power apps listed and checked on GitHub, add a project (with the release preview), install, update (fake Forgejo server), Find apps, Open |
| Renku OS, x86_64 | Same package as Haiku; 0.2.0 ran on Power Renku 8 (it lists, installs and checks the Power apps), 0.3.0 not tested on Renku yet |
| Renku OS, arm64 | 0.3.0 package tested on the Renku arm64 nightly in emulated QEMU: add, install, update (fake Forgejo server); HTTPS fails there until the clock is set |

## Licence

MIT

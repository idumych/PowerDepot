# PowerUp

Installs and updates apps on Haiku and Renku OS straight from their releases on a
code forge, like Obtainium does on Android.

Add a project's address, for example `https://github.com/idumych/PowerVM`. PowerUp
reads the project's latest release through the forge's API, picks the `.hpkg` asset
for this computer's architecture (x86_64 or arm64) and installs it with
`pkgman install -y`. It checks every project when it starts, sends a notification
when newer releases are out, and updates one app or all of them.

![PowerUp's main window, tracking four GitHub projects and a test package with an update available](docs/screenshots/haiku-main-window.png)

![The Add app window](docs/screenshots/haiku-add-app.png)

*Screenshots from Haiku R1/beta6. "hello" is the test package from `tests/fixture`.*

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
| Haiku R1/beta6, x86_64 | Built and run from the source tree (not yet as an .hpkg): add, install, update and the notification work against a fake Forgejo server; a real GitHub project was read |
| Renku OS, x86_64 | Not built or tested yet |
| Renku OS, arm64 | Not built or tested yet |

## Licence

MIT

#!/usr/bin/env python3
"""Write every package manifest for one release from its version and file hashes.

    packages.py <version> --dmg SHA --zip SHA --setup SHA --appimage SHA --setupfiles SHA --source SHA

Writes, relative to the repository root:
  Casks/smooly.rb                     Homebrew cask   (brew tap panelab/smooly <repo url>)
  bucket/smooly.json                  Scoop manifest  (scoop bucket add smooly <repo url>)
  packaging/aur/smooly/PKGBUILD       AUR, built from source
  packaging/aur/smooly/.SRCINFO
  packaging/aur/smooly-bin/PKGBUILD   AUR, from the release's AppImage
  packaging/aur/smooly-bin/.SRCINFO
  packaging/winget/*.yaml             winget manifests (check: winget validate)
The release workflow runs this after publishing and commits the result; run it by hand to
seed or repair the files.
"""
import argparse, json, os

ap = argparse.ArgumentParser()
ap.add_argument("version")
for k in ("dmg", "zip", "setup", "appimage", "setupfiles", "source"):
    ap.add_argument("--" + k, required=True)
a = ap.parse_args()
v = a.version
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = "https://github.com/panelab/smooly"
DESC = "Smooth scrolling, button remapping and gestures for any mouse"


def write(rel, text):
    path = os.path.join(root, rel)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    print("wrote", rel)


# ---- Homebrew --------------------------------------------------------------------------
write("Casks/smooly.rb", f'''cask "smooly" do
  version "{v}"
  sha256 "{a.dmg}"

  url "{REPO}/releases/download/v#{{version}}/smooly-#{{version}}-macos.dmg"
  name "smooly"
  desc "{DESC}"
  homepage "{REPO}"

  livecheck do
    url :url
    strategy :github_latest
  end

  auto_updates true
  depends_on macos: :monterey

  app "smooly.app"

  # The app isn't notarized yet: without this, macOS refuses to open a download from brew.
  postflight_steps do
    run "/usr/bin/xattr", args: ["-dr", "com.apple.quarantine", "{{{{appdir}}}}/smooly.app"], must_succeed: false
  end

  uninstall quit:      "com.smooly.app",
            launchctl: "com.smooly.app"

  zap trash: [
    "~/.config/smooly",
    "~/Library/Caches/com.smooly.app",
    "~/Library/LaunchAgents/com.smooly.app.plist",
    "~/Library/Preferences/com.smooly.app.plist",
  ]

  caveats <<~EOS
    smooly needs Accessibility access to see and send mouse events:
      System Settings > Privacy & Security > Accessibility > smooly
  EOS
end
''')

# ---- Scoop -----------------------------------------------------------------------------
scoop = {
    "version": v,
    "description": DESC + ".",
    "homepage": REPO,
    "license": "MIT",
    "architecture": {"64bit": {
        "url": f"{REPO}/releases/download/v{v}/smooly-{v}-portable.zip",
        "hash": a.zip,
    }},
    "bin": "smooly.exe",
    "shortcuts": [["smooly.exe", "smooly"]],
    "notes": "Scoop keeps smooly up to date: `scoop update smooly`.",
    "checkver": "github",
    "autoupdate": {"architecture": {"64bit": {
        "url": f"{REPO}/releases/download/v$version/smooly-$version-portable.zip",
    }}},
}
write("bucket/smooly.json", json.dumps(scoop, indent=4) + "\n")

# ---- AUR -------------------------------------------------------------------------------
MAINT = "# Maintainer: Nischal Dahal (broisnees) <nischaldahal01395 at gmail dot com>\n"
INSTALL = '''post_install() {
  cat <<'EOF'
smooly reads your mouse below the compositor. Once:
  sudo usermod -aG input "$USER"     # then log out and back in
  sudo modprobe uinput               # loads at boot from now on
Start it with your session:
  systemctl --user enable --now smooly
EOF
}
post_upgrade() {
  systemctl --user daemon-reload 2>/dev/null || true
  # Runs as root: it can't restart your copy. smooly 0.6.9+ restarts itself once it sees
  # the new binary; older copies keep running the old one until restarted.
  cat <<'EOF'
Restart smooly to use the new version:
  smooly --quit && smooly --background
(or, if you run it as a service: systemctl --user restart smooly)
EOF
}
'''

write("packaging/aur/smooly/PKGBUILD", MAINT + f'''pkgname=smooly
pkgver={v}
pkgrel=1
pkgdesc="{DESC}"
arch=('x86_64' 'aarch64')
url="{REPO}"
license=('MIT' 'GPL-3.0-or-later' 'OFL-1.1')   # smooly is MIT; bundled cursors are GPL-3.0 / OFL
depends=('qt6-base' 'qt6-declarative' 'qt6-svg' 'qt6-wayland' 'hicolor-icon-theme')   # qt6-wayland: native windows, no XWayland needed
makedepends=('cmake' 'ninja')
install=smooly.install
source=("$pkgname-$pkgver.tar.gz::$url/archive/v$pkgver.tar.gz")
sha256sums=('{a.source}')

build() {{
  cmake -S "$pkgname-$pkgver" -B build -G Ninja \\
    -DCMAKE_BUILD_TYPE=None -DCMAKE_INSTALL_PREFIX=/usr -DSMOOLY_UPDATER=OFF
  cmake --build build
}}

check() {{
  ctest --test-dir build --output-on-failure -E loopback   # loopback needs /dev/uinput
}}

package() {{
  DESTDIR="$pkgdir" cmake --install build
  cd "$pkgname-$pkgver/packaging/linux"
  # Older tags didn't install these through CMake.
  [ -e "$pkgdir/usr/lib/udev/rules.d/99-smooly-uinput.rules" ] || install -Dm644 99-smooly-uinput.rules "$pkgdir/usr/lib/udev/rules.d/99-smooly-uinput.rules"
  [ -e "$pkgdir/usr/lib/systemd/user/smooly.service" ] || install -Dm644 smooly.service "$pkgdir/usr/lib/systemd/user/smooly.service"
  [ -e "$pkgdir/usr/lib/modules-load.d/smooly.conf" ] || {{ install -dm755 "$pkgdir/usr/lib/modules-load.d"; echo uinput > "$pkgdir/usr/lib/modules-load.d/smooly.conf"; }}
}}
''')
write("packaging/aur/smooly/smooly.install", INSTALL)
write("packaging/aur/smooly/.SRCINFO", f'''pkgbase = smooly
\tpkgdesc = {DESC}
\tpkgver = {v}
\tpkgrel = 1
\turl = {REPO}
\tinstall = smooly.install
\tarch = x86_64
\tarch = aarch64
\tlicense = MIT\n\tlicense = GPL-3.0-or-later\n\tlicense = OFL-1.1
\tmakedepends = cmake
\tmakedepends = ninja
\tdepends = qt6-base
\tdepends = qt6-declarative
\tdepends = qt6-svg
\tdepends = qt6-wayland
\tdepends = hicolor-icon-theme
\tsource = smooly-{v}.tar.gz::{REPO}/archive/v{v}.tar.gz
\tsha256sums = {a.source}

pkgname = smooly
''')

write("packaging/aur/smooly-bin/PKGBUILD", MAINT + f'''pkgname=smooly-bin
pkgver={v}
pkgrel=1
pkgdesc="{DESC} (release build)"
arch=('x86_64')
url="{REPO}"
license=('MIT' 'GPL-3.0-or-later' 'OFL-1.1')   # smooly is MIT; bundled cursors are GPL-3.0 / OFL
depends=('hicolor-icon-theme')
provides=('smooly')
conflicts=('smooly')
options=('!strip' '!debug')
install=smooly.install
source=("smooly-$pkgver.AppImage::$url/releases/download/v$pkgver/smooly-$pkgver-x86_64.AppImage"
        "smooly-$pkgver-setup-files.tar.gz::$url/releases/download/v$pkgver/smooly-$pkgver-linux-setup-files.tar.gz")
noextract=("smooly-$pkgver.AppImage")
sha256sums=('{a.appimage}'
            '{a.setupfiles}')

prepare() {{
  chmod +x "smooly-$pkgver.AppImage"
  rm -rf squashfs-root
  "./smooly-$pkgver.AppImage" --appimage-extract >/dev/null   # no FUSE needed at run time
}}

package() {{
  install -dm755 "$pkgdir/opt/smooly" "$pkgdir/usr/bin"
  cp -a squashfs-root/. "$pkgdir/opt/smooly/"
  chmod -R u+rwX,go+rX,go-w "$pkgdir/opt/smooly"
  # A wrapper, not a symlink: AppRun finds its hooks next to $0, so through /usr/bin it
  # looked in /usr/bin/apprun-hooks/ and exited before the app started.
  printf '#!/bin/sh\\nexec /opt/smooly/AppRun "$@"\\n' > "$pkgdir/usr/bin/smooly"
  chmod 755 "$pkgdir/usr/bin/smooly"
  install -Dm644 squashfs-root/usr/share/applications/com.smooly.Smooly.desktop "$pkgdir/usr/share/applications/com.smooly.Smooly.desktop"
  install -Dm644 squashfs-root/usr/share/icons/hicolor/scalable/apps/com.smooly.Smooly.svg "$pkgdir/usr/share/icons/hicolor/scalable/apps/com.smooly.Smooly.svg"
  install -Dm644 99-smooly-uinput.rules "$pkgdir/usr/lib/udev/rules.d/99-smooly-uinput.rules"
  install -Dm644 smooly.service "$pkgdir/usr/lib/systemd/user/smooly.service"
  install -dm755 "$pkgdir/usr/lib/modules-load.d"
  echo uinput > "$pkgdir/usr/lib/modules-load.d/smooly.conf"
}}
''')
write("packaging/aur/smooly-bin/smooly.install", INSTALL)
write("packaging/aur/smooly-bin/.SRCINFO", f'''pkgbase = smooly-bin
\tpkgdesc = {DESC} (release build)
\tpkgver = {v}
\tpkgrel = 1
\turl = {REPO}
\tinstall = smooly.install
\tarch = x86_64
\tlicense = MIT\n\tlicense = GPL-3.0-or-later\n\tlicense = OFL-1.1
\tdepends = hicolor-icon-theme
\tprovides = smooly
\tconflicts = smooly
\tnoextract = smooly-{v}.AppImage
\toptions = !strip
\toptions = !debug
\tsource = smooly-{v}.AppImage::{REPO}/releases/download/v{v}/smooly-{v}-x86_64.AppImage
\tsource = smooly-{v}-setup-files.tar.gz::{REPO}/releases/download/v{v}/smooly-{v}-linux-setup-files.tar.gz
\tsha256sums = {a.appimage}
\tsha256sums = {a.setupfiles}

pkgname = smooly-bin
''')

# ---- winget ----------------------------------------------------------------------------
WG = "NischalDahal.smooly"
write(f"packaging/winget/{WG}.yaml", f'''# Winget version manifest.  Validate with:  winget validate .\\packaging\\winget
PackageIdentifier: {WG}
PackageVersion: {v}
DefaultLocale: en-US
ManifestType: version
ManifestVersion: 1.6.0
''')
write(f"packaging/winget/{WG}.installer.yaml", f'''PackageIdentifier: {WG}
PackageVersion: {v}
InstallerType: inno
Scope: machine
InstallModes:
  - interactive
  - silent
  - silentWithProgress
InstallerSwitches:
  Silent: /VERYSILENT /SUPPRESSMSGBOXES /NORESTART
  SilentWithProgress: /SILENT /SUPPRESSMSGBOXES /NORESTART
AppsAndFeaturesEntries:
  - ProductCode: '{{B2E9A6C4-3F1D-4A8E-9C7B-2D5E1F0A6B33}}_is1'
    UpgradeCode: '{{B2E9A6C4-3F1D-4A8E-9C7B-2D5E1F0A6B33}}'
Installers:
  - Architecture: x64
    InstallerUrl: {REPO}/releases/download/v{v}/smooly-{v}-setup.exe
    InstallerSha256: {a.setup.upper()}
ManifestType: installer
ManifestVersion: 1.6.0
''')
write(f"packaging/winget/{WG}.locale.en-US.yaml", f'''PackageIdentifier: {WG}
PackageVersion: {v}
PackageLocale: en-US
Publisher: Nischal Dahal
PublisherUrl: https://github.com/panelab
PackageName: smooly
PackageUrl: {REPO}
License: MIT
LicenseUrl: {REPO}/blob/master/LICENSE
ShortDescription: {DESC}.
Description: >-
  smooly makes any ordinary mouse feel like a premium one: momentum smooth
  scrolling with per-app exclusions, OS pointer speed/acceleration control,
  shake-to-locate, bundled cursor themes and sizes, and button remapping
  (Click / Double-Click / Hold / Click+Scroll / Click+Drag, including keyboard
  shortcuts and type-text macros).
Moniker: smooly
Tags:
  - mouse
  - scrolling
  - smooth-scroll
  - cursor
  - productivity
ManifestType: defaultLocale
ManifestVersion: 1.6.0
''')

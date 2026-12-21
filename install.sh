#!/bin/sh
# smooly installer for macOS and Linux.
#
#   curl -fsSL https://raw.githubusercontent.com/panelab/smooly/master/install.sh | sh
#
# macOS:   Homebrew cask if brew is installed, otherwise the dmg into /Applications.
# Arch:    the AUR package (smooly-bin) through paru or yay, otherwise the AppImage.
# NixOS:   prints the flake / module snippet (system config is yours to edit).
# Others:  the AppImage into ~/.local, a launcher, and /dev/uinput access (asks for sudo once).
#
# Environment:
#   SMOOLY_VERSION=0.6.0     install this version instead of the latest
#   SMOOLY_METHOD=appimage   skip brew / AUR and use the dmg / AppImage
#   SMOOLY_NO_SUDO=1         never call sudo (prints what to run instead)
#   SMOOLY_NO_AUTOSTART=1    don't start smooly with your session
#   SMOOLY_UNINSTALL=1       remove what this script installed (AppImage installs)
set -eu

REPO="panelab/smooly"
GH="https://github.com/$REPO"

say()  { printf '\033[1m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[33mwarning:\033[0m %s\n' "$*" >&2; }
die()  { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }
has()  { command -v "$1" >/dev/null 2>&1; }

has curl || die "curl is required"

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT INT TERM

latest_version() {
    if [ -n "${SMOOLY_VERSION:-}" ]; then echo "${SMOOLY_VERSION#v}"; return; fi
    # The /releases/latest redirect names the tag, without the API's rate limit.
    url=$(curl -fsSLI -o /dev/null -w '%{url_effective}' "$GH/releases/latest") ||
        die "couldn't reach GitHub"
    v=${url##*/tag/v}
    case "$v" in ''|*/*) die "couldn't find the latest release ($url)";; esac
    echo "$v"
}

# fetch NAME DEST: download a release asset and check it against NAME.sha256 when published.
fetch() {
    say "Downloading $1"
    curl -fL --progress-bar -o "$2" "$GH/releases/download/v$VERSION/$1" || die "download failed: $1"
    if curl -fsSL -o "$TMP/sum" "$GH/releases/download/v$VERSION/$1.sha256" 2>/dev/null; then
        want=$(cut -d' ' -f1 < "$TMP/sum")
        if has sha256sum; then got=$(sha256sum "$2" | cut -d' ' -f1)
        else got=$(shasum -a 256 "$2" | cut -d' ' -f1); fi
        [ "$want" = "$got" ] || die "checksum mismatch for $1"
    else
        say "No checksum published for $1: installing it unchecked"
    fi
}

as_root() {
    if [ "$(id -u)" = 0 ]; then "$@"; return; fi
    if [ -n "${SMOOLY_NO_SUDO:-}" ] || ! has sudo; then return 1; fi
    sudo "$@"
}

# ---------------------------------------------------------------- macOS
install_macos() {
    if [ "${SMOOLY_METHOD:-}" != appimage ] && has brew; then
        say "Installing with Homebrew"
        brew tap "$REPO" "$GH" >/dev/null
        brew install --cask "$REPO/smooly"
    else
        VERSION=$(latest_version)
        dmg="$TMP/smooly.dmg"
        fetch "smooly-$VERSION-macos.dmg" "$dmg"
        mnt="$TMP/mnt"; mkdir -p "$mnt"
        hdiutil attach -nobrowse -quiet -mountpoint "$mnt" "$dmg"
        osascript -e 'quit app "smooly"' >/dev/null 2>&1 || true
        dest=/Applications
        [ -w "$dest" ] || dest="$HOME/Applications"
        mkdir -p "$dest"
        rm -rf "$dest/smooly.app"
        ditto "$mnt/smooly.app" "$dest/smooly.app"
        hdiutil detach -quiet "$mnt" || true
        # The app is ad-hoc signed; downloaded with curl it carries no quarantine, but be sure.
        xattr -dr com.apple.quarantine "$dest/smooly.app" 2>/dev/null || true
        say "Installed $dest/smooly.app ($VERSION)"
        open "$dest/smooly.app"
    fi
    echo
    echo "smooly needs Accessibility access: System Settings > Privacy & Security > Accessibility."
    echo "It keeps itself up to date (Check for Updates… in its menu)."
}

# ---------------------------------------------------------------- NixOS
install_nixos() {
    cat <<EOF
NixOS: add smooly to your system flake.

  inputs.smooly.url = "github:$REPO";

  # in your nixosSystem modules:
  smooly.nixosModules.default
  {
    programs.smooly.enable = true;                 # app, udev rule, uinput, user service
    users.users.<you>.extraGroups = [ "input" ];   # optional: keyboard combinations
  }

then: sudo nixos-rebuild switch, and log out and back in.

Just trying it: nix run github:$REPO   (needs the input group and /dev/uinput access)
EOF
}

# ---------------------------------------------------------------- Linux setup shared by AUR / AppImage
uinput_access() {
    rule=/etc/udev/rules.d/99-smooly-uinput.rules
    mice=/etc/udev/rules.d/70-smooly-mice.rules
    # Mice (not keyboards) readable by whoever sits at the computer: smooly works at once,
    # before the input group (which keyboard combinations need) applies at the next login.
    if [ "${1:-}" = rule ] && [ ! -e "$mice" ] && [ ! -e /usr/lib/udev/rules.d/70-smooly-mice.rules ]; then
        cat > "$TMP/mice" <<'MICE'
# smooly: let the person at the computer read their mice and create smooly's virtual
# mouse, without joining the `input` group. Keyboards are left alone.
# logind turns the uaccess tag into an ACL for the active session, so this file has to
# sort before 73-seat-late.rules.
SUBSYSTEM=="input", KERNEL=="event*", ENV{ID_INPUT_MOUSE}=="1", ENV{ID_INPUT_TOUCHPAD}!="1", ENV{ID_INPUT_KEYBOARD}!="1", TAG+="uaccess"
KERNEL=="uinput", SUBSYSTEM=="misc", TAG+="uaccess", OPTIONS+="static_node=uinput"
MICE
        if as_root install -Dm644 "$TMP/mice" "$mice"; then MICE_RULE=1; fi
    fi
    need_group=1
    id -nG "$(id -un)" | tr ' ' '\n' | grep -qx input && need_group=0
    if [ "$need_group" = 0 ] && [ -w /dev/uinput ]; then return; fi
    say "Giving $(id -un) access to the mouse (input group, /dev/uinput)"
    if [ "${1:-}" = rule ] && [ ! -e "$rule" ] && [ ! -e /usr/lib/udev/rules.d/99-smooly-uinput.rules ]; then
        printf '%s\n' 'KERNEL=="uinput", GROUP="input", MODE="0660", OPTIONS+="static_node=uinput"' > "$TMP/rule"
        as_root install -Dm644 "$TMP/rule" "$rule" || { warn "run as root: install the udev rule from $GH"; }
    fi
    if [ ! -e /etc/modules-load.d/smooly.conf ] && [ ! -e /usr/lib/modules-load.d/smooly.conf ]; then
        echo uinput > "$TMP/mod"
        as_root install -Dm644 "$TMP/mod" /etc/modules-load.d/smooly.conf || true
    fi
    as_root modprobe uinput 2>/dev/null || true
    as_root udevadm control --reload-rules 2>/dev/null || true
    as_root udevadm trigger --subsystem-match=misc --sysname-match=uinput 2>/dev/null || true
    as_root udevadm trigger --subsystem-match=input --action=change 2>/dev/null || true
    [ -e /usr/lib/udev/rules.d/70-smooly-mice.rules ] && MICE_RULE=1   # the package's copy
    if [ "$need_group" = 1 ]; then
        if as_root usermod -aG input "$(id -un)"; then
            RELOGIN=1
        else
            warn "add yourself to the input group:  sudo usermod -aG input $(id -un)"
        fi
    fi
}

autostart() {   # $1 = ExecStart command
    [ -n "${SMOOLY_NO_AUTOSTART:-}" ] && return
    if has systemctl && systemctl --user show-environment >/dev/null 2>&1; then
        if [ -n "${1:-}" ]; then
            unit="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/smooly.service"
            mkdir -p "$(dirname "$unit")"
            cat > "$unit" <<EOF
[Unit]
Description=smooly — momentum scrolling and mouse buttons
Documentation=$GH
PartOf=graphical-session.target
After=graphical-session.target

[Service]
Type=simple
ExecStart="$1" --background
Restart=on-failure
RestartSec=2
TimeoutStopSec=5

[Install]
WantedBy=graphical-session.target
EOF
            systemctl --user daemon-reload
        fi
        systemctl --user enable smooly.service >/dev/null 2>&1 &&
            say "smooly will start with your session"
        if [ -z "${RELOGIN:-}" ] || [ -n "${MICE_RULE:-}" ]; then systemctl --user restart smooly.service 2>/dev/null || true; fi
    fi
}

finish_linux() {
    echo
    if [ -n "${RELOGIN:-}" ]; then
        if [ -n "${MICE_RULE:-}" ]; then
            echo "smooly is smoothing your mouse now. Log out and back in once for keyboard combinations (you were added to the input group)."
        else
            echo "Log out and back in once (you were added to the input group), then smooly starts by itself."
        fi
    else
        echo "Open smooly from your app launcher, or run: smooly"
    fi
}

# ---------------------------------------------------------------- Arch / Omarchy / Manjaro / EndeavourOS
install_aur() {
    helper=""
    for h in paru yay; do has "$h" && { helper=$h; break; }; done
    [ -n "$helper" ] || return 1
    curl -fsSL "https://aur.archlinux.org/rpc/v5/info?arg[]=smooly-bin" 2>/dev/null |
        grep -q '"resultcount":[1-9]' || return 1
    say "Installing smooly-bin from the AUR with $helper"
    # Run from a pipe, the helper's questions would read the script itself: ask on the terminal.
    if [ -r /dev/tty ]; then "$helper" -S --needed smooly-bin </dev/tty; else "$helper" -S --needed smooly-bin; fi ||
        die "$helper couldn't install smooly-bin. Run it again, or set SMOOLY_METHOD=appimage"
    uinput_access   # the package ships the udev rule; this adds the group
    autostart ""
    finish_linux
}

# ---------------------------------------------------------------- AppImage, any distribution
APPDIR="${XDG_DATA_HOME:-$HOME/.local/share}/smooly"
BINDIR="$HOME/.local/bin"

install_appimage() {
    case "$(uname -m)" in
        x86_64|amd64) ;;
        *) die "the AppImage is x86_64 only. On $(uname -m), build from source: $GH#building" ;;
    esac
    VERSION=$(latest_version)
    mkdir -p "$APPDIR" "$BINDIR"
    img="$APPDIR/smooly.AppImage"
    fetch "smooly-$VERSION-x86_64.AppImage" "$TMP/smooly.AppImage"
    chmod 755 "$TMP/smooly.AppImage"
    pkill -x smooly 2>/dev/null || true
    mv -f "$TMP/smooly.AppImage" "$img"

    # Without FUSE 2 an AppImage can't mount itself: unpack it instead (updates then come
    # from re-running this script rather than from inside the app).
    if { ldconfig -p 2>/dev/null || /sbin/ldconfig -p 2>/dev/null; } | grep -q 'libfuse\.so\.2'; then
        target="$img"
        rm -rf "$APPDIR/app"
    else
        say "FUSE 2 isn't installed; unpacking the AppImage"
        (cd "$APPDIR" && rm -rf squashfs-root app && "$img" --appimage-extract >/dev/null && mv squashfs-root app)
        rm -f "$img"
        target="$APPDIR/app/AppRun"
    fi

    cat > "$BINDIR/smooly" <<EOF
#!/bin/sh
exec "$target" "\$@"
EOF
    chmod 755 "$BINDIR/smooly"

    # Launcher entry and icon.
    icondir="${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps"
    appsdir="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
    mkdir -p "$icondir" "$appsdir"
    if [ -f "$APPDIR/app/com.smooly.Smooly.svg" ]; then
        cp "$APPDIR/app/com.smooly.Smooly.svg" "$icondir/"
    else
        (cd "$TMP" && "$img" --appimage-extract com.smooly.Smooly.svg >/dev/null 2>&1 &&
            cp -L squashfs-root/com.smooly.Smooly.svg "$icondir/") || true
    fi
    cat > "$appsdir/com.smooly.Smooly.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=smooly
GenericName=Mouse settings
Comment=Smooth scrolling, button remapping and gestures for any mouse
Exec=$BINDIR/smooly
Icon=com.smooly.Smooly
Terminal=false
Categories=Settings;HardwareSettings;Utility;
Keywords=mouse;scroll;smooth;buttons;gestures;
StartupWMClass=smooly
EOF
    if has update-desktop-database; then update-desktop-database "$appsdir" 2>/dev/null || true; fi
    say "Installed smooly $VERSION to $APPDIR"
    case ":$PATH:" in *":$BINDIR:"*) ;; *) warn "$BINDIR isn't on your PATH";; esac

    uinput_access rule
    autostart "$BINDIR/smooly"
    finish_linux
}

uninstall_appimage() {
    if has systemctl; then
        systemctl --user disable --now smooly.service 2>/dev/null || true
        rm -f "${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/smooly.service"
        systemctl --user daemon-reload 2>/dev/null || true
    fi
    pkill -x smooly 2>/dev/null || true
    rm -rf "$APPDIR" "$BINDIR/smooly" \
        "${XDG_DATA_HOME:-$HOME/.local/share}/applications/com.smooly.Smooly.desktop" \
        "${XDG_DATA_HOME:-$HOME/.local/share}/icons/hicolor/scalable/apps/com.smooly.Smooly.svg"
    say "Removed smooly. Your settings are in ${XDG_CONFIG_HOME:-$HOME/.config}/smooly."
    echo "System files (if you want them gone): /etc/udev/rules.d/99-smooly-uinput.rules /etc/udev/rules.d/70-smooly-mice.rules /etc/modules-load.d/smooly.conf"
}

# ---------------------------------------------------------------- main
case "$(uname -s)" in
    Darwin)
        [ -n "${SMOOLY_UNINSTALL:-}" ] && die "on macOS: brew uninstall --cask smooly, or drag smooly.app to the Trash"
        install_macos ;;
    Linux)
        if [ -n "${SMOOLY_UNINSTALL:-}" ]; then uninstall_appimage; exit 0; fi
        if [ -e /etc/NIXOS ]; then install_nixos; exit 0; fi
        if [ "${SMOOLY_METHOD:-}" != appimage ] && has pacman && install_aur; then exit 0; fi
        install_appimage ;;
    MINGW*|MSYS*|CYGWIN*)
        die "on Windows, in PowerShell:  irm https://raw.githubusercontent.com/$REPO/master/install.ps1 | iex" ;;
    *)  die "unsupported system: $(uname -s)" ;;
esac

#!/usr/bin/env bash
# Copies Qt runtime plugins and shared-library dependencies into a release bundle
# so DrishtiRemote and the bundled DrishtiRelay run without distro Qt packages.
#
# Supported layouts:
#   app bundle:   bin/DrishtiRemote + relay/DrishtiRelay -> lib/ + plugins/ + bin/qt.conf
#   relay bundle: DrishtiRelay                         -> lib/
set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "Usage: $0 <bundle-directory>" >&2
    exit 1
fi

BUNDLE_DIR="$(cd "$1" && pwd)"
LIB_DIR="$BUNDLE_DIR/lib"

if ! command -v patchelf >/dev/null 2>&1; then
    echo "patchelf is required to make the release bundle self-contained." >&2
    exit 1
fi

MODE=""
if [[ -x "$BUNDLE_DIR/bin/DrishtiRemote" && -x "$BUNDLE_DIR/relay/DrishtiRelay" ]]; then
    MODE="app"
elif [[ -x "$BUNDLE_DIR/DrishtiRelay" ]]; then
    MODE="relay"
else
    echo "The bundle is missing bin/DrishtiRemote + relay/DrishtiRelay (app) or DrishtiRelay (relay)." >&2
    exit 1
fi

mkdir -p "$LIB_DIR"

resolve_qt_plugins() {
    if [[ -n "${QT_PLUGIN_DIR:-}" ]]; then
        printf '%s\n' "$QT_PLUGIN_DIR"
        return 0
    fi
    local tool query output
    for tool in qmake6 qmake qtpaths6 qtpaths; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            continue
        fi
        if [[ "$tool" == qtpaths* ]]; then
            query="--query"
        else
            query="-query"
        fi
        output="$("$tool" "$query" QT_INSTALL_PLUGINS 2>/dev/null || true)"
        output="${output//$'\r'/}"
        if [[ -n "$output" && -d "$output" ]]; then
            printf '%s\n' "$output"
            return 0
        fi
    done
    local multiarch candidate
    multiarch="$(uname -m)-linux-gnu"
    for candidate in \
        "/usr/lib/${multiarch}/qt6/plugins" \
        "/usr/lib64/qt6/plugins" \
        "/usr/lib/qt6/plugins"; do
        if [[ -d "$candidate/platforms" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

copy_plugin() {
    local relative="$1"
    local source="$QT_PLUGINS/$relative"
    if [[ -f "$source" ]]; then
        install -Dm755 "$source" "$PLUGIN_OUT/$relative"
    fi
}

if [[ "$MODE" == "app" ]]; then
    BIN_DIR="$BUNDLE_DIR/bin"
    RELAY_DIR="$BUNDLE_DIR/relay"
    PLUGIN_OUT="$BUNDLE_DIR/plugins"

    QT_PLUGINS="$(resolve_qt_plugins)" || {
        echo "Could not locate the Qt 6 plugin directory; set QT_PLUGIN_DIR." >&2
        exit 1
    }
    if [[ ! -d "$QT_PLUGINS" ]]; then
        echo "Qt plugin directory does not exist: $QT_PLUGINS" >&2
        exit 1
    fi
    mkdir -p "$PLUGIN_OUT"

    # Platform plugins: X11/XWayland, native Wayland when the distro package provides it,
    # and offscreen for headless verification.
    for plugin in \
        platforms/libqxcb.so \
        platforms/libqoffscreen.so \
        platforms/libqminimal.so \
        imageformats/libqjpeg.so \
        imageformats/libqsvg.so \
        imageformats/libqgif.so \
        imageformats/libqico.so \
        iconengines/libqsvgicon.so \
        xcbglintegrations/libqxcb-glx-integration.so \
        xcbglintegrations/libqxcb-egl-integration.so \
        platforminputcontexts/libcomposeplatforminputcontextplugin.so; do
        copy_plugin "$plugin"
    done

    # Qt's Wayland platform plugins exist either as one libqwayland.so (older/newer
    # layouts) or as libqwayland-generic.so + libqwayland-egl.so (Ubuntu 24.04 Qt 6.4).
    if [[ -d "$QT_PLUGINS/platforms" ]]; then
        while IFS= read -r -d '' source; do
            relative="${source#"$QT_PLUGINS"/}"
            install -Dm755 "$source" "$PLUGIN_OUT/$relative"
        done < <(find "$QT_PLUGINS/platforms" -maxdepth 1 -type f -name 'libqwayland*.so' -print0)
    fi

    # The Wayland platform plugin loads shell, decoration, and graphics integration
    # plugins dynamically. They are small and only present when qt6-wayland is installed.
    for subdir in wayland-decoration-client wayland-graphics-integration-client wayland-shell-integration; do
        if [[ -d "$QT_PLUGINS/$subdir" ]]; then
            while IFS= read -r -d '' source; do
                relative="${source#"$QT_PLUGINS"/}"
                install -Dm755 "$source" "$PLUGIN_OUT/$relative"
            done < <(find "$QT_PLUGINS/$subdir" -maxdepth 1 -type f -name '*.so' -print0)
        fi
    done

    if [[ ! -f "$PLUGIN_OUT/platforms/libqxcb.so" && ! -f "$PLUGIN_OUT/platforms/libqwayland.so" \
        && ! -f "$PLUGIN_OUT/platforms/libqwayland-generic.so" && ! -f "$PLUGIN_OUT/platforms/libqwayland-egl.so" ]]; then
        echo "No Qt X11 or Wayland platform plugin was found under $QT_PLUGINS." >&2
        exit 1
    fi

    # Qt resolves Prefix/Plugins relative to the directory containing qt.conf, so the
    # bundle keeps the same bin/ + lib/ + plugins/ layout for tarballs and AppImage.
    cat > "$BIN_DIR/qt.conf" <<'EOF'
[Paths]
Prefix=..
Plugins=plugins
Libraries=lib
EOF
fi

# Libraries that must come from the host system (glibc, graphics drivers, display
# server, audio daemon, and other ABI-sensitive base libraries). This mirrors the
# AppImage excludelist plus libwayland-client.
declare -A EXCLUDED=()
for name in \
    ld-linux.so.2 ld-linux-x86-64.so.2 ld-linux-aarch64.so.1 \
    libanl.so.1 libBrokenLocale.so.1 libcidn.so.1 libc.so.6 libdl.so.2 \
    libm.so.6 libmvec.so.1 libnss_compat.so.2 libnss_dns.so.2 libnss_files.so.2 \
    libnss_hesiod.so.2 libnss_nisplus.so.2 libnss_nis.so.2 libpthread.so.0 \
    libresolv.so.2 librt.so.1 libthread_db.so.1 libutil.so.1 libstdc++.so.6 \
    libGL.so.1 libEGL.so.1 libGLdispatch.so.0 libGLX.so.0 libOpenGL.so.0 \
    libdrm.so.2 libglapi.so.0 libgbm.so.1 libxcb.so.1 libX11.so.6 libX11-xcb.so.1 \
    libwayland-client.so.0 libasound.so.2 libfontconfig.so.1 libfreetype.so.6 \
    libharfbuzz.so.0 libcom_err.so.2 libexpat.so.1 libgcc_s.so.1 libgpg-error.so.0 \
    libICE.so.6 libSM.so.6 libusb-1.0.so.0 libuuid.so.1 libz.so.1 libjack.so.0 \
    libpipewire-0.3.so.0 libxcb-dri3.so.0 libxcb-dri2.so.0 libfribidi.so.0 \
    libgmp.so.10; do
    EXCLUDED["$name"]=1
done

copy_needed_libs() {
    local elf="$1" line="" local_path="" soname=""
    while IFS= read -r line; do
        local_path=""
        if [[ "$line" =~ ^[[:space:]]*[^[:space:]]+[[:space:]]+=\>[[:space:]]+(/[^[:space:]]+) ]]; then # ldd "name => /path"
            local_path="${BASH_REMATCH[1]}"
        elif [[ "$line" =~ ^[[:space:]]*(/[^[:space:]]+) ]]; then
            local_path="${BASH_REMATCH[1]}"
        else
            continue
        fi
        if [[ -z "$local_path" || ! -e "$local_path" ]]; then
            continue
        fi
        soname="$(basename "$local_path")"
        if [[ -n "${EXCLUDED[$soname]:-}" ]]; then
            continue
        fi
        if [[ ! -e "$LIB_DIR/$soname" ]]; then
            cp -L "$local_path" "$LIB_DIR/$soname"
            chmod 0755 "$LIB_DIR/$soname"
        fi
    done < <(ldd "$elf" 2>/dev/null || true)
}

declare -a ELF_FILES=()
if [[ "$MODE" == "app" ]]; then
    ELF_FILES+=("$BIN_DIR/DrishtiRemote" "$RELAY_DIR/DrishtiRelay")
    while IFS= read -r -d '' file; do
        ELF_FILES+=("$file")
    done < <(find "$PLUGIN_OUT" -type f -name '*.so' -print0)
else
    ELF_FILES+=("$BUNDLE_DIR/DrishtiRelay")
fi
if [[ ${#ELF_FILES[@]} -eq 0 ]]; then
    echo "No runtime binaries were found to bundle." >&2
    exit 1
fi

for elf in "${ELF_FILES[@]}"; do
    copy_needed_libs "$elf"
done

if [[ "$MODE" == "app" ]]; then
    for elf in "$BIN_DIR/DrishtiRemote" "$RELAY_DIR/DrishtiRelay"; do
        patchelf --set-rpath '$ORIGIN/../lib' "$elf"
    done
    while IFS= read -r -d '' plugin; do
        patchelf --set-rpath '$ORIGIN/../../lib' "$plugin"
    done < <(find "$PLUGIN_OUT" -type f -name '*.so' -print0)
else
    patchelf --set-rpath '$ORIGIN/lib' "$BUNDLE_DIR/DrishtiRelay"
fi
while IFS= read -r -d '' library; do
    patchelf --set-rpath '$ORIGIN' "$library"
done < <(find "$LIB_DIR" -maxdepth 1 -type f -name '*.so*' -print0)

check_bundle_elf() {
    local elf="$1" lib_dir="$2" output="" line="" path="" resolved=""
    if ! output="$(ldd "$elf" 2>&1)"; then
        echo "Could not inspect shared libraries for $elf:" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    if grep -q 'not found' <<<"$output"; then
        echo "The bundled binary still has unresolved shared libraries: $elf" >&2
        printf '%s\n' "$output" >&2
        exit 1
    fi
    while IFS= read -r line; do
        if [[ "$line" != *libQt6Core.so* || "$line" != *"=>"* ]]; then
            continue
        fi
        path="${line#*=> }"
        if [[ "$path" =~ ^(.+)[[:space:]]+\(0x[0-9a-fA-F]+\)$ ]]; then
            path="${BASH_REMATCH[1]}"
        fi
        resolved="$(readlink -f -- "$path" 2>/dev/null || true)"
        if [[ "$(dirname -- "$resolved")" == "$lib_dir" ]]; then
            return 0
        fi
    done <<<"$output"
    echo "The bundle is not loading its own Qt libraries: $elf" >&2
    printf '%s\n' "$output" >&2
    exit 1
}

if [[ "$MODE" == "app" ]]; then
    check_bundle_elf "$BIN_DIR/DrishtiRemote" "$LIB_DIR"
    check_bundle_elf "$RELAY_DIR/DrishtiRelay" "$LIB_DIR"
else
    check_bundle_elf "$BUNDLE_DIR/DrishtiRelay" "$LIB_DIR"
fi

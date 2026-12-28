#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${1:-${ROOT_DIR}/build}"
OUT_DIR="${2:-${ROOT_DIR}/dist}"
VERSION="${VERSION:-1.0.0}"
TAG_VER="${TAG_VER:-1.0}"
BUILD_APPIMAGE="${BUILD_APPIMAGE:-0}"

UNAME_M="$(uname -m)"
case "${UNAME_M}" in
    x86_64|amd64)
        ARCH_LABEL="x64"
        DEB_ARCH="amd64"
        APPIMAGE_ARCH="x86_64"
        ;;
    aarch64|arm64)
        ARCH_LABEL="arm64"
        DEB_ARCH="arm64"
        APPIMAGE_ARCH="aarch64"
        ;;
    *)
        ARCH_LABEL="${UNAME_M}"
        DEB_ARCH="${UNAME_M}"
        APPIMAGE_ARCH="${UNAME_M}"
        ;;
esac

BIN_PATH="${BUILD_DIR}/tailremote-qt"
if [[ ! -x "${BIN_PATH}" ]]; then
    echo "Error: compiled binary not found at ${BIN_PATH}" >&2
    exit 1
fi

mkdir -p "${OUT_DIR}"
WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT

# 1. Portable tarball (lightweight, distro-native Qt6 + 1-click install.sh)
TAR_STAGE="${WORK_DIR}/tailremote-qt-v${TAG_VER}-linux-${ARCH_LABEL}"
mkdir -p "${TAR_STAGE}"
cp "${BIN_PATH}" "${TAR_STAGE}/tailremote-qt"
strip --strip-unneeded "${TAR_STAGE}/tailremote-qt" || true
cp "${ROOT_DIR}/packaging/linux/tailremote-qt.desktop" "${TAR_STAGE}/tailremote-qt.desktop"
cp "${ROOT_DIR}/packaging/tailremote-qt.svg" "${TAR_STAGE}/tailremote-qt.svg"
cp "${ROOT_DIR}/packaging/tailremote-qt.png" "${TAR_STAGE}/tailremote-qt.png"
cp "${ROOT_DIR}/README.md" "${TAR_STAGE}/README.md"
cp "${ROOT_DIR}/LICENSE" "${TAR_STAGE}/LICENSE"

cat > "${TAR_STAGE}/install.sh" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BIN_DEST="${HOME}/.local/bin"
APP_DEST="${HOME}/.local/share/applications"
ICON_DEST="${HOME}/.local/share/icons/hicolor/scalable/apps"
mkdir -p "${BIN_DEST}" "${APP_DEST}" "${ICON_DEST}"
install -m 755 "${DIR}/tailremote-qt" "${BIN_DEST}/tailremote-qt"
install -m 644 "${DIR}/tailremote-qt.svg" "${ICON_DEST}/tailremote-qt.svg"
sed "s|^Exec=.*|Exec=${BIN_DEST}/tailremote-qt %u|" "${DIR}/tailremote-qt.desktop" > "${APP_DEST}/tailremote-qt.desktop"
echo "Installed to ${BIN_DEST}/tailremote-qt and ${APP_DEST}/tailremote-qt.desktop"
EOF
chmod +x "${TAR_STAGE}/install.sh"

TAR_FILE="${OUT_DIR}/tailremote-qt-v${TAG_VER}-linux-${ARCH_LABEL}.tar.gz"
tar -C "${WORK_DIR}" -czf "${TAR_FILE}" "tailremote-qt-v${TAG_VER}-linux-${ARCH_LABEL}"
echo "Created ${TAR_FILE}"

# 2. Debian / Ubuntu .deb package (when dpkg-deb is present)
if command -v dpkg-deb >/dev/null 2>&1; then
    DEB_STAGE="${WORK_DIR}/deb"
    mkdir -p "${DEB_STAGE}/DEBIAN" \
             "${DEB_STAGE}/usr/bin" \
             "${DEB_STAGE}/usr/share/applications" \
             "${DEB_STAGE}/usr/share/icons/hicolor/scalable/apps" \
             "${DEB_STAGE}/usr/share/icons/hicolor/256x256/apps"
    install -m 755 "${BIN_PATH}" "${DEB_STAGE}/usr/bin/tailremote-qt"
    strip --strip-unneeded "${DEB_STAGE}/usr/bin/tailremote-qt" || true
    install -m 644 "${ROOT_DIR}/packaging/linux/tailremote-qt.desktop" "${DEB_STAGE}/usr/share/applications/tailremote-qt.desktop"
    install -m 644 "${ROOT_DIR}/packaging/tailremote-qt.svg" "${DEB_STAGE}/usr/share/icons/hicolor/scalable/apps/tailremote-qt.svg"
    install -m 644 "${ROOT_DIR}/packaging/tailremote-qt.png" "${DEB_STAGE}/usr/share/icons/hicolor/256x256/apps/tailremote-qt.png"

    cat > "${DEB_STAGE}/DEBIAN/control" <<EOF
Package: tailremote-qt
Version: ${VERSION}
Section: net
Priority: optional
Architecture: ${DEB_ARCH}
Maintainer: TailRemote Qt Contributors
Depends: libqt6core6t64 | libqt6core6, libqt6gui6t64 | libqt6gui6, libqt6widgets6t64 | libqt6widgets6, libqt6network6t64 | libqt6network6, libqt6websockets6, libqt6webenginewidgets6, libqt6webenginecore6, libqt6svg6, libwayland-client0
Recommends: tailscale
Description: Native Qt6 remote desktop client for TailRemote
 Moonlight-inspired native Linux client for TailRemote with Wayland/X11 OS
 shortcut capture, evdev scancodes, hardware decoding, and diagnostic logs.
EOF

    DEB_FILE="${OUT_DIR}/tailremote-qt-v${TAG_VER}-linux-${DEB_ARCH}.deb"
    dpkg-deb --root-owner-group --build "${DEB_STAGE}" "${DEB_FILE}"
    echo "Created ${DEB_FILE}"
fi

# 3. Portable self-contained AppImage (optional via BUILD_APPIMAGE=1)
if [[ "${BUILD_APPIMAGE}" == "1" ]]; then
    APPDIR="${WORK_DIR}/AppDir"
    mkdir -p "${APPDIR}/usr/bin" \
             "${APPDIR}/usr/share/applications" \
             "${APPDIR}/usr/share/icons/hicolor/256x256/apps" \
             "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

    install -m 755 "${BIN_PATH}" "${APPDIR}/usr/bin/tailremote-qt"
    strip --strip-unneeded "${APPDIR}/usr/bin/tailremote-qt" || true
    install -m 644 "${ROOT_DIR}/packaging/linux/tailremote-qt.desktop" "${APPDIR}/usr/share/applications/tailremote-qt.desktop"
    install -m 644 "${ROOT_DIR}/packaging/tailremote-qt.png" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/tailremote-qt.png"
    install -m 644 "${ROOT_DIR}/packaging/tailremote-qt.svg" "${APPDIR}/usr/share/icons/hicolor/scalable/apps/tailremote-qt.svg"

    TOOLS_DIR="${WORK_DIR}/tools"
    mkdir -p "${TOOLS_DIR}"
    wget -q -O "${TOOLS_DIR}/linuxdeploy.AppImage" \
        "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${APPIMAGE_ARCH}.AppImage"
    wget -q -O "${TOOLS_DIR}/linuxdeploy-plugin-qt.AppImage" \
        "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-${APPIMAGE_ARCH}.AppImage"
    wget -q -O "${TOOLS_DIR}/linuxdeploy-plugin-appimage.AppImage" \
        "https://github.com/linuxdeploy/linuxdeploy-plugin-appimage/releases/download/continuous/linuxdeploy-plugin-appimage-${APPIMAGE_ARCH}.AppImage"
    chmod +x "${TOOLS_DIR}"/*.AppImage

    QT_BIN_QMAKE="$(command -v qmake6 || find /usr/lib -name qmake6 -o -name qmake 2>/dev/null | head -n1)"
    export QMAKE="${QT_BIN_QMAKE}"
    export APPIMAGE_EXTRACT_AND_RUN=1
    export NO_STRIP=true
    export LDAI_OUTPUT="${OUT_DIR}/TailRemote-Qt-v${TAG_VER}-linux-${APPIMAGE_ARCH}.AppImage"

    # Step A: Populate AppDir with Qt libs & plugins
    "${TOOLS_DIR}/linuxdeploy.AppImage" \
        --appdir "${APPDIR}" \
        --executable "${APPDIR}/usr/bin/tailremote-qt" \
        --desktop-file "${APPDIR}/usr/share/applications/tailremote-qt.desktop" \
        --icon-file "${APPDIR}/usr/share/icons/hicolor/256x256/apps/tailremote-qt.png" \
        --plugin qt

    # Step B: Ensure QtWebEngineProcess + Chromium pak/icu resources exist in AppDir
    if [[ -z "$(find "${APPDIR}" -name QtWebEngineProcess 2>/dev/null | head -n1)" ]]; then
        WEBPROC_SRC="$(find /usr/lib -name QtWebEngineProcess 2>/dev/null | head -n1 || true)"
        if [[ -n "${WEBPROC_SRC}" ]]; then
            mkdir -p "${APPDIR}/usr/lib/qt6/libexec" "${APPDIR}/usr/libexec"
            install -m 755 "${WEBPROC_SRC}" "${APPDIR}/usr/lib/qt6/libexec/QtWebEngineProcess"
            install -m 755 "${WEBPROC_SRC}" "${APPDIR}/usr/libexec/QtWebEngineProcess"
        fi
    fi
    if [[ -z "$(find "${APPDIR}" -name icudtl.dat 2>/dev/null | head -n1)" ]]; then
        ICU_DIR="$(find /usr/share /usr/lib -type f -name icudtl.dat -exec dirname {} \; 2>/dev/null | head -n1 || true)"
        if [[ -n "${ICU_DIR}" ]]; then
            mkdir -p "${APPDIR}/usr/share/qt6/resources"
            cp -f "${ICU_DIR}"/* "${APPDIR}/usr/share/qt6/resources/" || true
        fi
    fi

    # Step C: Pack AppImage
    "${TOOLS_DIR}/linuxdeploy.AppImage" \
        --appdir "${APPDIR}" \
        --desktop-file "${APPDIR}/usr/share/applications/tailremote-qt.desktop" \
        --icon-file "${APPDIR}/usr/share/icons/hicolor/256x256/apps/tailremote-qt.png" \
        --output appimage

    chmod +x "${LDAI_OUTPUT}"
    echo "Created ${LDAI_OUTPUT}"
fi

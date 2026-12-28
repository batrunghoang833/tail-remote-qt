#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"

echo "==> Building tailremote-qt (Release)..."
cmake -S "${SCRIPT_DIR}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release
cmake --build "${BUILD_DIR}" -j"$(nproc)"

BIN_DEST="${HOME}/.local/bin"
APP_DEST="${HOME}/.local/share/applications"
mkdir -p "${BIN_DEST}" "${APP_DEST}"

install -m 755 "${BUILD_DIR}/tailremote-qt" "${BIN_DEST}/tailremote-qt"

cat > "${APP_DEST}/tailremote-qt.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=TailRemote Qt
GenericName=Remote Desktop Client
Comment=Native low-latency TailRemote client with Moonlight-style shortcut capture
Exec=${BIN_DEST}/tailremote-qt %u
Icon=tailremote
Terminal=false
Categories=Network;RemoteAccess;
StartupWMClass=tailremote-qt
EOF

echo "==> Installed successfully!"
echo "    Binary  : ${BIN_DEST}/tailremote-qt"
echo "    Desktop : ${APP_DEST}/tailremote-qt.desktop"

#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD_DIR="${1:-${ROOT_DIR}/build-win-arm64}"
OUT_ZIP="${2:-${ROOT_DIR}/dist/TailRemote-Qt-v1.0-windows-arm64.zip}"
PREFIX="/clangarm64"

EXE_PATH="${BUILD_DIR}/tailremote-qt.exe"
if [[ ! -f "${EXE_PATH}" ]]; then
    echo "Error: ${EXE_PATH} not found" >&2
    exit 1
fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "${WORK_DIR}"' EXIT
DIST_DIR="${WORK_DIR}/TailRemote-Qt-Windows-ARM64"
mkdir -p "${DIST_DIR}"

cp "${EXE_PATH}" "${DIST_DIR}/tailremote-qt.exe"
cp "${ROOT_DIR}/README.md" "${DIST_DIR}/README.md"
cp "${ROOT_DIR}/LICENSE" "${DIST_DIR}/LICENSE"

# Run windeployqt for Qt6 under CLANGARM64
WINDEPLOYQT="$(command -v windeployqt-qt6 || command -v windeployqt6 || find "${PREFIX}/bin" -maxdepth 1 -name '*windeployqt*.exe' | head -n1)"
if [[ -n "${WINDEPLOYQT}" ]]; then
    "${WINDEPLOYQT}" --release --no-opengl-sw --dir "${DIST_DIR}" "${DIST_DIR}/tailremote-qt.exe" || true
fi

# Ensure QtWebEngineProcess.exe and Chromium resources/locales are bundled cleanly
WEBPROC="$(find "${PREFIX}" -name 'QtWebEngineProcess.exe' 2>/dev/null | head -n1 || true)"
if [[ -n "${WEBPROC}" ]]; then
    cp -f "${WEBPROC}" "${DIST_DIR}/QtWebEngineProcess.exe"
else
    echo "Error: QtWebEngineProcess.exe not found under ${PREFIX}" >&2
    exit 1
fi

RES_DIR="$(find "${PREFIX}" -type f -name 'icudtl.dat' -exec dirname {} \; 2>/dev/null | head -n1 || true)"
if [[ -n "${RES_DIR}" ]]; then
    mkdir -p "${DIST_DIR}/resources"
    cp -f "${RES_DIR}"/* "${DIST_DIR}/resources/" || true
fi

LOC_DIR="$(find "${PREFIX}" -type d -name 'qtwebengine_locales' 2>/dev/null | head -n1 || true)"
if [[ -n "${LOC_DIR}" ]]; then
    mkdir -p "${DIST_DIR}/translations/qtwebengine_locales"
    cp -f "${LOC_DIR}"/* "${DIST_DIR}/translations/qtwebengine_locales/" || true
fi

# Ensure essential Qt plugins are present
for plug in platforms styles imageformats iconengines tls networkinformation; do
    SRC_PLUG="${PREFIX}/share/qt6/plugins/${plug}"
    if [[ -d "${SRC_PLUG}" ]]; then
        mkdir -p "${DIST_DIR}/plugins/${plug}"
        cp -rf "${SRC_PLUG}/"* "${DIST_DIR}/plugins/${plug}/"
    fi
done

cat > "${DIST_DIR}/qt.conf" <<'EOF'
[Paths]
Prefix = .
Binaries = .
LibraryExecutables = .
Plugins = plugins
Translations = translations
Data = .
EOF

# Walk transitive DLL dependencies in /clangarm64/bin until fixed point
copy_missing_deps() {
    local copied=0
    while IFS= read -r bin; do
        while IFS= read -r dll_path; do
            local base
            base="$(basename "${dll_path}")"
            if [[ -f "${dll_path}" && ! -f "${DIST_DIR}/${base}" ]]; then
                cp -f "${dll_path}" "${DIST_DIR}/${base}"
                copied=1
            fi
        done < <(ldd "${bin}" 2>/dev/null | grep -oE "${PREFIX}/bin/[^[:space:]]+\.dll" || true)
    done < <(find "${DIST_DIR}" -type f \( -name '*.exe' -o -name '*.dll' \))
    return ${copied}
}

for _ in 1 2 3 4 5; do
    if copy_missing_deps; then
        break
    fi
done

mkdir -p "$(dirname "${OUT_ZIP}")"
rm -f "${OUT_ZIP}"
if command -v zip >/dev/null 2>&1; then
    (cd "${DIST_DIR}" && zip -rq "${OUT_ZIP}" .)
else
    WIN_DIST="$(cygpath -w "${DIST_DIR}")"
    WIN_OUT="$(cygpath -w "${OUT_ZIP}")"
    /c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile -Command "Compress-Archive -Path '${WIN_DIST}\\*' -DestinationPath '${WIN_OUT}' -CompressionLevel Optimal"
fi
echo "Created ${OUT_ZIP}"

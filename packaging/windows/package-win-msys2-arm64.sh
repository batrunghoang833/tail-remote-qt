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

echo "==> Running windeployqt for CLANGARM64..."
WINDEPLOYQT="$(command -v windeployqt-qt6 || command -v windeployqt6 || ls "${PREFIX}"/bin/*windeployqt*.exe 2>/dev/null | head -n1 || true)"
if [[ -n "${WINDEPLOYQT}" ]]; then
    "${WINDEPLOYQT}" --release --no-opengl-sw --dir "${DIST_DIR}" "${DIST_DIR}/tailremote-qt.exe" || true
fi

echo "==> Locating QtWebEngineProcess.exe and Chromium resources..."
WEBPROC=""
for cand in \
    "${PREFIX}/share/qt6/bin/QtWebEngineProcess.exe" \
    "${PREFIX}/lib/qt6/bin/QtWebEngineProcess.exe" \
    "${PREFIX}/bin/QtWebEngineProcess.exe"; do
    if [[ -f "${cand}" ]]; then
        WEBPROC="${cand}"
        break
    fi
done
if [[ -z "${WEBPROC}" ]]; then
    WEBPROC="$(find "${PREFIX}/share" "${PREFIX}/lib" "${PREFIX}/bin" -maxdepth 4 -name 'QtWebEngineProcess.exe' 2>/dev/null | head -n1 || true)"
fi
if [[ -z "${WEBPROC}" ]]; then
    echo "Error: QtWebEngineProcess.exe not found under ${PREFIX}" >&2
    exit 1
fi
cp -f "${WEBPROC}" "${DIST_DIR}/QtWebEngineProcess.exe"

RES_DIR=""
for cand in "${PREFIX}/share/qt6/resources" "${PREFIX}/resources" "${PREFIX}/lib/qt6/resources"; do
    if [[ -f "${cand}/qtwebengine_resources.pak" || -f "${cand}/icudtl.dat" ]]; then
        RES_DIR="${cand}"
        break
    fi
done
if [[ -z "${RES_DIR}" ]]; then
    RES_DIR="$(find "${PREFIX}" -maxdepth 5 -type f -name 'qtwebengine_resources.pak' -exec dirname {} \; 2>/dev/null | head -n1 || true)"
fi
if [[ -n "${RES_DIR}" ]]; then
    mkdir -p "${DIST_DIR}/resources"
    cp -f "${RES_DIR}"/* "${DIST_DIR}/resources/" || true
    echo "==> Copied WebEngine resources from ${RES_DIR}: $(ls -1 "${DIST_DIR}/resources" | wc -l) files"
else
    echo "Warning: WebEngine resources directory not found under ${PREFIX}" >&2
fi

LOC_DIR="${PREFIX}/share/qt6/translations/qtwebengine_locales"
if [[ -d "${LOC_DIR}" ]]; then
    mkdir -p "${DIST_DIR}/translations/qtwebengine_locales"
    cp -f "${LOC_DIR}"/* "${DIST_DIR}/translations/qtwebengine_locales/" || true
fi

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

echo "==> Collecting transitive DLLs via static PE import inspection..."
SEEN_FILE="${WORK_DIR}/seen.txt"
touch "${SEEN_FILE}"
QUEUE_FILE="${WORK_DIR}/queue.txt"
find "${DIST_DIR}" -type f \( -name '*.exe' -o -name '*.dll' \) > "${QUEUE_FILE}"

list_pe_imports() {
    local target="$1"
    if command -v llvm-readobj >/dev/null 2>&1; then
        llvm-readobj --coff-imports "${target}" 2>/dev/null | sed -n 's/^[[:space:]]*Name:[[:space:]]*//p' | tr -d '\r'
    elif command -v objdump >/dev/null 2>&1; then
        objdump -p "${target}" 2>/dev/null | sed -n 's/^[[:space:]]*DLL Name:[[:space:]]*//p' | tr -d '\r'
    else
        ldd "${target}" 2>/dev/null | grep -oE "${PREFIX}/bin/[^[:space:]]+\.dll" | xargs -r -n1 basename
    fi
}

while [[ -s "${QUEUE_FILE}" ]]; do
    NEXT_QUEUE="${WORK_DIR}/next_queue.txt"
    : > "${NEXT_QUEUE}"
    while IFS= read -r bin; do
        grep -qxF "${bin}" "${SEEN_FILE}" && continue
        echo "${bin}" >> "${SEEN_FILE}"
        while IFS= read -r dll_name; do
            [[ -z "${dll_name}" ]] && continue
            src_dll="${PREFIX}/bin/${dll_name}"
            if [[ -f "${src_dll}" && ! -f "${DIST_DIR}/${dll_name}" ]]; then
                cp -f "${src_dll}" "${DIST_DIR}/${dll_name}"
                echo "${DIST_DIR}/${dll_name}" >> "${NEXT_QUEUE}"
            fi
        done < <(list_pe_imports "${bin}")
    done < "${QUEUE_FILE}"
    mv "${NEXT_QUEUE}" "${QUEUE_FILE}"
done

echo "==> Creating ZIP archive ${OUT_ZIP}..."
mkdir -p "$(dirname "${OUT_ZIP}")"
OUT_ZIP_ABS="$(cd "$(dirname "${OUT_ZIP}")" && pwd)/$(basename "${OUT_ZIP}")"
rm -f "${OUT_ZIP_ABS}"
if command -v zip >/dev/null 2>&1; then
    (cd "${DIST_DIR}" && zip -rq "${OUT_ZIP_ABS}" .)
else
    WIN_DIST="$(cygpath -w "${DIST_DIR}")"
    WIN_OUT="$(cygpath -w "${OUT_ZIP_ABS}")"
    /c/Windows/System32/WindowsPowerShell/v1.0/powershell.exe -NoProfile -Command "Compress-Archive -Path '${WIN_DIST}\\*' -DestinationPath '${WIN_OUT}' -CompressionLevel Optimal"
fi
echo "Created ${OUT_ZIP_ABS}"

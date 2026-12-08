#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${AUGMA_BUILD_DIR:-${ROOT_DIR}/build}"
COMP_BIN="${BUILD_DIR}/compositor/augma-compositor"
OSD_BIN="${BUILD_DIR}/osd/augma-osd"
TEST_CLIENT="${BUILD_DIR}/compositor/augma-test-layer"

SOCKET="${AUGMA_DEV_SOCKET:-wayland-augma-dev}"
MODE="${AUGMA_DEV_MODE:-preferred}"
CONFIG="${AUGMA_DEV_CONFIG:-${ROOT_DIR}/profiles/desktop-dev.json}"

if [[ ! -x "${COMP_BIN}" ]]; then
    echo "error: ${COMP_BIN} not found; build first with meson/ninja" >&2
    exit 1
fi

if [[ -z "${XDG_RUNTIME_DIR:-}" ]]; then
    export XDG_RUNTIME_DIR="/tmp/augma-runtime-${UID}"
    mkdir -p "${XDG_RUNTIME_DIR}"
    chmod 700 "${XDG_RUNTIME_DIR}"
fi

if [[ -z "${WLR_BACKENDS:-}" ]]; then
    if [[ -n "${WAYLAND_DISPLAY:-}" ]]; then
        export WLR_BACKENDS="wayland"
    elif [[ -n "${DISPLAY:-}" ]]; then
        export WLR_BACKENDS="x11"
    else
        export WLR_BACKENDS="headless"
    fi
fi

export WLR_RENDERER="${WLR_RENDERER:-pixman}"

comp_args=(--socket "${SOCKET}" --mode "${MODE}" --verbose)
if [[ -r "${CONFIG}" ]]; then
    comp_args=(--config "${CONFIG}" "${comp_args[@]}")
fi

"${COMP_BIN}" "${comp_args[@]}" &
COMP_PID=$!

cleanup() {
    if kill -0 "${COMP_PID}" 2>/dev/null; then
        kill -TERM "${COMP_PID}" 2>/dev/null || true
        wait "${COMP_PID}" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

for _ in $(seq 1 50); do
    if [[ -S "${XDG_RUNTIME_DIR}/${SOCKET}" ]]; then
        break
    fi
    if ! kill -0 "${COMP_PID}" 2>/dev/null; then
        echo "error: augma-compositor exited prematurely" >&2
        exit 1
    fi
    sleep 0.1
done

if [[ ! -S "${XDG_RUNTIME_DIR}/${SOCKET}" ]]; then
    echo "error: timed out waiting for ${XDG_RUNTIME_DIR}/${SOCKET}" >&2
    exit 1
fi

export WAYLAND_DISPLAY="${SOCKET}"

if [[ $# -gt 0 ]]; then
    "$@"
elif [[ -x "${OSD_BIN}" ]]; then
    if [[ -r "${CONFIG}" ]]; then
        "${OSD_BIN}" --config "${CONFIG}"
    else
        "${OSD_BIN}"
    fi
elif [[ -x "${TEST_CLIENT}" ]]; then
    echo "augma-osd not built; launching augma-test-layer" >&2
    "${TEST_CLIENT}"
else
    echo "augma-compositor running on WAYLAND_DISPLAY=${WAYLAND_DISPLAY} (Ctrl-C to stop)"
    wait "${COMP_PID}"
fi

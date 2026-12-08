#!/bin/bash
# SPDX-License-Identifier: MIT-0
# One-time host setup for building the gta4xlwifi firmware (devices/gta4xlwifi/uefi/apply.sh):
# the Mu-Silicium tree with its submodules, and a Python environment with EDK2's stuart tooling.
#
# Needs from the distro (Fedora names; the Mu-Silicium setup_env.sh lists the apt/pacman equivalents):
#   clang lld llvm nasm libuuid-devel gcc-aarch64-linux-gnu acpica-tools gettext python3-devel cmake
#   mono-devel nuget            (EDK2 fetches its mu_nasm NuGet package through Mono on Linux)
# Installing those needs root; this script only checks them and says what is missing.
set -euo pipefail

root=$(readlink -f "$(dirname "$(readlink -f "$0")")/..")
uefi="$root/uefi"
venv="$root/.venv-uefi"

missing=()
for tool in clang lld ld.lld llvm-objcopy nasm iasl aarch64-linux-gnu-gcc mono make python3; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done
if [ ${#missing[@]} -gt 0 ]; then
    echo "uefi-setup.sh: missing toolchain tools: ${missing[*]}" >&2
    echo "  dnf install -y clang lld llvm nasm libuuid-devel gcc-aarch64-linux-gnu acpica-tools gettext python3-devel cmake mono-devel nuget" >&2
    exit 1
fi

if [ ! -f "$uefi/build_uefi.py" ]; then
    echo "uefi-setup.sh: cloning Project-Silicium/Mu-Silicium into $uefi (about 3.3 GB with submodules)"
    git clone --depth 1 --recurse-submodules --shallow-submodules \
        https://github.com/Project-Silicium/Mu-Silicium.git "$uefi"
else
    echo "uefi-setup.sh: $uefi already cloned — submodules checked, not re-fetched"
    git -C "$uefi" submodule update --init --recursive --depth 1
fi

if [ ! -x "$venv/bin/python" ]; then
    echo "uefi-setup.sh: making the Python environment at $venv"
    python3 -m venv "$venv"
fi
# shellcheck disable=SC1091
. "$venv/bin/activate"
pip install --quiet --upgrade pip
pip install --quiet -r "$uefi/pip-requirements.txt"

echo
echo "uefi-setup.sh: ready. Build with:"
echo "  . $venv/bin/activate && export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-"
echo "  devices/gta4xlwifi/uefi/apply.sh"

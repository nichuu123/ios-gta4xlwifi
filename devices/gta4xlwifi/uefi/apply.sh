#!/bin/bash
# SPDX-License-Identifier: MIT-0
# Puts this tablet's platform onto the Mu-Silicium tree at uefi/ (repository root) and builds the firmware:
# SILICIUM_UEFI.fd, wrapped by the boot shim into Mu-gta4xlwifi.img, an Android boot image S-Boot can read.
#
#   uefi/                     Project-Silicium/Mu-Silicium, --recursive (tools/uefi-setup.sh)
#   uefi/Resources/DTBs/      this tablet's own DTB section, from `gta4xltool dtb` (not tracked: the vendor's)
#
# Nothing here is signed and nothing here writes to the tablet.
set -euo pipefail

here=$(dirname "$(readlink -f "$0")")
root=$(readlink -f "$here/../../..")
uefi="$root/uefi"

if [ ! -f "$uefi/build_uefi.py" ]; then
    echo "apply.sh: no Mu-Silicium tree at $uefi — run tools/uefi-setup.sh first" >&2
    exit 1
fi

# The DTB section of the boot image is Samsung's DT table out of the tablet's own boot partition. Without it the
# image is not one S-Boot accepts, so do not build around a missing one.
dtb="$here/files/Resources/DTBs/gta4xlwifi-dtb-table.bin"
if [ ! -f "$dtb" ]; then
    echo "apply.sh: $dtb is missing — with the tablet attached, run:" >&2
    echo "  cargo run --release --manifest-path $root/tools/gta4xltool/Cargo.toml -- dtb" >&2
    exit 1
fi

install -d "$uefi/Silicon/Samsung" "$uefi/Platforms/Samsung" "$uefi/Resources/Configs" "$uefi/Resources/DTBs"
cp -a "$here/files/Silicon/Samsung/S5E9611Pkg" "$uefi/Silicon/Samsung/"
# Modules upstream Mu-Silicium does not carry (HakiOS's Qualcomm USB device bridge); they land in Samsung's
# Silicon/Silicium package, where upstream's DXE.inc already looks for the SoC's own drivers.
install -d "$uefi/Silicon/Silicium/SiliciumPkg/Drivers"
cp -a "$here/files/Silicon/Silicium/SiliciumPkg/Drivers/." "$uefi/Silicon/Silicium/SiliciumPkg/Drivers/"
cp -a "$here/files/Platforms/Samsung/gta4xlwifiPkg" "$uefi/Platforms/Samsung/"
cp -a "$here/files/Resources/Configs/gta4xlwifi.toml" "$uefi/Resources/Configs/"
cp -a "$here/files/Resources/DTBs/." "$uefi/Resources/DTBs/"

cd "$uefi"
exec python3 "$uefi/build_uefi.py" -d gta4xlwifi -r RELEASE "$@"

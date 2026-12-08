#!/bin/bash
# SPDX-License-Identifier: MIT-0
# The gta4xlwifi platform on HakiOS's UEFI: uefi/apply.sh (Mu-Silicium with HakiOS's changes and banner),
# with this tablet's platform from files/ here. See README.md here for the build.
exec "$(dirname "$(readlink -f "$0")")/../../../uefi/apply.sh" gta4xlwifi

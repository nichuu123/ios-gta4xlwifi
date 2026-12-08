#!/bin/sh
# sync-refs.sh — clone the base and the reference repositories side by side under
# refs/ and record the exact commit each one landed on in refs/PINS.lock.
#
# Side by side, not nested: every repo keeps its own history, and nothing of a
# reference tree is ever copied into this repository wholesale. See REFS.md.
#
#   tools/sync-refs.sh            clone what is missing
#   tools/sync-refs.sh --update   fetch and fast-forward existing clones
#
# Refuses to touch a refs/ directory that has local modifications.
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
refs="$root/refs"
pins="$refs/PINS.lock"
update=0
[ "${1:-}" = "--update" ] && update=1

mkdir -p "$refs"

# name|url|branch
REPOS='
scion-kernel|https://github.com/Scion-Project/scion-kernel.git|main
scion-installer|https://github.com/Scion-Project/scion-installer.git|main
scion-starlte|https://github.com/Scion-Project/scion-starlte.git|main
scion-greatlte|https://github.com/olivia-hye/scion-greatlte.git|main
ios-s9plus-exynos|https://github.com/danstronics/ios-s9plus-exynos.git|main
ios-sweet|https://github.com/dipa-studio/ios-sweet.git|main
ios-gta4xlwifi-c12n|https://github.com/c12n/ios-gta4xlwifi.git|main
hakios-a51|https://github.com/AnkitChoudhary-1/Hakios-Galaxy-A515F.git|main
mu-silicium-sota4ever|https://github.com/Sota4Ever/Mu-Silicium.git|main
mu-silicium-upstream|https://github.com/Project-Silicium/Mu-Silicium.git|main
unixnu-exynos9611|https://github.com/JexOpy/UniXNU-exynos9611-common.git|main
kernel-gta4xl|https://github.com/LineageOS/android_kernel_samsung_gta4xl.git|lineage-23.2
device-gta4xlwifi|https://github.com/LineageOS/android_device_samsung_gta4xlwifi.git|lineage-23.2
'

echo "$REPOS" | while IFS='|' read -r name url branch; do
  [ -z "$name" ] && continue
  dest="$refs/$name"
  if [ -d "$dest/.git" ]; then
    if [ "$update" -eq 1 ]; then
      if [ -n "$(git -C "$dest" status --porcelain)" ]; then
        echo "skip $name: local changes, not touching it"
        continue
      fi
      echo "update $name ($branch)"
      git -C "$dest" fetch --depth 1 origin "$branch" >/dev/null 2>&1 &&
        git -C "$dest" reset --hard FETCH_HEAD >/dev/null 2>&1 || echo "  (fetch failed, kept as is)"
    else
      echo "have   $name"
    fi
  else
    echo "clone  $name ($branch)"
    # Depth 1 keeps the GPL kernel trees tolerable; the pinned commit is what matters.
    git clone --depth 1 --single-branch --branch "$branch" "$url" "$dest" || {
      echo "  FAILED: $name"; continue; }
  fi
done

{
  echo "# refs/PINS.lock — written by tools/sync-refs.sh; the commit each clone is at."
  echo "# Date: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo
  echo "$REPOS" | while IFS='|' read -r name url branch; do
    [ -z "$name" ] && continue
    dest="$refs/$name"
    [ -d "$dest/.git" ] || continue
    printf '%-24s %-12s %s\n' "$name" "$branch" "$(git -C "$dest" rev-parse HEAD)"
  done
} > "$pins"

echo
cat "$pins"

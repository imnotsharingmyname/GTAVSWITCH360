#!/usr/bin/env bash
# GTAVSWITCH360 converter app (2026-12-16): the release app carries no source. This script, inside the app, fetches the
# GTAVSWITCH360 source from GitHub the first time (a shallow clone, about 700 MB), updates it on later runs, and runs
# its tools/converter/convert.sh with the app's arguments. Builds and caches stay in that folder, so later conversions
# are quick.
#   bootstrap.sh <source folder> <convert.sh arguments...>
set -euo pipefail
SRC="$1"; shift
REPO="https://github.com/imnotsharingmyname/GTAVSWITCH360.git"
BRANCH="main"

if ! xcode-select -p > /dev/null 2>&1; then
  echo "##FAIL install Apple's command line tools first: open Terminal and run  xcode-select --install"
  exit 1
fi
if [ -d "$SRC/.git" ]; then
  echo "Updating the GTAVSWITCH360 source in $SRC"
  if ! git -C "$SRC" pull --ff-only -q origin "$BRANCH"; then
    echo "   (could not update; using the source already there)"
  fi
else
  echo "Downloading the GTAVSWITCH360 source to $SRC (once, about 700 MB)"
  mkdir -p "$(dirname "$SRC")"
  rm -rf "$SRC.partial"
  git clone -q --depth 1 --branch "$BRANCH" "$REPO" "$SRC.partial" || {
    echo "##FAIL could not download $REPO: check the internet connection"
    exit 1
  }
  mv "$SRC.partial" "$SRC"
fi
echo "Source at $(git -C "$SRC" log -1 --format='%h, %cd' --date=short)"
exec /bin/bash "$SRC/tools/converter/convert.sh" "$@"

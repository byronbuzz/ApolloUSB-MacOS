#!/bin/sh
# Rebuild a committed revision against the hash-pinned local private inputs.
set -eu
umask 077
root=$(git rev-parse --show-toplevel)
cd "$root"
rev=$(git rev-parse --verify "${1:-HEAD}^{commit}")
out=$(mktemp -d "${TMPDIR:-/tmp}/apollo-native.XXXXXXXX")
echo "Rebuilding $rev in $out"
git archive -o "$out/sources.tar" "$rev"
tar -xf "$out/sources.tar" -C "$out"
deployment="$out/native-provider/deployment"
shasum -a 256 -c "$deployment/private-inputs.sha256"
mkdir -p "$out/native-provider/originals" "$out/native-provider/build"
cp "$deployment/stock-files.sha256" "$out/native-provider/originals/SHA256SUMS"
ln -s "$root/native-provider/originals/UAD2System.kext" "$out/native-provider/originals/UAD2System.kext"
ln -s "$root/native-provider/build/board-boot.kc" "$out/native-provider/build/board-boot.kc"
ln -s "$root/native-provider/rx_capture_layout.txt" "$out/native-provider/rx_capture_layout.txt"
ln -s "$root/private" "$out/private"
make -C "$out/native-provider" -j2 FX3_PYTHON="$root/.venv/bin/python" startup-helper stage
shasum -a 256 "$out/native-provider/build/startup/apollo-usb-boot" "$out/native-provider/build/stage/UADUSBProvider.kext/Contents/MacOS/UADUSBProvider"

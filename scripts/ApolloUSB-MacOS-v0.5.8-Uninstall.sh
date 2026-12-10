#!/bin/sh
# ApolloUSB-MacOS v0.5.8 — safe, package-managed uninstall entry point.
# Only invokes the verified rollback installed by this exact package.
set -eu

STATE='/Library/Application Support/ApolloUSB-0.5.8'
MANAGER="$STATE/release.rb"
STOCK='/Library/Extensions/UAD2System.kext'
PROVIDER_BUNDLE='local.research.UADUSBProvider'

usage() {
  cat <<'USAGE'
ApolloUSB-MacOS v0.5.8 — Uninstall / restore official UA software

Usage:
  sh ApolloUSB-MacOS-v0.5.8-Uninstall.sh --check   (read-only)
  sudo sh ApolloUSB-MacOS-v0.5.8-Uninstall.sh      (uninstall)
  sh ApolloUSB-MacOS-v0.5.8-Uninstall.sh --help

This script works only for installations made by the v0.5.8 installer.
It runs the package's own pinned release.rb rollback, not a second
replacement or deletion routine. It never alters UA Connect, UADx,
Audio Units, DAW projects, user preferences or supplied FX3 source files.

After rollback, the original UA driver must be activated and macOS
restarted. Follow docs/UNINSTALL.md for those manual steps.
USAGE
}

error() { printf 'Error: %s\n' "$*" >&2; exit 1; }

case "${1:-}" in
  -h|--help) usage; exit 0 ;;
  --check) MODE=check ;;
  '') MODE=uninstall ;;
  *) usage >&2; error "Unknown option: $1" ;;
esac

[ "$(/usr/bin/uname -s)" = Darwin ] || error "This script requires macOS."
[ -d "$STATE" ] && [ ! -L "$STATE" ] ||
  error "No managed ApolloUSB-MacOS v0.5.8 installation found. Nothing changed. Do not use this script for older manual research installations."
[ -f "$MANAGER" ] && [ ! -L "$MANAGER" ] &&
[ -f "$STATE/state.json" ] && [ -f "$STATE/manifest.json" ] ||
  error "Incomplete or unrecognised package-managed rollback record. Nothing changed. See docs/UNINSTALL.md."
[ -d "$STOCK" ] && [ ! -L "$STOCK" ] ||
  error "Expected UA driver path is absent or redirected. Nothing changed."

if [ "$MODE" = check ]; then
  printf '%s\n' 'Checking the saved v0.5.8 rollback record (no changes)...'
  if [ -f "$STATE/complete" ]; then
    [ "$(/usr/bin/id -u)" -eq 0 ] ||
      error "Run the check with sudo to validate the recorded installation."
    /usr/bin/ruby --disable-gems "$MANAGER" verify
    printf '%s\n' 'The installed release and rollback record passed verification.'
  else
    printf '%s\n' 'The installation appears incomplete. Its rollback must be evaluated using the saved package manager; do not delete files manually.'
  fi
  exit 0
fi

[ "$(/usr/bin/id -u)" -eq 0 ] || error "Run with sudo from the account that installed this release."
[ -t 0 ] || error "An interactive Terminal is required for confirmation."
if /usr/bin/pgrep -x 'Logic Pro' >/dev/null 2>&1 ||
   /usr/bin/pgrep -x 'UAD Console' >/dev/null 2>&1; then
  error "Quit Logic Pro and UAD Console before uninstalling."
fi

printf '\n%s\n' 'ApolloUSB-MacOS v0.5.8 — restore original UA configuration'
printf '%s\n' 'The package rollback will stop ApolloUSB startup jobs, restore the'
printf '%s\n' 'original UA driver and mixer login policy, and remove its managed files.'
printf '%s\n' 'It will not remove official UA applications, plug-ins, DAW projects,'
printf '%s\n' 'or your original Windows FX3 firmware input files.'
printf '\nType UNINSTALL to continue: '
IFS= read -r answer || error "Confirmation was not received."
if [ "$answer" != UNINSTALL ]; then
  printf '%s\n' 'Cancelled. Nothing changed.'
  exit 0
fi

# release.rb validates all touched paths and its original-driver backup
# before modifying the installation, and stops rather than overwriting
# independent changes. Preserve its exact error/exit status on failure.
/usr/bin/ruby --disable-gems "$MANAGER" rollback || error "Rollback failed. Do not manually delete the driver or rollback directory; follow docs/UNINSTALL.md."

printf '\n%s\n' 'Package-managed rollback completed.'
printf '%s\n' 'The original UAD2System.kext is restored on disk.'
printf '\n%s\n' 'Finish activation (see docs/UNINSTALL.md):'
printf '  sudo kmutil unload -b %s\n' "$PROVIDER_BUNDLE"
printf '  sudo kmutil load -p %s\n' "$STOCK"
printf '%s\n' 'Follow any macOS approval prompts, then restart.'
printf '%s\n' 'If unload is refused or unavailable, do not force it: follow the'
printf '%s\n' 'documented restart/Recovery procedure instead.'
printf '%s\n' 'After verifying stock UA operation, you may restore your previous'
printf '%s\n' 'SIP/startup-security settings in macOS Recovery.'

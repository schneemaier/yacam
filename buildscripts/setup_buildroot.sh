#!/bin/bash
set -e

# Delegates to build_buildroot.sh so SET64/NET exports and idempotent patching stay in one place
exec /src/buildscripts/build_buildroot.sh "${1:-128}"

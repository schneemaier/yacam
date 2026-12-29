#!/bin/bash
set -e

export FORCE_UNSAFE_CONFIGURE=1
unset LC_ALL
export LC_COLLATE=C

# Ensure git commands work against bind-mounted /src regardless of host UID
git config --global --add safe.directory /src 2>/dev/null || true

case "${1:-128}" in
  '64')
    # Xiaofang 1S 64M
    export SET64=1
    export NET="FS"
    DEFCONFIG="ingenic_t20_64_defconfig"
    ;;
  'PAN')
    # Wyze Pan V1
    export SET64=0
    export NET="ES"
    DEFCONFIG="ingenic_t20_defconfig"
    ;;
  '128')
    # Wyze V2
    export SET64=0
    export NET="FS"
    DEFCONFIG="ingenic_t20_defconfig"
    ;;
  *)
    echo "Unknown target '$1'. Expected one of: 128, PAN, 64" >&2
    exit 1
    ;;
esac

BUILDROOT_DIR="${BUILDROOT_DIR:-/yacam/build/buildroot}"
cd "$BUILDROOT_DIR"

mkdir -p dl
cp "/src/config/${DEFCONFIG}" configs/

echo "Building YaCAM target=${1:-128} (SET64=${SET64}, NET=${NET}, DEFCONFIG=${DEFCONFIG})"
make BR2_EXTERNAL=/src/br2-external "${DEFCONFIG}"
make BR2_EXTERNAL=/src/br2-external

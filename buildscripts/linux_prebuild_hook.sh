#!/bin/bash
set -e

# Create the cpio root filesystem that is embedded in the kernel
# This is a minimal root filesystem to bootstrap the bigger rootfs

BASE_DIR="${BASE_DIR:-/yacam/build/buildroot/output}"
BINARIES_DIR="${BINARIES_DIR:-${BASE_DIR}/images}"
ROOTFS_DIR="${BASE_DIR}/initramfs_root"

rm -rf "$ROOTFS_DIR"

/src/buildscripts/make_initramfs.sh "$ROOTFS_DIR"

mkdir -p "$BINARIES_DIR"

cd "$ROOTFS_DIR"

find . | cpio -H newc -o > "${BINARIES_DIR}/initramfs.cpio"

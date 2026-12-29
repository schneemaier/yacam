#!/bin/bash
set -e

cd /yacam/build/buildroot
/src/buildscripts/linux_prebuild_hook.sh
make BR2_EXTERNAL=/src/br2-external linux-rebuild
make BR2_EXTERNAL=/src/br2-external

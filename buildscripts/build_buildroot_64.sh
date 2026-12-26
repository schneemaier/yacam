#!/bin/bash
set -e

# Delegates to build_buildroot.sh for the 64MB target
exec /src/buildscripts/build_buildroot.sh 64

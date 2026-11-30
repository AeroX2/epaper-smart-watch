#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CXX:-c++}" -std=c++17 -Itest/host/fakes -Iinclude \
  src/watch_ota.cpp test/host/ota.cpp -o "$tmp/ota"
"$tmp/ota" "$@"

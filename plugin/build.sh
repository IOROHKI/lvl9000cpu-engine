#!/bin/bash
set -eu
O=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-tf_bridge.dylib}
clang -O2 -std=c11 -arch arm64 -mmacosx-version-min=14.0 \
 -ffile-prefix-map="$O=/src" -fPIC -fvisibility=hidden -DTF_NATIVE_MOD \
 -dynamiclib -undefined dynamic_lookup -install_name "@rpath/tf_bridge.dylib" \
 -I"$O/plugin" "$O/plugin/tf_obs.c" "$O/plugin/tf_bridge.c" \
 -lm -lpthread -o "$out"
strip -x "$out"

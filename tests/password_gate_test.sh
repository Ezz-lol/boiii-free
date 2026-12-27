#!/bin/sh
# Run from the repository root: sh tests/password_gate_test.sh
# Set LIBTOMCRYPT to a checkout of the pinned submodule if deps/ is not fetched
set -eu
lib="${LIBTOMCRYPT:-deps/libtomcrypt}/src"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
# The same defines as deps/premake/libtomcrypt.lua
defines="-DLTC_NO_FAST -DLTC_NO_PROTOTYPES -DLTC_NO_RSA_BLINDING -DLTC_NO_FILE -DARGTYPE=4"

for file in "$lib"/hashes/sha2/sha*.c "$lib"/mac/hmac/hmac_*.c \
  "$lib"/hashes/helper/hash_memory.c "$lib"/misc/mem_neq.c \
  "$lib"/misc/compare_testvector.c "$lib"/misc/burn_stack.c \
  "$lib"/misc/zeromem.c "$lib"/misc/crypt/crypt_*hash*.c; do
  clang -c -w $defines -DLTC_SOURCE -ffunction-sections -I"$lib/headers" \
    "$file" -o "$out/$(basename "$file" .c).o"
done
clang++ -std=c++20 -Wall -Wextra $defines -Isrc/common -I"$lib/headers" \
  tests/password_gate_test.cpp src/common/utils/password_gate.cpp \
  src/common/utils/hmac_sha256.cpp "$out"/*.o -Wl,--gc-sections -o "$out/test"
"$out/test"

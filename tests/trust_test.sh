#!/bin/sh
# Run from the repository root: sh tests/trust_test.sh
# Set LIBTOMCRYPT to a checkout of the pinned submodule if deps/ is not fetched
set -eu
lib="${LIBTOMCRYPT:-deps/libtomcrypt}/src"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
# The same defines as deps/premake/libtomcrypt.lua
defines="-DLTC_NO_FAST -DLTC_NO_PROTOTYPES -DLTC_NO_RSA_BLINDING -DLTC_NO_FILE -DARGTYPE=4"

for file in "$lib"/hashes/sha2/sha256*.c "$lib"/misc/compare_testvector.c \
  "$lib"/misc/burn_stack.c "$lib"/misc/zeromem.c; do
  clang -c -w $defines -DLTC_SOURCE -ffunction-sections -I"$lib/headers" \
    "$file" -o "$out/$(basename "$file" .c).o"
done
clang++ -std=c++23 -g -Wall -Wextra -fsanitize=undefined \
  -fsanitize-trap=undefined $defines -Isrc/common -I"$lib/headers" \
  tests/folder_hash_test.cpp src/common/utils/folder_hash.cpp \
  src/common/utils/trust_file.cpp "$out"/*.o -Wl,--gc-sections \
  -o "$out/folder_hash_test"
"$out/folder_hash_test"

# The Python tests compare their results with this program
FOLDER_HASH_TEST="$out/folder_hash_test" python3 -m unittest -v tests/test_trust_mod.py

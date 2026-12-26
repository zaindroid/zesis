#!/usr/bin/env bash
# Build one relocatable object per pqm4 scheme so all six can live in one image.
#
# pqm4 does not namespace its symbols (every scheme defines crypto_kem_keypair,
# poly_ntt, ...), so each scheme is compiled together with its own copy of the
# mupq fips202.c, linked with `ld -r` into one object, and then every defined
# symbol except the API is made local. The API symbols are renamed to
# pqm4_<scheme>_<fn>. randombytes stays undefined and comes from the firmware.
#
# Flags match the firmware (-O2, Cortex-M33, hard float). Variants: ML-KEM
# m4fspeed, ML-DSA m4f (pqm4's speed implementations).
#
# Hashing: pqm4's own fips202 (stack contexts) with its Cortex-M assembly
# Keccak (common/keccakf1600.S), taken from the committed mupq files in
# pqm4_upstream_common/. The working copy of mupq/common/fips202.c in this
# checkout was replaced by PQClean's C version (malloc contexts, C Keccak),
# which is not what pqm4 runs and leaks with pqm4's scheme code.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
PQM4=${PQM4:-$ROOT/../../pqm4}
OUT=$ROOT/pqm4_blobs
# Toolchain bin directory: $TC, or the one holding arm-none-eabi-gcc on PATH
TC=${TC:-$(dirname "$(command -v arm-none-eabi-gcc)")}
CC=$TC/arm-none-eabi-gcc; LD=$TC/arm-none-eabi-ld; OC=$TC/arm-none-eabi-objcopy; NM=$TC/arm-none-eabi-nm
CFLAGS="-mthumb -mcpu=cortex-m33 -mfloat-abi=hard -mfpu=fpv5-sp-d16 -O2 -std=gnu99 -fno-common -ffunction-sections -fdata-sections -Wall"
mkdir -p "$OUT"
build() {   # $1 = scheme tag, $2 = source dir, $3.. = API functions
  local tag=$1 dir=$2; shift 2
  local tmp=$OUT/tmp_$tag; rm -rf "$tmp"; mkdir -p "$tmp"
  for f in "$dir"/*.c "$dir"/*.S "$dir"/*.s "$ROOT/pqm4_upstream_common/fips202.c" "$PQM4/common/keccakf1600.S"; do
    [ -e "$f" ] || continue
    "$CC" $CFLAGS -I"$dir" -I"$ROOT/pqm4_upstream_common" -I"$PQM4/mupq/common" -I"$PQM4/common" -c "$f" -o "$tmp/$(basename "$f").o"
  done
  "$LD" -r "$tmp"/*.o -o "$tmp/all.o"
  local keep=() ren=()
  for fn in "$@"; do keep+=(--keep-global-symbol="$fn"); ren+=(--redefine-sym "$fn=pqm4_${tag}_$fn"); done
  "$OC" "${keep[@]}" "$tmp/all.o" "$tmp/kept.o"
  "$OC" "${ren[@]}" "$tmp/kept.o" "$OUT/pqm4_$tag.o"
  rm -rf "$tmp"
  echo "$tag: $("$NM" -g --defined-only "$OUT/pqm4_$tag.o" | awk '{print $3}' | tr '\n' ' ')"
}
for l in 512 768 1024; do
  build mlkem$l "$PQM4/crypto_kem/ml-kem-$l/m4fspeed" crypto_kem_keypair crypto_kem_enc crypto_kem_dec
done
for l in 44 65 87; do
  build mldsa$l "$PQM4/crypto_sign/ml-dsa-$l/m4f" crypto_sign_keypair crypto_sign_signature_ctx crypto_sign_verify_ctx
done

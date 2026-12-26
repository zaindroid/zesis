# libwolfssl_tls13.a: wolfSSL 5.9.2 (TLS 1.3 + ML-KEM + ML-DSA) for the
# FRDM-MCXN947, built from the shared tree in codebase/wolfssl with
# user_settings.h from this directory.
#
# Same compiler and flags as the SecureMark-V2 harness library
# (securemark_v2_pqc/arm-none-eabi.cmake: -mcpu=cortex-m33 -mthumb
# -mfloat-abi=hard -mfpu=fpv5-sp-d16 -O2 -ffunction-sections -fdata-sections).
#
#   cmake -G Ninja -S . -B build \
#     -DCMAKE_TOOLCHAIN_FILE=../../securemark_v2_pqc/arm-none-eabi.cmake
#   cmake --build build
# Matched-ECC variant: same with -B build_specc -DTLS13_SP_ECC=1
cmake_minimum_required(VERSION 3.16)
project(wolfssl_tls13_mcxn947 C)

get_filename_component(WOLFSSL_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../wolfssl" ABSOLUTE)

# Source list per wolfSSL AGENTS.md "user_settings.h build": src/*.c and
# wolfcrypt/src/*.c, except the files #included into others.
file(GLOB TLS_SRC    "${WOLFSSL_DIR}/src/*.c")
file(GLOB CRYPTO_SRC "${WOLFSSL_DIR}/wolfcrypt/src/*.c")
list(FILTER TLS_SRC    EXCLUDE REGEX "/src/ssl_[^/]*\\.c$")
list(FILTER CRYPTO_SRC EXCLUDE REGEX "/wolfcrypt/src/(evp|misc)\\.c$")

# Thumb-2 inline-assembly sources (empty unless TLS13_ASM=1 enables them)
file(GLOB ARM_SRC "${WOLFSSL_DIR}/wolfcrypt/src/port/arm/thumb2-*_c.c")
add_library(wolfssl_tls13 STATIC ${TLS_SRC} ${CRYPTO_SRC} ${ARM_SRC})
target_include_directories(wolfssl_tls13 PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}"
    "${WOLFSSL_DIR}"
    "${WOLFSSL_DIR}/examples/configs")
set(TLS13_SP_ECC "0" CACHE STRING "1 = add WOLFSSL_HAVE_SP_ECC (matches the harness library)")
set(TLS13_NO_SHA512 "0" CACHE STRING "1 = leave out SHA-384/512 (transcript-hash experiment)")
set(TLS13_CRYPTO_CB "0" CACHE STRING "1 = WOLF_CRYPTO_CB (PQClean/pqm4 maths plugged into the handshake)")
target_compile_definitions(wolfssl_tls13 PUBLIC WOLFSSL_USER_SETTINGS TLS13_SP_ECC=${TLS13_SP_ECC}
                           TLS13_NO_SHA512=${TLS13_NO_SHA512} TLS13_ASM=${TLS13_ASM}
                           TLS13_CRYPTO_CB=${TLS13_CRYPTO_CB})
set(TLS13_ASM "0" CACHE STRING "1 = wolfSSL Thumb-2 / Cortex-M assembly (experiment)")
target_compile_options(wolfssl_tls13 PRIVATE -Wno-error)

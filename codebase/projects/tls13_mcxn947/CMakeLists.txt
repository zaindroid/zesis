
# Copyright 2026 NXP
#
# SPDX-License-Identifier: BSD-3-Clause
#
# TLS 1.3 handshake benchmark (client + server on one MCXN947) on wolfSSL
# 5.9.2 with upstream examples/configs/user_settings_pq.h. Build the library
# first (wolfssl-tls/CMakeLists.txt), then this firmware:
#
#   cmake --preset debug ... (see pqc_energy_mcxn947 for the exact command)

cmake_minimum_required(VERSION 3.22.0)

cmake_path(APPEND conf_file_path ${CMAKE_CURRENT_LIST_DIR} ${board}_${core_id} prj.conf)
set(CONF_FILE ${conf_file_path} ${CONF_FILE})
include(${SdkRootDirPath}/cmake/extension/mcux.cmake)

project(tls13_bench LANGUAGES C CXX ASM PROJECT_BOARD_PORT_PATH ${board_root}/${board}/demo_apps/hello_world)

include(${SdkRootDirPath}/CMakeLists.txt)

include("${board}_${core_id}/board_files.cmake")

mcux_add_source(SOURCES main.c pool_alloc.c prof.c)
mcux_convert_binary(BINARY ${APPLICATION_BINARY_DIR}/${MCUX_SDK_PROJECT_NAME}.bin)
mcux_add_config_mex_path( PATH ${board}_${core_id} )
mcux_add_include(INCLUDES .)

# Same optimisation level as the wolfSSL library and every other benchmark.
target_compile_options(${MCUX_SDK_PROJECT_NAME} PRIVATE -O2)

set(HS_REPS "10" CACHE STRING "Handshakes per configuration and round")
target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE HS_REPS=${HS_REPS})
set(TLS13_ENERGY "0" CACHE STRING "1 = 12 MHz gaps around every handshake for the PPK2")
target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE TLS13_ENERGY=${TLS13_ENERGY})

# wolfSSL: library and firmware share one user_settings.h (wolfSSL AGENTS.md:
# "the application must be compiled with the same feature defines").
set(WOLFSSL_DIR "${CMAKE_CURRENT_LIST_DIR}/../../wolfssl")
set(WOLFSSL_TLS_DIR "${CMAKE_CURRENT_LIST_DIR}/wolfssl-tls")
target_include_directories(${MCUX_SDK_PROJECT_NAME} PRIVATE
    "${WOLFSSL_TLS_DIR}" "${WOLFSSL_DIR}" "${WOLFSSL_DIR}/examples/configs")
# TLS13_SP_ECC must match the library build: 0 links build/, 1 links build_specc/.
set(TLS13_SP_ECC "0" CACHE STRING "1 = firmware for the WOLFSSL_HAVE_SP_ECC library")
set(TLS13_NO_SHA512 "0" CACHE STRING "1 = firmware for the library built without SHA-384/512")
set(TLS13_ASM "0" CACHE STRING "1 = firmware for the Thumb-2 assembly library")
set(TLS13_PQLIB "0" CACHE STRING "1 = pure-PQ grid on wolfSSL / PQClean / pqm4 maths (crypto callbacks)")
if(TLS13_PQLIB)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_asm_nosha512_cb")
elseif(TLS13_ASM AND TLS13_NO_SHA512)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_asm_nosha512")
elseif(TLS13_ASM)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_asm")
elseif(TLS13_SP_ECC AND TLS13_NO_SHA512)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_specc_nosha512")
elseif(TLS13_SP_ECC)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_specc")
else()
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build")
endif()
if(TLS13_PQLIB)
    # same switches as the build_asm_nosha512_cb library
    set(TLS13_ASM 1)
    set(TLS13_NO_SHA512 1)
    set(PQCLEAN "${CMAKE_CURRENT_LIST_DIR}/../../PQClean")
    file(GLOB PQC_SRC
        ${PQCLEAN}/crypto_kem/ml-kem-512/clean/*.c ${PQCLEAN}/crypto_kem/ml-kem-768/clean/*.c
        ${PQCLEAN}/crypto_kem/ml-kem-1024/clean/*.c ${PQCLEAN}/crypto_sign/ml-dsa-44/clean/*.c
        ${PQCLEAN}/crypto_sign/ml-dsa-65/clean/*.c ${PQCLEAN}/crypto_sign/ml-dsa-87/clean/*.c)
    target_sources(${MCUX_SDK_PROJECT_NAME} PRIVATE pqlib.c ${PQC_SRC} ${PQCLEAN}/common/fips202.c)
    target_include_directories(${MCUX_SDK_PROJECT_NAME} PRIVATE "${PQCLEAN}" "${PQCLEAN}/common")
    foreach(sch mlkem512 mlkem768 mlkem1024 mldsa44 mldsa65 mldsa87)
        target_link_libraries(${MCUX_SDK_PROJECT_NAME} PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/../pqc_matrix_mcxn947/pqm4_blobs/pqm4_${sch}.o")
    endforeach()
    # PQClean's fips202 allocates its contexts: route malloc/free to the pool
    target_link_options(${MCUX_SDK_PROJECT_NAME} PRIVATE "-Wl,--wrap=malloc" "-Wl,--wrap=free")
    # Same memory layout as the other TLS builds (184 KB pool, 48 KB stack):
    # PQClean/pqm4 run on a stack borrowed from the pool (pqlib.c).
    target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE TLS13_PQLIB=1 TLS13_CRYPTO_CB=1)
endif()
target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE WOLFSSL_USER_SETTINGS TLS13_SP_ECC=${TLS13_SP_ECC}
                           TLS13_NO_SHA512=${TLS13_NO_SHA512} TLS13_ASM=${TLS13_ASM})
target_link_libraries(${MCUX_SDK_PROJECT_NAME} PRIVATE "${WOLFSSL_TLS_LIBDIR}/libwolfssl_tls13.a")

# Handshake profiler: 1 = wrap wolfSSL functions with cycle counters (prof.c).
set(TLS13_PROF "0" CACHE STRING "1 = per-function handshake profile")
target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE TLS13_PROF=${TLS13_PROF})
if(TLS13_PROF)
    foreach(fn wc_MlDsaKey_SignCtx wc_MlDsaKey_VerifyCtx wc_MlDsaKey_Verify
               wc_MlDsaKey_PrivateKeyDecode wc_MlDsaKey_PublicKeyDecode
               wc_MlKemKey_MakeKey wc_MlKemKey_Encapsulate wc_MlKemKey_Decapsulate
               wc_MlKemKey_DecodePrivateKey wc_MlKemKey_DecodePublicKey
               wc_MlKemKey_EncodePrivateKey wc_MlKemKey_EncodePublicKey ParseCertRelative
               wc_curve25519_make_key wc_curve25519_shared_secret_ex wc_ecc_make_key_ex
               wc_ecc_shared_secret wc_ecc_sign_hash wc_ecc_verify_hash wc_Sha256Update
               wc_Sha256Final wc_HmacUpdate wc_AesGcmEncrypt wc_AesGcmDecrypt
               wc_AesGcmEncrypt_ex memcpy memset memmove)
        target_link_options(${MCUX_SDK_PROJECT_NAME} PRIVATE "-Wl,--wrap=${fn}")
    endforeach()
endif()

# 48 KB stack (default 32 KB); the 184 KB wolfSSL pool lives in .bss.
if(TLS13_PROF)
    # profiler build: 32 KB stack (peak use is ~2 KB) to make room for the PC tables
    target_link_options(${MCUX_SDK_PROJECT_NAME} PRIVATE "-Wl,--defsym=__stack_size__=0x8000")
else()
    target_link_options(${MCUX_SDK_PROJECT_NAME} PRIVATE "-Wl,--defsym=__stack_size__=0xC000")
endif()

target_compile_options(${MCUX_SDK_PROJECT_NAME} PRIVATE -Wno-error=cpp -Wno-error=unused-variable)

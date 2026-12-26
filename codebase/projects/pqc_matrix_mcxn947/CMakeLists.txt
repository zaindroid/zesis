# PQC operation matrix: ML-KEM-512/768/1024 and ML-DSA-44/65/87 for wolfSSL,
# PQClean and pqm4, plus classical baselines, on the FRDM-MCXN947. See suite.c.
#
#   -DMATRIX_WOLF_ASM=0|1  wolfSSL C (SP ECC) or Thumb-2 assembly build
#                          (the libraries of ../tls13_mcxn947/wolfssl-tls)
#   -DMATRIX_SET=0|1       0 = all three libraries benchmarked, 1 = wolfSSL only
#                          (PQClean is linked either way for the cross-check)
# Run build_pqm4_blobs.sh first (MATRIX_SET=0).
cmake_minimum_required(VERSION 3.22.0)
cmake_path(APPEND conf_file_path ${CMAKE_CURRENT_LIST_DIR} ${board}_${core_id} prj.conf)
set(CONF_FILE ${conf_file_path} ${CONF_FILE})
include(${SdkRootDirPath}/cmake/extension/mcux.cmake)
project(pqc_matrix LANGUAGES C CXX ASM PROJECT_BOARD_PORT_PATH ${board_root}/${board}/demo_apps/hello_world)
include(${SdkRootDirPath}/CMakeLists.txt)
include("${board}_${core_id}/board_files.cmake")
mcux_add_source(SOURCES suite.c pool_alloc.c)
mcux_convert_binary(BINARY ${APPLICATION_BINARY_DIR}/${MCUX_SDK_PROJECT_NAME}.bin)
mcux_add_config_mex_path( PATH ${board}_${core_id} )
mcux_add_include(INCLUDES .)
target_compile_options(${MCUX_SDK_PROJECT_NAME} PRIVATE -O2)

set(MATRIX_WOLF_ASM "0" CACHE STRING "1 = wolfSSL Thumb-2 assembly build")
set(MATRIX_SET "0" CACHE STRING "0 = wolfSSL+PQClean+pqm4, 1 = wolfSSL only")
target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE
    MATRIX_WOLF_ASM=${MATRIX_WOLF_ASM} MATRIX_SET=${MATRIX_SET}
    POOL_SIZE=\(120u*1024u\) WOLFSSL_USER_SETTINGS TLS13_SP_ECC=1 TLS13_ASM=${MATRIX_WOLF_ASM})

# wolfSSL: the TLS benchmark's libraries, so A and B use identical code
set(WOLFSSL_DIR "${CMAKE_CURRENT_LIST_DIR}/../../wolfssl")
set(WOLFSSL_TLS_DIR "${CMAKE_CURRENT_LIST_DIR}/../tls13_mcxn947/wolfssl-tls")
target_include_directories(${MCUX_SDK_PROJECT_NAME} PRIVATE
    "${WOLFSSL_TLS_DIR}" "${WOLFSSL_DIR}" "${WOLFSSL_DIR}/examples/configs")
if(MATRIX_WOLF_ASM)
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_asm")
else()
    set(WOLFSSL_TLS_LIBDIR "${WOLFSSL_TLS_DIR}/build_specc")
endif()
target_link_libraries(${MCUX_SDK_PROJECT_NAME} PRIVATE "${WOLFSSL_TLS_LIBDIR}/libwolfssl_tls13.a")

# PQClean clean C, all six parameter sets (fully namespaced, one shared fips202)
set(PQCLEAN "${CMAKE_CURRENT_LIST_DIR}/../../PQClean")
file(GLOB PQC_SRC
    ${PQCLEAN}/crypto_kem/ml-kem-512/clean/*.c ${PQCLEAN}/crypto_kem/ml-kem-768/clean/*.c
    ${PQCLEAN}/crypto_kem/ml-kem-1024/clean/*.c ${PQCLEAN}/crypto_sign/ml-dsa-44/clean/*.c
    ${PQCLEAN}/crypto_sign/ml-dsa-65/clean/*.c ${PQCLEAN}/crypto_sign/ml-dsa-87/clean/*.c)
target_sources(${MCUX_SDK_PROJECT_NAME} PRIVATE ${PQC_SRC} ${PQCLEAN}/common/fips202.c)
target_include_directories(${MCUX_SDK_PROJECT_NAME} PRIVATE "${PQCLEAN}" "${PQCLEAN}/common")

# pqm4: one renamed object per scheme (build_pqm4_blobs.sh)
if(MATRIX_SET EQUAL 0)
    foreach(s mlkem512 mlkem768 mlkem1024 mldsa44 mldsa65 mldsa87)
        target_link_libraries(${MCUX_SDK_PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/pqm4_blobs/pqm4_${s}.o")
    endforeach()
endif()

# PQClean/pqm4 fips202 call malloc/free: route them to the static pool.
target_link_options(${MCUX_SDK_PROJECT_NAME} PRIVATE "-Wl,--wrap=malloc" "-Wl,--wrap=free"
                    "-Wl,--defsym=__stack_size__=0x22000")
target_compile_options(${MCUX_SDK_PROJECT_NAME} PRIVATE -Wno-error=cpp -Wno-error=unused-variable
                       -Wno-error=unused-function)

# Diagnostics build: compare wolfSSL and PQClean ML-KEM encapsulation byte by byte
option(MATRIX_DIAG512 "ML-KEM-512 wolfSSL/PQClean diagnostic at boot" OFF)
if(MATRIX_DIAG512)
    target_compile_definitions(${MCUX_SDK_PROJECT_NAME} PRIVATE MATRIX_DIAG512)
endif()

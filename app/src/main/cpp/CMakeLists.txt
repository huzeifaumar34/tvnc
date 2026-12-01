cmake_minimum_required(VERSION 3.22.1)
project(tvnc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Núcleo RFB (C++ puro) fica em <raiz>/core
set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../../../core)

add_library(tvnc SHARED
    tvnc_jni.cpp
    ${CORE_DIR}/src/client.cpp
    ${CORE_DIR}/src/des.cpp)

target_include_directories(tvnc PRIVATE ${CORE_DIR}/include ${CORE_DIR}/src)
target_compile_options(tvnc PRIVATE -Wall -Wextra -fvisibility=hidden)

find_library(gles-lib GLESv2)
find_library(z-lib z)   # zlib já vem no sysroot do NDK
target_link_libraries(tvnc ${gles-lib} ${z-lib})

# Compatível com dispositivos de páginas de 16 KB (Android 15+)
target_link_options(tvnc PRIVATE -Wl,-z,max-page-size=16384)

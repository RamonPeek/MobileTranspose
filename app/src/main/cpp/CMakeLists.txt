cmake_minimum_required(VERSION 3.22.1)
project("mobiletranspose")

add_library(
    mobiletranspose
    SHARED
    audio_engine.cpp
    kiss_fft.c
)

find_library(log-lib log)

target_link_libraries(
    mobiletranspose
    ${log-lib}
)

target_compile_options(mobiletranspose PRIVATE -O2 -ffast-math)

cmake_minimum_required(VERSION 3.18.1)
project(cpu_hex VERSION 3.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(ANDROID)
    set(ANDROID_STL c++_shared)
endif()

# Optimized compilation flags for performance and size with security hardening
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O3 -flto -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 -fPIE -pie -Wall -Wextra")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--gc-sections -flto -Wl,-z,relro -Wl,-z,now -fPIE -pie")

add_executable(cpu_hex src/main.cpp)

set_target_properties(cpu_hex PROPERTIES
    OUTPUT_NAME "cpu_hex"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
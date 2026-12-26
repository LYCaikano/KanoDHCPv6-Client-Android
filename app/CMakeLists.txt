cmake_minimum_required(VERSION 3.22.1)
project(kanodhcpv6 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build the self-contained native DHCPv6 engine as PIE executable named libdhcpv6d.so
# so Android PackageManager extracts it directly to nativeLibraryDir with executable permissions.
add_executable(dhcpv6d
    src/main/cpp/dhcpv6_protocol.cpp
    src/main/cpp/ra_inspector.cpp
    src/main/cpp/dhcpv6_state_machine.cpp
    src/main/cpp/netlink_manager.cpp
    src/main/cpp/system_guard.cpp
    src/main/cpp/ipc_json.cpp
    src/main/cpp/daemon_loop.cpp
    src/main/cpp/main.cpp
)

set_target_properties(dhcpv6d PROPERTIES
    OUTPUT_NAME "dhcpv6d"
    PREFIX "lib"
    SUFFIX ".so"
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(dhcpv6d PRIVATE src/main/cpp)

# 16KB page-size alignment for Android 15/16+ compatibility + PIE + dead-code stripping
target_link_options(dhcpv6d PRIVATE
    "-pie"
    "-Wl,-z,max-page-size=16384"
    "-Wl,--gc-sections"
)

target_compile_options(dhcpv6d PRIVATE
    "-ffunction-sections"
    "-fdata-sections"
)

if(ANDROID)
    find_library(log-lib log)
    target_link_libraries(dhcpv6d PRIVATE ${log-lib})
endif()

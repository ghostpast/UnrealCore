cmake_minimum_required(VERSION 4.5.2)
project(httplib_build CXX)

set(HTTPLIB_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../cpp-httplib)

if(NOT EXISTS ${HTTPLIB_ROOT}/httplib.h)
    message(FATAL_ERROR "submodule src/deps/cpp-httplib не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- цель -----------------------------------------------------------------
# cpp-httplib используется как header-only. Upstream CMakeLists.txt не
# подключается: он ищет OpenSSL через find_package ещё на этапе конфигурации,
# а OpenSSL проекта собирается позже (цель openssl_ep).
add_library(httplib INTERFACE)
add_library(httplib::httplib ALIAS httplib)

target_include_directories(httplib SYSTEM
        INTERFACE $<BUILD_INTERFACE:${HTTPLIB_ROOT}>)

# Поддержка HTTPS через OpenSSL из src/deps/build/openssl.
target_compile_definitions(httplib INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(httplib INTERFACE openssl::ssl openssl::crypto)
add_dependencies(httplib openssl_ep)

if(WIN32)
    # crypt32 нужен для чтения системных сертификатов; для MSVC он приходит и
    # через #pragma comment, явная зависимость нужна другим тулчейнам.
    target_link_libraries(httplib INTERFACE ws2_32 crypt32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(httplib INTERFACE Threads::Threads)
endif()

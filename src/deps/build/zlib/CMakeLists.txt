include(ExternalProject)

# zlib имеет собственный CMakeLists.txt, но собирается внешним проектом, как
# OpenSSL и FreeTDS: его опции, цели и CPack не смешиваются с проектом.
# Результат — одна разделяемая библиотека (dll/so), её используют CascLib и
# MariaDB Connector/C; подмодуль не меняется.

set(ZLIB_SRC_DIR "${CMAKE_SOURCE_DIR}/src/deps/zlib")
set(ZLIB_EP_PREFIX "${CMAKE_CURRENT_BINARY_DIR}/ep")
set(ZLIB_EP_INSTALL "${CMAKE_CURRENT_BINARY_DIR}/install")

if(NOT EXISTS "${ZLIB_SRC_DIR}/CMakeLists.txt" OR
   NOT EXISTS "${ZLIB_SRC_DIR}/zlib.h")
    message(FATAL_ERROR
            "zlib submodule не инициализирован: git submodule update --init src/deps/zlib")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- конфигурация сборки ----
get_property(_zlib_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_zlib_multi_config)
    # Внешний проект собирается один раз; для мультиконфигурационных
    # генераторов берём Release.
    set(_zlib_cfg "Release")
else()
    set(_zlib_cfg "${CMAKE_BUILD_TYPE}")
    if(NOT _zlib_cfg)
        set(_zlib_cfg "Release")
    endif()
endif()

# ---- артефакты ----
if(WIN32)
    # Для Debug upstream добавляет к именам суффикс "d".
    set(_zlib_name "libz")
    if(_zlib_cfg STREQUAL "Debug")
        set(_zlib_name "libzd")
    endif()
    set(_zlib_runtime "${ZLIB_EP_INSTALL}/bin/${_zlib_name}.dll")
    set(_zlib_implib  "${ZLIB_EP_INSTALL}/lib/${_zlib_name}.lib")
    set(_zlib_byproducts "${_zlib_runtime}" "${_zlib_implib}")
else()
    set(_zlib_runtime "${ZLIB_EP_INSTALL}/lib/libz.so.1")
    set(_zlib_byproducts "${_zlib_runtime}")
endif()

ExternalProject_Add(zlib_ep
        SOURCE_DIR        "${ZLIB_SRC_DIR}"
        PREFIX            "${ZLIB_EP_PREFIX}"
        INSTALL_DIR       "${ZLIB_EP_INSTALL}"
        DOWNLOAD_COMMAND  ""
        UPDATE_COMMAND    ""
        PATCH_COMMAND     ""
        CMAKE_GENERATOR   "${CMAKE_GENERATOR}"
        CMAKE_ARGS
        -DCMAKE_BUILD_TYPE=${_zlib_cfg}
        -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
        -DCMAKE_MSVC_RUNTIME_LIBRARY=${CMAKE_MSVC_RUNTIME_LIBRARY}
        -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
        -DCMAKE_INSTALL_LIBDIR=lib
        -DZLIB_BUILD_SHARED=ON
        -DZLIB_BUILD_STATIC=OFF
        -DZLIB_BUILD_TESTING=OFF
        -DZLIB_INSTALL=ON
        BUILD_COMMAND
        ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${_zlib_cfg}
        INSTALL_COMMAND
        ${CMAKE_COMMAND} --install <BINARY_DIR> --config ${_zlib_cfg}
        BUILD_BYPRODUCTS  ${_zlib_byproducts}
        LOG_CONFIGURE     OFF
        LOG_BUILD         OFF
)

# каталог заголовков должен существовать на этапе конфигурации
file(MAKE_DIRECTORY "${ZLIB_EP_INSTALL}/include")

# ---- imported-цель ----
add_library(zlib_shared SHARED IMPORTED GLOBAL)
add_dependencies(zlib_shared zlib_ep)

set_target_properties(zlib_shared PROPERTIES
        IMPORTED_LOCATION             "${_zlib_runtime}"
        INTERFACE_INCLUDE_DIRECTORIES "${ZLIB_EP_INSTALL}/include")

if(WIN32)
    set_target_properties(zlib_shared PROPERTIES
            IMPORTED_IMPLIB               "${_zlib_implib}"
            INTERFACE_COMPILE_DEFINITIONS ZLIB_DLL)
else()
    set_target_properties(zlib_shared PROPERTIES IMPORTED_SONAME "libz.so.1")
    set(CMAKE_BUILD_RPATH "${CMAKE_BUILD_RPATH};${ZLIB_EP_INSTALL}/lib" PARENT_SCOPE)
endif()

add_library(ZLIB::ZLIB ALIAS zlib_shared)

# ---- копирование библиотеки в bin рядом с исполняемыми файлами ----
add_custom_target(zlib_runtime ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_zlib_runtime}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        DEPENDS zlib_ep
        COMMENT "zlib: копирование runtime-библиотеки в ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        VERBATIM)

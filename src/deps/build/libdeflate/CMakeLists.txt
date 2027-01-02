cmake_minimum_required(VERSION 4.5.2)
project(libdeflate_build C)

set(LIBDEFLATE_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../libdeflate)

if(NOT EXISTS ${LIBDEFLATE_ROOT}/CMakeLists.txt OR
   NOT EXISTS ${LIBDEFLATE_ROOT}/libdeflate.h)
    message(FATAL_ERROR "submodule src/deps/libdeflate не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- настройки upstream-сборки -------------------------------------------
# libdeflate поставляется с собственным CMakeLists.txt. Переиспользуем его и
# собираем только разделяемую библиотеку (dll/so) без программы gzip, тестов
# и установки.
set(LIBDEFLATE_BUILD_SHARED_LIB ON  CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_STATIC_LIB OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_GZIP       OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_INSTALL          OFF CACHE BOOL "" FORCE)

add_subdirectory(${LIBDEFLATE_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/libdeflate)

# ---- свойства цели --------------------------------------------------------
# Алиас libdeflate::libdeflate_shared создаёт сама upstream-сборка.
if(NOT TARGET libdeflate_shared)
    message(FATAL_ERROR "libdeflate: upstream-сборка не создала цель libdeflate_shared")
endif()

set_target_properties(libdeflate_shared PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows и .so на Linux направляем в bin, как у остальных подмодулей.
get_property(_libdeflate_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_libdeflate_multi_config)
    set(_libdeflate_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_libdeflate_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(libdeflate_shared PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_libdeflate_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_libdeflate_output_dir}")

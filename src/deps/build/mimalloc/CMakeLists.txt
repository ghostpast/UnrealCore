cmake_minimum_required(VERSION 4.5.2)
project(mimalloc_build C CXX)

set(MIMALLOC_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../mimalloc)

if(NOT EXISTS ${MIMALLOC_ROOT}/CMakeLists.txt OR
   NOT EXISTS ${MIMALLOC_ROOT}/include/mimalloc.h)
    message(FATAL_ERROR "submodule src/deps/mimalloc не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- настройки upstream-сборки -------------------------------------------
# mimalloc поставляется с собственным CMakeLists.txt. Переиспользуем его и
# собираем только разделяемую библиотеку (dll/so) без тестов.
set(MI_BUILD_SHARED ON  CACHE BOOL "" FORCE)
set(MI_BUILD_STATIC OFF CACHE BOOL "" FORCE)
set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
set(MI_BUILD_TESTS  OFF CACHE BOOL "" FORCE)

# Код библиотеки не рассчитан на C++23, поэтому для неё стандарт ниже.
set(CMAKE_CXX_STANDARD 17)

add_subdirectory(${MIMALLOC_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/mimalloc)

# ---- свойства цели --------------------------------------------------------
if(NOT TARGET mimalloc)
    message(FATAL_ERROR "mimalloc: upstream-сборка не создала цель mimalloc")
endif()
if(NOT TARGET mimalloc::mimalloc)
    add_library(mimalloc::mimalloc ALIAS mimalloc)
endif()

set_target_properties(mimalloc PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows попадает в bin через глобальный CMAKE_RUNTIME_OUTPUT_DIRECTORY,
# а на Linux .so по умолчанию остаётся в каталоге цели (тип LIBRARY).
# Направляем обе разделяемые библиотеки в bin, как у остальных подмодулей.
# mimalloc-redirect.dll (Windows) upstream сам копирует рядом с библиотекой.
get_property(_mimalloc_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_mimalloc_multi_config)
    set(_mimalloc_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_mimalloc_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(mimalloc PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_mimalloc_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_mimalloc_output_dir}")

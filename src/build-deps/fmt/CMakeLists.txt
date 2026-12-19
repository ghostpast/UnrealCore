cmake_minimum_required(VERSION 4.4.2)
project(fmt_build CXX)

set(FMT_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/fmt)

if(NOT EXISTS ${FMT_ROOT}/CMakeLists.txt OR
   NOT EXISTS ${FMT_ROOT}/include/fmt/format.h)
    message(FATAL_ERROR "submodule src/deps/fmt не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- настройки upstream-сборки -------------------------------------------
# fmt поставляется с собственным CMakeLists.txt. Переиспользуем его, но
# собираем только разделяемую библиотеку (dll/so) без тестов, документации
# и установки.
set(FMT_DOC      OFF CACHE BOOL "" FORCE)
set(FMT_TEST     OFF CACHE BOOL "" FORCE)
set(FMT_FUZZ     OFF CACHE BOOL "" FORCE)
set(FMT_CUDA_TEST OFF CACHE BOOL "" FORCE)
set(FMT_INSTALL  OFF CACHE BOOL "" FORCE)
set(FMT_OS       ON  CACHE BOOL "" FORCE)

# Нормальная переменная действует только в области этого каталога и его
# подкаталога, поэтому остальные цели проекта остаются статическими.
set(BUILD_SHARED_LIBS ON)

add_subdirectory(${FMT_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/fmt)

# ---- свойства цели --------------------------------------------------------
if(NOT TARGET fmt)
    message(FATAL_ERROR "fmt: upstream-сборка не создала цель fmt")
endif()
if(NOT TARGET fmt::fmt)
    add_library(fmt::fmt ALIAS fmt)
endif()

# Стандарт проекта — C++23.
set_target_properties(fmt PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)

target_compile_features(fmt PUBLIC cxx_std_23)

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows попадает в bin через глобальный CMAKE_RUNTIME_OUTPUT_DIRECTORY,
# а на Linux .so по умолчанию остаётся в каталоге цели (тип LIBRARY).
# Направляем обе разделяемые библиотеки в bin, как у остальных подмодулей.
get_property(_fmt_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_fmt_multi_config)
    set(_fmt_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_fmt_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(fmt PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_fmt_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_fmt_output_dir}")

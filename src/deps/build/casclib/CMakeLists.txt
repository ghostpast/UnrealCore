cmake_minimum_required(VERSION 4.5.2)
project(casclib_build C CXX)

set(CASCLIB_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../casclib)

if(NOT EXISTS ${CASCLIB_ROOT}/CMakeLists.txt OR
   NOT EXISTS ${CASCLIB_ROOT}/src/CascLib.h)
    message(FATAL_ERROR "submodule src/deps/casclib не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- настройки upstream-сборки -------------------------------------------
# CascLib поставляется с собственным CMakeLists.txt. Переиспользуем его и
# собираем только разделяемую библиотеку (dll/so) без тестового приложения.
set(CASC_BUILD_SHARED_LIB ON  CACHE BOOL "" FORCE)
set(CASC_BUILD_STATIC_LIB OFF CACHE BOOL "" FORCE)
set(CASC_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(CASC_UNICODE          OFF CACHE BOOL "" FORCE)

# zlib берётся из подмодуля src/deps/zlib (см. src/deps/build/zlib), а не из
# поставки CascLib и не из системы. Пути для find_package(ZLIB) в upstream-сборке
# заданы заранее, поэтому штатный FindZLIB ничего не ищет и использует уже
# созданную цель ZLIB::ZLIB. Сама библиотека на этапе конфигурации ещё не собрана.
if(NOT TARGET ZLIB::ZLIB)
    message(FATAL_ERROR "CascLib: нет цели ZLIB::ZLIB (проверьте add_subdirectory(src/deps/build/zlib))")
endif()
get_target_property(ZLIB_INCLUDE_DIR ZLIB::ZLIB INTERFACE_INCLUDE_DIRECTORIES)
get_target_property(ZLIB_LIBRARY ZLIB::ZLIB IMPORTED_LOCATION)

# Upstream объявляет cmake_minimum_required(VERSION 3.2), а CMake 4.x
# не принимает версии ниже 3.5.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

# Код библиотеки не рассчитан на C++23, поэтому для неё стандарт ниже.
set(CMAKE_CXX_STANDARD 17)

# EXCLUDE_FROM_ALL отключает upstream-правила install; сама библиотека
# собирается как зависимость common.
add_subdirectory(${CASCLIB_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/casclib EXCLUDE_FROM_ALL)

# ---- свойства цели --------------------------------------------------------
if(NOT TARGET casc)
    message(FATAL_ERROR "CascLib: upstream-сборка не создала цель casc")
endif()
if(NOT TARGET casc::casc)
    add_library(casc::casc ALIAS casc)
endif()

set_target_properties(casc PROPERTIES POSITION_INDEPENDENT_CODE ON)

# zlib должен быть собран и скопирован в bin раньше, чем CascLib.
add_dependencies(casc zlib_ep zlib_runtime)

# ---- распаковка через libdeflate ------------------------------------------
# CascDecompress подменяется реализацией на libdeflate (CascDecompressDeflate.cpp).
# Исходная функция переименовывается только в своём файле и остаётся запасной,
# подмодуль не меняется.
if(NOT TARGET libdeflate::libdeflate_shared)
    message(FATAL_ERROR "CascLib: нет цели libdeflate (проверьте add_subdirectory(src/deps/build/libdeflate))")
endif()
set_source_files_properties(${CASCLIB_ROOT}/src/CascDecompress.cpp
        TARGET_DIRECTORY casc
        PROPERTIES COMPILE_DEFINITIONS CascDecompress=CascDecompressZlib)
target_sources(casc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/CascDecompressDeflate.cpp)
target_include_directories(casc PRIVATE ${CASCLIB_ROOT}/src)
# Сигнатура без PRIVATE, как в upstream: смешивать две формы CMake не разрешает.
# BUILD_INTERFACE: у CascLib есть install(EXPORT), и без этой обёртки CMake
# требует включить libdeflate_shared в тот же набор экспорта.
target_link_libraries(casc $<BUILD_INTERFACE:libdeflate::libdeflate_shared>)

# DllMain.c сам объявляет WIN32_LEAN_AND_MEAN, уже заданный для всего проекта
# (C4005). Предупреждение отключено только для этого файла, подмодуль не меняется.
if(MSVC)
    set_source_files_properties(${CASCLIB_ROOT}/src/DllMain.c
            TARGET_DIRECTORY casc
            PROPERTIES COMPILE_OPTIONS "/wd4005")
endif()

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows попадает в bin через глобальный CMAKE_RUNTIME_OUTPUT_DIRECTORY,
# а на Linux .so по умолчанию остаётся в каталоге цели (тип LIBRARY).
# Направляем обе разделяемые библиотеки в bin, как у остальных подмодулей.
get_property(_casc_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_casc_multi_config)
    set(_casc_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_casc_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(casc PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_casc_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_casc_output_dir}")

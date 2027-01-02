cmake_minimum_required(VERSION 4.5.2)
project(onetbb_build C CXX)

set(ONETBB_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../onetbb)

if(NOT EXISTS ${ONETBB_ROOT}/CMakeLists.txt OR
   NOT EXISTS ${ONETBB_ROOT}/include/oneapi/tbb/version.h)
    message(FATAL_ERROR "submodule src/deps/onetbb не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- настройки upstream-сборки -------------------------------------------
# oneTBB поставляется с собственным CMakeLists.txt. Переиспользуем его и
# собираем только разделяемую библиотеку tbb (dll/so) без тестов, примеров
# и установки. Аллокатор tbbmalloc не нужен: в проекте используется mimalloc.
set(TBB_TEST              OFF CACHE BOOL "" FORCE)
set(TBB_EXAMPLES          OFF CACHE BOOL "" FORCE)
set(TBB_STRICT            OFF CACHE BOOL "" FORCE)
set(TBB_INSTALL           OFF CACHE BOOL "" FORCE)
set(TBBMALLOC_BUILD       OFF CACHE BOOL "" FORCE)
set(TBBMALLOC_PROXY_BUILD OFF CACHE BOOL "" FORCE)
set(TBB4PY_BUILD          OFF CACHE BOOL "" FORCE)
# Не зависим от установленного в системе hwloc (нужен только для tbbbind).
set(TBB_DISABLE_HWLOC_AUTOMATIC_SEARCH ON CACHE BOOL "" FORCE)
# Thread Composability Manager требует hwloc, поэтому отключаем его явно.
set(TCM_BUILD OFF CACHE BOOL "" FORCE)
# Windows: tbb загружает вспомогательные dll только с проверенной подписью.
# Своих таких dll проект не собирает, так что неподписанные просто не нужны.
set(TBB_VERIFY_DEPENDENCY_SIGNATURE ON CACHE BOOL "" FORCE)

# Нормальные переменные действуют только в области этого каталога и его
# подкаталога.
set(BUILD_SHARED_LIBS ON)
# Код библиотеки не рассчитан на C++23, поэтому для неё стандарт ниже.
set(CMAKE_CXX_STANDARD 17)

add_subdirectory(${ONETBB_ROOT} ${CMAKE_CURRENT_BINARY_DIR}/onetbb)

# ---- свойства цели --------------------------------------------------------
# Алиас TBB::tbb создаёт сама upstream-сборка.
if(NOT TARGET tbb)
    message(FATAL_ERROR "oneTBB: upstream-сборка не создала цель tbb")
endif()

set_target_properties(tbb PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Библиотека подключается только через цель CMake: без этого заголовки TBB
# под MSVC добавляют #pragma comment(lib, ...) с именем без пути.
target_compile_definitions(tbb INTERFACE __TBB_NO_IMPLICIT_LINKAGE=1)

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows и .so на Linux направляем в bin, как у остальных подмодулей.
get_property(_onetbb_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_onetbb_multi_config)
    set(_onetbb_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_onetbb_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(tbb PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_onetbb_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_onetbb_output_dir}")

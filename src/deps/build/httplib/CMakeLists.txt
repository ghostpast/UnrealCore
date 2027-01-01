cmake_minimum_required(VERSION 4.5.2)
project(httplib_build CXX)

# Путь нормализуется: src/common тоже следит за httplib.h, и при разной записи
# одного пути Ninja получает два одинаковых правила ("multiple times").
cmake_path(SET HTTPLIB_ROOT NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../cpp-httplib")

if(NOT EXISTS ${HTTPLIB_ROOT}/httplib.h)
    message(FATAL_ERROR "submodule src/deps/cpp-httplib не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- разделение заголовка -------------------------------------------------
# cpp-httplib поставляется одним заголовком. Для разделяемой библиотеки
# split.pl делит его на httplib.h и httplib.cc в каталоге сборки. Upstream
# CMakeLists.txt не подключается: ему нужен Python, а OpenSSL он ищет через
# find_package ещё на этапе конфигурации, до сборки openssl_ep.
find_package(Perl REQUIRED)

set(_httplib_split_dir ${CMAKE_CURRENT_BINARY_DIR}/split)
set(_httplib_out_dir   ${CMAKE_CURRENT_BINARY_DIR}/out)
file(MAKE_DIRECTORY ${_httplib_split_dir} ${_httplib_out_dir})

execute_process(
        COMMAND ${PERL_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/split.pl
                ${HTTPLIB_ROOT}/httplib.h ${_httplib_split_dir}
        RESULT_VARIABLE _httplib_split_result
        ERROR_VARIABLE _httplib_split_error)
if(NOT _httplib_split_result EQUAL 0)
    message(FATAL_ERROR "cpp-httplib: не удалось разделить httplib.h\n${_httplib_split_error}")
endif()

# Копируются только изменившиеся файлы, иначе каждая переконфигурация
# вызывала бы пересборку.
foreach(_file httplib.h httplib.cc)
    file(COPY_FILE ${_httplib_split_dir}/${_file} ${_httplib_out_dir}/${_file} ONLY_IF_DIFFERENT)
endforeach()

# После обновления подмодуля или скрипта разделение повторится само.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        ${HTTPLIB_ROOT}/httplib.h
        ${CMAKE_CURRENT_SOURCE_DIR}/split.pl)

# ---- цель -----------------------------------------------------------------
add_library(httplib SHARED ${_httplib_out_dir}/httplib.cc)
add_library(httplib::httplib ALIAS httplib)

set_target_properties(httplib PROPERTIES
        OUTPUT_NAME httplib
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    # Заголовок не размечен dllexport, экспорт берёт на себя CMake.
    set_target_properties(httplib PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()
if(MSVC)
    # Вся реализация в одной единице трансляции: секций больше обычного предела.
    target_compile_options(httplib PRIVATE /bigobj)
endif()

target_include_directories(httplib SYSTEM
        PUBLIC $<BUILD_INTERFACE:${_httplib_out_dir}>)

# Поддержка HTTPS через OpenSSL из src/deps/build/openssl.
target_compile_definitions(httplib PUBLIC CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(httplib PUBLIC openssl::ssl openssl::crypto)
add_dependencies(httplib openssl_ep)

if(WIN32)
    # crypt32 нужен для чтения системных сертификатов; для MSVC он приходит и
    # через #pragma comment, явная зависимость нужна другим тулчейнам.
    target_link_libraries(httplib PUBLIC ws2_32 crypt32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(httplib PUBLIC Threads::Threads)
endif()

# ---- размещение артефактов ------------------------------------------------
# DLL на Windows попадает в bin через глобальный CMAKE_RUNTIME_OUTPUT_DIRECTORY,
# а на Linux .so по умолчанию остаётся в каталоге цели (тип LIBRARY).
# Направляем обе разделяемые библиотеки в bin, как у остальных подмодулей.
get_property(_httplib_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_httplib_multi_config)
    set(_httplib_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_httplib_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(httplib PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_httplib_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_httplib_output_dir}")

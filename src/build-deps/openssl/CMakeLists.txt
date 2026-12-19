include(ExternalProject)

# OpenSSL не имеет собственного CMake: сборка идёт через `perl Configure`
# и nmake (Windows) / make (Linux). Собираем внешним проектом, вне дерева
# исходников, и устанавливаем (install_sw) в каталог внутри binary dir.
# Результат — две отдельные разделяемые библиотеки: crypto и ssl.

set(OPENSSL_SRC_DIR "${CMAKE_SOURCE_DIR}/src/deps/openssl")
set(OPENSSL_PREFIX  "${CMAKE_CURRENT_BINARY_DIR}/ep")
set(OPENSSL_INSTALL "${CMAKE_CURRENT_BINARY_DIR}/install")

if(NOT EXISTS "${OPENSSL_SRC_DIR}/Configure" OR
   NOT EXISTS "${OPENSSL_SRC_DIR}/VERSION.dat")
    message(FATAL_ERROR
            "OpenSSL submodule не инициализирован: git submodule update --init src/deps/openssl")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- версия из подмодуля (нужна для имён библиотек) ----
file(STRINGS "${OPENSSL_SRC_DIR}/VERSION.dat" _ossl_ver_lines)
foreach(_line IN LISTS _ossl_ver_lines)
    if(_line MATCHES "^MAJOR=([0-9]+)")
        set(OPENSSL_VERSION_MAJOR ${CMAKE_MATCH_1})
    elseif(_line MATCHES "^MINOR=([0-9]+)")
        set(OPENSSL_VERSION_MINOR ${CMAKE_MATCH_1})
    elseif(_line MATCHES "^PATCH=([0-9]+)")
        set(OPENSSL_VERSION_PATCH ${CMAKE_MATCH_1})
    endif()
endforeach()
if(NOT DEFINED OPENSSL_VERSION_MAJOR)
    message(FATAL_ERROR "OpenSSL: не удалось прочитать MAJOR из VERSION.dat")
endif()
if(NOT DEFINED OPENSSL_VERSION_MINOR)
    set(OPENSSL_VERSION_MINOR 0)
endif()
if(NOT DEFINED OPENSSL_VERSION_PATCH)
    set(OPENSSL_VERSION_PATCH 0)
endif()

# Пути и версия для соседних модулей (libpq, FreeTDS) и src/common.
set(OPENSSL_INSTALL_DIR "${OPENSSL_INSTALL}" CACHE INTERNAL "OpenSSL: каталог установки")
set(OPENSSL_VERSION_MAJOR "${OPENSSL_VERSION_MAJOR}" CACHE INTERNAL "OpenSSL: мажорная версия")
set(OPENSSL_VERSION "${OPENSSL_VERSION_MAJOR}.${OPENSSL_VERSION_MINOR}.${OPENSSL_VERSION_PATCH}"
        CACHE INTERNAL "OpenSSL: полная версия")

# ---- Perl ----
# Нужен для `perl Configure`. Под Windows OpenSSL требует нативный Perl
# (например, Strawberry Perl); Perl из Git for Windows (Cygwin) не подходит.
if(WIN32)
    set(_ossl_native_perl "")

    # Уже заданный (кэш или -DOPENSSL_PERL) оставляем, только если он нативный.
    if(OPENSSL_PERL AND EXISTS "${OPENSSL_PERL}")
        execute_process(
                COMMAND "${OPENSSL_PERL}" -e "print $^O"
                OUTPUT_VARIABLE _ossl_cached_perl_os
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
        if(_ossl_cached_perl_os STREQUAL "MSWin32")
            set(_ossl_native_perl "${OPENSSL_PERL}")
        endif()
    endif()

    # Иначе перебираем все perl из PATH и берём первый нативный.
    if(NOT _ossl_native_perl)
        execute_process(
                COMMAND where perl
                OUTPUT_VARIABLE _ossl_perl_candidates
                OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE _ossl_where_rc
                ERROR_QUIET)
        if(_ossl_where_rc EQUAL 0)
            string(REPLACE "\r" "" _ossl_perl_candidates "${_ossl_perl_candidates}")
            string(REPLACE "\n" ";" _ossl_perl_candidates "${_ossl_perl_candidates}")
            foreach(_cand IN LISTS _ossl_perl_candidates)
                if(NOT _cand OR NOT EXISTS "${_cand}")
                    continue()
                endif()
                execute_process(
                        COMMAND "${_cand}" -e "print $^O"
                        OUTPUT_VARIABLE _cand_os
                        OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET)
                if(_cand_os STREQUAL "MSWin32")
                    set(_ossl_native_perl "${_cand}")
                    break()
                endif()
            endforeach()
        endif()
    endif()

    if(_ossl_native_perl)
        set(OPENSSL_PERL "${_ossl_native_perl}" CACHE FILEPATH "Perl для сборки OpenSSL" FORCE)
    else()
        unset(OPENSSL_PERL CACHE)
        unset(OPENSSL_PERL)
    endif()
else()
    find_program(OPENSSL_PERL NAMES perl)
endif()

if(NOT OPENSSL_PERL)
    message(FATAL_ERROR
            "Нативный Perl не найден — он нужен для конфигурации OpenSSL.\n"
            "  Windows: установить Strawberry Perl (strawberryperl.com) и добавить в PATH.\n"
            "  Linux:   apt install perl / dnf install perl\n"
            "Либо задать вручную: -DOPENSSL_PERL=<путь к perl>")
endif()
message(STATUS "OpenSSL: perl = ${OPENSSL_PERL}, версия ${OPENSSL_VERSION_MAJOR}.x")

if(WIN32)
    execute_process(
            COMMAND ${OPENSSL_PERL} -e "print $^O"
            OUTPUT_VARIABLE _ossl_perl_os
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
    if(NOT _ossl_perl_os STREQUAL "MSWin32")
        message(FATAL_ERROR
                "OpenSSL: для сборки под Windows нужен нативный Perl (Strawberry Perl), "
                "а выбран ${OPENSSL_PERL} (${_ossl_perl_os}).\n"
                "Установите Strawberry Perl либо задайте -DOPENSSL_PERL=<путь к нативному perl>")
    endif()
endif()

# ---- конфигурация сборки ----
get_property(_ossl_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_ossl_multi_config)
    # Configure принимает один вариант за раз; для мультиконфигурационных
    # генераторов берём Release (OpenSSL всё равно собирается одним внешним проектом).
    set(_ossl_cfg "Release")
else()
    set(_ossl_cfg "${CMAKE_BUILD_TYPE}")
    if(NOT _ossl_cfg)
        set(_ossl_cfg "Release")
    endif()
endif()

if(_ossl_cfg STREQUAL "Debug")
    set(_ossl_build_flag --debug)
else()
    set(_ossl_build_flag --release)
endif()

set(_ossl_configure_opts
        shared
        no-tests
        no-docs
        ${_ossl_build_flag}
        --prefix=<INSTALL_DIR>
        --openssldir=<INSTALL_DIR>/ssl
        --libdir=lib)

if(WIN32)
    # no-asm: чтобы не требовать NASM. Для продакшена можно убрать флаг и поставить NASM.
    list(APPEND _ossl_configure_opts no-asm)
    set(_ossl_target VC-WIN64A)

    find_program(OPENSSL_NMAKE NAMES nmake)
    if(NOT OPENSSL_NMAKE)
        message(FATAL_ERROR
                "nmake не найден. Запускайте конфигурацию из окружения Visual Studio "
                "(x64 Native Tools Command Prompt) либо задайте -DOPENSSL_NMAKE=<путь>")
    endif()
    set(_ossl_make_cmd "${OPENSSL_NMAKE}")
    set(_ossl_make_jobs "")
else()
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "OpenSSL: неподдерживаемая платформа: ${CMAKE_SYSTEM_NAME}")
    endif()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(_ossl_target linux-aarch64)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
        set(_ossl_target linux-x86_64)
    else()
        message(FATAL_ERROR "OpenSSL: неподдерживаемая архитектура Linux: ${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    list(APPEND _ossl_configure_opts -fPIC)

    find_program(OPENSSL_MAKE NAMES make gmake)
    if(NOT OPENSSL_MAKE)
        message(FATAL_ERROR "make не найден. Linux: apt install make")
    endif()
    cmake_host_system_information(RESULT _ossl_cores QUERY NUMBER_OF_LOGICAL_CORES)
    set(_ossl_make_cmd "${OPENSSL_MAKE}")
    set(_ossl_make_jobs -j${_ossl_cores})
endif()

# ---- артефакты ----
if(WIN32)
    set(_ossl_crypto_runtime "${OPENSSL_INSTALL}/bin/libcrypto-${OPENSSL_VERSION_MAJOR}-x64.dll")
    set(_ossl_ssl_runtime    "${OPENSSL_INSTALL}/bin/libssl-${OPENSSL_VERSION_MAJOR}-x64.dll")
    set(_ossl_crypto_implib  "${OPENSSL_INSTALL}/lib/libcrypto.lib")
    set(_ossl_ssl_implib     "${OPENSSL_INSTALL}/lib/libssl.lib")
    set(_ossl_byproducts
            "${_ossl_crypto_runtime}" "${_ossl_ssl_runtime}"
            "${_ossl_crypto_implib}"  "${_ossl_ssl_implib}")
else()
    set(_ossl_crypto_runtime "${OPENSSL_INSTALL}/lib/libcrypto.so.${OPENSSL_VERSION_MAJOR}")
    set(_ossl_ssl_runtime    "${OPENSSL_INSTALL}/lib/libssl.so.${OPENSSL_VERSION_MAJOR}")
    set(_ossl_byproducts "${_ossl_crypto_runtime}" "${_ossl_ssl_runtime}")
endif()

ExternalProject_Add(openssl_ep
        SOURCE_DIR        "${OPENSSL_SRC_DIR}"
        PREFIX            "${OPENSSL_PREFIX}"
        INSTALL_DIR       "${OPENSSL_INSTALL}"
        DOWNLOAD_COMMAND  ""
        UPDATE_COMMAND    ""
        PATCH_COMMAND     ""
        CONFIGURE_COMMAND
        ${OPENSSL_PERL} <SOURCE_DIR>/Configure ${_ossl_target} ${_ossl_configure_opts}
        BUILD_COMMAND     ${_ossl_make_cmd} ${_ossl_make_jobs}
        INSTALL_COMMAND   ${_ossl_make_cmd} install_sw
        BUILD_BYPRODUCTS  ${_ossl_byproducts}
        LOG_CONFIGURE     OFF
        LOG_BUILD         OFF
)

# каталог заголовков должен существовать на этапе конфигурации
file(MAKE_DIRECTORY "${OPENSSL_INSTALL}/include")

# ---- imported-цели ----
add_library(openssl_crypto SHARED IMPORTED GLOBAL)
add_library(openssl_ssl    SHARED IMPORTED GLOBAL)
add_dependencies(openssl_crypto openssl_ep)
add_dependencies(openssl_ssl    openssl_ep)

set_target_properties(openssl_crypto PROPERTIES
        IMPORTED_LOCATION             "${_ossl_crypto_runtime}"
        INTERFACE_INCLUDE_DIRECTORIES "${OPENSSL_INSTALL}/include")
set_target_properties(openssl_ssl PROPERTIES
        IMPORTED_LOCATION             "${_ossl_ssl_runtime}"
        INTERFACE_INCLUDE_DIRECTORIES "${OPENSSL_INSTALL}/include"
        INTERFACE_LINK_LIBRARIES      openssl_crypto)

if(WIN32)
    set_target_properties(openssl_crypto PROPERTIES IMPORTED_IMPLIB "${_ossl_crypto_implib}")
    set_target_properties(openssl_ssl    PROPERTIES IMPORTED_IMPLIB "${_ossl_ssl_implib}")
else()
    set_target_properties(openssl_crypto PROPERTIES IMPORTED_SONAME "libcrypto.so.${OPENSSL_VERSION_MAJOR}")
    set_target_properties(openssl_ssl    PROPERTIES IMPORTED_SONAME "libssl.so.${OPENSSL_VERSION_MAJOR}")
    set(CMAKE_BUILD_RPATH "${CMAKE_BUILD_RPATH};${OPENSSL_INSTALL}/lib" PARENT_SCOPE)
endif()

add_library(openssl::crypto ALIAS openssl_crypto)
add_library(openssl::ssl    ALIAS openssl_ssl)

# ---- копирование библиотек в bin рядом с исполняемыми файлами ----
add_custom_target(openssl_runtime ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${_ossl_crypto_runtime}" "${_ossl_ssl_runtime}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        DEPENDS openssl_ep
        COMMENT "OpenSSL: копирование runtime-библиотек в ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        VERBATIM)

# ---- подключение к общей сборке ----
# На момент обработки этого файла цель common ещё не создана, поэтому
# добавляем зависимость отложенно, в конце конфигурации корневого каталога.
function(_openssl_attach_to_common)
    if(TARGET common)
        add_dependencies(common openssl_runtime)
    endif()
endfunction()
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _openssl_attach_to_common)

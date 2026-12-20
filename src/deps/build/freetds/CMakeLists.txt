include(ExternalProject)

set(FREETDS_SRC_DIR "${CMAKE_SOURCE_DIR}/src/deps/freetds")
set(FREETDS_PREFIX  "${CMAKE_CURRENT_BINARY_DIR}/ep")
set(FREETDS_INSTALL "${CMAKE_CURRENT_BINARY_DIR}/install")

# OpenSSL из src/deps/build/openssl.
if(WIN32)
    set(_freetds_openssl_ssl    "${OPENSSL_INSTALL_DIR}/lib/libssl.lib")
    set(_freetds_openssl_crypto "${OPENSSL_INSTALL_DIR}/lib/libcrypto.lib")
else()
    set(_freetds_openssl_ssl    "${OPENSSL_INSTALL_DIR}/lib/libssl.so.${OPENSSL_VERSION_MAJOR}")
    set(_freetds_openssl_crypto "${OPENSSL_INSTALL_DIR}/lib/libcrypto.so.${OPENSSL_VERSION_MAJOR}")
endif()

# FreeTDS собирается внешним проектом с уровнем предупреждений /W3.
# В коде библиотеки есть сужения длин, сокетов и сравнения signed/unsigned,
# из-за них MSVC на /W3 выдаёт C4267, C4244 и C4018. Гасим только их.
if(MSVC)
    set(_freetds_c_flags "${CMAKE_C_FLAGS} /W3 /wd4244 /wd4018 /wd4267")
    list(APPEND _freetds_extra_args "-DCMAKE_C_FLAGS=${_freetds_c_flags}")
endif()

if(NOT EXISTS "${FREETDS_SRC_DIR}/configure.ac")
    message(FATAL_ERROR
            "FreeTDS submodule не инициализирован: git submodule update --init --recursive")
endif()

# --- Perl: нужен для генерации src/replacements/iconv_charsets.h ---
# Под Windows FreeTDS требует нативный Perl (Strawberry Perl);
# Perl из Git for Windows (Cygwin) не подходит.
if(WIN32)
    set(_freetds_native_perl "")

    # Уже заданный (кэш или -DFREETDS_PERL) оставляем, только если он нативный.
    if(FREETDS_PERL AND EXISTS "${FREETDS_PERL}")
        execute_process(
                COMMAND "${FREETDS_PERL}" -e "print $^O"
                OUTPUT_VARIABLE _freetds_cached_perl_os
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET)
        if(_freetds_cached_perl_os STREQUAL "MSWin32")
            set(_freetds_native_perl "${FREETDS_PERL}")
        endif()
    endif()

    # Иначе перебираем все perl из PATH и берём первый нативный.
    if(NOT _freetds_native_perl)
        execute_process(
                COMMAND where perl
                OUTPUT_VARIABLE _freetds_perl_candidates
                OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE _freetds_where_rc
                ERROR_QUIET)
        if(_freetds_where_rc EQUAL 0)
            string(REPLACE "\r" "" _freetds_perl_candidates "${_freetds_perl_candidates}")
            string(REPLACE "\n" ";" _freetds_perl_candidates "${_freetds_perl_candidates}")
            foreach(_cand IN LISTS _freetds_perl_candidates)
                if(NOT _cand OR NOT EXISTS "${_cand}")
                    continue()
                endif()
                execute_process(
                        COMMAND "${_cand}" -e "print $^O"
                        OUTPUT_VARIABLE _cand_os
                        OUTPUT_STRIP_TRAILING_WHITESPACE
                        ERROR_QUIET)
                if(_cand_os STREQUAL "MSWin32")
                    set(_freetds_native_perl "${_cand}")
                    break()
                endif()
            endforeach()
        endif()
    endif()

    if(_freetds_native_perl)
        set(FREETDS_PERL "${_freetds_native_perl}" CACHE FILEPATH "Perl для сборки FreeTDS" FORCE)
    else()
        unset(FREETDS_PERL CACHE)
        unset(FREETDS_PERL)
    endif()
else()
    find_program(FREETDS_PERL NAMES perl)
endif()

if(NOT FREETDS_PERL)
    message(FATAL_ERROR
            "Нативный Perl не найден — он нужен FreeTDS для генерации iconv_charsets.h.\n"
            "  Windows: установить Strawberry Perl (strawberryperl.com) и добавить в PATH.\n"
            "  Linux:   apt install perl / dnf install perl\n"
            "Либо задать вручную: -DFREETDS_PERL=<путь к perl>")
endif()
message(STATUS "FreeTDS: perl = ${FREETDS_PERL}")

if(WIN32)
    execute_process(
            COMMAND ${FREETDS_PERL} -e "print $^O"
            OUTPUT_VARIABLE _freetds_perl_os
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET)
    if(NOT _freetds_perl_os STREQUAL "MSWin32")
        message(FATAL_ERROR
                "FreeTDS: для сборки под Windows нужен нативный Perl (Strawberry Perl), "
                "а выбран ${FREETDS_PERL} (${_freetds_perl_os}).\n"
                "Установите Strawberry Perl либо задайте -DFREETDS_PERL=<путь к нативному perl>")
    endif()
endif()

find_program(FREETDS_GPERF NAMES gperf)
if(NOT FREETDS_GPERF)
    message(FATAL_ERROR "gperf не найден. Windows: choco install gperf. Linux: apt install gperf")
endif()

get_property(_freetds_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_freetds_multi_config)
    set(_freetds_build_cfg "$<CONFIG>")
    set(_freetds_cfg_dir   "/$<CONFIG>")   # VS/Xcode кладут артефакты в подкаталог конфигурации
else()
    set(_freetds_build_cfg "${CMAKE_BUILD_TYPE}")
    if(NOT _freetds_build_cfg)
        set(_freetds_build_cfg "Release")
    endif()
    set(_freetds_cfg_dir "")
endif()

# --- артефакты, о которых должен знать генератор сборки ---
set(_freetds_byproducts
        "<BINARY_DIR>/src/ctlib${_freetds_cfg_dir}/${CMAKE_SHARED_LIBRARY_PREFIX}ct${CMAKE_SHARED_LIBRARY_SUFFIX}")
if(WIN32)
    list(APPEND _freetds_byproducts
            "<BINARY_DIR>/src/ctlib${_freetds_cfg_dir}/${CMAKE_IMPORT_LIBRARY_PREFIX}ct${CMAKE_IMPORT_LIBRARY_SUFFIX}")
endif()

# CMP0225 (CMake 4.5): CONFIGURE_COMMAND по умолчанию сам задаёт
# CMAKE_INSTALL_PREFIX=<INSTALL_DIR>, явный -D не нужен.
ExternalProject_Add(freetds_ep
        SOURCE_DIR        "${FREETDS_SRC_DIR}"
        PREFIX            "${FREETDS_PREFIX}"
        INSTALL_DIR       "${FREETDS_INSTALL}"
        DOWNLOAD_COMMAND  ""
        UPDATE_COMMAND    ""
        PATCH_COMMAND     ""
        CMAKE_GENERATOR   "${CMAKE_GENERATOR}"
        CMAKE_ARGS
        -DCMAKE_BUILD_TYPE=${_freetds_build_cfg}
        -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
        -DCMAKE_MSVC_RUNTIME_LIBRARY=${CMAKE_MSVC_RUNTIME_LIBRARY}
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        ${_freetds_extra_args}
        -DPERL_EXECUTABLE=${FREETDS_PERL}
        -DGPERF=${FREETDS_GPERF}
        -DWITH_OPENSSL=ON
        -DOPENSSL_ROOT_DIR=${OPENSSL_INSTALL_DIR}
        -DOPENSSL_INCLUDE_DIR=${OPENSSL_INSTALL_DIR}/include
        -DOPENSSL_SSL_LIBRARY=${_freetds_openssl_ssl}
        -DOPENSSL_CRYPTO_LIBRARY=${_freetds_openssl_crypto}
        -DENABLE_ODBC_WIDE=OFF
        -DENABLE_ODBC_MARS=OFF
        -DENABLE_KRB5=OFF
        -DENABLE_MSDBLIB=OFF
        BUILD_COMMAND
        ${CMAKE_COMMAND} --build <BINARY_DIR> --config ${_freetds_build_cfg} --target ct
        INSTALL_COMMAND   ""
        BUILD_BYPRODUCTS  ${_freetds_byproducts}
        LOG_CONFIGURE     OFF
        LOG_BUILD         OFF
)

# FreeTDS конфигурируется и собирается после установки OpenSSL.
add_dependencies(freetds_ep openssl_ep)

ExternalProject_Get_Property(freetds_ep BINARY_DIR)

set(_freetds_ct_dir "${BINARY_DIR}/src/ctlib${_freetds_cfg_dir}")

set(FREETDS_CT_RUNTIME
        "${_freetds_ct_dir}/${CMAKE_SHARED_LIBRARY_PREFIX}ct${CMAKE_SHARED_LIBRARY_SUFFIX}")

add_library(freetds_ct SHARED IMPORTED GLOBAL)
add_dependencies(freetds_ct freetds_ep)

set_target_properties(freetds_ct PROPERTIES
        IMPORTED_LOCATION             "${FREETDS_CT_RUNTIME}"
        INTERFACE_INCLUDE_DIRECTORIES "${FREETDS_SRC_DIR}/include;${BINARY_DIR}/include"
)

if(WIN32)
    # на Windows линкуемся через импортную библиотеку
    set_target_properties(freetds_ct PROPERTIES
            IMPORTED_IMPLIB "${_freetds_ct_dir}/${CMAKE_IMPORT_LIBRARY_PREFIX}ct${CMAKE_IMPORT_LIBRARY_SUFFIX}")
else()
    # чтобы .so находился в рантайме без установки
    set_target_properties(freetds_ct PROPERTIES
            IMPORTED_NO_SONAME TRUE)
    set(CMAKE_BUILD_RPATH "${CMAKE_BUILD_RPATH};${_freetds_ct_dir}" PARENT_SCOPE)
endif()

# каталоги должны существовать на этапе конфигурации
file(MAKE_DIRECTORY "${FREETDS_SRC_DIR}/include" "${BINARY_DIR}/include")

add_library(freetds ALIAS freetds_ct)

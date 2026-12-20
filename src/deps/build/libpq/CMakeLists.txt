cmake_minimum_required(VERSION 4.4.2)
project(libpq_build C)

set(PG_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../libpq)
set(PG_SRC  ${PG_ROOT}/src)
set(GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/include)

if(NOT EXISTS ${PG_SRC}/interfaces/libpq/fe-connect.c)
    message(FATAL_ERROR "submodule src/deps/libpq не инициализирован")
endif()

# ---- определение платформы ----
if(WIN32)
    set(PG_OS_HEADER win32.h)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(PG_OS_HEADER linux.h)
else()
    message(FATAL_ERROR "неподдерживаемая платформа: ${CMAKE_SYSTEM_NAME}")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- проверки конфигурации ----
include(CheckIncludeFile)
include(CheckSymbolExists)
include(CheckTypeSize)
include(CheckStructHasMember)
include(CheckCSourceCompiles)
include(TestBigEndian)

set(CMAKE_REQUIRED_QUIET ON)
if(UNIX)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
    set(CMAKE_REQUIRED_LIBRARIES pthread)
endif()

# ---- версия из подмодуля ----
file(READ ${PG_ROOT}/configure.ac _cfg_ac)
string(REGEX MATCH "AC_INIT\\(\\[PostgreSQL\\], \\[([0-9.]+)\\]" _m "${_cfg_ac}")
set(PG_VERSION ${CMAKE_MATCH_1})
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)" _m "${PG_VERSION}")
set(PG_MAJORVERSION ${CMAKE_MATCH_1})
set(PG_MAJORVERSION_NUM ${CMAKE_MATCH_1})
set(PG_MINORVERSION_NUM ${CMAKE_MATCH_2})
math(EXPR PG_VERSION_NUM "${PG_MAJORVERSION_NUM} * 10000 + ${PG_MINORVERSION_NUM}")

# ---- заголовки ----
foreach(h poll strings sys/personality sys/prctl sys/ucred termios uchar ucred)
    string(TOUPPER "HAVE_${h}_H" _v)
    string(REPLACE "/" "_" _v "${_v}")
    check_include_file("${h}.h" ${_v})
endforeach()

# ---- функции ----
set(_hdrs "stdlib.h;string.h;unistd.h;pthread.h;fcntl.h;getopt.h;poll.h;signal.h;sys/socket.h;arpa/inet.h")
foreach(f explicit_bzero getopt getopt_long getpeereid getpeerucred inet_aton
        inet_pton mkdtemp poll posix_fallocate pthread_barrier_wait readlink
        setsid strerror_r strsignal sync_file_range)
    string(TOUPPER "HAVE_${f}" _v)
    check_symbol_exists(${f} "${_hdrs}" ${_v})
endforeach()

# ---- типы и размеры ----
set(_types long "long long" size_t)
set(_type_vars LONG LONG_LONG SIZE_T)
foreach(_type _s IN ZIP_LISTS _types _type_vars)
    check_type_size("${_type}" SIZEOF_${_s} LANGUAGE C)
    if(NOT SIZEOF_${_s})
        set(SIZEOF_${_s} 0)
    endif()
endforeach()
set(SIZEOF_VOID_P ${CMAKE_SIZEOF_VOID_P})

# intmax_t (нужен snprintf.c для квалификатора %j); intmax_t всегда 64-битный
set(CMAKE_EXTRA_INCLUDE_FILES stdint.h)
check_type_size("intmax_t" SIZEOF_INTMAX_T LANGUAGE C)
unset(CMAKE_EXTRA_INCLUDE_FILES)
if(NOT SIZEOF_INTMAX_T)
    set(SIZEOF_INTMAX_T 8)
endif()

# socklen_t (иначе port.h объявляет свой typedef и MSVC ругается C4142)
set(_saved_req_defs "${CMAKE_REQUIRED_DEFINITIONS}")
if(WIN32)
    list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_WIN32_WINNT=0x0601)
    set(CMAKE_EXTRA_INCLUDE_FILES winsock2.h ws2tcpip.h)
else()
    set(CMAKE_EXTRA_INCLUDE_FILES sys/socket.h)
endif()
unset(SIZEOF_SOCKLEN_T_LIBPQ CACHE)
check_type_size("socklen_t" SIZEOF_SOCKLEN_T_LIBPQ LANGUAGE C)
unset(CMAKE_EXTRA_INCLUDE_FILES)
set(CMAKE_REQUIRED_DEFINITIONS "${_saved_req_defs}")
if(SIZEOF_SOCKLEN_T_LIBPQ OR WIN32)
    set(HAVE_SOCKLEN_T 1)
endif()

check_struct_has_member("struct option" name "getopt.h" HAVE_STRUCT_OPTION)
test_big_endian(WORDS_BIGENDIAN)

# ---- проверки компилятора ----
foreach(_item
        "HAVE_INT128|int main(void){__int128 x=0;return (int)x;}"
        "HAVE_VISIBILITY_ATTRIBUTE|extern __attribute__((visibility(\"default\"))) int f(void); int f(void){return 0;} int main(void){return f();}")
    string(FIND "${_item}" "|" _sep)
    string(SUBSTRING "${_item}" 0 ${_sep} _v)
    math(EXPR _sep "${_sep} + 1")
    string(SUBSTRING "${_item}" ${_sep} -1 _src)
    check_c_source_compiles("${_src}" ${_v})
endforeach()

if(HAVE_INT128)
    set(PG_INT128_TYPE "PG_INT128_TYPE __int128")
endif()
if(NOT MSVC)
    set(PG_PRINTF_ATTRIBUTE "PG_PRINTF_ATTRIBUTE printf")
endif()

# ---- сгенерированные заголовки ----
file(MAKE_DIRECTORY ${GEN_DIR})
configure_file(config/pg_config.h.in       ${GEN_DIR}/pg_config.h)
configure_file(config/pg_config_os.h.in    ${GEN_DIR}/pg_config_os.h)
configure_file(config/pg_config_paths.h.in ${GEN_DIR}/pg_config_paths.h)

# ---- exports.txt -> libpq.def / libpq.map ----
set(_exports_file ${PG_SRC}/interfaces/libpq/exports.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_exports_file})
# отсеиваем комментарии и пустые строки
file(STRINGS ${_exports_file} _export_lines REGEX "^[A-Za-z0-9_]")
if(WIN32)
    # exports.txt: "имя  ordinal" -> libpq.def
    set(_def_text "EXPORTS\n")
    foreach(line IN LISTS _export_lines)
        string(REGEX REPLACE "^([A-Za-z0-9_]+)[ \t]+([0-9]+).*$" "    \\1 @\\2" _entry "${line}")
        string(APPEND _def_text "${_entry}\n")
    endforeach()
    set(DEF_FILE ${CMAKE_CURRENT_BINARY_DIR}/libpq.def)
    file(WRITE ${DEF_FILE} "${_def_text}")
else()
    # exports.txt -> version script libpq.map
    set(_map_syms "")
    foreach(line IN LISTS _export_lines)
        string(REGEX REPLACE "[ \t].*$" "" _name "${line}")
        string(APPEND _map_syms "        ${_name};\n")
    endforeach()
    set(MAP_FILE ${CMAKE_CURRENT_BINARY_DIR}/libpq.map)
    file(WRITE ${MAP_FILE} "PQ_5 {\n    global:\n${_map_syms}    local:\n        *;\n};\n")
endif()

# ---- исходники libpq (Makefile, REL_19_0, без SSL/GSS) --------------------
set(LIBPQ_SRC
        fe-auth.c fe-auth-scram.c fe-auth-oauth.c fe-cancel.c fe-connect.c
        fe-exec.c fe-lobj.c fe-misc.c fe-print.c fe-protocol3.c fe-secure.c
        fe-secure-common.c fe-secure-openssl.c
        fe-trace.c legacy-pqsignal.c libpq-events.c pqexpbuffer.c)
if(WIN32)
    list(APPEND LIBPQ_SRC pthread-win32.c win32.c)
endif()
list(TRANSFORM LIBPQ_SRC PREPEND ${PG_SRC}/interfaces/libpq/)

# ---- pgport / pgcommon (стартовый набор, дополняем по undefined refs) -----
set(PGPORT_SRC
        noblock.c path.c pg_strong_random.c pgsleep.c pgstrcasecmp.c pqsignal.c
        snprintf.c strerror.c strlcpy.c strlcat.c inet_net_ntop.c
        chklocale.c pg_bitutils.c
        explicit_bzero.c timingsafe_bcmp.c win32gettimeofday.c strsep.c)

# inet_aton нужен fe-secure-common.c/fe-secure-openssl.c; в Windows его нет
# (HAVE_INET_ATON не определён), поэтому берём реализацию из src/port.
if(NOT HAVE_INET_ATON)
    list(APPEND PGPORT_SRC inet_aton.c)
endif()

if(WIN32)
    list(APPEND PGPORT_SRC
            getpeereid.c open.c dirmod.c system.c
            win32common.c win32error.c win32ntdll.c win32security.c win32setlocale.c
            win32stat.c win32gai_strerror.c)
endif()
list(TRANSFORM PGPORT_SRC PREPEND ${PG_SRC}/port/)

set(PGCOMMON_SRC
        base64.c cryptohash.c encnames.c hmac.c ip.c link-canary.c md5.c
        md5_common.c percentrepl.c pg_prng.c saslprep.c scram-common.c sha1.c
        sha2.c string.c stringinfo.c unicode_norm.c wchar.c
        jsonapi.c fe_memutils.c psprintf.c logging.c)

list(TRANSFORM PGCOMMON_SRC PREPEND ${PG_SRC}/common/)

# ---- цель -----------------------------------------------------------------
# отсеиваем файлы, отсутствующие в текущей версии postgres
set(_all_src ${PGPORT_SRC} ${PGCOMMON_SRC} ${LIBPQ_SRC})
set(_missing "")
foreach(_f IN LISTS _all_src)
    if(NOT EXISTS "${_f}")
        list(APPEND _missing "${_f}")
    endif()
endforeach()
if(_missing)
    message(WARNING "libpq: отсутствуют исходники, исключены:\n  ${_missing}")
    list(REMOVE_ITEM PGPORT_SRC   ${_missing})
    list(REMOVE_ITEM PGCOMMON_SRC ${_missing})
    list(REMOVE_ITEM LIBPQ_SRC    ${_missing})
endif()

add_library(pq SHARED ${LIBPQ_SRC} ${PGPORT_SRC} ${PGCOMMON_SRC})
add_library(libpq ALIAS pq)

target_include_directories(pq
        PRIVATE
        ${GEN_DIR}
        ${PG_SRC}/include
        ${PG_SRC}/port
        ${PG_SRC}/interfaces/libpq
        $<$<BOOL:${MSVC}>:${PG_SRC}/include/port/win32_msvc>
        $<$<BOOL:${WIN32}>:${PG_SRC}/include/port/win32>
        INTERFACE
        $<BUILD_INTERFACE:${GEN_DIR}>
        $<BUILD_INTERFACE:${PG_SRC}/include>
        $<BUILD_INTERFACE:${PG_SRC}/interfaces/libpq>)

target_compile_definitions(pq PRIVATE FRONTEND SO_MAJOR_VERSION=5)

# OpenSSL импортируется из src/deps/build/openssl (openssl::ssl, openssl::crypto).
target_link_libraries(pq PRIVATE openssl::ssl openssl::crypto)
add_dependencies(pq openssl_ep)

set_target_properties(pq PROPERTIES
        C_STANDARD 11 OUTPUT_NAME $<IF:$<BOOL:${WIN32}>,libpq,pq>
        VERSION 5.19 SOVERSION 5 POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    target_compile_definitions(pq PRIVATE WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    # win32_port.h сам определяет WIN32_LEAN_AND_MEAN, уже заданный глобально, —
    # MSVC предупреждает C4005 на одинаковое переопределение. Гасим только его.
    if(MSVC)
        target_compile_options(pq PRIVATE /wd4005)
    endif()
    target_link_libraries(pq PRIVATE ws2_32 secur32 shell32 advapi32)
    target_sources(pq PRIVATE ${DEF_FILE})
else()
    target_link_libraries(pq PRIVATE pthread m dl)
    set_target_properties(pq PROPERTIES C_VISIBILITY_PRESET hidden)

    target_link_options(pq PRIVATE
            "LINKER:--version-script=${MAP_FILE}"
            "LINKER:--no-undefined")
    target_compile_options(pq PRIVATE
            -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers)
endif()

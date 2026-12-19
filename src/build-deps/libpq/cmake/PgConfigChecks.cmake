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
check_type_size("long"      SIZEOF_LONG      LANGUAGE C)
check_type_size("long long" SIZEOF_LONG_LONG LANGUAGE C)
check_type_size("size_t"    SIZEOF_SIZE_T    LANGUAGE C)
check_type_size("void *"    SIZEOF_VOID_P    LANGUAGE C)
foreach(_s LONG LONG_LONG SIZE_T VOID_P)
    if(NOT SIZEOF_${_s})
        set(SIZEOF_${_s} 0)
    endif()
endforeach()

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

check_c_source_compiles("int main(void){__int128 x=0;return (int)x;}" HAVE_INT128)
if(HAVE_INT128)
    set(PG_INT128_TYPE "PG_INT128_TYPE __int128")
endif()
test_big_endian(WORDS_BIGENDIAN)

# ---- атрибуты компилятора ----
check_c_source_compiles("
  extern __attribute__((visibility(\"default\"))) int f(void);
  int f(void){return 0;} int main(void){return f();}" HAVE_VISIBILITY_ATTRIBUTE)

if(NOT MSVC)
    set(PG_PRINTF_ATTRIBUTE "PG_PRINTF_ATTRIBUTE printf")
endif()

unset(CMAKE_REQUIRED_QUIET)
unset(CMAKE_REQUIRED_LIBRARIES)

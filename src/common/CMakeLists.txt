add_library(common SHARED
        logging/ConsoleAppender.cpp
        logging/FileAppender.cpp
        logging/Log.cpp
        logging/LogFormatter.cpp
        logging/LogLevel.cpp
        config/config.cpp

        database/DatabaseFactory.cpp
        database/IDatabaseConnection.cpp
        database/mariadb/MariaDbConnection.cpp
        database/mariadb/MariaDbResult.cpp
        database/mariadb/MariaDbStatement.cpp
        database/mariadb/MariaDbStmtResult.cpp

        database/postgresql/PostgreSqlConnection.cpp
        database/postgresql/PostgreSqlResult.cpp
        database/postgresql/PostgreSqlStatement.cpp

        database/mssql/MsSqlConnection.cpp
        database/mssql/MsSqlResult.cpp
        database/mssql/MsSqlSession.cpp
        database/mssql/MsSqlStatement.cpp
)

# Заголовки перечислены, чтобы IDE относила их к цели common.
target_sources(common PRIVATE
        config/config.h
        database/DatabaseFactory.h
        database/IDatabaseConnection.h
        database/IDatabaseResult.h
        database/IDatabaseStatement.h
        database/mariadb/MariaDbConnection.h
        database/mariadb/MariaDbResult.h
        database/mariadb/MariaDbStatement.h
        database/mariadb/MariaDbStmtResult.h
        database/mssql/MsSqlConnection.h
        database/mssql/MsSqlResult.h
        database/mssql/MsSqlSession.h
        database/mssql/MsSqlStatement.h
        database/postgresql/PostgreSqlConnection.h
        database/postgresql/PostgreSqlResult.h
        database/postgresql/PostgreSqlStatement.h
        logging/ConsoleAppender.h
        logging/FileAppender.h
        logging/ILogAppender.h
        logging/Log.h
        logging/LogCategory.h
        logging/LogFormatter.h
        logging/LogLevel.h
        logging/LogMessage.h
)

# --- revision.h: версии подмодулей и информация о сборке ---
# Версии подмодулей из src/deps читаются из их собственных файлов.
set(_deps_dir "${CMAKE_SOURCE_DIR}/src/deps")

# Первая подстрока файла, подходящая под regex; в out_var попадает первая группа.
function(uc_read_version out_var file regex)
    set(value "unknown")
    if(EXISTS "${file}")
        file(STRINGS "${file}" lines REGEX "${regex}")
        if(lines MATCHES "${regex}")
            set(value "${CMAKE_MATCH_1}")
        endif()
        # После обновления подмодуля CMake перечитает версию сам.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    endif()
    set(${out_var} "${value}" PARENT_SCOPE)
endfunction()

# asio: ASIO_VERSION = major * 100000 + minor * 100 + patch
uc_read_version(_asio "${_deps_dir}/asio/include/asio/version.hpp" "#define ASIO_VERSION ([0-9]+)")
set(ASIO_SUBMODULE_VERSION "unknown")
if(NOT _asio STREQUAL "unknown")
    math(EXPR _major "${_asio} / 100000")
    math(EXPR _minor "${_asio} / 100 % 1000")
    math(EXPR _patch "${_asio} % 100")
    set(ASIO_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")
endif()

# fmt: FMT_VERSION = major * 10000 + minor * 100 + patch
uc_read_version(_fmt "${_deps_dir}/fmt/include/fmt/base.h" "#define FMT_VERSION ([0-9]+)")
set(FMT_SUBMODULE_VERSION "unknown")
if(NOT _fmt STREQUAL "unknown")
    math(EXPR _major "${_fmt} / 10000")
    math(EXPR _minor "${_fmt} / 100 % 100")
    math(EXPR _patch "${_fmt} % 100")
    set(FMT_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")
endif()

uc_read_version(_major "${_deps_dir}/openssl/VERSION.dat" "^MAJOR=([0-9]+)")
uc_read_version(_minor "${_deps_dir}/openssl/VERSION.dat" "^MINOR=([0-9]+)")
uc_read_version(_patch "${_deps_dir}/openssl/VERSION.dat" "^PATCH=([0-9]+)")
set(OPENSSL_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")

uc_read_version(CASCLIB_SUBMODULE_VERSION "${_deps_dir}/casclib/src/CascLib.h"
        "#define CASCLIB_VERSION_STRING +\"([^\"]+)\"")

uc_read_version(HTTPLIB_SUBMODULE_VERSION "${_deps_dir}/cpp-httplib/httplib.h"
        "#define CPPHTTPLIB_VERSION +\"([^\"]+)\"")

# mimalloc: MI_MALLOC_VERSION = major * 10000 + minor * 100 + patch
uc_read_version(_mimalloc "${_deps_dir}/mimalloc/include/mimalloc.h" "#define MI_MALLOC_VERSION +([0-9]+)")
set(MIMALLOC_SUBMODULE_VERSION "unknown")
if(NOT _mimalloc STREQUAL "unknown")
    math(EXPR _major "${_mimalloc} / 10000")
    math(EXPR _minor "${_mimalloc} / 100 % 100")
    math(EXPR _patch "${_mimalloc} % 100")
    set(MIMALLOC_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")
endif()

# oneTBB: версия задана тремя макросами в version.h
set(_onetbb "${_deps_dir}/onetbb/include/oneapi/tbb/version.h")
uc_read_version(_major "${_onetbb}" "#define TBB_VERSION_MAJOR +([0-9]+)")
uc_read_version(_minor "${_onetbb}" "#define TBB_VERSION_MINOR +([0-9]+)")
uc_read_version(_patch "${_onetbb}" "#define TBB_VERSION_PATCH +([0-9]+)")
set(ONETBB_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")

set(_mariadb "${_deps_dir}/mariadb-connector-c/CMakeLists.txt")
uc_read_version(_major "${_mariadb}" "CPACK_PACKAGE_VERSION_MAJOR ([0-9]+)")
uc_read_version(_minor "${_mariadb}" "CPACK_PACKAGE_VERSION_MINOR ([0-9]+)")
uc_read_version(_patch "${_mariadb}" "CPACK_PACKAGE_VERSION_PATCH ([0-9]+)")
set(MARIADB_SUBMODULE_VERSION "${_major}.${_minor}.${_patch}")

uc_read_version(LIBPQ_SUBMODULE_VERSION "${_deps_dir}/libpq/configure.ac"
        "AC_INIT\\(\\[PostgreSQL\\], \\[([^]]+)\\]")
uc_read_version(FREETDS_SUBMODULE_VERSION "${_deps_dir}/freetds/configure.ac"
        "AC_INIT\\(FreeTDS, ([^)]+)\\)")

uc_read_version(ZLIB_SUBMODULE_VERSION "${_deps_dir}/zlib/zlib.h"
        "#define ZLIB_VERSION +\"([^\"]+)\"")

uc_read_version(LIBDEFLATE_SUBMODULE_VERSION "${_deps_dir}/libdeflate/libdeflate.h"
        "#define LIBDEFLATE_VERSION_STRING[ \t]+\"([^\"]+)\"")

# Git-переменные REVISION_* заданы в корневом CMakeLists.txt.
configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/revision/revision.h.in
        ${CMAKE_BINARY_DIR}/src/common/revision.h
        @ONLY
)
# --- конец генерации ---

# --- MariaDB Connector/C: динамическая сборка ---
set(WITH_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(WITH_MYSQLCOMPAT OFF CACHE BOOL "" FORCE)
set(WITH_CURL OFF CACHE BOOL "" FORCE)
set(WITH_ICONV OFF CACHE BOOL "" FORCE)
set(WITH_DOCS OFF CACHE BOOL "" FORCE)

# --- OpenSSL (src/deps/build/openssl) ---
# Пути и версия заданы в src/deps/build/openssl/CMakeLists.txt.
if(NOT OPENSSL_INSTALL_DIR)
    message(FATAL_ERROR "OpenSSL: не задан OPENSSL_INSTALL_DIR (проверьте add_subdirectory(src/deps/build/openssl))")
endif()
set(OPENSSL_FOUND TRUE)
set(OPENSSL_INCLUDE_DIR "${OPENSSL_INSTALL_DIR}/include")
set(OPENSSL_INCLUDE_DIRS "${OPENSSL_INCLUDE_DIR}")
if(WIN32)
    set(OPENSSL_SSL_LIBRARY    "${OPENSSL_INSTALL_DIR}/lib/libssl.lib")
    set(OPENSSL_CRYPTO_LIBRARY "${OPENSSL_INSTALL_DIR}/lib/libcrypto.lib")
else()
    set(OPENSSL_SSL_LIBRARY    "${OPENSSL_INSTALL_DIR}/lib/libssl.so.${OPENSSL_VERSION_MAJOR}")
    set(OPENSSL_CRYPTO_LIBRARY "${OPENSSL_INSTALL_DIR}/lib/libcrypto.so.${OPENSSL_VERSION_MAJOR}")
endif()
set(OPENSSL_LIBRARIES "${OPENSSL_SSL_LIBRARY}" "${OPENSSL_CRYPTO_LIBRARY}")
# Заголовки появятся после сборки openssl_ep, но сами файлы в поставке есть.
set(HAVE_evp_pkey 1)
if(WIN32)
    set(HAVE_OPENSSL_APPLINK_C 1)
endif()

# MariaDB Connector/C собирается с OpenSSL на всех платформах.
set(WITH_SSL "OPENSSL" CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_DIALOG OFF CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_AUTH_GSSAPI_CLIENT OFF CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_CLEARTEXT OFF CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_SHA256_PASSWORD DYNAMIC CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_CACHING_SHA2_PASSWORD DYNAMIC CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_MYSQL_CLEAR_PASSWORD OFF CACHE STRING "" FORCE)
set(CLIENT_PLUGIN_REMOTE_IO OFF CACHE STRING "" FORCE)
set(INSTALL_PLUGINDIR "lib/mariadb/plugin" CACHE STRING "" FORCE)

# --- zlib (src/deps/build/zlib) ---
# Вместо встроенной копии из external/zlib используется подмодуль src/deps/zlib:
# с WITH_EXTERNAL_ZLIB upstream берёт цель MariaDB::zlib.
if(NOT TARGET ZLIB::ZLIB)
    message(FATAL_ERROR "zlib: нет цели ZLIB::ZLIB (проверьте add_subdirectory(src/deps/build/zlib))")
endif()
set(WITH_EXTERNAL_ZLIB ON CACHE BOOL "" FORCE)
# Пока идёт конфигурация MariaDB, в цели только заголовки: под Linux upstream
# компонует с ней проверочные программы, а libz ещё не собрана.
add_library(MariaDB::zlib INTERFACE IMPORTED GLOBAL)
get_target_property(_zlib_include_dir ZLIB::ZLIB INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(MariaDB::zlib PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${_zlib_include_dir}")

add_subdirectory(${CMAKE_SOURCE_DIR}/src/deps/mariadb-connector-c
        ${CMAKE_BINARY_DIR}/src/deps/mariadb-connector-c
        EXCLUDE_FROM_ALL)

# Проверки конфигурации позади: подключаем к MariaDB::zlib саму библиотеку.
set_property(TARGET MariaDB::zlib PROPERTY INTERFACE_LINK_LIBRARIES ZLIB::ZLIB)

# libmariadb компилируется уже с заголовками OpenSSL и zlib, поэтому ждём их установки.
add_dependencies(libmariadb openssl_ep zlib_ep zlib_runtime)
if(TARGET mariadb_obj)
    add_dependencies(mariadb_obj openssl_ep zlib_ep)
endif()

target_include_directories(common PUBLIC
        ${CMAKE_BINARY_DIR}/src/common
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/src/deps/mariadb-connector-c/include
        ${CMAKE_BINARY_DIR}/src/deps/mariadb-connector-c/include
)

# Клиентские библиотеки СУБД и остальные зависимости берутся из целей,
# созданных CMake-файлами в src/deps/build/ и подмодулей.
target_link_libraries(common PUBLIC
        libmariadb
        libpq
        freetds_ct
        asio
        fmt::fmt
        TBB::tbb
        openssl::ssl
        openssl::crypto
)
add_dependencies(common freetds_ep openssl_ep)

if(WIN32)
    target_link_libraries(common PUBLIC ws2_32 wsock32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(common PUBLIC Threads::Threads)
endif()

# --- Размещение разделяемой библиотеки common в bin ---
# DLL на Windows попадает в bin через глобальный CMAKE_RUNTIME_OUTPUT_DIRECTORY,
# а на Linux .so по умолчанию остаётся в каталоге цели (тип LIBRARY).
# Направляем обе разделяемые библиотеки в bin, как у остальных подмодулей.
get_property(_common_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(_common_multi_config)
    set(_common_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>")
else()
    set(_common_output_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()

set_target_properties(common PROPERTIES
        OUTPUT_NAME common
        RUNTIME_OUTPUT_DIRECTORY "${_common_output_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_common_output_dir}"
        POSITION_INDEPENDENT_CODE ON
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)

if(WIN32)
    # Экспортирует все символы common.dll и создаёт import-библиотеку для exe.
    set_target_properties(common PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()

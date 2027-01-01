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
        database/DatabaseConfig.h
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

add_subdirectory(${CMAKE_SOURCE_DIR}/src/deps/mariadb-connector-c
        ${CMAKE_BINARY_DIR}/src/deps/mariadb-connector-c
        EXCLUDE_FROM_ALL)

# libmariadb компилируется уже с заголовками OpenSSL, поэтому ждём его установки.
add_dependencies(libmariadb openssl_ep)
if(TARGET mariadb_obj)
    add_dependencies(mariadb_obj openssl_ep)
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

cmake_minimum_required(VERSION 4.4.2)
project(asio_build CXX)

set(ASIO_ROOT    ${CMAKE_CURRENT_SOURCE_DIR}/../../deps/asio)
set(ASIO_INCLUDE ${ASIO_ROOT}/include)

if(NOT EXISTS ${ASIO_INCLUDE}/asio.hpp OR
   NOT EXISTS ${ASIO_INCLUDE}/asio/impl/src.hpp)
    message(FATAL_ERROR "submodule src/deps/asio не инициализирован")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "поддерживается только 64-bit сборка")
endif()

# ---- цель -----------------------------------------------------------------
# Asio поставляется только заголовками, поэтому единица трансляции для
# отдельной компиляции (аналог upstream src/asio.cpp) лежит рядом с этим
# файлом. Шаблонная часть остаётся в заголовках, сюда попадают только
# реализации, объявленные с ASIO_DECL (io_context, socket_ops, сервисы и т.п.).
add_library(asio SHARED src/asio.cpp)
add_library(asio::asio ALIAS asio)

set_target_properties(asio PROPERTIES
        OUTPUT_NAME asio
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        POSITION_INDEPENDENT_CODE ON)

target_include_directories(asio
        PUBLIC $<BUILD_INTERFACE:${ASIO_INCLUDE}>)

# ASIO_DYN_LINK включает отдельную компиляцию и под MSVC даёт
# dllexport/dllimport (ASIO_SOURCE выставляется в asio/impl/src.hpp).
# ASIO_SEPARATE_COMPILATION не даёт заголовкам свернуться в header-only.
target_compile_definitions(asio PUBLIC
        ASIO_STANDALONE
        ASIO_NO_DEPRECATED
        ASIO_DYN_LINK
        ASIO_SEPARATE_COMPILATION)

if(WIN32)
    # ws2_32/mswsock также приходят через #pragma comment в socket_types.hpp,
    # явные зависимости нужны для не-MSVC тулчейнов.
    target_link_libraries(asio PRIVATE ws2_32 mswsock)
    if(NOT MSVC)
        # для не-MSVC нет #pragma comment(lib, "bcrypt.lib") в connect_pipe.ipp
        target_link_libraries(asio PRIVATE bcrypt)
        # без _MSC_VER макрос ASIO_DECL пуст, экспорт берёт на себя линкер
        set_target_properties(asio PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
    endif()
else()
    find_package(Threads REQUIRED)
    target_link_libraries(asio PRIVATE Threads::Threads)
endif()

add_executable(authserver main.cpp)

target_link_libraries(authserver PRIVATE common)

add_custom_command(TARGET authserver POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:libmariadb>
        $<TARGET_FILE:freetds_ct>
        $<TARGET_FILE_DIR:authserver>
)

# Шаблон конфигурации логирования копируется рядом с бинарником под именем
# authserver.conf (если файла ещё нет, ручные правки не перезаписываются).
add_custom_command(TARGET authserver POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                -DSRC=${CMAKE_SOURCE_DIR}/src/common/logging/authserver.conf
                -DDST=$<TARGET_FILE_DIR:authserver>/authserver.conf
                -P ${CMAKE_SOURCE_DIR}/src/common/logging/CopyConfigIfMissing.cmake
        COMMENT "Копирование шаблона authserver.conf в bin (если файла ещё нет)"
        VERBATIM)

add_executable(worldserver main.cpp)

target_link_libraries(worldserver PRIVATE common)

add_custom_command(TARGET worldserver POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:libmariadb>
        $<TARGET_FILE:freetds_ct>
        $<TARGET_FILE_DIR:worldserver>
)

# Шаблон конфигурации логирования копируется рядом с бинарником под именем
# worldserver.conf (если файла ещё нет, ручные правки не перезаписываются).
add_custom_command(TARGET worldserver POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                -DSRC=${CMAKE_SOURCE_DIR}/src/common/logging/worldserver.conf
                -DDST=$<TARGET_FILE_DIR:worldserver>/worldserver.conf
                -P ${CMAKE_SOURCE_DIR}/src/common/logging/CopyConfigIfMissing.cmake
        COMMENT "Копирование шаблона worldserver.conf в bin (если файла ещё нет)"
        VERBATIM)

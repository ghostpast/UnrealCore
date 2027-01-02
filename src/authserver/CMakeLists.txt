add_executable(authserver main.cpp)

# mimalloc указан первым: он должен загружаться раньше остальных библиотек.
target_link_libraries(authserver PRIVATE mimalloc::mimalloc common)

add_custom_command(TARGET authserver POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:libmariadb>
        $<TARGET_FILE:freetds_ct>
        $<TARGET_FILE_DIR:authserver>
)
# Шаблон конфигурации логирования копируется в bin под именем authserver.conf,
# только если файла ещё нет (ручные правки не перезаписываются).
file(MAKE_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
if(NOT EXISTS ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/authserver.conf)
    file(COPY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/authserver.conf ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/authserver.conf)
endif()

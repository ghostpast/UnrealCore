add_executable(extractor main.cpp download.cpp download.h)

# OpenSSL нужен для загрузки списка имён по HTTPS.
target_link_libraries(extractor PRIVATE common casc::casc httplib::httplib openssl::ssl openssl::crypto)

add_custom_command(TARGET extractor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:libmariadb>
        $<TARGET_FILE:freetds_ct>
        $<TARGET_FILE_DIR:extractor>
)
# Шаблон конфигурации копируется в bin под именем extractor.conf,
# только если файла ещё нет (ручные правки не перезаписываются).
file(MAKE_DIRECTORY ${CMAKE_RUNTIME_OUTPUT_DIRECTORY})
if(NOT EXISTS ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/extractor.conf)
    file(COPY_FILE ${CMAKE_CURRENT_SOURCE_DIR}/extractor.conf ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/extractor.conf)
endif()

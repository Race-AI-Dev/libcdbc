function(cdbc_embed_text INPUT VAR OUTPUT)
    # Refresh the embedded registry on changes. Byte arrays avoid long C string literals.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${INPUT}")
    file(READ "${INPUT}" contents HEX)
    string(REPEAT "[0-9a-f]" 32 line)
    string(REGEX REPLACE "(${line})" "\\1\n" contents "${contents}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," contents "${contents}")
    file(APPEND "${OUTPUT}" "const char ${VAR}[] = {\n${contents}0\n};\n")
    file(APPEND "${OUTPUT}" "const size_t ${VAR}_len = sizeof(${VAR}) - 1;\n")
endfunction()

set(CDBC_EMBEDDED_DATA_C "${CMAKE_CURRENT_BINARY_DIR}/embedded_data.c")
file(WRITE "${CDBC_EMBEDDED_DATA_C}" "#include <stddef.h>\n\n")
cdbc_embed_text("${PROJECT_SOURCE_DIR}/data/signals.json" "cdbc_embedded_signals_json" "${CDBC_EMBEDDED_DATA_C}")

add_executable(cdbc-compile main.c "${CDBC_EMBEDDED_DATA_C}")
target_link_libraries(cdbc-compile PRIVATE cdbc)

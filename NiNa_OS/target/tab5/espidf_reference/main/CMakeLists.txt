set(NINAOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")

idf_component_register(
    SRCS
        "main.c"
        "${NINAOS_ROOT}/src/pong.c"
        "${NINAOS_ROOT}/src/common.c"
    INCLUDE_DIRS
        "."
        "${NINAOS_ROOT}/include"
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wpedantic)

# ESP-IDF component of env:esp32s3_idf: the esp32_main.cpp entry point and the
# one-line wrappers that pull in ../../server/*.cpp.
FILE(GLOB app_sources ${CMAKE_SOURCE_DIR}/src/*.c ${CMAKE_SOURCE_DIR}/src/*.cpp)

idf_component_register(SRCS ${app_sources}
                       INCLUDE_DIRS "../../server")

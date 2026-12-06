# ESP-IDF project file for env:esp32s3_idf (framework = espidf, arduino).
# The prebuilt-Arduino env (env:esp32s3) does not use it.
cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Components the Arduino core lists but this server never uses; several of
# them break the PlatformIO link.
set(EXCLUDE_COMPONENTS esp_insights esp_rainmaker esp_diagnostics esp_diag_data_store esp_modem esp_zboss_lib esp_zigbee_lib esp_secure_cert_mgr)

project(TibiaESP)

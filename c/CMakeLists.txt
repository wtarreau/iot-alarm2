# iot-alarm in C for the ESP8266/ESP8285 (ESP8266_RTOS_SDK 3.4), on espux,
# with esh embedded as a component for the console and telnet:
#   . ~/espressif/esp8266/env.sh
#   mkdir -p build; touch build/sdkconfig
#   idf.py -D SDKCONFIG=build/sdkconfig build
cmake_minimum_required(VERSION 3.5)
set(ESH_PATH ${CMAKE_CURRENT_LIST_DIR}/../../esh CACHE PATH "esh repository")
set(ESPUX_PATH ${CMAKE_CURRENT_LIST_DIR}/../../espux CACHE PATH "espux repository")
set(EXTRA_COMPONENT_DIRS ${ESH_PATH}/port/esp32/components ${ESPUX_PATH}/idf)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(iot-alarm)

# Минимальное требование к версии CMake
cmake_minimum_required(VERSION 3.16)

# Определение версии прошивки из git и обновление version.json.
# Выполняется до project(), чтобы версия попала во все компоненты сборки
find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/versioning.py
    WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}
    OUTPUT_VARIABLE PROJECT_VER
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Значение на случай, если скрипт или git недоступны
if(NOT PROJECT_VER)
    set(PROJECT_VER "unknown")
endif()

# Пересчет версии при новом коммите, смене ветки или создании тега
foreach(GIT_FILE HEAD logs/HEAD refs/tags packed-refs)
    if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/.git/${GIT_FILE})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/.git/${GIT_FILE})
    endif()
endforeach()

# Базовая конфигурация ESP-IDF
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(Clock_ESP32)

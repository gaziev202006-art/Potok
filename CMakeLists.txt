cmake_minimum_required(VERSION 3.21)
project(Potok VERSION 0.4 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
if(MSVC)
    add_compile_options(/utf-8)
endif()
find_package(Qt6 REQUIRED COMPONENTS Widgets Svg Concurrent)
# ядро: чистый C++/STL, без Qt
add_library(potok_core STATIC core/maxflow.cpp core/robustness.cpp)
target_include_directories(potok_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# ввод-вывод (разбор CSV): тоже без Qt
add_library(potok_io STATIC io/csvimport.cpp)
target_include_directories(potok_io PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# автотесты 
enable_testing()
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE potok_core potok_io)
target_compile_definitions(core_tests PRIVATE
    POTOK_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/examples")
add_test(NAME core_tests COMMAND core_tests)
add_executable(io_tests tests/io_tests.cpp)
target_link_libraries(io_tests PRIVATE potok_io)
add_test(NAME io_tests COMMAND io_tests)
# приложение
add_executable(Potok WIN32
    main.cpp
    mainwindow.h mainwindow.cpp mainwindow.ui
    graphview.h
    graphscene.h graphscene.cpp
    nodeitem.h nodeitem.cpp
    edgeitem.h edgeitem.cpp
    uihelpers.h
    labelplacer.h labelplacer.cpp
    exporter.h exporter.cpp
    report.h report.cpp
    robustnessdialog.h robustnessdialog.cpp robustnessdialog.ui
)
target_link_libraries(Potok PRIVATE Qt6::Widgets Qt6::Svg Qt6::Concurrent potok_core potok_io)
if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt
                 HINTS "${CMAKE_PREFIX_PATH}/bin")
    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET Potok POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-compiler-runtime
                    --translations ru "$<TARGET_FILE:Potok>"
            COMMENT "windeployqt: копирование Qt DLL рядом с exe")
    endif()
endif()
cmake_minimum_required(VERSION 3.16)
project(nvwayland-control VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(CTest)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Widgets DBus Test)
find_package(Qt6 COMPONENTS Charts QUIET)
find_package(Qt6 COMPONENTS LinguistTools QUIET)

if(Qt6Charts_FOUND)
    add_compile_definitions(HAS_QT_CHARTS=1)
    message(STATUS "Qt6 Charts found")
else()
    add_compile_definitions(HAS_QT_CHARTS=0)
    message(STATUS "Qt6 Charts not found - using progress-bar fallback (install qt6-charts-dev)")
endif()

find_library(NVML_LIBRARY nvidia-ml)
if(NVML_LIBRARY)
    add_compile_definitions(HAS_NVML=1)
    message(STATUS "NVML library found: ${NVML_LIBRARY}")
else()
    add_compile_definitions(HAS_NVML=0)
    message(STATUS "NVML library not found - NvmlBackend will be disabled")
endif()

# Core library (static, backend-independent logic)
add_library(nvcore STATIC
    src/core/CoreInfo.cpp
    src/core/NvmlBackend.cpp
    src/core/ElevatedApply.cpp
    src/core/KdeDisplayBackend.cpp
    src/core/KdeColorService.cpp
)
target_include_directories(nvcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nvcore PUBLIC Qt6::Core Qt6::Widgets Qt6::DBus)
if(NVML_LIBRARY)
    target_link_libraries(nvcore PUBLIC ${NVML_LIBRARY})
endif()

# UI library (widgets that depend on nvcore)
add_library(nvui STATIC
    src/ui/MainWindow.cpp
    src/ui/DashboardWidget.cpp
    src/ui/RevertConfirmDialog.cpp
    src/ui/FanCurveWidget.cpp
)
target_include_directories(nvui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nvui PUBLIC nvcore Qt6::Core Qt6::Widgets)
if(Qt6Charts_FOUND)
    target_link_libraries(nvui PUBLIC Qt6::Charts)
endif()

# Translations: generate the .qm files in the binary dir, then embed them as
# Qt resources under prefix /i18n so main.cpp can load them via QTranslator.
set(TRANSLATION_TS_FILES
    i18n/nvwayland_it.ts
    i18n/nvwayland_de.ts
    i18n/nvwayland_fr.ts
    i18n/nvwayland_es.ts
    i18n/nvwayland_pt.ts
)
set(QM_OUTPUTS "")
foreach(TS_FILE IN LISTS TRANSLATION_TS_FILES)
    get_filename_component(QM_NAME ${TS_FILE} NAME_WE)
    set(QM_OUTPUTS ${QM_OUTPUTS} ${CMAKE_CURRENT_BINARY_DIR}/i18n/${QM_NAME}.qm)
endforeach()

if(Qt6LinguistTools_FOUND)
    qt_add_translations(nvwayland-control_translations
        TS_FILES ${TRANSLATION_TS_FILES}
        QM_FILES_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/i18n
    )
else()
    find_program(LRELEASE_EXECUTABLE lrelease HINTS /usr/lib/qt6/bin)
    if(LRELEASE_EXECUTABLE)
        set(_translations_deps "")
        foreach(QM_OUTPUT IN LISTS QM_OUTPUTS)
            get_filename_component(_qm_dir ${QM_OUTPUT} DIRECTORY)
            get_filename_component(_ts_path ${QM_OUTPUT} NAME_WE)
            add_custom_command(
                OUTPUT ${QM_OUTPUT}
                COMMAND ${CMAKE_COMMAND} -E make_directory ${_qm_dir}
                COMMAND ${LRELEASE_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/i18n/${_ts_path}.ts -qm ${QM_OUTPUT}
                DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/i18n/${_ts_path}.ts
                COMMENT "Compiling ${_ts_path}.ts with lrelease"
            )
            list(APPEND _translations_deps ${QM_OUTPUT})
        endforeach()
        add_custom_target(translations DEPENDS ${_translations_deps})
    else()
        set(QM_OUTPUTS "")
        add_custom_target(translations)
        message(STATUS "lrelease not found - translations will be disabled")
    endif()
endif()

# Application executable
qt_add_executable(nvwayland-control
    src/main.cpp
    resources/resources.qrc
)
target_link_libraries(nvwayland-control PRIVATE nvui Qt6::Core Qt6::Widgets)

# Desktop file and application icon.
install(TARGETS nvwayland-control RUNTIME DESTINATION bin)
install(FILES data/nvwayland-control.desktop DESTINATION share/applications)
install(FILES resources/icons/nvwayland-control.png
        DESTINATION share/icons/hicolor/256x256/apps)
if(QM_OUTPUTS)
    foreach(QM_OUTPUT IN LISTS QM_OUTPUTS)
        get_filename_component(QM_ALIAS ${QM_OUTPUT} NAME)
        set_source_files_properties(${QM_OUTPUT} PROPERTIES QT_RESOURCE_ALIAS "${QM_ALIAS}")
    endforeach()
    qt_add_resources(nvwayland-control "i18n_qm"
        PREFIX "/i18n"
        FILES ${QM_OUTPUTS}
    )
    if(TARGET translations)
        add_dependencies(nvwayland-control translations)
    elseif(TARGET nvwayland-control_translations)
        add_dependencies(nvwayland-control nvwayland-control_translations)
    endif()
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

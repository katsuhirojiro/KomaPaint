cmake_minimum_required(VERSION 3.21)

project(KomaPaint
    VERSION 0.1.0
    DESCRIPTION "Professional 2D digital painting and animation application."
    HOMEPAGE_URL "https://komapaint.app"
    LANGUAGES CXX
)

# ---- Global configuration ---------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Honor visibility properties for all targets.
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Export compile commands for IDEs / linters.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build output directories.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

# ---- Options ----------------------------------------------------------------
if(ANDROID)
    set(KOMAPAINT_BUILD_TESTS_DEFAULT OFF)
else()
    set(KOMAPAINT_BUILD_TESTS_DEFAULT ON)
endif()
option(KOMAPAINT_ANDROID_HISTORY_INPUT "Use the matching patched Qt Android input plugin." OFF)
option(KOMAPAINT_ANDROID_INPUT_SELFTEST "Include emulator-only Android MotionEvent verification." OFF)
option(KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT "Enable causal curves by default in an Android test build only." OFF)
if(KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT AND NOT ANDROID)
    message(FATAL_ERROR "The causal-default test option is Android-only")
endif()
if(KOMAPAINT_ANDROID_INPUT_SELFTEST AND (NOT ANDROID OR NOT KOMAPAINT_ANDROID_HISTORY_INPUT))
    message(FATAL_ERROR "Android MotionEvent self-test requires the patched Android input build")
endif()
option(KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK "Enable unvalidated continuous ink in developer builds only." OFF)
option(KOMAPAINT_BUILD_TESTS      "Build unit tests."             ${KOMAPAINT_BUILD_TESTS_DEFAULT})
option(KOMAPAINT_ENABLE_WARNINGS  "Enable strict compiler warnings." ON)
option(KOMAPAINT_BUILD_BENCHMARKS "Build the Qt-free workload benchmarks." OFF)

if(KOMAPAINT_ENABLE_WARNINGS)
    if(MSVC)
        add_compile_options(/W4 /permissive- /w14242 /w14254 /w14263 /w14265 /w14287 /we4289 /w14296 /w14311 /w14545 /w14546 /w14547 /w14549 /w14555 /w14640 /w14826 /w14905 /w14906 /w14928)
    else()
        add_compile_options(-Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Woverloaded-virtual)
    endif()
endif()

# ---- Qt ---------------------------------------------------------------------
# Widgets is intentionally not required on Android: the application shell is
# Qt Quick, native file picking comes from Qt Quick Dialogs, and the desktop
# tests that use QApplication are disabled for Android builds. Keeping Widgets
# out of the Android component list lets the same tree configure on Qt for
# Android installations that omit the widget module.
set(KOMAPAINT_QT_COMPONENTS
    Core
    Gui
    Qml
    Quick
    QuickControls2
)
if(NOT ANDROID)
    list(APPEND KOMAPAINT_QT_COMPONENTS Widgets)
endif()
find_package(Qt6 6.5 REQUIRED COMPONENTS ${KOMAPAINT_QT_COMPONENTS})

qt_standard_project_setup()

# ---- Testing must be enabled at the top level before adding tests/ ----------
if(KOMAPAINT_BUILD_TESTS)
    enable_testing()
    include(CTest)
endif()

# ---- Subdirectories ---------------------------------------------------------
add_subdirectory(src)
add_subdirectory(apps/desktop)

if(KOMAPAINT_BUILD_TESTS)
    add_subdirectory(tests)
endif()

if(KOMAPAINT_BUILD_BENCHMARKS)
    add_subdirectory(bench)
endif()

# ---- Install ----------------------------------------------------------------
# Android is delivered as an APK by androiddeployqt; CMake's install() sees the
# Android module as a LIBRARY target and has no destination for it. The APK
# pipeline does not use these install rules, so keep them for desktop bundles.
if(NOT ANDROID)
    include(GNUInstallDirs)
    install(TARGETS komapaint
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        BUNDLE  DESTINATION .
    )
endif()
# Note: qt_add_executable() finalises the target automatically at the end of
# apps/desktop's directory scope; no explicit qt_finalize_executable() call is
# needed (and calling it twice is an error).

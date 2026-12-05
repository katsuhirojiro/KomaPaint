# Desktop executable entry point.
#
# All QML files are bundled into the executable via a Qt resource collection
# file (resources/qml.qrc). This ensures that windeployqt/macdeployqt produce
# a self-contained binary that finds its UI without any path tricks or
# post-install copies of ui/ next to the executable.

qt_add_executable(komapaint WIN32
    main.cpp
    ${CMAKE_SOURCE_DIR}/resources/resources.qrc
    ${CMAKE_SOURCE_DIR}/resources/qml.qrc
)

set_target_properties(komapaint PROPERTIES
    OUTPUT_NAME "KomaPaint"
)

target_link_libraries(komapaint PRIVATE
    komapaint::app
)

if(APPLE)
    set_target_properties(komapaint PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "KomaPaint"
        MACOSX_BUNDLE_GUI_IDENTIFIER "app.komapaint.koma"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in"
    )
    target_compile_definitions(komapaint PRIVATE KOMAPAINT_MACOS_BUNDLE=1)
endif()

if(ANDROID)
    # The primary deployment ABI is ARM64. x86_64 is added only by the CI
    # emulator build (and can be added by a developer) as a documented,
    # tested exception; it is not a second architecture fork.
    set(KOMAPAINT_ANDROID_ABIS "arm64-v8a" CACHE STRING
        "Android ABIs to package (semicolon-separated).")
    # __android_log_print lives in liblog; the log sink in main.cpp uses it so
    # startup and QML failures reach logcat instead of being dropped.
    target_link_libraries(komapaint PRIVATE log)
    if(KOMAPAINT_ANDROID_HISTORY_INPUT)
        target_compile_definitions(komapaint PRIVATE KOMAPAINT_ANDROID_HISTORY_INPUT=1)
    endif()
    if(KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT)
        target_compile_definitions(komapaint PRIVATE KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT=1)
    endif()
    # The UI is compiled into the executable through resources/qml.qrc, so
    # androiddeployqt has no QML files to scan unless told where the sources
    # are. Without this the APK ships QtQuick.Controls' libraries but not its
    # QML module or plugin, and MainWindow.qml fails to load on the device.
    set(android_package_source "${CMAKE_SOURCE_DIR}/packaging/android")
    if(KOMAPAINT_ANDROID_INPUT_SELFTEST)
        set(android_package_source "${CMAKE_BINARY_DIR}/android-input-test-package")
        file(COPY "${CMAKE_SOURCE_DIR}/packaging/android/" DESTINATION "${android_package_source}")
        file(COPY "${CMAKE_SOURCE_DIR}/tests/android/java/" DESTINATION "${android_package_source}/src")
    endif()
    set_target_properties(komapaint PROPERTIES
        QT_QML_ROOT_PATH "${CMAKE_SOURCE_DIR}/ui"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${android_package_source}"
        QT_ANDROID_PACKAGE_NAME "app.komapaint.koma"
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE 1
        QT_ANDROID_MIN_SDK_VERSION 26
        # Target SDK deliberately follows the Qt for Android installation so
        # CI and developers do not need an extra platform image just to build.
        QT_ANDROID_ABIS "${KOMAPAINT_ANDROID_ABIS}"
    )
endif()

# The WIN32 keyword above makes komapaint a Windows GUI-subsystem
# executable: the Windows loader will not allocate a separate console
# window for it. Qt's entry-point support still calls our portable
# main(). Development diagnostics use Qt logging instead of stdio; on
# Windows they are routed to the debugger output channel (see main.cpp),
# so no console is needed to inspect them during development.

# No explicit qt_finalize_executable() call here: since Qt 6.3 qt_add_executable
# finalises the target at the end of this directory scope by itself (it runs the
# AUTOMOC/AUTORCC final pass and registers the windeployqt / macdeployqt
# deployment hooks). Calling it again produced "Tried to call
# qt6_finalize_target twice on target 'komapaint'" on every reconfigure. The
# project requires Qt 6.5, so the automatic pass is always available.

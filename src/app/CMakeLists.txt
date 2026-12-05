# Application-level services (QML engine, main window controller).
add_library(komapaint_app STATIC
    BrushLibraryStore.cpp
    BrushLibraryStore.h
    BrushSettings.h
    BrushStudioAssetView.cpp
    BrushStudioAssetView.h
    BrushStudioHistory.cpp
    BrushStudioModel.cpp
    BrushStudioModel.h
    BrushStudioPad.cpp
    BrushStudioPad.h
    BrushTipExtraction.cpp
    BrushTipExtraction.h
    CanvasToolExecutor.cpp
    CanvasToolExecutor.h
    ToolSettings.h
    TransformSession.cpp
    TransformSession.h
    CanvasViewport.cpp
    CanvasViewport.h
    CommandLine.cpp
    CommandLine.h
    DockModel.cpp
    DockModel.h
    DocumentRecovery.cpp
    DocumentRecovery.h
    FileAssociation.cpp
    FileAssociation.h
    ImageImportService.cpp
    ImageImportService.h
    KomaPaintApp.cpp
    LevelsController.cpp
    LevelsController.h
    LevelsPreviewItem.cpp
    LevelsPreviewItem.h
    KomaPaintApp.h
    MixerSurfaceItem.cpp
    MixerSurfaceItem.h
    PaintMixerController.cpp
    PaintMixerController.h
    PaintMixerStore.cpp
    PaintMixerStore.h
    PanelManager.cpp
    PanelManager.h
    PlatformFileAccess.cpp
    PlatformFileAccess.h
    PerformanceSettings.cpp
    PerformanceSettings.h
    ProjectCreationService.cpp
    ProjectCreationService.h
    SessionStore.cpp
    SessionStore.h
    ShortcutManager.cpp
    ShortcutManager.h
    SubToolLibrary.cpp
    SubToolLibrary.h
    ../../resources/brush_presets.qrc
    WorkspaceState.cpp
    WorkspaceState.h
)

target_include_directories(komapaint_app PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

if(WIN32)
    # advapi32: registry (file association). shell32: SHChangeNotify.
    # Also in MSVC's default libraries, listed explicitly for clarity.
    set(KOMAPAINT_WIN_LIBS advapi32 shell32)
else()
    set(KOMAPAINT_WIN_LIBS)
endif()

target_link_libraries(komapaint_app PUBLIC
    komapaint::core
    komapaint::input
    komapaint::canvas
    komapaint::region
    komapaint::drawing
    komapaint::layers
    komapaint::animation
    komapaint::color
    komapaint::history
    komapaint::transform
    komapaint::adjustments
    komapaint::files
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    ${KOMAPAINT_WIN_LIBS}
)

# Make QML / resource files reachable relative to this source dir.
target_compile_definitions(komapaint_app PRIVATE
    KOMAPAINT_QML_DIR="${CMAKE_SOURCE_DIR}/ui"
    KOMAPAINT_RESOURCE_DIR="${CMAKE_SOURCE_DIR}/resources"
)

if(KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK)
    target_compile_definitions(komapaint_app PUBLIC KOMAPAINT_EXPERIMENTAL_CONTINUOUS_INK=1)
endif()
add_library(komapaint::app ALIAS komapaint_app)

if(ANDROID AND KOMAPAINT_ANDROID_INPUT_SELFTEST)
    target_sources(komapaint_app PRIVATE "${CMAKE_SOURCE_DIR}/tests/android/AndroidInputSmoke.cpp")
    target_compile_definitions(komapaint_app PRIVATE KOMAPAINT_ANDROID_INPUT_SELFTEST=1)
    if(KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT)
        target_compile_definitions(komapaint_app PRIVATE KOMAPAINT_ANDROID_TEST_CAUSAL_DEFAULT=1)
    endif()
endif()

if(ANDROID AND KOMAPAINT_ANDROID_HISTORY_INPUT)
    target_link_libraries(komapaint_app PRIVATE Qt6::QuickPrivate)
    target_compile_definitions(komapaint_app PRIVATE KOMAPAINT_ANDROID_HISTORY_INPUT=1)
endif()

cmake_minimum_required(VERSION 3.21)
project(KomaAndroidQtPlatform LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.8.3 EXACT REQUIRED COMPONENTS Core Gui)
if(NOT ANDROID OR NOT EXISTS "${QTBASE_SOURCE}/src/plugins/platforms/android/androidjniinput.cpp")
    message(FATAL_ERROR "Android toolchain and patched QTBASE_SOURCE are required")
endif()
set(ANDROID_QPA "${QTBASE_SOURCE}/src/plugins/platforms/android")
set(SOURCES
    androidcontentfileengine.cpp androidjniaccessibility.cpp androidjniinput.cpp
    androidjnimain.cpp androidjnimenu.cpp main.cpp
    qandroidassetsfileenginehandler.cpp qandroideventdispatcher.cpp
    qandroidinputcontext.cpp qandroidplatformaccessibility.cpp
    qandroidplatformclipboard.cpp qandroidplatformdialoghelpers.cpp
    qandroidplatformfiledialoghelper.cpp qandroidplatformfontdatabase.cpp
    qandroidplatformforeignwindow.cpp qandroidplatformiconengine.cpp
    qandroidplatformintegration.cpp qandroidplatformmenu.cpp
    qandroidplatformmenubar.cpp qandroidplatformmenuitem.cpp
    qandroidplatformoffscreensurface.cpp qandroidplatformopenglcontext.cpp
    qandroidplatformopenglwindow.cpp qandroidplatformscreen.cpp
    qandroidplatformservices.cpp qandroidplatformtheme.cpp
    qandroidplatformwindow.cpp qandroidsystemlocale.cpp
    androidwindowembedding.cpp androidbackendregister.cpp)
list(TRANSFORM SOURCES PREPEND "${ANDROID_QPA}/")
# Qt's platform build chooses the native style extractor with this feature.
if(QT_FEATURE_android_style_assets)
    list(APPEND SOURCES "${ANDROID_QPA}/extract.cpp")
else()
    list(APPEND SOURCES "${ANDROID_QPA}/extract-dummy.cpp")
endif()
if(QT_FEATURE_vulkan)
    list(APPEND SOURCES "${ANDROID_QPA}/qandroidplatformvulkaninstance.cpp"
                        "${ANDROID_QPA}/qandroidplatformvulkanwindow.cpp")
endif()
add_library(komapaint_qtforandroid MODULE ${SOURCES})
target_compile_features(komapaint_qtforandroid PRIVATE cxx_std_17)
# Qt's own plugin build enables QStringBuilder globally for plugins.
target_compile_definitions(komapaint_qtforandroid PRIVATE QT_PLUGIN QT_USE_QSTRINGBUILDER)
target_include_directories(komapaint_qtforandroid PRIVATE "${ANDROID_QPA}"
    "${QTBASE_SOURCE}/src/3rdparty/android"
    "${QT_ANDROID_PATH}/include/QtGui/6.8.3/QtGui/qpa")
target_link_options(komapaint_qtforandroid PRIVATE -Wl,--no-undefined)
target_link_libraries(komapaint_qtforandroid PRIVATE Qt6::Core Qt6::CorePrivate
    Qt6::Gui Qt6::GuiPrivate android jnigraphics EGL log)

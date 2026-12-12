cmake_minimum_required(VERSION 3.20)

project(Editor VERSION 1.4.2 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets)

set(PROJECT_SOURCES
        main.cpp
        mainwindow.cpp
        mainwindow.h
        mainwindow.ui
        assetpaths.cpp
        assetpaths.h
        fieldwidgets.cpp
        fieldwidgets.h
        pathfieldwidget.cpp
        pathfieldwidget.h
        viewport.cpp
        viewport.h
        scenetree.cpp
        scenetree.h
        scenetreemodel.cpp
        scenetreemodel.h
        componentmenu.h
        inspector.cpp
        inspector.h
        logwidget.cpp
        logwidget.h
        preview.cpp
        preview.h
        undostack.cpp
        undostack.h
        assetsdock.cpp
        assetsdock.h
        tilesetdock.cpp
        tilesetdock.h
        animatoreditorwidget.cpp
        animatoreditorwidget.h
        animatorwidget.cpp
        animatorwidget.h
        animatorgraphview.cpp
        animatorgraphview.h
        animatordock.cpp
        animatordock.h
        dopesheetwidget.cpp
        dopesheetwidget.h
        animationdock.cpp
        animationdock.h
        spriteeditordialog.cpp
        spriteeditordialog.h
        spritesheetdock.cpp
        spritesheetdock.h
        project.cpp
        project.h
        projectwizard.cpp
        projectwizard.h
        projectsettingsdialog.cpp
        projectsettingsdialog.h
        exportdialog.cpp
        exportdialog.h
        gameexporter.cpp
        gameexporter.h
        idefinder.cpp
        idefinder.h
        keys.cpp
        keys.h
        scriptbuilder.cpp
        scriptbuilder.h
        resources.qrc
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(Editor
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
    )
# Define target properties for Android with Qt 6 as:
#    set_property(TARGET Editor APPEND PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
#                 ${CMAKE_CURRENT_SOURCE_DIR}/android)
# For more information, see https://doc.qt.io/qt-6/qt-add-executable.html#target-creation
else()
    if(ANDROID)
        add_library(Editor SHARED
            ${PROJECT_SOURCES}
        )
# Define properties for Android with Qt 5 after find_package() calls as:
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
    else()
        add_executable(Editor
            ${PROJECT_SOURCES}
        )
    endif()
endif()

target_link_libraries(Editor PRIVATE Qt${QT_VERSION_MAJOR}::Widgets)
# 由根工程 add_subdirectory 引入时链接引擎目标；独立构建编辑器（无 ShitEngine 目标）则跳过
if(TARGET ShitEngine)
    target_link_libraries(Editor PRIVATE ShitEngine)
endif()

# Qt for iOS sets MACOSX_BUNDLE_GUI_IDENTIFIER automatically since Qt 6.1.
# If you are developing for iOS or macOS you should consider setting an
# explicit, fixed bundle identifier manually though.
if(${QT_VERSION} VERSION_LESS 6.1.0)
  set(BUNDLE_ID_OPTION MACOSX_BUNDLE_GUI_IDENTIFIER com.example.Editor)
endif()
set_target_properties(Editor PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS Editor
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# ── Qt 运行库部署（P32）：cmake --install 后 SDK/安装目录自带 Qt DLL，双击 Editor.exe 即可运行 ──
# 不与 CI 的 windeployqt 步骤冲突（CI 已显式部署，这里只覆盖本地开发安装）。
# 从 Qt6_DIR（形如 <Qt>/lib/cmake/Qt6）反推 <Qt>/bin/windeployqt。
if(WIN32)
    set(_qt_deploy_root "${Qt6_DIR}/../..")
    get_filename_component(_qt_deploy_root "${_qt_deploy_root}" ABSOLUTE)
    set(_windeployqt_exe "${_qt_deploy_root}/bin/windeployqt.exe")
    if(EXISTS "${_windeployqt_exe}")
        install(CODE "
            execute_process(COMMAND \"${_windeployqt_exe}\"
                --no-translations
                --dir \"\$<TARGET_FILE_DIR:Editor>\"
                \"\$<TARGET_FILE:Editor>\"
                RESULT_VARIABLE _wdq_rt)
            if(NOT _wdq_rt EQUAL 0)
                message(WARNING \"windeployqt 部署 Qt 运行库失败（exit \${_wdq_rt}），SDK 可能缺少 Qt DLL\")
            endif()
        ")
    else()
        message(WARNING "未找到 windeployqt：${_windeployqt_exe}（跳过 Qt 运行库部署）")
    endif()
endif()

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(Editor)
endif()

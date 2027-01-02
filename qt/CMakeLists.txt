cmake_minimum_required(VERSION 3.21)
project(LBViewQt VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Quick QuickControls2 SerialPort)
qt_standard_project_setup(REQUIRES 6.8)

# 应用逻辑源码（按模块分目录）
set(LBVIEW_CORE_SOURCES
    common/chipdatabase.h
    serial/seriallogmodel.h
    serial/seriallogmodel.cpp
    serial/ansi.h
    serial/ansi.cpp
    serial/serialsession.h
    serial/serialsession.cpp
    serial/serialmanager.h
    serial/serialmanager.cpp
    serial/xmodemtransfer.h
    serial/xmodemtransfer.cpp
    protocol/protocollogmodel.h
    protocol/protocollogmodel.cpp
    protocol/protocolparser.h
    protocol/protocolparser.cpp
    plot/plotengine.h
    plot/plotengine.cpp
    rtt/jlinkapi.h
    rtt/jlinkapi.cpp
    rtt/rttlogmodel.h
    rtt/rttlogmodel.cpp
    rtt/rttmanager.h
    rtt/rttmanager.cpp
    rtt/systemviewparser.h
    rtt/systemviewparser.cpp
    rtt/freertosmanager.h
    rtt/freertosmanager.cpp
    logic/logicmanager.h
    logic/logicmanager.cpp
    logic/fx2lafwusb.h
    logic/fx2lafwusb.cpp
    logic/logicmeasure.h
    logic/logicmeasure.cpp
    logic/logicdecodemodel.h
    logic/logicdecodemodel.cpp
    logic/logicdecoders.h
    logic/logicdecoders.cpp
    ui/thememanager.h
    ui/thememanager.cpp
)

# 应用图标：Windows 下同时嵌入 exe 资源（资源管理器图标）
if(WIN32)
    set(LBVIEW_WIN_RC common/app.rc)
    # 让 rc 目标依赖图标文件：否则改图标后 windres 不会自动重编，exe 里仍是旧图标
    set_source_files_properties(common/app.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/common/app.ico")
endif()

qt_add_executable(LBViewQt
    main.cpp
    ${LBVIEW_CORE_SOURCES}
    plot/plotview.h
    plot/plotview.cpp
    logic/logicwaveitem.h
    logic/logicwaveitem.cpp
    ${LBVIEW_WIN_RC}
)

# 运行时窗口/任务栏图标（通过 Qt 资源内嵌，便携版无需额外文件）
qt_add_resources(LBViewQt "appicon"
    PREFIX "/"
    BASE common
    FILES common/app.ico common/app.png
)
target_compile_definitions(LBViewQt PRIVATE LBVIEW_VERSION="${PROJECT_VERSION}")

qt_add_qml_module(LBViewQt
    URI LBView
    VERSION 1.0
    QML_FILES
        ui/Main.qml
        ui/AppButton.qml
        ui/AppComboBox.qml
        ui/AppCheckBox.qml
        ui/AppTextField.qml
)

target_include_directories(LBViewQt PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(LBViewQt PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Qml Qt6::SerialPort setupapi winusb)
set_target_properties(LBViewQt PROPERTIES WIN32_EXECUTABLE TRUE)

# 自测程序（不含界面相关源码）
qt_add_executable(serial_selftest
    tests/serial_selftest.cpp
    ${LBVIEW_CORE_SOURCES}
)
target_include_directories(serial_selftest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(serial_selftest PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::SerialPort setupapi winusb)
set_target_properties(serial_selftest PROPERTIES WIN32_EXECUTABLE FALSE)

# 命令行无头模式（不启动界面）
qt_add_executable(lbview-cli
    cli/cli_main.cpp
    ${LBVIEW_CORE_SOURCES}
)
target_include_directories(lbview-cli PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lbview-cli PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::SerialPort setupapi winusb)
set_target_properties(lbview-cli PROPERTIES WIN32_EXECUTABLE FALSE)

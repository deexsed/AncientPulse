cmake_minimum_required(VERSION 3.22)
project(GSIstatTrackerDesktop LANGUAGES CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Quick QuickControls2 Network SerialPort Sql)
qt_standard_project_setup(REQUIRES 6.5)
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
    qt_policy(SET QTP0004 NEW)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

qt_add_executable(GSIstatTracker WIN32
    src/main.cpp src/tracker_session.cpp src/gsi_server.cpp src/device_link.cpp
    src/steam_config.cpp src/match_history.cpp
)
target_link_libraries(GSIstatTracker PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2
    Qt6::Network Qt6::SerialPort Qt6::Sql)
qt_add_qml_module(GSIstatTracker
    URI GSIstat.Tracker
    QML_FILES qml/Main.qml qml/MatchPage.qml qml/HistoryPage.qml qml/DevicePage.qml qml/Panel.qml
)
qt_add_resources(GSIstatTracker "templates"
    PREFIX "/config"
    BASE "../config"
    FILES "../config/gamestate_integration_gsistat_tracker.cfg"
)

include(CTest)
if(BUILD_TESTING)
    qt_add_executable(tracker_desktop_tests
        tests/tracker_desktop_tests.cpp src/gsi_server.cpp src/match_history.cpp
    )
    target_include_directories(tracker_desktop_tests PRIVATE src)
    target_link_libraries(tracker_desktop_tests PRIVATE Qt6::Network Qt6::Sql)
    add_test(NAME tracker_desktop COMMAND tracker_desktop_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/../protocol/fixtures/match.json")
endif()

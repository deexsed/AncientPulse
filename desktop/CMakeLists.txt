cmake_minimum_required(VERSION 3.22)
project(AncientPulse VERSION 0.1.0 LANGUAGES C CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Quick QuickControls2 Network SerialPort Sql)
qt_standard_project_setup(REQUIRES 6.5)
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
    qt_policy(SET QTP0004 NEW)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

qt_add_executable(AncientPulse WIN32
    src/main.cpp src/tracker_session.cpp src/gsi_server.cpp src/device_link.cpp
    src/steam_config.cpp src/match_history.cpp src/net_worth.cpp src/atlas_images.cpp src/loadout_model.cpp
    src/pixel_text.cpp src/pixel_text.h ../protocol/icon_atlas.c ../protocol/display_glyphs.c
)
if(WIN32)
    configure_file(assets/tracker.rc.in tracker.rc @ONLY)
    set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/tracker.rc" APPEND PROPERTY
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/tracker.ico")
    target_sources(AncientPulse PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tracker.rc")
endif()
target_include_directories(AncientPulse PRIVATE src ../protocol)
target_link_libraries(AncientPulse PRIVATE Qt6::Widgets Qt6::Quick Qt6::QuickControls2
    Qt6::Network Qt6::SerialPort Qt6::Sql)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(AncientPulse
    URI AncientPulse
    QML_FILES qml/Main.qml qml/MatchPage.qml qml/HistoryPage.qml qml/DevicePage.qml qml/Panel.qml
              qml/Theme.qml qml/VitalBar.qml qml/LoadoutSlot.qml qml/EconomyChart.qml
              qml/EventFeed.qml qml/HudText.qml qml/HistoryChart.qml
              qml/SetupWizard.qml
              qml/PixelFrame.qml qml/PixelButton.qml qml/PixelField.qml qml/PixelComboBox.qml
              qml/PixelCheckBox.qml qml/PixelSpinBox.qml
)
set_source_files_properties(assets/tracker.ico PROPERTIES QT_RESOURCE_ALIAS tracker.ico)
set_source_files_properties(assets/app-icon.png PROPERTIES QT_RESOURCE_ALIAS app-icon.png)
set_source_files_properties(assets/gsistat-controls.ttf PROPERTIES QT_RESOURCE_ALIAS gsistat-controls.ttf)
set_source_files_properties(assets/hero-portraits.jpg PROPERTIES QT_RESOURCE_ALIAS hero-portraits.jpg)
set_source_files_properties(assets/hero-portraits.json PROPERTIES QT_RESOURCE_ALIAS hero-portraits.json)
set_source_files_properties(../firmware/main/dota_icons.bin PROPERTIES QT_RESOURCE_ALIAS dota_icons.bin)
qt_add_resources(AncientPulse "artwork" PREFIX "/assets"
    FILES assets/tracker.ico assets/app-icon.png assets/gsistat-controls.ttf
          assets/hero-portraits.jpg assets/hero-portraits.json ../firmware/main/dota_icons.bin)
set(gsi_template "../config/gamestate_integration_ancient_pulse.cfg")
qt_add_resources(AncientPulse "templates"
    PREFIX "/config"
    BASE "../config"
    FILES "${gsi_template}"
)

if(WIN32)
    include(packaging/Windows.cmake)
endif()

include(CTest)
if(BUILD_TESTING)
    qt_add_executable(tracker_desktop_tests
        tests/tracker_desktop_tests.cpp src/gsi_server.cpp src/match_history.cpp src/net_worth.cpp
        src/steam_config.cpp ../protocol/icon_atlas.c
    )
    target_include_directories(tracker_desktop_tests PRIVATE src ../protocol)
    target_link_libraries(tracker_desktop_tests PRIVATE Qt6::Network Qt6::Sql)
    qt_add_resources(tracker_desktop_tests "test_templates" PREFIX "/config" BASE "../config"
        FILES "${gsi_template}")
    add_test(NAME tracker_desktop COMMAND tracker_desktop_tests
        "${CMAKE_CURRENT_SOURCE_DIR}/../protocol/fixtures/match.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firmware/main/dota_icons.bin")
    add_test(NAME desktop_net_worth COMMAND tracker_desktop_tests --economy-only
        "${CMAKE_CURRENT_SOURCE_DIR}/../temp")
    add_test(NAME desktop_objectives COMMAND tracker_desktop_tests --objectives-only
        "${CMAKE_CURRENT_SOURCE_DIR}/../temp")
    add_test(NAME desktop_setup COMMAND tracker_desktop_tests --setup-only
        "${CMAKE_CURRENT_SOURCE_DIR}/../temp")

    add_test(NAME desktop_history COMMAND tracker_desktop_tests --history-only
        "${CMAKE_CURRENT_SOURCE_DIR}/../temp")
    qt_add_executable(pixel_text_tests
        tests/pixel_text_tests.cpp src/pixel_text.cpp src/pixel_text.h ../protocol/display_glyphs.c)
    target_include_directories(pixel_text_tests PRIVATE src ../protocol)
    target_link_libraries(pixel_text_tests PRIVATE Qt6::Quick)
    foreach(scale IN ITEMS 1 1.25 1.5 2)
        add_test(NAME pixel_text_${scale} COMMAND pixel_text_tests ${scale}
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/gsistat-controls.ttf")
        set_tests_properties(pixel_text_${scale} PROPERTIES ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_SCALE_FACTOR=${scale}")
    endforeach()
endif()

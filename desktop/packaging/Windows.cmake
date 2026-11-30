set(deploy_options NO_TRANSLATIONS)
set(windeploy_options)
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.7 AND MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    # The LLVM-MinGW kit ships unsuffixed Windows plugins classified as debug by windeployqt.
    list(APPEND windeploy_options --debug)
endif()
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.12)
    list(APPEND windeploy_options
        --skip-plugin-types qmltooling,platforminputcontexts,vectorimageformats
        --exclude-plugins qsqlibase,qsqlmimer,qsqloci,qsqlodbc,qsqlpsql)
endif()
if(windeploy_options)
    list(APPEND deploy_options DEPLOY_TOOL_OPTIONS ${windeploy_options})
endif()

include(GNUInstallDirs)
install(TARGETS AncientPulse RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT WindowsRuntime)
qt_generate_deploy_qml_app_script(
    TARGET AncientPulse OUTPUT_SCRIPT deploy_script ${deploy_options})
install(SCRIPT "${deploy_script}" COMPONENT WindowsRuntime)

set(packaging_dir "${CMAKE_CURRENT_LIST_DIR}")
set(windows_dir "${CMAKE_CURRENT_BINARY_DIR}/windows/$<CONFIG>")
get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
add_custom_target(qdeploy
    COMMAND "${CMAKE_COMMAND}"
        "-DBUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}"
        "-DCONFIG=$<CONFIG>"
        "-DQT_BIN=$<TARGET_FILE_DIR:Qt6::Core>"
        "-DCOMPILER_BIN=${compiler_bin}"
        -P "${packaging_dir}/Deploy.cmake"
    DEPENDS AncientPulse
    USES_TERMINAL VERBATIM
)

find_program(QT_IFW_BINARYCREATOR NAMES binarycreator
    HINTS "$ENV{QT_IFW_ROOT}/bin")
if(QT_IFW_BINARYCREATOR)
    get_filename_component(ifw_bin "${QT_IFW_BINARYCREATOR}" DIRECTORY)
    find_program(ifw_archivegen NAMES archivegen HINTS "${ifw_bin}" NO_DEFAULT_PATH NO_CACHE REQUIRED)
    set(ifw_source "${packaging_dir}/ifw")
    string(SHA256 ifw_build_id "${CMAKE_CURRENT_BINARY_DIR}")
    string(SUBSTRING "${ifw_build_id}" 0 12 ifw_build_id)
    set(ifw_work "${PROJECT_SOURCE_DIR}/../temp/ifw-${ifw_build_id}")
    set(ifw_config "${ifw_work}/config")
    set(ifw_package "${ifw_work}/metadata")
    string(TIMESTAMP package_date "%Y-%m-%d" UTC)
    # Preserve Qt IFW variables when substituting CMake variables in the same templates.
    set(HomeDir "@HomeDir@")
    set(TargetDir "@TargetDir@")
    set(StartMenuDir "@StartMenuDir@")
    configure_file("${ifw_source}/config.xml.in" "${ifw_config}/config.xml" @ONLY)
    configure_file("${ifw_source}/package.xml.in" "${ifw_package}/meta/package.xml" @ONLY)
    configure_file("${ifw_source}/install.qs.in" "${ifw_package}/meta/install.qs" @ONLY)
    foreach(asset IN ITEMS logo.png style.qss watermark.png)
        configure_file("${ifw_source}/${asset}" "${ifw_config}/${asset}" COPYONLY)
    endforeach()
    configure_file(assets/tracker.ico "${ifw_config}/ancient-pulse.ico" COPYONLY)

    configure_file("${packaging_dir}/Installer.cmake.in" "${CMAKE_CURRENT_BINARY_DIR}/Installer.cmake" @ONLY)
    add_custom_target(windows_installer
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT_DIR=${windows_dir}"
            -P "${CMAKE_CURRENT_BINARY_DIR}/Installer.cmake"
        DEPENDS qdeploy
        USES_TERMINAL VERBATIM
    )
else()
    message(STATUS "Qt Installer Framework not found. Set QT_IFW_ROOT to enable windows_installer.")
endif()

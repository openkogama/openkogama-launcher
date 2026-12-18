set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

include(FetchContent)

find_package(nlohmann_json 3.10 QUIET)
if(NOT nlohmann_json_FOUND)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
        DOWNLOAD_EXTRACT_TIMESTAMP ON
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif()

option(ENABLE_VELOPACK "Enable Velopack auto-updater" ON)
if(ENABLE_VELOPACK)
    FetchContent_Declare(velopack
        URL https://github.com/velopack/velopack/releases/download/1.2.161/velopack_libc_1.2.161.zip
        URL_HASH SHA256=31de8f2cf05a47bd5328a9f98b0c41aec1582156f6075f1058b26941f7f17c20
        DOWNLOAD_EXTRACT_TIMESTAMP ON
    )
    FetchContent_MakeAvailable(velopack)

    add_library(velopack STATIC IMPORTED)
    set_target_properties(velopack PROPERTIES
        IMPORTED_LOCATION ${velopack_SOURCE_DIR}/lib-static/velopack_libc_linux_x64_gnu.a
        INTERFACE_LINK_LIBRARIES "Threads::Threads;${CMAKE_DL_LIBS};m"
        INTERFACE_INCLUDE_DIRECTORIES ${velopack_SOURCE_DIR}/include
    )
endif()

# Embed static resources, v1.10.4 SVG icons, CSS themes, and Qt Linguist .ts files
set(EMBEDDED_RESOURCES_CPP "${CMAKE_CURRENT_BINARY_DIR}/resources_data.cpp")
set(RESOURCE_FILES
    versions.json
    launcher.css
    retro.css
    discord.png
    install.png
    unknown.png
    launch.png
    lemonplus.png
    logo.png
    openkogama-font.ttf
    arrow-down.svg
    arrow-down-light.svg
    check.svg
    close.svg
    copied.svg
    copy.svg
    download.svg
    download-light.svg
    new-code.svg
    plus.svg
    plus-light.svg
    settings.svg
    stop.svg
)

set(RESOURCE_PAIRS "")
set(RESOURCE_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_resources.cmake")

foreach(REL IN LISTS RESOURCE_FILES)
    list(APPEND RESOURCE_PAIRS "/${REL}=${CMAKE_CURRENT_SOURCE_DIR}/resources/${REL}")
    list(APPEND RESOURCE_DEPS "${CMAKE_CURRENT_SOURCE_DIR}/resources/${REL}")
endforeach()

file(GLOB RETRO_SVG_ICONS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/*.svg")
foreach(ICON_FILE IN LISTS RETRO_SVG_ICONS)
    get_filename_component(ICON_NAME "${ICON_FILE}" NAME)
    list(APPEND RESOURCE_PAIRS "/icons/${ICON_NAME}=${ICON_FILE}")
    list(APPEND RESOURCE_DEPS "${ICON_FILE}")
endforeach()

file(GLOB LAUNCHER_TS_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/i18n/launcher_*.ts")
foreach(TS_FILE IN LISTS LAUNCHER_TS_FILES)
    get_filename_component(TS_NAME "${TS_FILE}" NAME)
    list(APPEND RESOURCE_PAIRS "/i18n/${TS_NAME}=${TS_FILE}")
    list(APPEND RESOURCE_DEPS "${TS_FILE}")
endforeach()

set(RESOURCE_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/resources_manifest.txt")
string(JOIN "\n" RESOURCE_MANIFEST_CONTENT ${RESOURCE_PAIRS})
file(WRITE "${RESOURCE_MANIFEST}" "${RESOURCE_MANIFEST_CONTENT}\n")

add_custom_command(
    OUTPUT "${EMBEDDED_RESOURCES_CPP}"
    COMMAND ${CMAKE_COMMAND}
        "-DOUTPUT_CPP=${EMBEDDED_RESOURCES_CPP}"
        "-DMANIFEST_FILE=${RESOURCE_MANIFEST}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_resources.cmake"
    DEPENDS ${RESOURCE_DEPS} "${RESOURCE_MANIFEST}"
    COMMENT "Embedding launcher resources and i18n translations"
)

set(LAUNCHER_CORE_SOURCES
    src/gtk3/core/util.h src/gtk3/core/util.cpp
    src/gtk3/core/i18n.h src/gtk3/core/i18n.cpp
    src/gtk3/core/http.h src/gtk3/core/http.cpp
    src/gtk3/core/process.h src/gtk3/core/process.cpp
    src/gtk3/core/ziputil.h src/gtk3/core/ziputil.cpp
    src/gtk3/core/imageutil.h src/gtk3/core/imageutil.cpp
    src/gtk3/core/gtkutil.h src/gtk3/core/gtkutil.cpp
    src/gtk3/core/jsonutil.h
    src/gtk3/core/resources.h
    ${EMBEDDED_RESOURCES_CPP}
    src/gtk3/paths.h src/gtk3/paths.cpp
    src/gtk3/settings.h src/gtk3/settings.cpp
    src/gtk3/languages.h src/gtk3/languages.cpp
    src/gtk3/links.h src/gtk3/links.cpp
    src/gtk3/singleinstance.h src/gtk3/singleinstance.cpp
    src/gtk3/tunnel.h src/gtk3/tunnel.cpp
    src/gtk3/account.h src/gtk3/account.cpp
    src/gtk3/serverfeatures.h src/gtk3/serverfeatures.cpp
    src/gtk3/playerprofile.h src/gtk3/playerprofile.cpp
    src/gtk3/discordpresence.h src/gtk3/discordpresence.cpp
    src/gtk3/gameruntime.h src/gtk3/gameruntime.cpp
    src/gtk3/webplayerruntime.h src/gtk3/webplayerruntime.cpp
    src/gtk3/assetinstaller.h src/gtk3/assetinstaller.cpp
    src/gtk3/modelpreview.h src/gtk3/modelpreview.cpp
    src/gtk3/contentimporter.h src/gtk3/contentimporter.cpp
    src/gtk3/clientpatches.h src/gtk3/clientpatches.cpp
    src/gtk3/theme.h src/gtk3/theme.cpp
    src/gtk3/tilegrid.h src/gtk3/tilegrid.cpp
    src/gtk3/consolewindow.h src/gtk3/consolewindow.cpp
    src/gtk3/downloadmanager.h src/gtk3/downloadmanager.cpp
    src/gtk3/gamelauncher.h src/gtk3/gamelauncher.cpp
    src/gtk3/creditsdialog.h src/gtk3/creditsdialog.cpp
    src/gtk3/serverconfigdialog.h src/gtk3/serverconfigdialog.cpp
    src/gtk3/admintabs.h src/gtk3/admintabs.cpp
    src/gtk3/serverdialog.h src/gtk3/serverdialog.cpp
    src/gtk3/settingsdialog.h src/gtk3/settingsdialog.cpp
    src/gtk3/installdialog.h src/gtk3/installdialog.cpp
    src/gtk3/installprogressdialog.h src/gtk3/installprogressdialog.cpp
    src/gtk3/launchdialog.h src/gtk3/launchdialog.cpp
    src/gtk3/sharebar.h src/gtk3/sharebar.cpp
    src/gtk3/serverspage.h src/gtk3/serverspage.cpp
    src/gtk3/pluginspage.h src/gtk3/pluginspage.cpp
    src/gtk3/archivebrowser.h src/gtk3/archivebrowser.cpp
    src/gtk3/archivepage.h src/gtk3/archivepage.cpp
    src/gtk3/evententrydialog.h src/gtk3/evententrydialog.cpp
    src/gtk3/eventpage.h src/gtk3/eventpage.cpp
    src/gtk3/versionprompt.h src/gtk3/versionprompt.cpp
    src/gtk3/worldsdialog.h src/gtk3/worldsdialog.cpp
)

add_library(openkogama-core STATIC ${LAUNCHER_CORE_SOURCES})
target_include_directories(openkogama-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/gtk3)
target_link_libraries(openkogama-core
    PUBLIC
        PkgConfig::GTK3
        PkgConfig::LIBCURL
        PkgConfig::LIBZIP
        ZLIB::ZLIB
        nlohmann_json::nlohmann_json
        Threads::Threads
)

add_executable(openkogama-launcher
    src/gtk3/main.cpp
    src/gtk3/mainwindow.h src/gtk3/mainwindow.cpp
    src/gtk3/updater.h src/gtk3/updater.cpp
)
target_link_libraries(openkogama-launcher PRIVATE openkogama-core)

if(ENABLE_VELOPACK)
    target_compile_definitions(openkogama-launcher PRIVATE HAVE_VELOPACK)
    target_link_libraries(openkogama-launcher PRIVATE velopack)
endif()

include(GNUInstallDirs)
file(RELATIVE_PATH _launcher_libdir "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
set_target_properties(openkogama-launcher PROPERTIES
    INSTALL_RPATH "$ORIGIN:$ORIGIN/lib:$ORIGIN/${_launcher_libdir}"
    BUILD_WITH_INSTALL_RPATH ON
)
target_link_options(openkogama-launcher PRIVATE "LINKER:--disable-new-dtags")

install(TARGETS openkogama-launcher
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

add_executable(openkogama-launcher-dispatch tools/linux_ui_dispatch.cpp)
target_link_libraries(openkogama-launcher-dispatch PRIVATE ${CMAKE_DL_LIBS})
set_target_properties(openkogama-launcher-dispatch PROPERTIES
    INSTALL_RPATH "$ORIGIN:$ORIGIN/lib:$ORIGIN/${_launcher_libdir}"
    BUILD_WITH_INSTALL_RPATH ON
)
target_link_options(openkogama-launcher-dispatch PRIVATE "LINKER:--disable-new-dtags")

option(BUILD_TESTING "Build launcher tests" OFF)
include(CTest)
if(BUILD_TESTING)
    add_executable(launcher-tests tests/gtk3_test.cpp)
    target_link_libraries(launcher-tests PRIVATE openkogama-core)
    add_dependencies(launcher-tests openkogama-launcher-dispatch)
    add_test(NAME launcher-servers COMMAND launcher-tests)
endif()

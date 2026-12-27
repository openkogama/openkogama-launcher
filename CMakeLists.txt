cmake_minimum_required(VERSION 3.19)
project(openkogama-launcher LANGUAGES CXX)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core CorePrivate Widgets Network Concurrent LinguistTools)

qt_standard_project_setup()

qt_add_executable(openkogama-launcher
    WIN32 MACOSX_BUNDLE
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
    src/mainwindow.ui
    src/installdialog.h src/installdialog.cpp src/installdialog.ui
    src/installprogressdialog.h src/installprogressdialog.cpp src/installprogressdialog.ui
    src/launchdialog.h src/launchdialog.cpp src/launchdialog.ui
    src/assetinstaller.h src/assetinstaller.cpp
    src/worldsdialog.h src/worldsdialog.cpp src/worldsdialog.ui
    src/gamelauncher.h src/gamelauncher.cpp
    src/regama.h src/regama.cpp
    src/singleinstance.h src/singleinstance.cpp
    src/clientpatches.h src/clientpatches.cpp
    src/serverfeatures.h src/serverfeatures.cpp
    src/playerprofile.h src/playerprofile.cpp
    src/discordpresence.h src/discordpresence.cpp
    src/links.h src/links.cpp
    src/dialogs.h src/dialogs.cpp
    src/eventpage.h src/eventpage.cpp
    src/evententrydialog.h src/evententrydialog.cpp
    src/eventballot.h src/eventballot.cpp
    src/eventgame.h src/eventgame.cpp
    src/serverspage.h src/serverspage.cpp
    src/pluginspage.h src/pluginspage.cpp
    src/tunnel.h src/tunnel.cpp
    src/sharebar.h src/sharebar.cpp
    src/serverconfigdialog.h src/serverconfigdialog.cpp
    src/admintabs.h src/admintabs.cpp
    src/serverdialog.h src/serverdialog.cpp
    src/tilegrid.h src/tilegrid.cpp
    src/modelpreview.h src/modelpreview.cpp
    src/webplayerruntime.h src/webplayerruntime.cpp
    src/paths.h src/paths.cpp
    src/gameruntime.h src/gameruntime.cpp
    src/updater.h src/updater.cpp
    src/theme.h src/theme.cpp
    src/settings.h src/settings.cpp
    src/languages.h src/languages.cpp
    src/settingsdialog.h src/settingsdialog.cpp src/settingsdialog.ui
    src/account.h src/account.cpp
    src/social.h src/social.cpp
    src/personrow.h src/personrow.cpp
    src/friendspanel.h src/friendspanel.cpp
    src/chatinput.h src/chatinput.cpp
    src/chatwindow.h src/chatwindow.cpp
    src/chatview.h src/chatview.cpp
    src/emotepicker.h src/emotepicker.cpp
    src/emotes.h src/emotes.cpp
    src/chatdock.h src/chatdock.cpp
    src/consolewindow.h src/consolewindow.cpp
    src/centereddelegate.h
    src/creditsdialog.h src/creditsdialog.cpp
    src/contentimporter.h src/contentimporter.cpp
    src/archivebrowser.h src/archivebrowser.cpp
    src/archivepage.h src/archivepage.cpp
    src/versionprompt.h src/versionprompt.cpp
    src/downloadmanager.h src/downloadmanager.cpp
)

if(WIN32)
    target_sources(openkogama-launcher PRIVATE resources/app.rc)
endif()

qt_add_resources(openkogama-launcher "resources"
    PREFIX "/"
    BASE resources
    FILES
        resources/versions.json
        resources/discord.png
        resources/heads.png
        resources/install.png
        resources/unknown.png
        resources/launch.png
        resources/lemonplus.png
        resources/logo.png
        resources/openkogama-font.ttf
        resources/launcher.qss
        resources/launcher-linux.qss
        resources/retro.qss
        resources/icons/book.svg
        resources/icons/cog.svg
        resources/icons/emote.svg
        resources/icons/ban.svg
        resources/icons/bell.svg
        resources/icons/bell-off.svg
        resources/icons/check.svg
        resources/icons/comment.svg
        resources/icons/copy.svg
        resources/icons/flag.svg
        resources/icons/map-marker.svg
        resources/icons/pencil.svg
        resources/icons/send.svg
        resources/icons/sign-out.svg
        resources/icons/times.svg
        resources/icons/trash.svg
        resources/icons/user-times.svg
        resources/icons/users.svg
        resources/emotes/angry.png
        resources/emotes/cool.png
        resources/emotes/fire.png
        resources/emotes/gamecoin.png
        resources/emotes/heart.png
        resources/emotes/lol.png
        resources/emotes/love.png
        resources/emotes/sad.png
        resources/emotes/scared.png
        resources/emotes/smile.png
        resources/emotes/sob.png
        resources/emotes/star.png
        resources/icons/file.svg
        resources/icons/heart.svg
        resources/icons/lock.svg
        resources/icons/play.svg
        resources/icons/plus.svg
        resources/icons/refresh.svg
        resources/icons/server.svg
        resources/icons/shield.svg
        resources/icons/sword.svg
        resources/icons/cube.svg
        resources/icons/cubes.svg
        resources/icons/floppy.svg
        resources/icons/gamepad.svg
        resources/icons/globe.svg
        resources/icons/star.svg
        resources/icons/tags.svg
        resources/icons/user.svg
        resources/icons/user-plus.svg
        resources/icons/wrench.svg
        resources/arrow-down.svg
        resources/arrow-left.svg
        resources/arrow-right.svg
        resources/check.svg
        resources/plus.svg
        resources/plus-light.svg
        resources/download.svg
        resources/download-light.svg
        resources/copy.svg
        resources/copied.svg
        resources/new-code.svg
        resources/settings.svg
        resources/stop.svg
        resources/close.svg
        resources/arrow-down-light.svg
)

include(FetchContent)
FetchContent_Declare(velopack
    URL https://github.com/velopack/velopack/releases/download/1.2.161/velopack_libc_1.2.161.zip
    URL_HASH SHA256=31de8f2cf05a47bd5328a9f98b0c41aec1582156f6075f1058b26941f7f17c20
    DOWNLOAD_EXTRACT_TIMESTAMP ON
)
FetchContent_MakeAvailable(velopack)

if(WIN32)
    configure_file(${velopack_SOURCE_DIR}/lib/velopack_libc_win_x64_msvc.dll ${CMAKE_CURRENT_BINARY_DIR}/velopack_libc.dll COPYONLY)
    add_library(velopack SHARED IMPORTED)
    set_target_properties(velopack PROPERTIES
        IMPORTED_LOCATION ${CMAKE_CURRENT_BINARY_DIR}/velopack_libc.dll
        IMPORTED_IMPLIB ${velopack_SOURCE_DIR}/lib/velopack_libc_win_x64_msvc.dll.lib
    )
else()
    find_package(Threads REQUIRED)
    add_library(velopack STATIC IMPORTED)
    set_target_properties(velopack PROPERTIES
        IMPORTED_LOCATION ${velopack_SOURCE_DIR}/lib-static/velopack_libc_linux_x64_gnu.a
        INTERFACE_LINK_LIBRARIES "Threads::Threads;${CMAKE_DL_LIBS};m"
    )
endif()
set_target_properties(velopack PROPERTIES INTERFACE_INCLUDE_DIRECTORIES ${velopack_SOURCE_DIR}/include)

find_package(Qt6 OPTIONAL_COMPONENTS ZlibPrivate)
if(TARGET Qt6::ZlibPrivate)
    set(LAUNCHER_ZLIB Qt6::ZlibPrivate)
else()
    find_package(ZLIB REQUIRED)
    set(LAUNCHER_ZLIB ZLIB::ZLIB)
endif()

target_include_directories(openkogama-launcher PRIVATE src)
target_link_libraries(openkogama-launcher
    PRIVATE
        ${LAUNCHER_ZLIB}
        Qt::Core
        Qt::Widgets
        Qt::Network
        Qt::CorePrivate
        Qt::Concurrent
        velopack
)
if(WIN32)
    target_link_libraries(openkogama-launcher PRIVATE crypt32)
    add_custom_command(TARGET openkogama-launcher POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:velopack> $<TARGET_FILE_DIR:openkogama-launcher>
    )
elseif(UNIX AND NOT APPLE)
    include(GNUInstallDirs)
    file(RELATIVE_PATH _launcher_libdir "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}")
    set_target_properties(openkogama-launcher PROPERTIES
        INSTALL_RPATH "$ORIGIN:$ORIGIN/${_launcher_libdir}"
    )
    target_link_options(openkogama-launcher PRIVATE "LINKER:--disable-new-dtags")
endif()

file(GLOB LAUNCHER_TRANSLATIONS CONFIGURE_DEPENDS i18n/launcher_*.ts)
list(REMOVE_ITEM LAUNCHER_TRANSLATIONS ${CMAKE_CURRENT_SOURCE_DIR}/i18n/launcher_en.ts)
qt_add_translations(openkogama-launcher
    TS_FILES i18n/launcher.ts ${LAUNCHER_TRANSLATIONS}
    PLURALS_TS_FILE i18n/launcher_en.ts
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete -locations none
)

install(TARGETS openkogama-launcher
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

qt_generate_deploy_app_script(
    TARGET openkogama-launcher
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
)
install(SCRIPT ${deploy_script})
if(WIN32)
    install(FILES $<TARGET_FILE:velopack> DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

option(BUILD_TESTING "Build launcher tests" OFF)
include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(launcher-tests tests/serverspage_test.cpp src/serverspage.cpp src/serverspage.h src/dialogs.cpp src/dialogs.h src/tilegrid.cpp src/tilegrid.h src/settings.cpp src/settings.h src/tunnel.cpp src/tunnel.h src/sharebar.cpp src/sharebar.h src/serverconfigdialog.cpp src/serverconfigdialog.h
        src/gamelauncher.cpp src/gamelauncher.h src/singleinstance.cpp src/singleinstance.h src/clientpatches.cpp src/clientpatches.h src/serverfeatures.cpp src/serverfeatures.h src/account.cpp src/account.h src/playerprofile.cpp src/playerprofile.h src/discordpresence.cpp src/discordpresence.h src/consolewindow.cpp src/consolewindow.h src/webplayerruntime.cpp src/webplayerruntime.h src/paths.cpp src/paths.h src/theme.cpp src/theme.h
        src/launchdialog.cpp src/launchdialog.h src/launchdialog.ui src/assetinstaller.cpp src/assetinstaller.h
        src/installdialog.cpp src/installdialog.h src/installdialog.ui
        src/regama.cpp src/regama.h
        src/gameruntime.cpp src/gameruntime.h
        src/archivebrowser.cpp src/archivebrowser.h
        src/contentimporter.cpp src/contentimporter.h
        src/downloadmanager.cpp src/downloadmanager.h
        src/links.cpp src/links.h
        src/languages.cpp src/languages.h)
    target_include_directories(launcher-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(launcher-tests PRIVATE LAUNCHER_TRANSLATIONS="${CMAKE_CURRENT_BINARY_DIR}")
    add_dependencies(launcher-tests openkogama-launcher_lrelease)
    target_link_libraries(launcher-tests PRIVATE Qt::Widgets Qt::Network Qt::Test Qt::CorePrivate ${LAUNCHER_ZLIB})
    if(WIN32)
        target_link_libraries(launcher-tests PRIVATE crypt32)
    endif()
    qt_add_resources(launcher-tests "test_resources" PREFIX "/" BASE resources FILES resources/logo.png resources/versions.json)
    add_test(NAME launcher-servers COMMAND launcher-tests -o ${CMAKE_CURRENT_BINARY_DIR}/launcher-tests.txt,txt)
    set_tests_properties(launcher-servers PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

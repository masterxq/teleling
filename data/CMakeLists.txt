# SPDX-License-Identifier: AGPL-3.0-or-later
# Desktop integration: launcher entry, autostart, D-Bus activation, notification events, AppStream metadata.
option(TELELING_INSTALL_AUTOSTART "Start Teleling in the background at login for all users (XDG autostart)" ON)

install(FILES org.teleling.Teleling.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES org.teleling.Teleling.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
install(FILES teleling.notifyrc DESTINATION ${KDE_INSTALL_KNOTIFYRCDIR})

configure_file(org.teleling.Teleling.service.in ${CMAKE_CURRENT_BINARY_DIR}/org.teleling.Teleling.service @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/org.teleling.Teleling.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})

if(TELELING_INSTALL_AUTOSTART)
    install(FILES org.teleling.Teleling-autostart.desktop DESTINATION ${KDE_INSTALL_AUTOSTARTDIR}
            RENAME org.teleling.Teleling.desktop)
endif()

add_subdirectory(icons)

if(BUILD_TESTING)
    find_program(DESKTOP_FILE_VALIDATE desktop-file-validate)
    find_program(APPSTREAMCLI appstreamcli)
    if(DESKTOP_FILE_VALIDATE)
        add_test(NAME data-desktop COMMAND ${DESKTOP_FILE_VALIDATE} ${CMAKE_CURRENT_SOURCE_DIR}/org.teleling.Teleling.desktop)
        add_test(NAME data-autostart
                 COMMAND ${DESKTOP_FILE_VALIDATE} ${CMAKE_CURRENT_SOURCE_DIR}/org.teleling.Teleling-autostart.desktop)
    endif()
    # No homepage yet; add <url type="homepage"> once there is one and drop the override.
    if(APPSTREAMCLI)
        add_test(NAME data-metainfo
                 COMMAND ${APPSTREAMCLI} validate --no-net --override=url-homepage-missing=info ${CMAKE_CURRENT_SOURCE_DIR}/org.teleling.Teleling.metainfo.xml)
    endif()
endif()

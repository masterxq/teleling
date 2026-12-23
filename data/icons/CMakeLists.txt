# SPDX-License-Identifier: AGPL-3.0-or-later
# App icon (scalable plus a bolder variant for small sizes) and monochrome tray icons.
install(FILES org.teleling.Teleling.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps)
foreach(_size 16 22 32)
    install(FILES org.teleling.Teleling-small.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/${_size}x${_size}/apps
            RENAME org.teleling.Teleling.svg)
endforeach()
install(FILES teleling-symbolic.svg teleling-unread-symbolic.svg DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/status)

# SPDX-License-Identifier: GPL-3.0-or-later
# Models and the "Teleling" QML singleton. Everything talks to the core only through CoreBackend.
add_library(teleling_models STATIC
    TelelingModels.cpp TelelingModels.h
    TelelingApi.cpp TelelingApi.h
    ThreadRowsModel.cpp ThreadRowsModel.h
    ThreadListModel.cpp ThreadListModel.h
    TopicListModel.cpp TopicListModel.h
    MessageModel.cpp MessageModel.h
    MessageSearchModel.cpp MessageSearchModel.h
    CameraCapture.cpp CameraCapture.h
    CodeCamera.cpp CodeCamera.h
    LottieFile.cpp
    OwnLocation.cpp OwnLocation.h
    PageSlide.cpp PageSlide.h
    RealDevices.cpp RealDevices.h
    StickerAnimation.cpp StickerAnimation.h
    StickerFile.cpp StickerFile.h
    NavigationTiming.cpp NavigationTiming.h
    PerfDiagnostics.cpp PerfDiagnostics.h
    ContactModel.cpp ContactModel.h
    GroupMemberModel.cpp GroupMemberModel.h
    PhoneBookImageProvider.cpp PhoneBookImageProvider.h
    TouchInput.cpp TouchInput.h
    VoiceRecorder.cpp VoiceRecorder.h
    WebmFile.cpp
)
target_include_directories(teleling_models PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(teleling_models
    PUBLIC teleling_common teleling_backend teleling_platform Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick
    PRIVATE KF6::I18n Qt6::Multimedia)
target_compile_definitions(teleling_models PRIVATE TRANSLATION_DOMAIN="teleling")

# Camera for reading the code of another device: the camera portal and PipeWire through GStreamer (CameraCapture).
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER_VIDEO REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(teleling_models PRIVATE PkgConfig::GSTREAMER_VIDEO Qt6::DBus)

# Animated stickers: Lottie, gzipped (GIO unpacks it).
pkg_check_modules(RLOTTIE REQUIRED IMPORTED_TARGET rlottie)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
target_link_libraries(teleling_models PRIVATE PkgConfig::RLOTTIE PkgConfig::GIO)

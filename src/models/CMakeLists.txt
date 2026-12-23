# SPDX-License-Identifier: AGPL-3.0-or-later
# Models and the "Teleling" QML singleton. Everything talks to the core only through CoreBackend.
add_library(teleling_models STATIC
    TelelingModels.cpp TelelingModels.h
    TelelingApi.cpp TelelingApi.h
    ThreadListModel.cpp ThreadListModel.h
    MessageModel.cpp MessageModel.h
    MessageSearchModel.cpp MessageSearchModel.h
    NavigationTiming.cpp NavigationTiming.h
    PerfDiagnostics.cpp PerfDiagnostics.h
    ContactModel.cpp ContactModel.h
    GroupMemberModel.cpp GroupMemberModel.h
    PhoneBookModel.cpp PhoneBookModel.h
    CallLogModel.cpp CallLogModel.h
    CallParticipantModel.cpp CallParticipantModel.h
    CallSession.cpp CallSession.h
    CallVideo.cpp CallVideo.h
    CameraCapture.cpp CameraCapture.h
    PhoneBookImageProvider.cpp PhoneBookImageProvider.h
    TouchInput.cpp TouchInput.h
    VoiceRecorder.cpp VoiceRecorder.h
)
target_include_directories(teleling_models PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(teleling_models
    PUBLIC teleling_common teleling_backend teleling_platform Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick
    PRIVATE KF6::I18n Qt6::Multimedia)
target_compile_definitions(teleling_models PRIVATE TRANSLATION_DOMAIN="teleling")

# Camera for video calls: the camera portal and PipeWire through GStreamer (CameraCapture); video frames to and from
# the call library (target teleling_calls, TELELING_HAVE_CALLS once the library is part of the build).
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER_VIDEO REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
target_link_libraries(teleling_models PRIVATE PkgConfig::GSTREAMER_VIDEO Qt6::DBus teleling_calls)

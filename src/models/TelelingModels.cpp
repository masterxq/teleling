// SPDX-License-Identifier: GPL-3.0-or-later
#include "TelelingModels.h"

#include "CodeCamera.h"
#include "ContactModel.h"
#include "GroupMemberModel.h"
#include "MessageModel.h"
#include "MessageSearchModel.h"
#include "NavigationTiming.h"
#include "OwnLocation.h"
#include "PageSlide.h"
#include "StickerAnimation.h"
#include "PhoneBookImageProvider.h"
#include "TelelingApi.h"
#include "ThreadListModel.h"
#include "TopicListModel.h"
#include "TouchInput.h"
#include "VoiceRecorder.h"

#include <QQmlEngine>

namespace TelelingModels
{
TelelingApi *initialize(CoreBackend *core, ContactDirectory *contacts)
{
    auto *instance = TelelingApi::instance();
    if (!instance) {
        instance = new TelelingApi(core, contacts);
        constexpr const char *uri = "org.teleling.models";
        // Not qmlRegisterSingletonInstance: that binds the instance to the first engine, and the app releases
        // its engine in the background and builds a new one later. Every engine gets the same object; C++
        // ownership keeps an engine from deleting it when it goes away.
        qmlRegisterSingletonType<TelelingApi>(uri, 1, 0, "Teleling", [](QQmlEngine *, QJSEngine *) -> QObject * {
            TelelingApi *api = TelelingApi::instance();
            QJSEngine::setObjectOwnership(api, QJSEngine::CppOwnership);
            return api;
        });
        qmlRegisterType<ThreadListModel>(uri, 1, 0, "ThreadListModel");
        qmlRegisterType<TopicListModel>(uri, 1, 0, "TopicListModel");
        qmlRegisterType<MessageModel>(uri, 1, 0, "MessageModel");
        qmlRegisterType<MessageSearchModel>(uri, 1, 0, "MessageSearchModel");
        qmlRegisterType<CodeCamera>(uri, 1, 0, "CodeCamera");
        qmlRegisterType<ContactModel>(uri, 1, 0, "ContactModel");
        qmlRegisterType<GroupMemberModel>(uri, 1, 0, "GroupMemberModel");
        qmlRegisterType<NavigationTiming>(uri, 1, 0, "NavigationTiming");
        qmlRegisterType<OwnLocation>(uri, 1, 0, "OwnLocation");
        qmlRegisterType<PageSlide>(uri, 1, 0, "PageSlide");
        qmlRegisterType<StickerAnimation>(uri, 1, 0, "StickerAnimation");
        qmlRegisterType<VoiceRecorder>(uri, 1, 0, "VoiceRecorder");
        TouchInput::install();
    }
    return instance;
}

TelelingApi *api()
{
    return TelelingApi::instance();
}

void registerImageProviders(QQmlEngine *engine)
{
    if (engine && !engine->imageProvider(QString::fromLatin1(PhoneBookImageProvider::Id)))
        engine->addImageProvider(QString::fromLatin1(PhoneBookImageProvider::Id), new PhoneBookImageProvider);
}

void ensureImageProviders(QObject *qmlObject)
{
    registerImageProviders(qmlEngine(qmlObject));
}
}

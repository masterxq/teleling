// SPDX-License-Identifier: AGPL-3.0-or-later
// The models on the core in demo mode: the sample account as the pages show it, commands and their events.
#include "ContactModel.h"
#include "GroupMemberModel.h"
#include "MessageModel.h"
#include "MessageSearchModel.h"
#include "PhoneBookModel.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "ThreadListModel.h"
#include "demo/DemoSession.h"
#include "platform/AddressBook.h"
#include "platform/ContactDirectory.h"
#include "platform/Settings.h"

#include <QSignalSpy>
#include <QTest>

using namespace Qt::StringLiterals;

class TestModels : public QObject
{
    Q_OBJECT

    DemoSession *session = nullptr;
    TelelingApi *api = nullptr;
    QString hike, mia, family, news;

    QString threadByTitle(const QString &title) const
    {
        return session->threadByTitle(title);
    }

    // The result of a command: {ok, error, data}.
    QList<QVariant> resultOf(const std::function<qint64()> &run)
    {
        QSignalSpy finished(api, &TelelingApi::commandFinished);
        const qint64 id = run();
        QList<QVariant> result;
        [&] {
            QTRY_VERIFY(std::any_of(finished.cbegin(), finished.cend(), [&](const auto &args) {
                if (args.at(0).toLongLong() == id)
                    result = args.mid(1);
                return args.at(0).toLongLong() == id;
            }));
        }();
        return result;
    }

    template<typename Match>
    static int rowWhere(const MessageModel &model, const Match &match)
    {
        for (int i = 0; i < model.rowCount(); ++i)
            if (match(model.index(i)))
                return i;
        return -1;
    }

private Q_SLOTS:
    void initTestCase()
    {
        session = new DemoSession({}, this);
        api = session->setUpModels();
        QTRY_VERIFY(api->registered());
        hike = threadByTitle(u"Wandergruppe"_s);
        mia = threadByTitle(u"Mia"_s);
        family = threadByTitle(u"Familie"_s);
        news = threadByTitle(u"Tuxling Neuigkeiten"_s);
        QVERIFY(!hike.isEmpty() && !mia.isEmpty() && !family.isEmpty() && !news.isEmpty());
        QTRY_VERIFY(api->unreadTotal() > 0);
        // Messages can be sent once the core is connected.
        QTRY_COMPARE(api->connectionState(), u"online"_s);
    }

    void chatList()
    {
        ThreadListModel model;
        QVERIFY(model.rowCount() > 5);
        QCOMPARE(model.index(0).data(ThreadListModel::ThreadIdRole).toString(), hike);
        QVERIFY(model.index(0).data(ThreadListModel::PinnedRole).toBool());
        QCOMPARE(model.index(0).data(ThreadListModel::UnreadMentionsRole).toInt(), 1);
        for (int i = 2; i < model.rowCount(); ++i)
            QVERIFY(model.index(i - 1).data(ThreadListModel::LastTimestampRole).toLongLong()
                    >= model.index(i).data(ThreadListModel::LastTimestampRole).toLongLong());
        const auto channel = model.index(model.indexOf(news));
        QCOMPARE(channel.data(ThreadListModel::KindRole).toString(), u"channel"_s);
        QVERIFY(channel.data(ThreadListModel::VerifiedRole).toBool());
        QVERIFY(!channel.data(ThreadListModel::CanSendRole).toBool());
        QVERIFY(model.index(model.indexOf(family)).data(ThreadListModel::MutedRole).toBool());
        QCOMPARE(model.index(model.indexOf(threadByTitle(u"Robert"_s))).data(ThreadListModel::LastStatusRole).toString(), u"failed"_s);

        ThreadListModel archived;
        archived.setArchived(true);
        QTRY_COMPARE(archived.rowCount(), 1);
        QVERIFY(model.otherCount() > 0);
    }

    // The rest of the chats is loaded on demand.
    void chatListPages()
    {
        ThreadListModel model;
        while (model.hasMore()) {
            const int before = model.rowCount();
            model.loadMore();
            QTRY_VERIFY(!model.loading());
            QVERIFY(model.rowCount() > before || !model.hasMore());
        }
        QVERIFY2(model.rowCount() > 30, qPrintable(QString::number(model.rowCount())));
    }

    void paging()
    {
        MessageModel model;
        model.setThread(hike);
        QTRY_VERIFY(model.rowCount() > 0 && !model.loading());
        const auto newest = model.index(0).data(MessageModel::IdRole);
        for (int i = 0; i < 30 && model.hasOlder(); ++i) {
            const int before = model.rowCount();
            model.loadOlder();
            QTRY_VERIFY(!model.loading());
            QVERIFY(model.rowCount() > before || !model.hasOlder());
        }
        QVERIFY(!model.hasOlder());
        QVERIFY(model.rowCount() > 120);
        QCOMPARE(model.index(0).data(MessageModel::IdRole), newest);
        for (int i = 1; i < model.rowCount(); ++i)
            QVERIFY(model.index(i - 1).data(MessageModel::IdRole).toLongLong() > model.index(i).data(MessageModel::IdRole).toLongLong());
        const auto oldest = model.index(model.rowCount() - 1);
        QVERIFY(oldest.data(MessageModel::ShowDayRole).toBool());
        QCOMPARE(oldest.data(MessageModel::KindRole).toString(), u"system"_s);
        QVERIFY(oldest.data(MessageModel::BodyRole).toString().contains(u"Jonas"));
    }

    void albumsAndReplies()
    {
        MessageModel model;
        model.setThread(mia);
        QTRY_VERIFY(model.rowCount() > 5);
        const int album = rowWhere(model, [](const QModelIndex &i) { return i.data(MessageModel::IdsRole).toList().size() == 3; });
        QVERIFY(album >= 0);
        QCOMPARE(model.index(album).data(MessageModel::AttachmentsRole).toList().size(), 3);
        QCOMPARE(model.index(album).data(MessageModel::BodyRole).toString(), u"Ein paar Bilder von unterwegs"_s);

        const int reply = rowWhere(model, [](const QModelIndex &i) { return !i.data(MessageModel::ReplyToRole).toMap().isEmpty(); });
        QVERIFY(reply >= 0);
        const auto to = model.index(reply).data(MessageModel::ReplyToRole).toMap();
        QVERIFY(model.indexOfId(to.value(u"id"_s).toLongLong()) > reply);
        QVERIFY(rowWhere(model, [](const QModelIndex &i) { return !i.data(MessageModel::LinkPreviewRole).toMap().isEmpty(); }) >= 0);
    }

    void sendEditReactDelete()
    {
        MessageModel model;
        model.setThread(mia);
        QTRY_VERIFY(model.rowCount() > 0 && !model.loading());
        const int before = model.rowCount();
        QSignalSpy added(&model, &MessageModel::messageAdded);
        api->sendMessage(mia, u"Hallo Test"_s);
        QTRY_COMPARE(added.count(), 1);
        QCOMPARE(model.rowCount(), before + 1);
        QCOMPARE(model.index(0).data(MessageModel::BodyRole).toString(), u"Hallo Test"_s);
        // Sent: the id changes, the row stays.
        QTRY_VERIFY(model.index(0).data(MessageModel::StatusRole).toString() != u"pending");
        QCOMPARE(model.rowCount(), before + 1);
        const qint64 id = model.index(0).data(MessageModel::IdRole).toLongLong();

        const auto properties = resultOf([&] { return api->requestProperties(mia, id); });
        QVERIFY(properties.value(0).toBool());
        const auto can = properties.value(2).toMap();
        QVERIFY(can.value(u"can_edit"_s).toBool());
        QVERIFY(can.value(u"can_delete_all"_s).toBool());
        QVERIFY(can.value(u"reactions"_s).toList().contains(u"👍"_s));

        api->editMessage(mia, id, u"Hallo Welt"_s);
        QTRY_COMPARE(model.index(0).data(MessageModel::BodyRole).toString(), u"Hallo Welt"_s);
        QTRY_VERIFY(model.index(0).data(MessageModel::EditedRole).toBool());
        api->react(mia, id, u"👍"_s);
        QTRY_COMPARE(model.index(0).data(MessageModel::ReactionsRole).toList().size(), 1);
        QVERIFY(model.index(0).data(MessageModel::ReactionsRole).toList().first().toMap().value(u"mine"_s).toBool());
        api->deleteMessages(mia, {id}, true);
        QTRY_VERIFY(model.indexOfId(id) < 0);
    }

    void failedMessage()
    {
        MessageModel model;
        model.setThread(mia);
        QTRY_VERIFY(model.rowCount() > 0 && !model.loading());
        api->sendMessage(mia, u"fehler"_s);
        QTRY_COMPARE(model.index(0).data(MessageModel::BodyRole).toString(), u"fehler"_s);
        QTRY_COMPARE(model.index(0).data(MessageModel::StatusRole).toString(), u"failed"_s);
        QVERIFY(!model.index(0).data(MessageModel::ErrorRole).toString().isEmpty());
        api->deleteMessages(mia, {model.index(0).data(MessageModel::IdRole)}, false);
        QTRY_VERIFY(model.index(0).data(MessageModel::BodyRole).toString() != u"fehler");
    }

    void forward()
    {
        MessageModel from, to;
        from.setThread(mia);
        to.setThread(family);
        QTRY_VERIFY(from.rowCount() > 0 && to.rowCount() > 0);
        const int row = rowWhere(from, [](const QModelIndex &i) { return i.data(MessageModel::BodyRole).toString().startsWith(u"Perfekt"); });
        QVERIFY(row >= 0);
        api->forwardMessages(mia, {from.index(row).data(MessageModel::IdRole)}, family);
        QTRY_VERIFY(to.index(0).data(MessageModel::BodyRole).toString().startsWith(u"Perfekt"));
        QCOMPARE(to.index(0).data(MessageModel::ForwardedFromRole).toString(), u"Mia Sommer"_s);
    }

    void vote()
    {
        MessageModel model;
        model.setThread(hike);
        const auto isPoll = [](const QModelIndex &i) { return i.data(MessageModel::KindRole).toString() == u"poll"; };
        QTRY_VERIFY(rowWhere(model, isPoll) >= 0);
        const auto options = [&] { return model.index(rowWhere(model, isPoll)).data(MessageModel::PollRole).toMap().value(u"options"_s).toList(); };
        QCOMPARE(options().size(), 3);
        QVERIFY(!options().at(1).toMap().value(u"mine"_s).toBool());
        api->votePoll(hike, model.index(rowWhere(model, isPoll)).data(MessageModel::IdRole).toLongLong(), {1});
        QTRY_VERIFY(options().at(1).toMap().value(u"mine"_s).toBool());
        QCOMPARE(options().at(1).toMap().value(u"votes"_s).toInt(), 4);
    }

    void download()
    {
        MessageModel model;
        model.setThread(threadByTitle(u"Lena"_s));
        const auto isVoice = [](const QModelIndex &i) {
            const auto a = i.data(MessageModel::AttachmentsRole).toList();
            return !a.isEmpty() && a.first().toMap().value(u"kind"_s).toString() == u"voice";
        };
        QTRY_VERIFY(rowWhere(model, isVoice) >= 0);
        const auto voice = [&] { return model.index(rowWhere(model, isVoice)).data(MessageModel::AttachmentsRole).toList().first().toMap(); };
        QVERIFY(voice().value(u"duration_ms"_s).toInt() > 0);
        api->downloadAttachment(model.thread(), voice().value(u"message_id"_s).toLongLong(), voice().value(u"index"_s).toInt());
        QTRY_COMPARE_WITH_TIMEOUT(voice().value(u"state"_s).toString(), u"ready"_s, 15000);
        QVERIFY(!voice().value(u"file"_s).toString().isEmpty());
    }

    void markReadUpdatesUnread()
    {
        const int before = api->unreadTotal();
        MessageModel model;
        model.setThread(hike);
        QTRY_VERIFY(model.rowCount() > 0);
        model.markRead();
        QTRY_VERIFY(api->unreadTotal() < before);
        QTRY_COMPARE(api->thread(hike).value(u"unread_mentions"_s).toInt(), 0);
    }

    void incomingMovesChat()
    {
        ThreadListModel model;
        const QString robert = threadByTitle(u"Robert"_s);
        // Chats are ordered by the second of their last message; an earlier test wrote just now.
        QTest::qWait(1100);
        session->incoming(robert, u"Bist du da?"_s);
        // Below the pinned one.
        QTRY_COMPARE(model.indexOf(robert), 1);
        QTRY_COMPARE(model.index(1).data(ThreadListModel::LastSnippetRole).toString(), u"Bist du da?"_s);
        QTRY_COMPARE(model.index(1).data(ThreadListModel::UnreadRole).toInt(), 1);
    }

    void typing()
    {
        session->typing(mia);
        QTRY_COMPARE(api->typingNames(mia), QStringList{u"Mia Sommer"_s});
    }

    // The search of the chat list: archived chats too, people without a chat among them, public chats, messages.
    void search()
    {
        ThreadListModel chats;
        chats.setFilterText(u"jonas"_s);
        QVERIFY(chats.indexOf(threadByTitle(u"Jonas"_s)) >= 0);
        QVERIFY(!chats.users().isEmpty());
        ContactModel people;
        people.setFilterText(u"jonas"_s);
        QCOMPARE(people.rowCount(), 1);
        people.setExcluded(chats.users());
        QCOMPARE(people.rowCount(), 0);

        MessageSearchModel hits;
        hits.setFilterText(u"parkplatz"_s);
        QTRY_VERIFY(!hits.searching() && hits.rowCount() > 5);
        QCOMPARE(hits.index(0).data(MessageSearchModel::ThreadIdRole).toString(), hike);
        QVERIFY(hits.index(0).data(MessageSearchModel::MessageIdRole).toLongLong() > 0);
        hits.setFilterText(u"community"_s);
        QTRY_VERIFY(!hits.threads().isEmpty());
        const auto found = hits.threads().first().toMap();
        QCOMPARE(found.value(u"title"_s).toString(), u"Tuxling Community"_s);
        QVERIFY(!found.value(u"joined"_s).toBool());
        hits.setFilterText({});
        QTRY_COMPARE(hits.rowCount(), 0);
    }

    void groupMembers()
    {
        GroupMemberModel model;
        model.setGroup(hike);
        QTRY_VERIFY(!model.loading() && model.rowCount() > 3);
        QCOMPARE(model.memberCount(), 32);
        QCOMPARE(model.description(), u"Jeden zweiten Sonntag raus."_s);
        QVERIFY(model.canGetMembers());
        bool owner = false;
        for (int i = 0; i < model.rowCount(); ++i)
            owner = owner || (model.index(i).data(GroupMemberModel::NameRole).toString() == u"Jonas Winter"
                              && model.index(i).data(GroupMemberModel::RoleRole).toString() == u"owner");
        QVERIFY(owner);
    }

    void links()
    {
        QVERIFY(api->isTelegramLink(u"https://t.me/tuxling_demo"_s));
        QVERIFY(!api->isTelegramLink(u"https://example.org/t.me"_s));
        const auto channel = resultOf([&] { return api->resolveLink(u"https://t.me/tuxling_demo"_s); });
        QCOMPARE(channel.value(2).toMap().value(u"thread"_s).toString(), news);
        const auto invitation = resultOf([&] { return api->resolveLink(u"https://t.me/+DemoEinladung"_s); });
        QCOMPARE(invitation.value(2).toMap().value(u"type"_s).toString(), u"join"_s);
        QCOMPARE(invitation.value(2).toMap().value(u"title"_s).toString(), u"Radtour Sommer"_s);
    }

    void profile()
    {
        QCOMPARE(api->profile().value(u"name"_s).toString(), u"Alex Berg"_s);
        QVERIFY(resultOf([&] { return api->setProfile({{u"bio"_s, u"Neu"_s}}); }).value(0).toBool());
        QTRY_COMPARE(api->profile().value(u"bio"_s).toString(), u"Neu"_s);
        QCOMPARE(api->profile().value(u"name"_s).toString(), u"Alex Berg"_s);
    }

    void startErrorsWithoutCodes()
    {
        api->setCoreState(u"databaseFailed"_s, u"wrong_key: file is not a database"_s);
        QVERIFY(!api->coreError().isEmpty());
        QVERIFY(!api->coreError().contains(u"wrong_key"));
        QCOMPARE(api->coreErrorDetail(), u"file is not a database"_s);
        api->setCoreState(u"startFailed"_s, u"storage_full"_s);
        QVERIFY(!api->coreError().contains(u"storage_full"));
        QCOMPARE(api->coreErrorDetail(), QString());
        for (const auto &error : {u"no_api_credentials"_s, u"tdlib_missing"_s}) {
            api->setCoreState(u"startFailed"_s, error);
            QVERIFY(!api->coreError().isEmpty() && !api->coreError().contains(error));
        }
        // Key errors come as sentences already.
        api->setCoreState(u"keyFailed"_s, u"The wallet did not answer."_s);
        QCOMPARE(api->coreError(), u"The wallet did not answer."_s);
        api->setCoreState(u"running"_s);
        QVERIFY(api->coreError().isEmpty());
    }

    void snippets()
    {
        QCOMPARE(api->formatSnippet({}, u"image"_s), u"📷 Photo"_s);
        QCOMPARE(api->formatSnippet({}, u"voice"_s), u"🎤 Voice message"_s);
        QCOMPARE(api->formatSnippet(u"and/or"_s, u"text"_s), u"and/or"_s);
        QCOMPARE(api->formatSnippet(u"Wann?"_s, u"poll"_s), u"📊 Wann?"_s);
    }

    // The phone book is off until the user turns it on; then its other entries are listed.
    void phoneBook()
    {
        ContactModel contacts;
        contacts.setProperty("includePhoneBook", true);
        QCOMPARE(contacts.phoneBookCount(), 0);
        session->settings()->setAddressBookEnabled(true);
        QTRY_VERIFY(session->addressBook()->size() > 5);
        QVERIFY(api->phoneBookActive());
        contacts.reload();
        QVERIFY(contacts.phoneBookCount() >= 5);
        QStringList numbers;
        for (int i = 0; i < contacts.contactCount(); ++i)
            numbers << contacts.index(i).data(ContactModel::NumberRole).toString();
        for (int i = contacts.contactCount(); i < contacts.rowCount(); ++i) {
            const auto idx = contacts.index(i);
            QCOMPARE(idx.data(ContactModel::KindRole).toString(), u"phonebook"_s);
            QVERIFY(idx.data(ContactModel::SectionRole).toString().startsWith(u"pb:"));
            QVERIFY(!numbers.contains(idx.data(ContactModel::NumberRole).toString()));
        }
        PhoneBookModel pb;
        pb.componentComplete();
        QVERIFY(pb.active());
        QVERIFY(pb.count() >= 5);
        session->settings()->setAddressBookEnabled(false);
        QVERIFY(!api->phoneBookActive());
    }

    // Last: another device logs this one out.
    void sessionEnded()
    {
        ThreadListModel threads;
        QVERIFY(threads.rowCount() > 0);
        session->endSession();
        QTRY_COMPARE(api->accountState(), u"unregistered"_s);
        QCOMPARE(api->accountReason(), u"session_ended"_s);
        QTRY_COMPARE(threads.rowCount(), 0);
        QTRY_COMPARE(api->unreadTotal(), 0);
    }
};

QTEST_MAIN(TestModels)
#include "tst_models.moc"

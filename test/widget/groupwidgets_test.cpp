/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "mock/mockgroupmessagesender.h"
#include "mock/mockgroupquery.h"
#include "src/chatlog/documentcache.h"
#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/friendlist.h"
#include "src/grouplist.h"
#include "src/ipc.h"
#include "src/model/chatroom/grouproom.h"
#include "src/model/friend.h"
#include "src/model/friendlist/friendlistmanager.h"
#include "src/model/group.h"
#include "src/model/groupinvite.h"
#include "src/model/groupmessagedispatcher.h"
#include "src/model/sessionchatlog.h"
#include "src/nexus.h"
#include "src/persistence/history.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/persistence/smileypack.h"
#include "src/video/camerasource.h"
#include "src/widget/contentdialog.h"
#include "src/widget/contentdialogmanager.h"
#include "src/widget/form/groupform.h"
#include "src/widget/form/groupinviteform.h"
#include "src/widget/form/groupinvitewidget.h"
#include "src/widget/friendwidget.h"
#include "src/widget/groupwidget.h"
#include "src/widget/style.h"
#include "src/widget/tool/chattextedit.h"
#include "src/widget/tool/messageboxmanager.h"
#include "src/widget/tool/removechatdialog.h"
#include "src/widget/widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

#include <limits>
#include <memory>
#include <tox/tox.h>

namespace {
/**
 * @brief Waits for a dialog or menu while the code under test is showing it.
 * @param test Stops waiting when this is gone.
 */
template <typename T, typename F>
void whenShown(QObject& test, F handle)
{
    auto* timer = new QTimer(&test);
    QObject::connect(timer, &QTimer::timeout, timer, [timer, handle] {
        for (QWidget* window : QApplication::topLevelWidgets()) {
            if (auto* found = qobject_cast<T*>(window); found != nullptr && found->isVisible()) {
                timer->stop();
                handle(*found);
                return;
            }
        }
    });
    timer->start(10);
}

QPushButton* findButton(const QWidget& parent, const QString& text)
{
    for (QPushButton* button : parent.findChildren<QPushButton*>()) {
        if (button->text() == text) {
            return button;
        }
    }
    return nullptr;
}
} // namespace

class TestGroupWidgets : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();

    void privateMessageStaysPrivate();
    void privateMessageBarFollowsName();
    void privateMessageBarHasIcon();
    void peerMenu_data();
    void peerMenu();
    void peerLimitStartsAtOne();
    void tooLongPassword();
    void clearingChatOfRemovedGroup();
    void invalidGroupId();
    void cancelledInviteStays();
    void declineInviteTwice();
    void removedWhileDragging();
    void removeGroupFromDialog();
    void removeRenamedGroupFromDialog();
    void autoAcceptedInviteAsksNothing();
    void removeGroupTwice();
    void removeGroupWithoutHistory();
    void wrongPasswordIsShown();
    void kickIsShown();
    void fullGroupIsShown();

private:
    /** A group with its form. We're in it, and Alice too. */
    struct Chat
    {
        Chat(TestGroupWidgets& test, const QString& name);
        QLabel* aliceLabel() const;

        // Another one in each chat, because the header with the names stays around
        // when a form is gone.
        ToxPk alice;
        MockGroupQuery query;
        MockGroupMessageSender sender;
        MessageProcessor::SharedParams params{1372};
        std::unique_ptr<Group> group;
        std::unique_ptr<GroupMessageDispatcher> dispatcher;
        std::unique_ptr<SessionChatLog> chatLog;
        std::unique_ptr<GroupForm> form;
    };

    /** qTox with a new profile. */
    struct MainWindow
    {
        explicit MainWindow(TestGroupWidgets& test, const QString& password = {});

        IPC ipc;
        Nexus nexus;
        Core* core = nullptr;
        Widget* widget = nullptr;
    };

    std::unique_ptr<QTemporaryDir> dir;
    MessageBoxManager messageBoxManager{nullptr};
    std::unique_ptr<Settings> settings;
    std::unique_ptr<Style> style;
    std::unique_ptr<SmileyPack> smileyPack;
    std::unique_ptr<DocumentCache> documentCache;
    std::unique_ptr<CameraSource> cameraSource;
    std::unique_ptr<Profile> profile;
    Core* core = nullptr;
    FriendList friendList;
    ConferenceList conferenceList;
    GroupList groupList;
    int chats = 0;
};

void TestGroupWidgets::init()
{
    dir = std::make_unique<QTemporaryDir>();
    QVERIFY(dir->isValid());
    settings = std::make_unique<Settings>(messageBoxManager, Paths::Portable::Portable);
    settings->getPaths().setPortablePath(dir->path());
    // Don't save while the profile is going away.
    settings->setSaveTimerInterval(std::numeric_limits<int>::max());
    style = std::make_unique<Style>();
    smileyPack = std::make_unique<SmileyPack>(*settings);
    documentCache = std::make_unique<DocumentCache>(*smileyPack, *settings);
    cameraSource = std::make_unique<CameraSource>(*settings);
    profile = Profile::createProfile("bob", {}, *settings, nullptr, *cameraSource, messageBoxManager);
    QVERIFY(profile != nullptr);
    core = &profile->getCore();
}

void TestGroupWidgets::cleanup()
{
    if (profile != nullptr) {
        profile->save();
        profile.reset();
    }
    cameraSource.reset();
    documentCache.reset();
    smileyPack.reset();
    style.reset();
    settings.reset();
    dir.reset();
}

TestGroupWidgets::Chat::Chat(TestGroupWidgets& test, const QString& name)
    : alice{QCryptographicHash::hash(QByteArray::number(++test.chats), QCryptographicHash::Sha256)}
{
    const int number = test.core->createGroup(name);
    group = std::make_unique<Group>(number, test.core->getGroupPersistentId(number), name, "Bob",
                                    query, *test.core, test.friendList);
    group->onPeerJoin(test.core->getGroupSelfPk(number), "Bob", GroupRole::Founder,
                      Status::Status::Online);
    group->onPeerJoin(alice, "Alice", GroupRole::User, Status::Status::Online);
    dispatcher = std::make_unique<GroupMessageDispatcher>(*group, MessageProcessor(params),
                                                          *test.core, sender, *test.settings);
    chatLog = std::make_unique<SessionChatLog>(*test.core, test.friendList, test.conferenceList,
                                               test.groupList);
    form = std::make_unique<GroupForm>(*test.core, group.get(), *chatLog, *dispatcher,
                                       *test.settings, *test.documentCache, *test.smileyPack,
                                       *test.style, test.messageBoxManager, test.friendList,
                                       test.conferenceList, test.groupList);
}

QLabel* TestGroupWidgets::Chat::aliceLabel() const
{
    for (QWidget* widget : QApplication::allWidgets()) {
        if (auto* label = qobject_cast<QLabel*>(widget);
            label != nullptr && label->toolTip() == alice.toString()) {
            return label;
        }
    }
    return nullptr;
}

/**
 * @brief Alice leaves while we're writing to her, and we press enter twice.
 */
void TestGroupWidgets::privateMessageStaysPrivate()
{
    const Chat chat{*this, "group"};
    QMetaObject::invokeMethod(chat.form.get(), "startPrivateMessage", Q_ARG(ToxPk, chat.alice));
    auto* input = chat.form->findChild<ChatTextEdit*>();
    QVERIFY(input != nullptr);
    input->setPlainText("secret");

    chat.group->onPeerExit(chat.alice);
    emit input->enterPressed();
    emit input->enterPressed();
    QCOMPARE(chat.sender.publicMessages, QStringList{});
    QCOMPARE(chat.sender.privateMessages, QStringList{});
    QCOMPARE(input->toPlainText(), QString("secret"));

    chat.group->onPeerJoin(chat.alice, "Alice", GroupRole::User, Status::Status::Online);
    emit input->enterPressed();
    QCOMPARE(chat.sender.publicMessages, QStringList{});
    QCOMPARE(chat.sender.privateMessages, QStringList{"secret"});
}

void TestGroupWidgets::privateMessageBarFollowsName()
{
    const Chat chat{*this, "group"};
    QMetaObject::invokeMethod(chat.form.get(), "startPrivateMessage", Q_ARG(ToxPk, chat.alice));
    const auto* bar = chat.form->findChild<QLabel*>("privateMessageLabel");
    QVERIFY(bar != nullptr);
    QCOMPARE(bar->text(), QString("Private message to Alice"));

    chat.group->onPeerNameChanged(chat.alice, "Mallory");
    QCOMPARE(bar->text(), QString("Private message to Mallory"));
}

void TestGroupWidgets::privateMessageBarHasIcon()
{
    QVERIFY(QFile::exists(":/img/close.svg"));
}

void TestGroupWidgets::peerMenu_data()
{
    QTest::addColumn<GroupRole>("ourRole");
    QTest::addColumn<GroupRole>("aliceRole");
    QTest::addColumn<QStringList>("offered");
    const QString promote = "promote to moderator";
    const QString demote = "demote to user";
    const QString kick = "kick from group";
    QTest::newRow("founder, user")
        << GroupRole::Founder << GroupRole::User << QStringList{promote, kick};
    QTest::newRow("founder, moderator")
        << GroupRole::Founder << GroupRole::Moderator << QStringList{demote, kick};
    QTest::newRow("moderator, user") << GroupRole::Moderator << GroupRole::User << QStringList{kick};
    QTest::newRow("moderator, moderator")
        << GroupRole::Moderator << GroupRole::Moderator << QStringList{};
    QTest::newRow("moderator, founder") << GroupRole::Moderator << GroupRole::Founder << QStringList{};
    QTest::newRow("user, user") << GroupRole::User << GroupRole::User << QStringList{};
}

/**
 * @brief We only offer what toxcore lets us do.
 */
void TestGroupWidgets::peerMenu()
{
    QFETCH(const GroupRole, ourRole);
    QFETCH(const GroupRole, aliceRole);
    QFETCH(const QStringList, offered);

    const Chat chat{*this, "group"};
    chat.group->onPeerJoin(core->getGroupSelfPk(chat.group->getId()), "Bob", ourRole,
                           Status::Status::Online);
    chat.group->onPeerJoin(chat.alice, "Alice", aliceRole, Status::Status::Online);
    QLabel* label = chat.aliceLabel();
    QVERIFY(label != nullptr);

    QObject test;
    bool shown = false;
    QStringList found;
    whenShown<QMenu>(test, [&shown, &found](QMenu& menu) {
        shown = true;
        static const QStringList moderation{"promote to moderator", "demote to user",
                                            "kick from group"};
        for (const QAction* action : menu.actions()) {
            if (moderation.contains(action->text())) {
                found.append(action->text());
            }
        }
        menu.close();
    });
    emit label->customContextMenuRequested({});
    QVERIFY(shown);
    QCOMPARE(found, offered);
}

void TestGroupWidgets::peerLimitStartsAtOne()
{
    const Chat chat{*this, "group"};
    QObject test;
    int minimum = 0;
    whenShown<QInputDialog>(test, [&minimum](QInputDialog& dialog) {
        minimum = dialog.intMinimum();
        dialog.reject();
    });
    QMetaObject::invokeMethod(chat.form.get(), "setPeerLimit");
    QCOMPARE(minimum, 1);
}

/**
 * @brief The founder shouldn't think that the group has a password when it hasn't.
 */
void TestGroupWidgets::tooLongPassword()
{
    const int number = core->createGroup("group");
    Group group(number, core->getGroupPersistentId(number), "group", "Bob", *core, *core, friendList);
    MockGroupMessageSender sender;
    MessageProcessor::SharedParams params{1372};
    GroupMessageDispatcher dispatcher(group, MessageProcessor(params), *core, sender, *settings);
    SessionChatLog chatLog(*core, friendList, conferenceList, groupList);
    GroupForm form(*core, &group, chatLog, dispatcher, *settings, *documentCache, *smileyPack,
                   *style, messageBoxManager, friendList, conferenceList, groupList);

    QObject test;
    bool warned = false;
    whenShown<QInputDialog>(test, [](QInputDialog& dialog) {
        dialog.setTextValue(QString(TOX_GROUP_MAX_PASSWORD_SIZE + 1, 'x'));
        dialog.accept();
    });
    whenShown<QMessageBox>(test, [&warned](QMessageBox& warning) {
        warned = true;
        warning.accept();
    });
    QMetaObject::invokeMethod(&form, "setPassword");
    QVERIFY(warned);
    QVERIFY(!core->getGroupHasPassword(number));
}

/**
 * @brief The group can go while we're asked whether to clear its chat.
 */
void TestGroupWidgets::clearingChatOfRemovedGroup()
{
    Chat chat{*this, "group"};
    const QPointer<GroupForm> form{chat.form.get()};
    QObject test;
    whenShown<QMessageBox>(test, [&chat](QMessageBox&) { chat.form.reset(); });
    form->clearChatArea();
    QVERIFY(form.isNull());
}

void TestGroupWidgets::invalidGroupId()
{
    GroupInviteForm form(*settings, *core);
    QPushButton* join = findButton(form, "Join group by ID");
    QVERIFY(join != nullptr);

    QObject test;
    bool warned = false;
    whenShown<QInputDialog>(test, [&test](QInputDialog& dialog) {
        // The right length without the g.
        dialog.setTextValue(QString(32, 'a') + 'g' + QString(32, 'a'));
        dialog.accept();
        whenShown<QInputDialog>(test, [](QInputDialog& password) { password.reject(); });
    });
    whenShown<QMessageBox>(test, [&warned](QMessageBox& warning) {
        warned = true;
        warning.accept();
    });
    join->click();
    QVERIFY(warned);
}

/**
 * @brief The main window asks for a password when we accept an invite. We can still
 * accept it later if we cancel that.
 */
void TestGroupWidgets::cancelledInviteStays()
{
    GroupInviteForm form(*settings, *core);
    const GroupInvite invite(0, QByteArray(64, 'x'), "group");
    form.addGroupInvite(invite);

    const QSignalSpy accepted(&form, &GroupInviteForm::groupInviteAccepted);
    findButton(form, "Join")->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(form.findChildren<GroupInviteWidget*>().size(), 1);

    form.removeGroupInvite(invite);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(form.findChildren<GroupInviteWidget*>().size(), 0);
}

void TestGroupWidgets::declineInviteTwice()
{
    GroupInviteForm form(*settings, *core);
    form.addGroupInvite(GroupInvite(0, QByteArray(64, 'x'), "group"));
    QPushButton* decline = findButton(form, "Decline");
    QVERIFY(decline != nullptr);
    decline->click();
    decline->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(form.findChildren<GroupInviteWidget*>().size(), 0);
}

/**
 * @brief Dragging has its own event loop, so the widget has to live until that's done.
 */
void TestGroupWidgets::removedWhileDragging()
{
    const Chat chat{*this, "group"};
    FriendListManager manager(0);
    const QPointer<GroupWidget> widget =
        new GroupWidget(std::make_shared<GroupRoom>(chat.group.get(), nullptr, *core, friendList),
                        false, *settings, *style, nullptr);
    manager.addFriendListItem(widget);
    manager.removeFriendListItem(widget);
    QVERIFY(!widget.isNull());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(widget.isNull());
}

void TestGroupWidgets::removeGroupFromDialog()
{
    const Chat stays{*this, "stays"};
    const Chat goes{*this, "goes"};
    ContentDialogManager manager(friendList);
    ContentDialog dialog(*core, *settings, *style, messageBoxManager, friendList, conferenceList,
                         groupList, *profile);
    manager.addContentDialog(dialog);
    for (const Chat* chat : {&stays, &goes}) {
        manager.addGroupToDialog(&dialog,
                                 std::make_shared<GroupRoom>(chat->group.get(), &manager, *core,
                                                             friendList),
                                 chat->form.get());
    }
    QCOMPARE(manager.getGroupDialog(goes.group->getPersistentId()), &dialog);

    dialog.removeGroup(goes.group->getPersistentId());
    QCOMPARE(manager.getGroupDialog(goes.group->getPersistentId()), nullptr);
    QCOMPARE(manager.getGroupDialog(stays.group->getPersistentId()), &dialog);

    // A second click can come after the group is gone.
    dialog.removeGroup(goes.group->getPersistentId());
    QCOMPARE(dialog.chatroomCount(), 1);
}

/**
 * @brief Groups are sorted by name, but not again when they're renamed.
 */
void TestGroupWidgets::removeRenamedGroupFromDialog()
{
    const Chat first{*this, "A"};
    const Chat second{*this, "B"};
    ContentDialog dialog(*core, *settings, *style, messageBoxManager, friendList, conferenceList,
                         groupList, *profile);
    GroupWidget* widget =
        dialog.addGroup(std::make_shared<GroupRoom>(first.group.get(), nullptr, *core, friendList),
                        first.form.get());
    GroupWidget* other =
        dialog.addGroup(std::make_shared<GroupRoom>(second.group.get(), nullptr, *core, friendList),
                        second.form.get());
    emit widget->chatroomWidgetClicked(widget);

    first.group->updateName("C");
    dialog.removeGroup(first.group->getPersistentId());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(dialog.chatroomCount(), 1);
    emit other->chatroomWidgetClicked(other);
}

TestGroupWidgets::MainWindow::MainWindow(TestGroupWidgets& test, const QString& password)
    : ipc{test.settings->getCurrentProfileId()}
    , nexus{*test.settings, test.messageBoxManager, *test.cameraSource, ipc}
{
    test.profile->save();
    test.profile.reset();
    nexus.bootstrapWithProfile(Profile::createProfile("carol", password, *test.settings, nullptr,
                                                      *test.cameraSource, test.messageBoxManager)
                                   .release());
    core = &nexus.getProfile()->getCore();
    // Core adds the friends it has when it starts, so wait for that before we add one.
    QMetaObject::invokeMethod(core, [] {}, Qt::BlockingQueuedConnection);
    for (QWidget* window : QApplication::topLevelWidgets()) {
        if (auto* found = qobject_cast<Widget*>(window)) {
            widget = found;
        }
    }
}

void TestGroupWidgets::autoAcceptedInviteAsksNothing()
{
    const MainWindow window{*this};
    QVERIFY(window.widget != nullptr);

    Tox* alice = tox_new(nullptr, nullptr);
    QVERIFY(alice != nullptr);
    QByteArray address(TOX_ADDRESS_SIZE, 0);
    tox_self_get_address(alice, reinterpret_cast<uint8_t*>(address.data()));
    tox_kill(alice);
    window.core->requestFriendship(ToxId(address), "hi");
    QTRY_COMPARE(window.widget->findChildren<FriendWidget*>().size(), 1);
    const Friend* f = window.widget->findChild<FriendWidget*>()->getFriend();
    settings->setAutoGroupInvite(f->getPublicKey(), true);

    QObject test;
    bool asked = false;
    whenShown<QInputDialog>(test, [&asked](QInputDialog& dialog) {
        asked = true;
        dialog.reject();
    });
    emit window.core->groupInviteReceived(GroupInvite(f->getId(), QByteArray(64, 'x'), "group"));
    QCoreApplication::processEvents();
    QVERIFY(!asked);
}

/**
 * @brief A second click can come after the group is gone.
 */
void TestGroupWidgets::removeGroupTwice()
{
    const MainWindow window{*this};
    QVERIFY(window.widget != nullptr);
    window.core->createGroup("group");
    auto* widget = window.widget->findChild<GroupWidget*>();
    QVERIFY(widget != nullptr);

    emit widget->removeGroup(GroupId(QByteArray(GroupId::size, 'x')));

    QCOMPARE(window.widget->findChildren<GroupWidget*>().size(), 1);
}

void TestGroupWidgets::removeGroupWithoutHistory()
{
    QFile database(dir->filePath("carol.db"));
    QVERIFY(database.open(QIODevice::WriteOnly));
    database.write(QByteArray(4096, 'x'));
    database.close();
    QObject test;
    whenShown<QMessageBox>(test, [](QMessageBox& error) { error.reject(); });
    MainWindow window{*this, "password"};
    QVERIFY(window.widget != nullptr);
    QVERIFY(window.nexus.getProfile()->getHistory() == nullptr);
    window.core->createGroup("group");
    auto* widget = window.widget->findChild<GroupWidget*>();
    QVERIFY(widget != nullptr);

    whenShown<RemoveChatDialog>(test, [](RemoveChatDialog& dialog) {
        dialog.findChild<QCheckBox*>("removeHistory")->setChecked(true);
        dialog.onAccepted();
    });
    emit widget->removeGroup(widget->getGroup()->getPersistentId());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

    QCOMPARE(window.widget->findChildren<GroupWidget*>().size(), 0);
}

void TestGroupWidgets::wrongPasswordIsShown()
{
    MainWindow window{*this};
    QVERIFY(window.widget != nullptr);
    const int number = window.core->createGroup("group");
    const GroupId groupId = window.core->getGroupPersistentId(number);
    History* history = window.nexus.getProfile()->getHistory();
    const size_t before = history->getNumMessagesForChat(groupId);

    emit window.core->groupPasswordRejected(number);

    QCOMPARE(history->getNumMessagesForChat(groupId), before + 1);
}

void TestGroupWidgets::kickIsShown()
{
    MainWindow window{*this};
    QVERIFY(window.widget != nullptr);
    const int number = window.core->createGroup("group");
    const GroupId groupId = window.core->getGroupPersistentId(number);
    History* history = window.nexus.getProfile()->getHistory();
    const size_t before = history->getNumMessagesForChat(groupId);

    emit window.core->groupKicked(number);

    QCOMPARE(history->getNumMessagesForChat(groupId), before + 1);
}

void TestGroupWidgets::fullGroupIsShown()
{
    MainWindow window{*this};
    QVERIFY(window.widget != nullptr);
    const int number = window.core->createGroup("group");
    const GroupId groupId = window.core->getGroupPersistentId(number);
    History* history = window.nexus.getProfile()->getHistory();
    const size_t before = history->getNumMessagesForChat(groupId);

    emit window.core->groupFull(number);

    QCOMPARE(history->getNumMessagesForChat(groupId), before + 1);
}

QTEST_MAIN(TestGroupWidgets)
#include "groupwidgets_test.moc"

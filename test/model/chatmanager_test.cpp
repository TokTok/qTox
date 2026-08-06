/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/model/chatmanager.h"

#include "src/conferencelist.h"
#include "src/core/core.h"
#include "src/friendlist.h"
#include "src/grouplist.h"
#include "src/model/group.h"
#include "src/model/ichatlog.h"
#include "src/persistence/profile.h"
#include "src/persistence/settings.h"
#include "src/video/camerasource.h"
#include "src/widget/tool/messageboxmanager.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <limits>
#include <memory>

/**
 * @brief Groups in a profile that isn't online.
 */
class TestChatManager : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void noSavedGroups();
    void joinedAfterLeaving();
    void wrongPasswordKeepsGroup();
    void privateGroupIsNotSaved();
    void createdGroupHasNoAlias();
    void loadedGroupHasAliasAndNickname();
    void loadedGroupHasRoleAndStatus();
    void historyAfterProfileRemoval();

private:
    std::unique_ptr<QTemporaryDir> dir;
    MessageBoxManager messageBoxManager{nullptr};
    std::unique_ptr<Settings> settings;
    std::unique_ptr<CameraSource> cameraSource;
    std::unique_ptr<Profile> profile;
    Core* core = nullptr;
    FriendList friendList;
    ConferenceList conferenceList;
    GroupList groupList;
    std::unique_ptr<ChatManager> chatManager;
};

void TestChatManager::init()
{
    dir = std::make_unique<QTemporaryDir>();
    QVERIFY(dir->isValid());
    settings = std::make_unique<Settings>(messageBoxManager, Paths::Portable::Portable);
    settings->getPaths().setPortablePath(dir->path());
    // Don't save while the profile is going away.
    settings->setSaveTimerInterval(std::numeric_limits<int>::max());
    cameraSource = std::make_unique<CameraSource>(*settings);
    profile =
        Profile::createProfile("alice", {}, *settings, nullptr, *cameraSource, messageBoxManager);
    QVERIFY(profile != nullptr);
    core = &profile->getCore();
    chatManager = std::make_unique<ChatManager>(*profile, *settings, friendList, conferenceList,
                                                groupList, nullptr);
    chatManager->connectToCore(*core);
}

void TestChatManager::cleanup()
{
    chatManager.reset();
    groupList.clear();
    profile->save();
    profile.reset();
    cameraSource.reset();
    settings.reset();
    dir.reset();
}

void TestChatManager::noSavedGroups()
{
    QCOMPARE(settings->getSavedGroups(), QStringList{});
}

/**
 * @brief Core tells us that we've joined from its own thread, so we may have left by then.
 */
void TestChatManager::joinedAfterLeaving()
{
    const int number = core->createGroup("group");
    const GroupId groupId = core->getGroupPersistentId(number);
    const std::unique_ptr<Group> group{groupList.findGroup(groupId)};
    QVERIFY(group != nullptr);
    chatManager->removeGroup(groupId);
    groupList.removeGroup(groupId);

    emit core->groupSelfJoined(number);

    QVERIFY(groupList.getAllGroups().isEmpty());
}

void TestChatManager::wrongPasswordKeepsGroup()
{
    const int number = core->createGroup("group");
    const GroupId groupId = core->getGroupPersistentId(number);
    settings->setGroupPassword(groupId.toString(), "wrong");

    emit core->groupPasswordRejected(number);

    QVERIFY(groupList.findGroup(groupId) != nullptr);
    QCOMPARE(core->getGroupPersistentId(number), groupId);
    QVERIFY(settings->getGroupPassword(groupId.toString()).isEmpty());
}

/**
 * @brief Saved groups are joined by their ID, which makes them public.
 */
void TestChatManager::privateGroupIsNotSaved()
{
    const int number = core->createGroup("group");
    const QString groupId = core->getGroupPersistentId(number).toString();
    QCOMPARE(settings->getSavedGroups(), QStringList{groupId});

    QVERIFY(core->setGroupPrivacyState(number, GroupPrivacyState::Private));
    QCOMPARE(settings->getSavedGroups(), QStringList{});

    QVERIFY(core->setGroupPrivacyState(number, GroupPrivacyState::Public));
    QCOMPARE(settings->getSavedGroups(), QStringList{groupId});
}

void TestChatManager::createdGroupHasNoAlias()
{
    const GroupId groupId = core->getGroupPersistentId(core->createGroup("group"));

    QCOMPARE(groupList.findGroup(groupId)->getDisplayedName(), QString("group"));
    QCOMPARE(settings->getGroupName(groupId.toString()), QString());
}

/**
 * @brief The alias and nickname aren't news, so they don't belong in the chat. Nobody
 * should see our profile name either.
 */
void TestChatManager::loadedGroupHasAliasAndNickname()
{
    // Toxcore has the group from the last time.
    int number = -1;
    {
        const QSignalBlocker notYet{core};
        number = core->createGroup("group");
    }
    const GroupId groupId = core->getGroupPersistentId(number);
    settings->setGroupName(groupId.toString(), "alias");
    settings->setGroupNickname(groupId.toString(), "nick");

    int changes = 0;
    connect(chatManager.get(), &ChatManager::groupAdded, this, [this, &changes](Group* group) {
        connect(group, &Group::titleChanged, this, [&changes] { ++changes; });
        connect(group, &Group::peerNameChanged, this, [&changes] { ++changes; });
    });
    emit core->groupJoined(number, groupId);
    QCOMPARE(groupList.findGroup(groupId)->getDisplayedName(), QString("alias"));
    QCOMPARE(core->getGroupSelfName(number), QString("nick"));

    core->setUsername("Alice");
    QCOMPARE(core->getGroupSelfName(number), QString("nick"));
    emit core->groupSelfJoined(number);
    QCOMPARE(core->getGroupSelfName(number), QString("nick"));
    QCOMPARE(changes, 0);
}

/**
 * @brief The chat shows our role and status as soon as it opens.
 */
void TestChatManager::loadedGroupHasRoleAndStatus()
{
    int number = -1;
    {
        const QSignalBlocker notYet{core};
        number = core->createGroup("group");
    }
    QVERIFY(core->setGroupSelfStatus(number, Status::Status::Away));

    GroupRole role = GroupRole::Unknown;
    Status::Status status = Status::Status::Online;
    connect(chatManager.get(), &ChatManager::groupAdded, this, [&role, &status](Group* group) {
        role = group->getPeerRole(group->getSelfPeerPk());
        status = group->getGroupStatus();
    });
    emit core->groupJoined(number, core->getGroupPersistentId(number));

    QCOMPARE(role, GroupRole::Founder);
    QCOMPARE(status, Status::Status::Away);
}

/**
 * @brief The chats are closed after the profile is removed, and write that we've left.
 */
void TestChatManager::historyAfterProfileRemoval()
{
    std::shared_ptr<IChatLog> chatLog;
    connect(chatManager.get(), &ChatManager::groupAdded, this,
            [&chatLog](Group* group, const std::shared_ptr<GroupRoom>& room,
                       const std::shared_ptr<GroupMessageDispatcher>& dispatcher,
                       std::shared_ptr<IChatLog> log) {
                std::ignore = group;
                std::ignore = room;
                std::ignore = dispatcher;
                chatLog = std::move(log);
            });
    core->createGroup("group");
    QVERIFY(chatLog != nullptr);

    QCOMPARE(profile->remove(), QStringList{});
    chatLog->addSystemMessage(
        {SystemMessageType::selfLeftConference, QDateTime::currentDateTime(), {}});
}

QTEST_MAIN(TestChatManager)
#include "chatmanager_test.moc"

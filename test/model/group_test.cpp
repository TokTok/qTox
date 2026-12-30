/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/model/group.h"

#include "mock/mockcoreidhandler.h"
#include "mock/mockgroupquery.h"
#include "src/core/icoregroupmessagesender.h"
#include "src/friendlist.h"
#include "src/grouplist.h"
#include "src/model/groupmessagedispatcher.h"
#include "src/persistence/iconferencesettings.h"
#include "util/interface.h"

#include <QList>
#include <QSignalSpy>
#include <QtTest/QtTest>

#include <tox/tox.h> // tox_max_message_length

namespace {
class RecordingGroupSender : public ICoreGroupMessageSender
{
public:
    void sendGroupAction(uint32_t groupNumber, const QString& message) override
    {
        std::ignore = groupNumber;
        std::ignore = message;
    }

    void sendGroupMessage(uint32_t groupNumber, const QString& message) override
    {
        std::ignore = groupNumber;
        std::ignore = message;
    }

    void sendGroupPrivateMessage(uint32_t groupNumber, const ToxPk& recipient,
                                 const QString& message) override
    {
        std::ignore = groupNumber;
        std::ignore = message;
        recipients.append(recipient);
    }

    void sendGroupPrivateAction(uint32_t groupNumber, const ToxPk& recipient, const QString& message) override
    {
        sendGroupPrivateMessage(groupNumber, recipient, message);
    }

    QList<ToxPk> recipients;
};

ToxPk peerKey(uint8_t first)
{
    uint8_t key[ToxPk::size] = {first};
    return ToxPk(key);
}
} // namespace

class NoBlocking : public QObject, public IConferenceSettings
{
    Q_OBJECT

public:
    QStringList getBlockList() const override
    {
        return {};
    }
    void setBlockList(const QStringList& blist) override
    {
        std::ignore = blist;
    }
    SIGNAL_IMPL(NoBlocking, blockListChanged, const QStringList& blist)

    bool getShowConferenceJoinLeaveMessages() const override
    {
        return false;
    }
    void setShowConferenceJoinLeaveMessages(bool newValue) override
    {
        std::ignore = newValue;
    }
    SIGNAL_IMPL(NoBlocking, showConferenceJoinLeaveMessagesChanged, bool show)
};

class TestGroup : public QObject
{
    Q_OBJECT

private slots:
    void privateMessageGoesToTheMembersKey();
    void groupWithoutNicknameFollowsProfileName();
    void groupNicknameStaysOnRename();
    void groupNicknameStaysOnReconnect();
    void learningTheNameIsNoRename();
    void clearedGroupListHasNoGroups();
    void roleAndStatusChangeOnReconnect();
};

/**
 * @brief Toxcore gives a new peer the lowest free peer number, so a number
 * qTox remembered can be someone else's by the time a message goes. Members
 * are known by key outside Core, and Core finds their number when it sends.
 */
void TestGroup::privateMessageGoesToTheMembersKey()
{
    const ToxPk alice = peerKey(1);
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    NoBlocking settings;
    RecordingGroupSender sender;
    Group group(0, GroupId{}, QStringLiteral("group"), QStringLiteral("self"), query, idHandler,
                friendList);
    MessageProcessor::SharedParams params(tox_max_message_length());
    GroupMessageDispatcher dispatcher(group, MessageProcessor(params), idHandler, sender, settings);

    group.onPeerJoin(alice, QStringLiteral("Alice"), GroupRole::User, Status::Status::Online);
    dispatcher.sendPrivateMessage(alice, false, QStringLiteral("psst"));

    QCOMPARE(sender.recipients, QList<ToxPk>{alice});
}

/**
 * @brief Toxcore keeps our name per group, so renaming the profile has to set
 * it in every group that uses the profile name.
 */
void TestGroup::groupWithoutNicknameFollowsProfileName()
{
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    Group group(0, GroupId{}, QStringLiteral("group"), QStringLiteral("self"), query, idHandler,
                friendList);

    idHandler.username = QStringLiteral("renamed");
    group.followProfileName();

    QCOMPARE(query.selfName, QStringLiteral("renamed"));
}

void TestGroup::groupNicknameStaysOnRename()
{
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    Group group(0, GroupId{}, QStringLiteral("group"), QStringLiteral("self"), query, idHandler,
                friendList);
    QVERIFY(group.setGroupNickname(QStringLiteral("nick")));

    idHandler.username = QStringLiteral("renamed");
    group.followProfileName();

    QCOMPARE(query.selfName, QStringLiteral("nick"));
}

void TestGroup::groupNicknameStaysOnReconnect()
{
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    Group group(0, GroupId{}, QStringLiteral("group"), QStringLiteral("self"), query, idHandler,
                friendList);
    QVERIFY(group.setGroupNickname(QStringLiteral("nick")));

    const ToxPk self = query.getGroupSelfPk(0);
    group.onPeerJoin(self, QStringLiteral("nick"), GroupRole::User, Status::Status::Online);

    QCOMPARE(group.getDisplayedName(self), QStringLiteral("nick"));
}

/**
 * @brief A title change with an author is shown in the chat.
 */
void TestGroup::learningTheNameIsNoRename()
{
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    Group group(0, GroupId{}, QString(), QStringLiteral("self"), query, idHandler, friendList);

    const QSignalSpy changed(&group, &Group::titleChanged);
    group.updateName(QStringLiteral("group"));

    QCOMPARE(changed.count(), 1);
    QCOMPARE(changed[0][0].toString(), QString());
    QCOMPARE(changed[0][1].toString(), QStringLiteral("group"));
}

void TestGroup::clearedGroupListHasNoGroups()
{
    GroupList groupList;
    groupList.setToxGroupNum(0, 1, GroupId(QByteArray(GroupId::size, 'x')));
    groupList.clear();
    QVERIFY(groupList.id2Key(1).isEmpty());
}

void TestGroup::roleAndStatusChangeOnReconnect()
{
    MockGroupQuery query;
    MockCoreIdHandler idHandler;
    FriendList friendList;
    Group group(0, GroupId(), "group", "name", query, idHandler, friendList);
    const ToxPk self = group.getSelfPeerPk();
    group.onPeerJoin(self, "name", GroupRole::User, Status::Status::Online);

    const QSignalSpy roles(&group, &Group::peerRolesChanged);
    const QSignalSpy statuses(&group, &Group::peerStatusChanged);
    group.onPeerJoin(self, "name", GroupRole::Founder, Status::Status::Away);

    QCOMPARE(roles.count(), 1);
    QCOMPARE(statuses.count(), 1);
    QCOMPARE(group.getPeerRole(self), GroupRole::Founder);
    QCOMPARE(group.getGroupStatus(), Status::Status::Away);
}

QTEST_GUILESS_MAIN(TestGroup)
#include "group_test.moc"

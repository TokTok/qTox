/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/core.h"

#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include "src/core/icoresettings.h"
#include "src/model/groupinvite.h"
#include "src/model/ibootstraplistgenerator.h"

#include <QElapsedTimer>
#include <QMutexLocker>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QtGlobal>
#include <QtTest/QtTest>

#include <algorithm>
#include <memory>

Q_DECLARE_METATYPE(QList<DhtServer>)
Q_DECLARE_METATYPE(ToxPk)
Q_DECLARE_METATYPE(uint32_t)
Q_DECLARE_METATYPE(Status::Status)
Q_DECLARE_METATYPE(GroupInvite)
Q_DECLARE_METATYPE(GroupRole)
Q_DECLARE_METATYPE(GroupPrivacyState)
Q_DECLARE_METATYPE(GroupId)

class TestCore : public QObject
{
    Q_OBJECT
public:
    TestCore()
    {
        qRegisterMetaType<ToxPk>("ToxPk");
        qRegisterMetaType<uint32_t>("uint32_t");
        qRegisterMetaType<Status::Status>("Status::Status");
        qRegisterMetaType<GroupInvite>("GroupInvite");
        qRegisterMetaType<GroupRole>("GroupRole");
        qRegisterMetaType<GroupId>("GroupId");
    }

private slots:
    void startup_with_invalid_socks5_proxy();
    void startup_with_invalid_http_proxy();
    void bootstrap();
    void make_friends();
    void change_name();
    void change_status_message();
    void change_status();
    void group_members_by_key();
    void unsynced_group_survives_restart();
    void group_without_user_name();
    void group_peer_limit_not_zero();
    void group_settings_are_saved();
    void group_members_are_saved();
    void join_again_with_other_password();
    void wrong_password_then_right_data();
    void wrong_password_then_right();
    void password_rejected_while_connected();
    void unsynced_private_group_stays_private();
    void rejoin_after_kick();
    void kicked_member_is_told();
    void full_group_is_reported();
    void kicked_member_stays_out_after_restart();
    void join_again_after_kicking_last_member();
    void private_invite_to_slow_friend();
    void join_by_id_before_founder_is_online();

private:
    /* Test Variables */
    MockSettings settings;
    ToxCorePtr alice;
    ToxCorePtr bob;
    MockBootstrapListGenerator alicesNodes{};
    MockBootstrapListGenerator bobsNodes{};
};

namespace {
const int bootstrap_timeout = 20000;
const int connected_message_wait = 5000;
const int group_join_wait = 30000;
// Long enough to see that someone doesn't come back.
const int group_rejoin_wait = 5000;
// Toxcore used to give up on joining after 12 seconds.
const int group_slow_join = 13000;
// It still does for an invite that isn't answered by then.
const int group_slow_invite = 11000;

void bootstrapToxes(Core& alice, MockBootstrapListGenerator& alicesNodes, Core& bob,
                    MockBootstrapListGenerator& bobsNodes)
{
    alicesNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(bob));
    bobsNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(alice));

    const QSignalSpy spyAlice(&alice, &Core::connected);
    const QSignalSpy spyBob(&bob, &Core::connected);

    alice.start();
    bob.start();

    QTRY_VERIFY_WITH_TIMEOUT(spyAlice.count() == 1 && spyBob.count() == 1, bootstrap_timeout);
}

/**
 * @brief Invites the first friend to a group.
 * @return The invite they got, or one that can't be accepted if they didn't get any.
 */
GroupInvite inviteFriend(Core& from, const Core& to, int groupNumber)
{
    const QSignalSpy invited(&to, &Core::groupInviteReceived);
    // They may have just lost their connection, e.g. to another client with the same key.
    QElapsedTimer timer;
    timer.start();
    while (invited.isEmpty() && !timer.hasExpired(group_join_wait)) {
        from.groupInviteFriend(from.getFriendList().first(), groupNumber);
        std::ignore =
            QTest::qWaitFor([&invited] { return !invited.isEmpty(); }, connected_message_wait);
    }
    return invited.isEmpty() ? GroupInvite{} : qvariant_cast<GroupInvite>(invited[0][0]);
}

/**
 * @brief Whether a spy saw its signal for the group.
 */
bool sawGroup(const QSignalSpy& spy, uint32_t groupNumber)
{
    return std::any_of(spy.begin(), spy.end(), [groupNumber](const QList<QVariant>& args) {
        return args[0].toUInt() == groupNumber;
    });
}
} // namespace

void TestCore::startup_with_invalid_socks5_proxy()
{
    settings.setProxyAddr("Test::haha:::nope");
    settings.setProxyPort(9985);
    settings.setProxyType(MockSettings::ProxyType::ptSOCKS5);

    auto [core, err] = Core::makeToxCore({}, settings, alicesNodes);

    QVERIFY(!core);
    QCOMPARE(err, Core::ToxCoreErrors::BAD_PROXY);
}

void TestCore::startup_with_invalid_http_proxy()
{
    settings.setProxyAddr("Test::haha:::nope");
    settings.setProxyPort(9985);
    settings.setProxyType(MockSettings::ProxyType::ptHTTP);

    auto [core, err] = Core::makeToxCore({}, settings, alicesNodes);

    QVERIFY(!core);
    QCOMPARE(err, Core::ToxCoreErrors::BAD_PROXY);
}

void TestCore::bootstrap()
{
    // No proxy
    settings.setProxyAddr("");
    settings.setProxyPort(0);
    settings.setProxyType(MockSettings::ProxyType::ptNone);

    auto [aliceCore, aliceErr] = Core::makeToxCore({}, settings, alicesNodes);
    auto [bobCore, bobErr] = Core::makeToxCore({}, settings, bobsNodes);
    QVERIFY(aliceCore != nullptr);
    QVERIFY(bobCore != nullptr);

    alice = std::move(aliceCore);
    bob = std::move(bobCore);

    bootstrapToxes(*alice, alicesNodes, *bob, bobsNodes);
}

void TestCore::make_friends()
{
    // Make a friend request from alice to bob
    const QLatin1String friendMsg{"Test Invite Message"};

    QSignalSpy spyBobFriendMsg(bob.get(), &Core::friendRequestReceived);
    QSignalSpy spyAliceFriendMsg(alice.get(), &Core::requestSent);
    alice->requestFriendship(bob->getSelfId(), friendMsg);

    // Wait for friend message to be received
    QTRY_VERIFY_WITH_TIMEOUT(spyBobFriendMsg.count() == 1 && spyAliceFriendMsg.count() == 1,
                             connected_message_wait);

    // Check for expected signal content
    QVERIFY(qvariant_cast<ToxPk>(spyBobFriendMsg[0][0]) == alice->getSelfPublicKey());
    QVERIFY(spyBobFriendMsg[0][1].toString() == friendMsg);

    QVERIFY(qvariant_cast<ToxPk>(spyAliceFriendMsg[0][0]) == bob->getSelfPublicKey());
    QVERIFY(spyAliceFriendMsg[0][1].toString() == friendMsg);

    // Let Bob accept the friend request from Alice
    bob->acceptFriendRequest(alice->getSelfPublicKey());

    // Wait until both see each other
    QSignalSpy spyAliceFriendOnline(alice.get(), &Core::friendStatusChanged);
    QSignalSpy spyBobFriendOnline(bob.get(), &Core::friendStatusChanged);

    QTRY_VERIFY_WITH_TIMEOUT(spyAliceFriendOnline.count() >= 1 && spyBobFriendOnline.count() >= 1,
                             connected_message_wait);

    // Check for expected signal content
    QVERIFY(spyAliceFriendOnline[0][0].toInt() == static_cast<int>(Status::Status::Online));
    QVERIFY(spyBobFriendOnline[0][0].toInt() == static_cast<int>(Status::Status::Online));
}

void TestCore::change_name()
{
    // Change the name of Alice to "Alice"
    const QLatin1String aliceName{"Alice"};

    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceUsernameChanged(alice.get(), &Core::usernameSet);
    QSignalSpy bobUsernameChangeReceived(bob.get(), &Core::friendUsernameChanged);

    alice->setUsername(aliceName);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, bootstrap_timeout);
    QTRY_VERIFY_WITH_TIMEOUT(aliceUsernameChanged.count() == 1
                                 && aliceUsernameChanged[0][0].toString() == aliceName,
                             bootstrap_timeout);

    QTRY_VERIFY_WITH_TIMEOUT(bobUsernameChangeReceived.count() == 1
                                 && bobUsernameChangeReceived[0][1].toString() == aliceName,
                             bootstrap_timeout);

    // Setting the username again to the same value should NOT trigger any signals
    alice->setUsername(aliceName);

    // Need to sleep here, because we're testing that these don't increase based on
    // Alice re-setting her username, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(aliceSaveRequest.count() == 1);
    QVERIFY(aliceUsernameChanged.count() == 1);
    QVERIFY(bobUsernameChangeReceived.count() == 1);
}

void TestCore::change_status_message()
{
    // Change the status message of Alice
    const QLatin1String aliceStatusMsg{"Testing a lot"};

    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceStatusMsgChanged(alice.get(), &Core::statusMessageSet);
    QSignalSpy bobStatusMsgChangeReceived(bob.get(), &Core::friendStatusMessageChanged);

    alice->setStatusMessage(aliceStatusMsg);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusMsgChanged.count() == 1
                                 && aliceStatusMsgChanged[0][0].toString() == aliceStatusMsg,
                             connected_message_wait);

    QTRY_VERIFY_WITH_TIMEOUT(bobStatusMsgChangeReceived.count() == 1
                                 && bobStatusMsgChangeReceived[0][1].toString() == aliceStatusMsg,
                             connected_message_wait);

    // Setting the status message again to the same value should NOT trigger any signals
    alice->setStatusMessage(aliceStatusMsg);

    // Need to sleep here, because we're testing that these don't increase based on
    // Alice re-setting her status message, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(aliceSaveRequest.count() == 1);
    QVERIFY(aliceStatusMsgChanged.count() == 1);
    QVERIFY(bobStatusMsgChangeReceived.count() == 1);
}

void TestCore::change_status()
{
    const QSignalSpy aliceSaveRequest(alice.get(), &Core::saveRequest);
    QSignalSpy aliceStatusChanged(alice.get(), &Core::statusSet);
    QSignalSpy bobStatusChangeReceived(bob.get(), &Core::friendStatusChanged);

    alice->setStatus(Status::Status::Away);

    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 1, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusChanged.count() == 1
                                 && qvariant_cast<Status::Status>(aliceStatusChanged[0][0])
                                        == Status::Status::Away,
                             connected_message_wait);

    QTRY_VERIFY_WITH_TIMEOUT(bobStatusChangeReceived.count() == 1
                                 && qvariant_cast<Status::Status>(bobStatusChangeReceived[0][1])
                                        == Status::Status::Away,
                             connected_message_wait);

    // Setting the status message again to the same value again triggers all signals
    alice->setStatus(Status::Status::Away);

    // TODO(sudden6): Emitting these again odd and should probably be changed, lets codify it for now though
    QTRY_VERIFY_WITH_TIMEOUT(aliceSaveRequest.count() == 2, connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(aliceStatusChanged.count() == 2
                                 && qvariant_cast<Status::Status>(aliceStatusChanged[1][0])
                                        == Status::Status::Away,
                             connected_message_wait);

    // Need to sleep here, because we're testing that we don't get a new signal for the re-set but
    // unchanged status, so QTRY_VERIFY_WITH_TIMEOUT would return immediately.
    QTest::qSleep(connected_message_wait);
    QVERIFY(bobStatusChangeReceived.count() == 1);
}


/**
 * @brief Members reach the GUI by their key in the group, never by toxcore's
 * peer number: toxcore gives a new peer the lowest free number, so a number
 * can be someone else's by the time the GUI handles it.
 */
void TestCore::group_members_by_key()
{
    // Toxcore takes no group nickname that's empty.
    bob->setUsername(QStringLiteral("Bob"));

    QSignalSpy bobInvited(bob.get(), &Core::groupInviteReceived);
    QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    QSignalSpy bobMetAlice(bob.get(), &Core::groupPeerJoined);
    QSignalSpy alicePrivate(alice.get(), &Core::groupPrivateMessageReceived);

    const int aliceGroup = alice->createGroup(QStringLiteral("Lab"));
    QVERIFY(aliceGroup >= 0);
    alice->groupInviteFriend(alice->getFriendList().first(), aliceGroup);
    QTRY_VERIFY_WITH_TIMEOUT(bobInvited.count() == 1, connected_message_wait);

    const uint32_t bobGroup = bob->joinGroup(qvariant_cast<GroupInvite>(bobInvited[0][0]));
    QVERIFY(bobGroup != std::numeric_limits<uint32_t>::max());
    const ToxPk bobInGroup = bob->getGroupSelfPk(static_cast<int>(bobGroup));
    const ToxPk aliceInGroup = alice->getGroupSelfPk(aliceGroup);

    QTRY_VERIFY_WITH_TIMEOUT(aliceMetBob.count() >= 1 && bobMetAlice.count() >= 1, group_join_wait);
    QCOMPARE(qvariant_cast<ToxPk>(aliceMetBob[0][1]), bobInGroup);
    QCOMPARE(qvariant_cast<ToxPk>(bobMetAlice[0][1]), aliceInGroup);

    bob->sendGroupPrivateMessage(bobGroup, aliceInGroup, QStringLiteral("psst"));
    QTRY_VERIFY_WITH_TIMEOUT(alicePrivate.count() == 1, connected_message_wait);
    QCOMPARE(qvariant_cast<ToxPk>(alicePrivate[0][1]), bobInGroup);
    QCOMPARE(alicePrivate[0][2].toString(), QStringLiteral("psst"));

    // A kicked member stays out.
    QSignalSpy bobLostAlice(bob.get(), &Core::groupPeerExited);
    QSignalSpy aliceMetBobAgain(alice.get(), &Core::groupPeerJoined);
    QVERIFY(alice->kickGroupPeer(aliceGroup, bobInGroup));
    QTRY_VERIFY_WITH_TIMEOUT(bobLostAlice.count() == 1, connected_message_wait);
    QTest::qWait(group_rejoin_wait);
    QCOMPARE(aliceMetBobAgain.count(), 0);
}

void TestCore::group_without_user_name()
{
    // Toxcore takes no group nickname that's empty.
    MockSettings davesSettings;
    MockBootstrapListGenerator davesNodes{};
    auto [dave, err] = Core::makeToxCore({}, davesSettings, davesNodes);
    QVERIFY(dave != nullptr);
    QVERIFY(dave->getUsername().isEmpty());
    QVERIFY(dave->createGroup(QStringLiteral("Lab")) >= 0);
}

void TestCore::unsynced_group_survives_restart()
{
    // Toxcore doesn't save a group before its first sync, so our own list
    // brings it back.
    const GroupId groupId = alice->getGroupPersistentId(
        static_cast<uint32_t>(alice->createGroup(QStringLiteral("Quiet"))));
    MockSettings carolsSettings;
    MockBootstrapListGenerator carolsNodes{};
    QByteArray savedata;
    {
        auto [carol, err] = Core::makeToxCore({}, carolsSettings, carolsNodes);
        QVERIFY(carol != nullptr);
        carol->setUsername(QStringLiteral("Carol"));
        QVERIFY(carol->joinGroup(groupId) >= 0);
        savedata = carol->getToxSaveData();
    }
    carolsSettings.setSavedGroups({groupId.toString()});

    auto [carol, err] = Core::makeToxCore(savedata, carolsSettings, carolsNodes);
    QVERIFY(carol != nullptr);
    QSignalSpy carolJoined(carol.get(), &Core::groupJoined);
    carol->start();
    QTRY_VERIFY_WITH_TIMEOUT(carolJoined.count() == 1, connected_message_wait);
    QCOMPARE(qvariant_cast<GroupId>(carolJoined[0][1]), groupId);
}

void TestCore::group_peer_limit_not_zero()
{
    const int group = alice->createGroup(QStringLiteral("Small"));
    const auto quit = qScopeGuard([&] { alice->quitGroup(group); });

    QVERIFY(!alice->setGroupPeerLimit(group, 0));
    QVERIFY(alice->getGroupPeerLimit(group) > 0);
}

/**
 * @brief A crash shouldn't make a private group public again, or lose its password.
 */
void TestCore::group_settings_are_saved()
{
    const int group = alice->createGroup(QStringLiteral("Saved"));
    const auto quit = qScopeGuard([&] { alice->quitGroup(group); });

    const QSignalSpy saved(alice.get(), &Core::saveRequest);
    QVERIFY(alice->setGroupPrivacyState(group, GroupPrivacyState::Private));
    QCOMPARE(saved.count(), 1);
    QVERIFY(alice->setGroupPassword(group, "secret"));
    QCOMPARE(saved.count(), 2);
}

/**
 * @brief Without its members, toxcore can't get back into a private group after a crash.
 */
void TestCore::group_members_are_saved()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Saved"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    const GroupInvite invite = inviteFriend(*alice, *bob, alicesGroup);

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    const QSignalSpy joined(bob.get(), &Core::groupSelfJoined);
    const uint32_t bobsGroup = bob->joinGroup(invite);
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    const QSignalSpy bobSaved(bob.get(), &Core::saveRequest);
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(joined, bobsGroup) && sawGroup(aliceMetBob, alicesGroup),
                             group_join_wait);
    QVERIFY(!bobSaved.isEmpty());

    const QSignalSpy aliceSaved(alice.get(), &Core::saveRequest);
    const ToxPk member = bob->getGroupSelfPk(bobsGroup);
    QVERIFY(alice->setGroupPeerRole(alicesGroup, member, GroupRole::Moderator));
    QCOMPARE(aliceSaved.count(), 1);
    QVERIFY(alice->kickGroupPeer(alicesGroup, member));
    QCOMPARE(aliceSaved.count(), 2);
}

void TestCore::join_again_with_other_password()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Locked"));
    const auto quit = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    const GroupId groupId = alice->getGroupPersistentId(alicesGroup);

    MockSettings carolsSettings;
    MockBootstrapListGenerator carolsNodes{};
    auto [carol, err] = Core::makeToxCore({}, carolsSettings, carolsNodes);
    QVERIFY(carol != nullptr);
    const int group = carol->joinGroup(groupId, "old");
    QVERIFY(group >= 0);
    QCOMPARE(carol->joinGroup(groupId, "other"), group);

    Tox_Err_Group_State_Query error;
    QByteArray password(tox_group_get_password_size(carol->getTox(), group, &error), '\0');
    QCOMPARE(error, TOX_ERR_GROUP_STATE_QUERY_OK);
    QVERIFY(tox_group_get_password(carol->getTox(), group,
                                   reinterpret_cast<uint8_t*>(password.data()), &error));
    QCOMPARE(password, QByteArray("other"));
}

void TestCore::wrong_password_then_right_data()
{
    QTest::addColumn<GroupPrivacyState>("privacy");
    QTest::addColumn<bool>("byId");
    QTest::newRow("public group by ID") << GroupPrivacyState::Public << true;
    QTest::newRow("public group by invite") << GroupPrivacyState::Public << false;
    QTest::newRow("private group by ID") << GroupPrivacyState::Private << true;
    QTest::newRow("private group by invite") << GroupPrivacyState::Private << false;
}

void TestCore::wrong_password_then_right()
{
    QFETCH(const GroupPrivacyState, privacy);
    QFETCH(const bool, byId);

    const int alicesGroup = alice->createGroup(QStringLiteral("Locked"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    QVERIFY(alice->setGroupPassword(alicesGroup, "secret"));
    if (privacy == GroupPrivacyState::Private) {
        QVERIFY(alice->setGroupPrivacyState(alicesGroup, privacy));
    }
    const GroupInvite invite = inviteFriend(*alice, *bob, alicesGroup);

    const QSignalSpy rejected(bob.get(), &Core::groupPasswordRejected);
    const uint32_t bobsGroup = bob->joinGroup(invite, "guess");
    QVERIFY(bobsGroup != std::numeric_limits<uint32_t>::max());
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(rejected, bobsGroup), group_join_wait);

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    if (byId) {
        QCOMPARE(bob->joinGroup(alice->getGroupPersistentId(alicesGroup), "secret"),
                 static_cast<int>(bobsGroup));
    } else {
        QCOMPARE(bob->joinGroup(invite, "secret"), bobsGroup);
    }
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBob, alicesGroup), group_join_wait);
}

/**
 * @brief A member with a newer password can refuse us while others are still connected.
 */
void TestCore::password_rejected_while_connected()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Locked"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    const GroupId groupId = alice->getGroupPersistentId(alicesGroup);

    const QSignalSpy met(bob.get(), &Core::groupPeerJoined);
    const uint32_t bobsGroup = bob->joinGroup(inviteFriend(*alice, *bob, alicesGroup));
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(met, bobsGroup), group_join_wait);
    const QSignalSpy changed(bob.get(), &Core::groupPasswordChanged);
    QVERIFY(alice->setGroupPassword(alicesGroup, "new"));
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(changed, bobsGroup), connected_message_wait);

    {
        const QMutexLocker<QRecursiveMutex> locker{&bob->getCoreLoopLock()};
        Core::onGroupJoinFail(nullptr, bobsGroup, TOX_GROUP_JOIN_FAIL_INVALID_PASSWORD, bob.get());
    }
    const ToxPk alicesKey = alice->getGroupSelfPk(alicesGroup);
    QCOMPARE(bob->getGroupPeerRole(bobsGroup, alicesKey), GroupRole::Founder);

    // She leaves and joins again, so she isn't in the list twice.
    const QSignalSpy left(bob.get(), &Core::groupPeerExited);
    const QSignalSpy metAgain(bob.get(), &Core::groupPeerJoined);
    QCOMPARE(bob->joinGroup(groupId, "new"), static_cast<int>(bobsGroup));
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(left, bobsGroup), connected_message_wait);
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(metAgain, bobsGroup), group_join_wait);
}

/**
 * @brief Joining a private group by its ID makes it public.
 */
void TestCore::unsynced_private_group_stays_private()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Hidden"));
    const auto quit = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    QVERIFY(alice->setGroupPrivacyState(alicesGroup, GroupPrivacyState::Private));
    const GroupId groupId = alice->getGroupPersistentId(alicesGroup);
    const GroupInvite invite = inviteFriend(*alice, *bob, alicesGroup);

    QByteArray savedata;
    {
        // Bob restarts before Alice answers.
        const QMutexLocker<QRecursiveMutex> pauseAlice{&alice->getCoreLoopLock()};
        const uint32_t bobsGroup = bob->joinGroup(invite);
        QVERIFY(bobsGroup != std::numeric_limits<uint32_t>::max());
        savedata = bob->getToxSaveData();
        bob->quitGroup(bobsGroup);
    }

    MockSettings newSettings;
    newSettings.setSavedGroups({groupId.toString()});
    MockBootstrapListGenerator newNodes{};
    auto [newBob, err] = Core::makeToxCore(savedata, newSettings, newNodes);
    QVERIFY(newBob != nullptr);
    const QSignalSpy joined(newBob.get(), &Core::groupJoined);
    newBob->start();
    const auto find = [&joined, &groupId] {
        return std::find_if(joined.begin(), joined.end(), [&groupId](const QList<QVariant>& args) {
            return qvariant_cast<GroupId>(args[1]) == groupId;
        });
    };
    QTRY_VERIFY_WITH_TIMEOUT(find() != joined.end(), connected_message_wait);
    const int group = find()->at(0).toInt();
    QCOMPARE(newBob->getGroupPrivacyState(group), GroupPrivacyState::Private);
}

void TestCore::rejoin_after_kick()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Door"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    const uint32_t bobsGroup = bob->joinGroup(inviteFriend(*alice, *bob, alicesGroup));
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBob, alicesGroup), group_join_wait);

    const QSignalSpy bobLostAlice(bob.get(), &Core::groupPeerExited);
    QVERIFY(alice->kickGroupPeer(alicesGroup, bob->getGroupSelfPk(bobsGroup)));
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(bobLostAlice, bobsGroup), connected_message_wait);

    const QSignalSpy aliceMetBobAgain(alice.get(), &Core::groupPeerJoined);
    QVERIFY(bob->joinGroup(alice->getGroupPersistentId(alicesGroup)) >= 0);
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBobAgain, alicesGroup), group_join_wait);
}

void TestCore::kicked_member_is_told()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Door"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    const QSignalSpy bobMetAlice(bob.get(), &Core::groupPeerJoined);
    const uint32_t bobsGroup = bob->joinGroup(inviteFriend(*alice, *bob, alicesGroup));
    QVERIFY(bobsGroup != std::numeric_limits<uint32_t>::max());
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBob, alicesGroup) && sawGroup(bobMetAlice, bobsGroup),
                             group_join_wait);

    const QSignalSpy aliceKicked(alice.get(), &Core::groupKicked);
    const QSignalSpy bobKicked(bob.get(), &Core::groupKicked);
    QVERIFY(alice->kickGroupPeer(alicesGroup, bob->getGroupSelfPk(bobsGroup)));
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(bobKicked, bobsGroup), connected_message_wait);
    QVERIFY(aliceKicked.isEmpty());
}

void TestCore::full_group_is_reported()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Full"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    QVERIFY(alice->setGroupPeerLimit(alicesGroup, 1));

    const QSignalSpy full(bob.get(), &Core::groupFull);
    const uint32_t bobsGroup = bob->joinGroup(inviteFriend(*alice, *bob, alicesGroup));
    QVERIFY(bobsGroup != std::numeric_limits<uint32_t>::max());
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(full, bobsGroup), group_join_wait);
}

void TestCore::kicked_member_stays_out_after_restart()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Door"));
    const auto quit = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    const GroupId groupId = alice->getGroupPersistentId(alicesGroup);

    MockSettings carolsSettings;
    MockBootstrapListGenerator carolsNodes{};
    carolsNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(*alice));
    QByteArray savedata;
    {
        auto [carol, err] = Core::makeToxCore({}, carolsSettings, carolsNodes);
        QVERIFY(carol != nullptr);
        const QSignalSpy connected(carol.get(), &Core::connected);
        carol->start();
        QTRY_COMPARE_WITH_TIMEOUT(connected.count(), 1, bootstrap_timeout);

        const QSignalSpy aliceMetCarol(alice.get(), &Core::groupPeerJoined);
        const QSignalSpy carolMetAlice(carol.get(), &Core::groupPeerJoined);
        const int carolsGroup = carol->joinGroup(groupId);
        QVERIFY(carolsGroup >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetCarol, alicesGroup)
                                     && sawGroup(carolMetAlice, carolsGroup),
                                 group_join_wait);

        const QSignalSpy carolLostAlice(carol.get(), &Core::groupPeerExited);
        QVERIFY(alice->kickGroupPeer(alicesGroup, carol->getGroupSelfPk(carolsGroup)));
        QTRY_VERIFY_WITH_TIMEOUT(sawGroup(carolLostAlice, carolsGroup), connected_message_wait);
        savedata = carol->getToxSaveData();
    }

    auto [carol, err] = Core::makeToxCore(savedata, carolsSettings, carolsNodes);
    QVERIFY(carol != nullptr);
    const QSignalSpy connected(carol.get(), &Core::connected);
    const QSignalSpy aliceMetCarolAgain(alice.get(), &Core::groupPeerJoined);
    carol->start();
    QTRY_COMPARE_WITH_TIMEOUT(connected.count(), 1, bootstrap_timeout);
    QTest::qWait(group_rejoin_wait);
    QVERIFY(!sawGroup(aliceMetCarolAgain, alicesGroup));
}

/**
 * @brief Toxcore doesn't tell us that someone we kicked has left.
 */
void TestCore::join_again_after_kicking_last_member()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Door"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    const uint32_t bobsGroup = bob->joinGroup(inviteFriend(*alice, *bob, alicesGroup));
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBob, alicesGroup), group_join_wait);

    // Core only joins again when nobody else is in the group.
    const GroupId groupId = alice->getGroupPersistentId(alicesGroup);
    const QSignalSpy joined(alice.get(), &Core::groupJoined);
    QCOMPARE(alice->joinGroup(groupId), alicesGroup);
    QCOMPARE(joined.count(), 0);
    QVERIFY(alice->kickGroupPeer(alicesGroup, bob->getGroupSelfPk(bobsGroup)));
    QCOMPARE(alice->joinGroup(groupId), alicesGroup);
    QCOMPARE(joined.count(), 1);
}

void TestCore::private_invite_to_slow_friend()
{
    const int alicesGroup = alice->createGroup(QStringLiteral("Slow"));
    const auto aliceQuits = qScopeGuard([&] { alice->quitGroup(alicesGroup); });
    QVERIFY(alice->setGroupPrivacyState(alicesGroup, GroupPrivacyState::Private));
    const GroupInvite invite = inviteFriend(*alice, *bob, alicesGroup);

    const QSignalSpy aliceMetBob(alice.get(), &Core::groupPeerJoined);
    uint32_t bobsGroup = std::numeric_limits<uint32_t>::max();
    {
        const QMutexLocker<QRecursiveMutex> pauseAlice{&alice->getCoreLoopLock()};
        bobsGroup = bob->joinGroup(invite);
        QTest::qWait(group_slow_invite);
    }
    QVERIFY(bobsGroup != std::numeric_limits<uint32_t>::max());
    const auto bobQuits = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(aliceMetBob, alicesGroup), group_join_wait);
}

void TestCore::join_by_id_before_founder_is_online()
{
    MockSettings carolsSettings;
    MockBootstrapListGenerator carolsNodes{};
    carolsNodes.setBootstrapNodes(MockBootstrapListGenerator::makeListFromSelf(*alice));
    GroupId groupId;
    QByteArray savedata;
    {
        auto [carol, err] = Core::makeToxCore({}, carolsSettings, carolsNodes);
        QVERIFY(carol != nullptr);
        groupId = carol->getGroupPersistentId(carol->createGroup(QStringLiteral("Early")));
        savedata = carol->getToxSaveData();
    }

    const QSignalSpy bobMetCarol(bob.get(), &Core::groupPeerJoined);
    const int bobsGroup = bob->joinGroup(groupId);
    QVERIFY(bobsGroup >= 0);
    const auto quit = qScopeGuard([&] { bob->quitGroup(bobsGroup); });
    QTest::qWait(group_slow_join);

    auto [carol, err] = Core::makeToxCore(savedata, carolsSettings, carolsNodes);
    QVERIFY(carol != nullptr);
    carol->start();
    QTRY_VERIFY_WITH_TIMEOUT(sawGroup(bobMetCarol, bobsGroup), group_join_wait);
}

QTEST_GUILESS_MAIN(TestCore)
#include "core_test.moc"

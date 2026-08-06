/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include "ichatlog.h"

#include "src/model/imessagedispatcher.h"
#include "src/model/sessionchatlog.h"

#include <QMap>
#include <QMutex>
#include <QSet>

#include <memory>
#include <optional>

class Chat;
class ICoreIdHandler;
class Settings;
class FriendList;
class ConferenceList;
class GroupList;

class ChatHistory : public IChatLog
{
    Q_OBJECT
public:
    ChatHistory(Chat& chat_, History* history_, const ICoreIdHandler& coreIdHandler_,
                const Settings& settings_, IMessageDispatcher& messageDispatcher,
                FriendList& friendList, ConferenceList& conferenceList, GroupList& groupList);
    const ChatLogItem& at(ChatLogIdx idx) const override;
    SearchResult searchForward(SearchPos startIdx, const QString& phrase,
                               const ParameterSearch& parameter) const override;
    SearchResult searchBackward(SearchPos startIdx, const QString& phrase,
                                const ParameterSearch& parameter) const override;
    ChatLogIdx getFirstIdx() const override;
    ChatLogIdx getNextIdx() const override;
    std::vector<DateChatLogIdxPair> getDateIdxs(const QDate& startDate, size_t maxDates) const override;
    void addSystemMessage(const SystemMessage& message) override;

public slots:
    void onFileUpdated(const ToxPk& sender, const ToxFile& file);
    void onFileTransferRemotePausedUnpaused(const ToxPk& sender, const ToxFile& file, bool paused);
    void onFileTransferBrokenUnbroken(const ToxPk& sender, const ToxFile& file, bool broken);


private slots:
    void onMessageReceived(const ToxPk& sender, const Message& message);
    void onMessageSent(DispatchedMessageId id, const Message& message);
    void onMessageComplete(DispatchedMessageId id);
    void onMessageBroken(DispatchedMessageId id, BrokenMessageReason reason);

private:
    // What became of the messages we sent. The database thread has it too, since
    // it can insert a message after the chat is gone.
    class PendingMessages
    {
    public:
        explicit PendingMessages(History* history_);

        void inserted(DispatchedMessageId dispatchId, RowId historyId);
        void complete(DispatchedMessageId id);
        void broken(DispatchedMessageId id, BrokenMessageReason reason);
        std::optional<DispatchedMessageId> find(RowId historyId) const;

    private:
        History* history;
        mutable QMutex mutex;

        // If a message completes before it's inserted into history it will end up
        // in this set
        QSet<DispatchedMessageId> completedMessages;
        // If a message breaks before it's inserted into history it will end up
        // in this set
        QMap<DispatchedMessageId, BrokenMessageReason> brokenMessages;

        // If a message is inserted into history before it gets a completion
        // callback it will end up in this map
        QMap<DispatchedMessageId, RowId> dispatchedMessageRowIdMap;
    };

    void ensureIdxInSessionChatLog(ChatLogIdx idx) const;
    void loadHistoryIntoSessionChatLog(ChatLogIdx start) const;
    void dispatchUnsentMessages(IMessageDispatcher& messageDispatcher);
    bool canUseHistory() const;
    ChatLogIdx getInitialChatLogIdx() const;

    Chat& chat;
    History* history;
    const Settings& settings;
    const ICoreIdHandler& coreIdHandler;
    std::shared_ptr<PendingMessages> pendingMessages;
    mutable SessionChatLog sessionChatLog;
};

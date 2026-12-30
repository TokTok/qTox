/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#pragma once

#include "src/core/icoregroupmessagesender.h"

#include <QStringList>

/** Keeps what was sent to everyone in the group, and what was sent privately. */
class MockGroupMessageSender : public ICoreGroupMessageSender
{
public:
    MockGroupMessageSender() = default;
    ~MockGroupMessageSender() override;
    MockGroupMessageSender(const MockGroupMessageSender&) = default;
    MockGroupMessageSender& operator=(const MockGroupMessageSender&) = default;
    MockGroupMessageSender(MockGroupMessageSender&&) = default;
    MockGroupMessageSender& operator=(MockGroupMessageSender&&) = default;

    void sendGroupAction(uint32_t groupNumber, const QString& message) override
    {
        std::ignore = groupNumber;
        publicMessages.append(message);
    }

    void sendGroupMessage(uint32_t groupNumber, const QString& message) override
    {
        std::ignore = groupNumber;
        publicMessages.append(message);
    }

    void sendGroupPrivateMessage(uint32_t groupNumber, const ToxPk& recipient,
                                 const QString& message) override
    {
        std::ignore = groupNumber;
        std::ignore = recipient;
        privateMessages.append(message);
    }

    void sendGroupPrivateAction(uint32_t groupNumber, const ToxPk& recipient, const QString& message) override
    {
        std::ignore = groupNumber;
        std::ignore = recipient;
        privateMessages.append(message);
    }

    QStringList publicMessages;
    QStringList privateMessages;
};

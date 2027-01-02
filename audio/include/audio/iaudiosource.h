/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#pragma once

#include <QList>
#include <QObject>

/**
 * @fn void Audio::frameAvailable(const QList<int16_t> &pcm, uint8_t channels,
 * uint32_t sampling_rate);
 *
 * When there are input subscribers, we regularly emit captured audio frames with this signal.
 */

class IAudioSource : public QObject
{
    Q_OBJECT
public:
    ~IAudioSource() override = default;

    virtual explicit operator bool() const = 0;

signals:
    void frameAvailable(const QList<int16_t>& pcm, uint8_t channels, uint32_t sampling_rate);
    void volumeAvailable(qreal value);
    void invalidated();
};

/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2017-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "src/core/toxid.h"

#include <QString>
#include <QtTest/QtTest>

const QString corrupted =
    QStringLiteral("A369865720756105C324F27C20093F26BEEB2655F803977D5C2EB6B408B8E404AFC201CC15D2");
const QString testToxId =
    QStringLiteral("A369865720756105C324F27C20093F26BEEB2655F803977D5C2EB6B408B8E404AFC201CC15D1");
const QString newNoSpam =
    QStringLiteral("A369865720756105C324F27C20093F26BEEB2655F803977D5C2EB6B408B8E40476ECD68C1BBF");
const QString echoToxId =
    QStringLiteral("76518406F6A9F2217E8DC487CC783C25CC16A15EB36FF32E335A235342C48A39218F515C39A6");

class TestToxId : public QObject
{
    Q_OBJECT
private slots:
    void toStringTest();
    void equalTest();
    void notEqualTest();
    void clearTest();
    void copyTest();
    void validationTest();
    void publicKeyFromTest();
};

void TestToxId::toStringTest()
{
    const ToxId toxId(testToxId);
    QVERIFY(testToxId == toxId.toString());
}

void TestToxId::equalTest()
{
    const ToxId toxId1(testToxId);
    const ToxId toxId2(newNoSpam);
    QVERIFY(toxId1 == toxId2);
    QVERIFY(!(toxId1 != toxId2));
}

void TestToxId::notEqualTest()
{
    const ToxId toxId1(testToxId);
    const ToxId toxId2(echoToxId);
    QVERIFY(toxId1 != toxId2);
}

void TestToxId::clearTest()
{
    const ToxId empty;
    ToxId test(testToxId);
    QVERIFY(empty != test);
    test.clear();
    QVERIFY(empty == test);
}

void TestToxId::copyTest()
{
    const ToxId src(testToxId);
    const ToxId copy = src;
    QVERIFY(copy == src);
}

void TestToxId::validationTest()
{
    QVERIFY(ToxId(testToxId).isValid());
    QVERIFY(ToxId(newNoSpam).isValid());
    QVERIFY(!ToxId(corrupted).isValid());
}

void TestToxId::publicKeyFromTest()
{
    const ToxPk testPk = ToxId(testToxId).getPublicKey();
    QVERIFY(ToxId::publicKeyFrom(testToxId) == testPk);
    QVERIFY(ToxId::publicKeyFrom(testToxId.left(ToxPk::numHexChars)) == testPk);
    QVERIFY(!ToxId::publicKeyFrom(corrupted));
    QVERIFY(!ToxId::publicKeyFrom(testToxId.left(ToxPk::numHexChars + 6)));
    QVERIFY(!ToxId::publicKeyFrom(QString()));
}

QTEST_GUILESS_MAIN(TestToxId)
#include "toxid_test.moc"

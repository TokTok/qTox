/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2026 The TokTok team.
 */

#include "src/widget/form/addfriendform.h"

#include "mock/mockbootstraplistgenerator.h"
#include "mock/mockcoresettings.h"
#include "src/core/core.h"
#include "src/persistence/settings.h"
#include "src/widget/style.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/tool/imessageboxmanager.h"

#include <QApplication>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <memory>

namespace {
const QString ownToxId =
    QStringLiteral("A369865720756105C324F27C20093F26BEEB2655F803977D5C2EB6B408B8E404AFC201CC15D1");
const QString friendPk =
    QStringLiteral("76518406F6A9F2217E8DC487CC783C25CC16A15EB36FF32E335A235342C48A39");

class MockMessageBoxManager : public IMessageBoxManager
{
public:
    ~MockMessageBoxManager() override;
    void showInfo(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    void showWarning(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        warnings.append(msg);
    }
    void showError(const QString& title, const QString& msg) override
    {
        std::ignore = title;
        std::ignore = msg;
    }
    bool askQuestion(const QString& title, const QString& msg, bool defaultAns = false,
                     bool warning = true, bool yesno = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = warning;
        std::ignore = yesno;
        return defaultAns;
    }
    bool askQuestion(const QString& title, const QString& msg, const QString& button1,
                     const QString& button2, bool defaultAns = false, bool warning = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = button1;
        std::ignore = button2;
        std::ignore = warning;
        return defaultAns;
    }
    IMessageBoxManager::Answer askQuestion(const QString& title, const QString& msg,
                                           const QString& button1, const QString& button2,
                                           const QString& button3, bool defaultAns = false,
                                           bool warning = true) override
    {
        std::ignore = title;
        std::ignore = msg;
        std::ignore = button1;
        std::ignore = button2;
        std::ignore = button3;
        std::ignore = warning;
        return defaultAns ? IMessageBoxManager::Answer::Accepted : IMessageBoxManager::Answer::Rejected;
    }
    void confirmExecutableOpen(const QFileInfo& file) override
    {
        std::ignore = file;
    }

    QStringList warnings;
};

MockMessageBoxManager::~MockMessageBoxManager() = default;

QLineEdit* toxIdEdit()
{
    for (QWidget* widget : QApplication::allWidgets()) {
        auto* edit = qobject_cast<QLineEdit*>(widget);
        if (edit != nullptr && qobject_cast<CroppingLabel*>(edit->parentWidget()) == nullptr) {
            return edit;
        }
    }
    return nullptr;
}

QPushButton* button(const QString& text)
{
    for (QWidget* widget : QApplication::allWidgets()) {
        auto* pushButton = qobject_cast<QPushButton*>(widget);
        if (pushButton != nullptr && pushButton->text() == text) {
            return pushButton;
        }
    }
    return nullptr;
}
} // namespace

class TestAddFriendForm : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void addWithoutRequestAcceptsPendingRequest();
    void addWithoutRequestRefusesExistingFriend();
    void enterWithPublicKeySendsNoRequest();

private:
    std::unique_ptr<QTemporaryDir> tempHome;
    std::unique_ptr<MockMessageBoxManager> messageBoxManager;
    std::unique_ptr<Settings> settings;
    std::unique_ptr<Style> style;
    MockSettings coreSettings;
    MockBootstrapListGenerator nodes;
    ToxCorePtr core;
    std::unique_ptr<AddFriendForm> form;
    QList<ToxPk> added;
    int requested = 0;
};

void TestAddFriendForm::init()
{
    tempHome = std::make_unique<QTemporaryDir>();
    qputenv("HOME", tempHome->path().toUtf8());
    qputenv("XDG_CONFIG_HOME", tempHome->path().toUtf8());

    messageBoxManager = std::make_unique<MockMessageBoxManager>();
    settings = std::make_unique<Settings>(*messageBoxManager);
    style = std::make_unique<Style>();
    auto [core_, err] = Core::makeToxCore({}, coreSettings, nodes);
    QVERIFY(core_ != nullptr);
    core = std::move(core_);
    form = std::make_unique<AddFriendForm>(ToxId(ownToxId), *settings, *style, *messageBoxManager,
                                           *core);

    added.clear();
    requested = 0;
    connect(form.get(), &AddFriendForm::friendAddedWithoutRequest, this,
            [this](const ToxPk& pk) { added.append(pk); });
    connect(form.get(), &AddFriendForm::friendRequested, this, [this] { ++requested; });
}

void TestAddFriendForm::cleanup()
{
    form.reset();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    core.reset();
    style.reset();
    settings.reset();
    messageBoxManager.reset();
    tempHome.reset();
}

void TestAddFriendForm::addWithoutRequestAcceptsPendingRequest()
{
    form->addFriendRequest(friendPk, QStringLiteral("hi"));

    toxIdEdit()->setText(friendPk);
    emit button(QStringLiteral("Add friend without request"))->clicked();

    QCOMPARE(added, QList<ToxPk>{ToxPk(friendPk)});
    QCOMPARE(settings->getFriendRequestSize(), 0);
}

void TestAddFriendForm::addWithoutRequestRefusesExistingFriend()
{
    core->acceptFriendRequest(ToxPk(friendPk));

    toxIdEdit()->setText(friendPk);
    emit button(QStringLiteral("Add friend without request"))->clicked();

    QVERIFY(added.isEmpty());
    QCOMPARE(messageBoxManager->warnings, QStringList{QStringLiteral("Friend is already added")});
}

void TestAddFriendForm::enterWithPublicKeySendsNoRequest()
{
    QLineEdit* const edit = toxIdEdit();
    edit->setText(friendPk);
    emit edit->returnPressed();

    QCOMPARE(requested, 0);
    QCOMPARE(messageBoxManager->warnings.size(), 1);
}

QTEST_MAIN(TestAddFriendForm)
#include "addfriendform_test.moc"

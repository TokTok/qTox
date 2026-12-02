/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright © 2014-2019 by The qTox Project Contributors
 * Copyright © 2024-2026 The TokTok team.
 */

#include "addfriendform.h"

#include "src/core/core.h"
#include "src/nexus.h"
#include "src/persistence/settings.h"
#include "src/widget/contentlayout.h"
#include "src/widget/style.h"
#include "src/widget/tool/croppinglabel.h"
#include "src/widget/tool/imessageboxmanager.h"
#include "src/widget/translator.h"

#include <QApplication>
#include <QClipboard>
#include <QErrorMessage>
#include <QFileDialog>
#include <QFont>
#include <QMessageBox>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSignalMapper>
#include <QTabWidget>
#include <QWindow>

#include <optional>

namespace {
QString getToxId(const QString& id)
{
    const QString toxUriPrefix{"tox:"};
    QString strippedId = id.trimmed();
    if (strippedId.startsWith(toxUriPrefix)) {
        strippedId.remove(0, toxUriPrefix.length());
    }
    return strippedId;
}

bool checkIsValidId(const QString& id)
{
    return ToxId::isToxId(id);
}
} // namespace

/**
 * @var QString AddFriendForm::lastUsername
 * @brief Cached username so we can retranslate the invite message
 */

AddFriendForm::AddFriendForm(ToxId ownId_, Settings& settings_, Style& style_,
                             IMessageBoxManager& messageBoxManager_, Core& core_)
    : ownId{std::move(ownId_)}
    , settings{settings_}
    , style{style_}
    , messageBoxManager{messageBoxManager_}
    , core{core_}
{
    tabWidget = new QTabWidget();
    main = new QWidget(tabWidget);
    head = new QWidget();
    QFont bold;
    bold.setBold(true);
    headLabel.setFont(bold);
    toxIdLabel.setTextFormat(Qt::RichText);

    main->setLayout(&layout);
    layout.addWidget(&toxIdLabel);
    layout.addWidget(&toxId);
    layout.addWidget(&messageLabel);
    layout.addWidget(&message);
    layout.addWidget(&sendButton);
    layout.addWidget(&addWithoutRequestButton);
    tabWidget->addTab(main, QString());

    importContacts = new QWidget(tabWidget);
    importContacts->setLayout(&importContactsLayout);
    importFileLine.addWidget(&importFileLabel);
    importFileLine.addStretch();
    importFileLine.addWidget(&importFileButton);
    importContactsLayout.addLayout(&importFileLine);
    importContactsLayout.addWidget(&importMessageLabel);
    importContactsLayout.addWidget(&importMessage);
    importContactsLayout.addWidget(&importSendButton);
    tabWidget->addTab(importContacts, QString());

    auto* scrollArea = new QScrollArea(tabWidget);
    auto* requestWidget = new QWidget(tabWidget);
    scrollArea->setWidget(requestWidget);
    scrollArea->setWidgetResizable(true);
    requestsLayout = new QVBoxLayout(requestWidget);
    requestsLayout->addStretch(1);
    tabWidget->addTab(scrollArea, QString());

    head->setLayout(&headLayout);
    headLayout.addWidget(&headLabel);

    connect(&toxId, &QLineEdit::returnPressed, this, &AddFriendForm::onSendTriggered);
    connect(&toxId, &QLineEdit::textChanged, this, &AddFriendForm::onIdChanged);
    connect(tabWidget, &QTabWidget::currentChanged, this, &AddFriendForm::onCurrentChanged);
    connect(&sendButton, &QPushButton::clicked, this, &AddFriendForm::onSendTriggered);
    connect(&addWithoutRequestButton, &QPushButton::clicked, this,
            &AddFriendForm::onAddWithoutRequestTriggered);
    connect(&importSendButton, &QPushButton::clicked, this, &AddFriendForm::onImportSendClicked);
    connect(&importFileButton, &QPushButton::clicked, this, &AddFriendForm::onImportOpenClicked);
    connect(&core, &Core::usernameSet, this, &AddFriendForm::onUsernameSet);

    // accessibility stuff
    toxIdLabel.setAccessibleDescription(
        tr("Tox ID or Tox Public Key, 76 or 64 hexadecimal characters"));
    toxId.setAccessibleDescription(tr("Type in your friend's Tox ID or Tox Public Key"));
    messageLabel.setAccessibleDescription(tr("Friend request message"));
    message.setAccessibleDescription(tr(
        "Type message to send with the friend request or leave empty to send a default message"));
    message.setTabChangesFocus(true);

    retranslateUi();
    Translator::registerHandler([this] { retranslateUi(); }, this);

    const int size = settings.getFriendRequestSize();
    for (int i = 0; i < size; ++i) {
        const Settings::Request request = settings.getFriendRequest(i);
        addFriendRequestWidget(request.address, request.message);
    }
}

AddFriendForm::~AddFriendForm()
{
    Translator::unregister(this);
    head->deleteLater();
    tabWidget->deleteLater();
}

bool AddFriendForm::isShown() const
{
    if (head->isVisible()) {
        head->window()->windowHandle()->alert(0);
        return true;
    }

    return false;
}

void AddFriendForm::show(ContentLayout* contentLayout)
{
    contentLayout->mainContent->layout()->addWidget(tabWidget);
    contentLayout->mainHead->layout()->addWidget(head);
    tabWidget->show();
    head->show();
    setIdFromClipboard();
    toxId.setFocus();

    // Fix #3421
    // Needed to update tab after opening window
    const int index = tabWidget->currentIndex();
    onCurrentChanged(index);
}

QString AddFriendForm::getMessage() const
{
    const QString msg = message.toPlainText();
    return !msg.isEmpty() ? msg : message.placeholderText();
}

QString AddFriendForm::getImportMessage() const
{
    const QString msg = importMessage.toPlainText();
    return msg.isEmpty() ? importMessage.placeholderText() : msg;
}

void AddFriendForm::setMode(Mode mode)
{
    tabWidget->setCurrentIndex(mode);
}

bool AddFriendForm::addFriendRequest(const QString& friendAddress, const QString& message_)
{
    if (settings.addFriendRequest(friendAddress, message_)) {
        addFriendRequestWidget(friendAddress, message_);
        if (isShown()) {
            onCurrentChanged(tabWidget->currentIndex());
        }

        return true;
    }
    return false;
}

void AddFriendForm::onUsernameSet(const QString& username)
{
    lastUsername = username;
    retranslateUi();
}

void AddFriendForm::addFriend(const QString& idText)
{
    if (!ToxId::isValidToxId(idText)) {
        messageBoxManager.showWarning(tr("Couldn't add friend"),
                                      tr("%1 is not a valid Tox ID", "Tox address error").arg(idText));
        return;
    }

    const ToxId friendId(idText);

    removeFriendRequest(friendId.getPublicKey());
    if (friendId == ownId) {
        messageBoxManager.showWarning(tr("Couldn't add friend"),
                                      //: When trying to add your own Tox ID as friend
                                      tr("You can't add yourself as a friend!"));
    } else {
        emit friendRequested(friendId, getMessage());
    }
}

void AddFriendForm::addFriendWithoutRequest(const QString& idText)
{
    const std::optional<ToxPk> friendPk = ToxId::publicKeyFrom(idText);
    if (!friendPk) {
        messageBoxManager.showWarning(tr("Couldn't add friend"),
                                      tr("%1 is not a valid Tox ID", "Tox address error").arg(idText));
        return;
    }

    if (*friendPk == ownId.getPublicKey()) {
        messageBoxManager.showWarning(tr("Couldn't add friend"),
                                      //: When trying to add your own Tox ID as friend
                                      tr("You can't add yourself as a friend!"));
        return;
    }

    if (core.hasFriendWithPublicKey(*friendPk)) {
        messageBoxManager.showWarning(tr("Couldn't add friend"), tr("Friend is already added"));
        return;
    }

    // take care of possibly pending requests that may be for the same friend
    if (removeFriendRequest(*friendPk)) {
        emit friendRequestsUpdate();
    }
    emit friendAddedWithoutRequest(*friendPk);
}

void AddFriendForm::onSendTriggered()
{
    const QString id = getToxId(toxId.text());
    addFriend(id);

    toxId.clear();
    message.clear();
}

void AddFriendForm::onAddWithoutRequestTriggered()
{
    // accepting both Tox ID as well as Tox Public Key
    const QString pk = getToxId(toxId.text());
    addFriendWithoutRequest(pk);

    toxId.clear();
    // do not clear the message since we did not use it
}

void AddFriendForm::onImportSendClicked()
{
    for (const QString& id : contactsToImport) {
        addFriend(id);
    }

    contactsToImport.clear();
    importMessage.clear();
    retranslateUi(); // Update the importFileLabel
}

void AddFriendForm::onImportOpenClicked()
{
    const QString path = QFileDialog::getOpenFileName(Q_NULLPTR, tr("Open contact list"));
    if (path.isEmpty()) {
        return;
    }

    QFile contactFile(path);
    if (!contactFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        messageBoxManager.showWarning(tr("Couldn't open file"),
                                      //: Error message when trying to open a contact list file to import
                                      tr("Couldn't open the contact file"));
        return;
    }

    contactsToImport = QString::fromUtf8(contactFile.readAll()).split('\n');
    qDebug() << "Import list:";
    for (auto it = contactsToImport.begin(); it != contactsToImport.end();) {
        const QString id = getToxId(*it);
        if (checkIsValidId(id)) {
            *it = id;
            qDebug() << *it;
            ++it;
        } else {
            if (!id.isEmpty()) {
                qDebug() << "Invalid ID:" << *it;
            }
            it = contactsToImport.erase(it);
        }
    }

    if (contactsToImport.isEmpty()) {
        messageBoxManager.showWarning(tr("Invalid file"),
                                      tr("We couldn't find any contacts to import in this file!"));
    }

    retranslateUi(); // Update the importFileLabel to show how many contacts we have
}

void AddFriendForm::onIdChanged(const QString& id)
{
    const QString strippedId = getToxId(id);

    const bool isValidId = checkIsValidId(strippedId);
    const bool isValidPublicKey = ToxId::publicKeyFrom(strippedId).has_value();
    const bool isValidOrEmpty = strippedId.isEmpty() || isValidId || isValidPublicKey;

    //: Tox ID or Tox Public Key of the person you're adding as a friend
    const QString toxIdText(tr("Tox ID or Tox Public Key"));
    //: Tox ID and Tox Public Key format description
    const QString toxIdComment(tr("76 or 64 hexadecimal characters"));

    const QString labelText = isValidId || isValidPublicKey
                                  ? QStringLiteral("%1 (%2)")
                                  : QStringLiteral("%1 <font color='red'>(%2)</font>");
    toxIdLabel.setText(labelText.arg(toxIdText, toxIdComment));
    toxId.setStyleSheet(isValidOrEmpty ? QStringLiteral("")
                                       : style.getStylesheet("addFriendForm/toxId.qss", settings));
    if (strippedId.isEmpty() || isValidId) {
        toxId.setToolTip(QString());
    } else if (isValidPublicKey) {
        toxId.setToolTip(tr("Valid Tox Public Key format only"));
    } else {
        toxId.setToolTip(tr("Invalid Tox ID or Tox Public Key format"));
    }

    sendButton.setEnabled(isValidId);
    addWithoutRequestButton.setEnabled(isValidPublicKey);
}

void AddFriendForm::setIdFromClipboard()
{
    const QClipboard* clipboard = QApplication::clipboard();
    const QString trimmedId = clipboard->text().trimmed();
    const QString strippedId = getToxId(trimmedId);
    const bool isSelf = ToxId::isToxId(strippedId) && ToxId(strippedId) != ownId;
    if (!strippedId.isEmpty() && ToxId::isToxId(strippedId) && isSelf) {
        toxId.setText(trimmedId);
    }
}

bool AddFriendForm::removeFriendRequest(const ToxPk& friendPk)
{
    const QString address = friendPk.toString();

    // clean up visible request widget if there is one that match
    const int widgetCount = requestsLayout->count();
    for (int i = 0; i < widgetCount; ++i) {
        QWidget* friendWidget = requestsLayout->itemAt(i)->widget();
        if (friendWidget != nullptr && friendWidget->property("toxId").toString() == address) {
            removeFriendRequestWidget(friendWidget);
            break;
        }
    }

    // clean up persistent request record if there is one that match
    const int size = settings.getFriendRequestSize();
    for (int i = 0; i < size; ++i) {
        if (ToxPk(settings.getFriendRequest(i).address) == friendPk) {
            settings.removeFriendRequest(i);
            settings.savePersonal();
            return true;
        }
    }

    return false;
}

void AddFriendForm::onFriendRequestAccepted()
{
    auto* acceptButton = static_cast<QPushButton*>(sender());
    QWidget* friendWidget = acceptButton->parentWidget();
    const int index = requestsLayout->indexOf(friendWidget);
    removeFriendRequestWidget(friendWidget);
    const int indexFromEnd = requestsLayout->count() - index - 1;
    const Settings::Request request = settings.getFriendRequest(indexFromEnd);
    emit friendRequestAccepted(ToxPk{request.address});
    settings.removeFriendRequest(indexFromEnd);
    settings.savePersonal();
}

void AddFriendForm::onFriendRequestRejected()
{
    auto* rejectButton = static_cast<QPushButton*>(sender());
    QWidget* friendWidget = rejectButton->parentWidget();
    const int index = requestsLayout->indexOf(friendWidget);
    removeFriendRequestWidget(friendWidget);
    const int indexFromEnd = requestsLayout->count() - index - 1;
    settings.removeFriendRequest(indexFromEnd);
    settings.savePersonal();
}

void AddFriendForm::onCurrentChanged(int index)
{
    if (index == FriendRequest && settings.getUnreadFriendRequests() != 0) {
        settings.clearUnreadFriendRequests();
        settings.savePersonal();
        emit friendRequestsSeen();
    }
}

void AddFriendForm::retranslateUi()
{
    headLabel.setText(tr("Add Friends"));
    //: The message you send in friend requests
    static const QString messageLabelText = tr("Message");
    messageLabel.setText(messageLabelText);
    importMessageLabel.setText(messageLabelText);
    //: Button to choose a file with a list of contacts to import
    importFileButton.setText(tr("Open"));
    importSendButton.setText(tr("Send friend requests"));
    sendButton.setText(tr("Send friend request"));
    addWithoutRequestButton.setText(tr("Add friend without request"));
    //: Default message in friend requests if the field is left blank. Write something appropriate!
    message.setPlaceholderText(tr("%1 here! Tox me maybe?").arg(lastUsername));
    importMessage.setPlaceholderText(message.placeholderText());

    importFileLabel.setText(
        contactsToImport.isEmpty()
            ? tr("Import a list of contacts, one Tox ID per line")
            //: Shows the number of contacts we're about to import from a file (at least one)
            : tr("Ready to import %n contact(s), click send to confirm", "", contactsToImport.size()));

    onIdChanged(toxId.text());

    tabWidget->setTabText(AddFriend, tr("Add friend"));
    tabWidget->setTabText(ImportContacts, tr("Import contacts"));
    tabWidget->setTabText(FriendRequest, tr("Friend requests"));

    for (QPushButton* acceptButton : acceptButtons) {
        retranslateAcceptButton(acceptButton);
    }

    for (QPushButton* rejectButton : rejectButtons) {
        retranslateRejectButton(rejectButton);
    }
}

void AddFriendForm::addFriendRequestWidget(const QString& friendAddress_, const QString& message_)
{
    auto* friendWidget = new QWidget(tabWidget);
    friendWidget->setProperty("toxId", friendAddress_);
    auto* friendLayout = new QHBoxLayout(friendWidget);
    auto* horLayout = new QVBoxLayout();
    horLayout->setContentsMargins(0, 0, 0, 0);
    friendLayout->addLayout(horLayout);

    auto* friendLabel = new CroppingLabel(friendWidget);
    friendLabel->setTextInteractionFlags(Qt::TextBrowserInteraction);
    friendLabel->setText("<b>" + friendAddress_ + "</b>");
    horLayout->addWidget(friendLabel);

    auto* messageLabel_ = new QLabel(message_);
    // allow to select text, but treat links as plaintext to prevent phishing
    messageLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    messageLabel_->setTextFormat(Qt::PlainText);
    messageLabel_->setWordWrap(true);
    horLayout->addWidget(messageLabel_, 1);

    auto* acceptButton = new QPushButton(friendWidget);
    acceptButtons.insert(friendWidget, acceptButton);
    connect(acceptButton, &QPushButton::released, this, &AddFriendForm::onFriendRequestAccepted);
    friendLayout->addWidget(acceptButton);
    retranslateAcceptButton(acceptButton);

    auto* rejectButton = new QPushButton(friendWidget);
    rejectButtons.insert(friendWidget, rejectButton);
    connect(rejectButton, &QPushButton::released, this, &AddFriendForm::onFriendRequestRejected);
    friendLayout->addWidget(rejectButton);
    retranslateRejectButton(rejectButton);

    requestsLayout->insertWidget(0, friendWidget);
}

void AddFriendForm::removeFriendRequestWidget(QWidget* friendWidget)
{
    requestsLayout->removeWidget(friendWidget);
    acceptButtons.remove(friendWidget);
    rejectButtons.remove(friendWidget);
    friendWidget->deleteLater();
}

void AddFriendForm::retranslateAcceptButton(QPushButton* acceptButton)
{
    acceptButton->setText(tr("Accept"));
}

void AddFriendForm::retranslateRejectButton(QPushButton* rejectButton)
{
    rejectButton->setText(tr("Reject"));
}

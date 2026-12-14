#include "engine_connect_dialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QVBoxLayout>

EngineConnectDialog::EngineConnectDialog(const QUrl& current, const QUrl& localDefault, QWidget* parent)
    : QDialog(parent)
    , m_localDefault(localDefault)
{
    setWindowTitle("Engine Connection");
    setMinimumWidth(460);

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();

    m_addressEdit = new QLineEdit(this);
    m_addressEdit->setPlaceholderText(tr("engine_connect_dialog.address_placeholder").arg(localDefault.toString()));
    if (current != localDefault) {
        m_addressEdit->setText(current.toString());
    }
    m_testButton = new QPushButton(tr("engine_connect_dialog.test"), this);
    auto* addressRow = new QHBoxLayout();
    addressRow->addWidget(m_addressEdit, 1);
    addressRow->addWidget(m_testButton);
    form->addRow(tr("engine_connect_dialog.address_label"), addressRow);
    layout->addLayout(form);

    m_resultLabel = new QLabel(this);
    m_resultLabel->setWordWrap(true);
    m_resultLabel->setMinimumHeight(36);
    layout->addWidget(m_resultLabel);

    auto* hint = new QLabel(tr("engine_connect_dialog.hint"), this);
    hint->setWordWrap(true);
    hint->setStyleSheet("color: #888888;");
    layout->addWidget(hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);

    connect(m_testButton, &QPushButton::clicked, this, &EngineConnectDialog::onTest);
    connect(buttons, &QDialogButtonBox::accepted, this, &EngineConnectDialog::onAccept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QUrl EngineConnectDialog::parseAddress(const QString& text) {
    QString address = text.trimmed();
    if (address.isEmpty()) {
        return QUrl();
    }
    if (!address.contains("://")) {
        address.prepend("http://");
    }
    QUrl url(address, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || url.scheme() != "http") {
        return QUrl();
    }
    QUrl result;
    result.setScheme("http");
    result.setHost(url.host());
    result.setPort(url.port(8600));
    return result;
}

QUrl EngineConnectDialog::enteredUrl() const {
    return parseAddress(m_addressEdit->text());
}

void EngineConnectDialog::onTest() {
    const bool empty = m_addressEdit->text().trimmed().isEmpty();
    const QUrl base = empty ? m_localDefault : enteredUrl();
    if (!base.isValid() || base.isEmpty()) {
        m_resultLabel->setStyleSheet("color: #f44336;");
        m_resultLabel->setText(tr("engine_connect_dialog.invalid_address"));
        return;
    }
    QUrl url = base;
    url.setPath("/api/v1/system/info");
    QNetworkRequest request(url);
    request.setTransferTimeout(4000);
    m_testButton->setEnabled(false);
    m_resultLabel->setStyleSheet(QString());
    m_resultLabel->setText(tr("engine_connect_dialog.testing").arg(base.toString()));

    QNetworkReply* reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, base]() {
        reply->deleteLater();
        m_testButton->setEnabled(true);
        const QJsonObject info = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() == QNetworkReply::NoError && info.contains("apiVersion")) {
            m_resultLabel->setStyleSheet("color: #00c853;");
            m_resultLabel->setText(tr("engine_connect_dialog.test_ok")
                                       .arg(base.toString(), info.value("name").toString(), info.value("version").toString()));
        } else {
            m_resultLabel->setStyleSheet("color: #f44336;");
            m_resultLabel->setText(tr("engine_connect_dialog.test_failed")
                                       .arg(base.toString(), reply->error() == QNetworkReply::NoError
                                                                 ? QString("not a VMS engine") : reply->errorString()));
        }
    });
}

void EngineConnectDialog::onAccept() {
    if (!m_addressEdit->text().trimmed().isEmpty() && !enteredUrl().isValid()) {
        m_resultLabel->setStyleSheet("color: #f44336;");
        m_resultLabel->setText(tr("engine_connect_dialog.invalid_address"));
        return;
    }
    accept();
}

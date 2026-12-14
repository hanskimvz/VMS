#include "system_settings_widget.h"
#include "app_settings.h"
#include "engine_client.h"
#include "engine_status_page.h"
#include "analysis_settings_page.h"
#include "general_settings_page.h"
#include "protocol_settings_page.h"
#include "storage_settings_page.h"
#include "user_account.h"
#include "user_settings_page.h"

#include <QDebug>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollArea>
#include <QShowEvent>
#include <QStackedWidget>
#include <QVBoxLayout>

SystemSettingsWidget::SystemSettingsWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(20, 20, 20, 15);
    mainLayout->setSpacing(12);

    auto* bodyLayout = new QHBoxLayout();
    bodyLayout->setSpacing(20);

    m_pageList = new QListWidget(this);
    m_pageList->setFixedWidth(190);
    m_pageList->setStyleSheet(
        "QListWidget { background: #252526; border: 1px solid #3a3a3a; border-radius: 5px; outline: none; } "
        "QListWidget::item { padding: 10px 12px; color: #cccccc; } "
        "QListWidget::item:hover { background: #2f2f33; } "
        "QListWidget::item:selected { background: #094771; color: white; }"
    );
    bodyLayout->addWidget(m_pageList);

    m_pageStack = new QStackedWidget(this);
    bodyLayout->addWidget(m_pageStack, 1);

    mainLayout->addLayout(bodyLayout, 1);

    // 아래 줄: 상태 글 + Reset / Apply
    auto* buttonRow = new QHBoxLayout();
    m_statusLabel = new QLabel(this);
    m_statusLabel->setStyleSheet("color: #888888;");
    m_resetBtn = new QPushButton(tr("system_settings_widget.reset"), this);
    m_resetBtn->setToolTip(tr("system_settings_widget.reset_tooltip"));
    m_applyBtn = new QPushButton(tr("common.apply"), this);
    m_resetBtn->setMinimumSize(100, 30);
    m_applyBtn->setMinimumSize(100, 30);
    m_applyBtn->setStyleSheet(
        "QPushButton:enabled { background-color: #0e639c; color: white; border: 1px solid #1177bb; border-radius: 3px; } "
        "QPushButton:enabled:hover { background-color: #1177bb; }"
    );
    buttonRow->addWidget(m_statusLabel, 1);
    buttonRow->addWidget(m_resetBtn);
    buttonRow->addWidget(m_applyBtn);
    mainLayout->addLayout(buttonRow);

    m_generalPage = new GeneralSettingsPage(this);
    m_userPage = new UserSettingsPage(this);
    m_storagePage = new StorageSettingsPage(this);
    m_protocolPage = new ProtocolSettingsPage(this);
    addPage(tr("system_settings_widget.general"), m_generalPage);
    addPage(tr("system_settings_widget.users_login"), m_userPage);
    addPage(tr("system_settings_widget.storage"), m_storagePage);
    addPage(tr("system_settings_widget.network_onvif"), m_protocolPage);
    m_analysisPage = new AnalysisSettingsPage(this);
    addPage(tr("system_settings_widget.ai_analysis"), m_analysisPage);
    // 읽기 전용 페이지. 번호가 밀리지 않도록 맨 끝에 둔다 (system_settings.exe --page <n>).
    m_statusPage = new EngineStatusPage(this);
    addPage(tr("system_settings_widget.engine_status"), m_statusPage);

    connect(m_pageList, &QListWidget::currentRowChanged, this, &SystemSettingsWidget::onPageChanged);
    connect(m_resetBtn, &QPushButton::clicked, this, &SystemSettingsWidget::reload);
    connect(m_applyBtn, &QPushButton::clicked, this, &SystemSettingsWidget::apply);

    m_pageList->setCurrentRow(0);
    reload();   // 엔진 연결을 받기 전이다. 화면을 잠가 둔다
}

void SystemSettingsWidget::addPage(const QString& title, SettingsPage* page) {
    m_pageList->addItem(title);

    // 창이 작아도 모든 항목에 닿을 수 있게 페이지마다 스크롤 영역에 넣는다.
    auto* scroll = new QScrollArea(m_pageStack);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(page);
    m_pageStack->addWidget(scroll);

    m_pages.append(page);
    connect(page, &SettingsPage::changed, this, [this]() {
        if (!m_loading) {
            setDirty(true);
        }
    });
}

void SystemSettingsWidget::setEngineClient(EngineClient* client) {
    m_client = client;
    m_userPage->setEngineClient(client);
    m_storagePage->setEngineClient(client);
    m_protocolPage->setEngineClient(client);
    m_analysisPage->setEngineClient(client);
    m_statusPage->setEngineClient(client);

    // 붙거나 끊길 때마다 화면을 맞춘다. 고치던 중이면 입력을 지키고, 끊긴 동안에는 Apply 만 막는다.
    connect(m_client, &EngineClient::stateChanged, this, [this]() {
        if (!m_dirty) {
            reload();
        } else {
            updateButtons();
        }
    });
    // 다른 화면(다른 PC 의 VMS.exe)이 설정을 바꿨다.
    connect(m_client, &EngineClient::eventReceived, this, [this](const QString& type, const QJsonObject& data) {
        if (type == "settings.changed" && !m_dirty && !m_busy) {
            showSettings(data.value("settings").toObject());
        }
    });
    reload();
}

void SystemSettingsWidget::setCurrentUser(const UserAccount& user) {
    m_userPage->setCurrentUser(user);
}

void SystemSettingsWidget::onPageChanged() {
    m_pageStack->setCurrentIndex(m_pageList->currentRow());
}

void SystemSettingsWidget::setDirty(bool dirty) {
    m_dirty = dirty;
    updateButtons();
    if (dirty) {
        m_statusLabel->setText(tr("system_settings_widget.unapplied_changes"));
    }
}

void SystemSettingsWidget::updateButtons() {
    const bool online = m_client && m_client->isConnected();
    m_applyBtn->setEnabled(m_dirty && m_loaded && online && !m_busy);
    m_resetBtn->setEnabled(m_dirty && !m_busy);
}

void SystemSettingsWidget::lockPages(const QString& reason) {
    m_loaded = false;
    m_pageStack->setEnabled(false);
    setDirty(false);
    m_statusLabel->setText(reason);
}

void SystemSettingsWidget::showSettings(const QJsonObject& engineSettings) {
    m_engineSettings = engineSettings;
    {
        QScopedValueRollback<bool> loading(m_loading, true);
        // 이 PC 의 파일 값(언어 등) 위에 엔진의 값을 덮은 사본을 페이지에 보여 준다.
        AppSettings settings(AppSettings::Detached);
        QString problem;
        if (!settings.applyEngineJson(engineSettings, nullptr, &problem)) {
            qWarning() << "System settings: the engine sent settings this version cannot read:" << problem;
        }
        for (SettingsPage* page : std::as_const(m_pages)) {
            page->load(settings);
        }
    }
    m_loaded = true;
    m_pageStack->setEnabled(true);
    setDirty(false);
    m_statusLabel->clear();
    qInfo().noquote() << QString("System settings: showing the engine's settings (system name '%1', storage '%2')")
                             .arg(engineSettings.value("system").toObject().value("name").toString(),
                                  engineSettings.value("storage").toObject().value("root").toString());
    emit settingsLoaded();
}

void SystemSettingsWidget::reload() {
    if (!m_client || !m_client->isConnected()) {
        ++m_loadSerial;
        lockPages(tr("system_settings_widget.engine_not_connected"));
        return;
    }
    const int serial = ++m_loadSerial;
    m_client->get("/settings", QUrlQuery(), this, [this, serial](const ApiResult& result) {
        if (serial != m_loadSerial) {
            return;   // 그사이 다시 읽기 시작했다
        }
        if (!result.ok) {
            qWarning() << "System settings: cannot read the engine settings:" << result.errorCode << result.errorMessage;
            lockPages(tr("system_settings_widget.load_failed").arg(result.errorCode, result.errorMessage));
            return;
        }
        showSettings(result.body);
    });
}

bool SystemSettingsWidget::apply() {
    if (!m_client || !m_client->isConnected() || !m_loaded || m_busy) {
        return false;
    }
    for (int i = 0; i < m_pages.size(); ++i) {
        QString error;
        if (!m_pages[i]->validate(&error)) {
            m_pageList->setCurrentRow(i);
            QMessageBox::warning(this, tr("common.system_settings"), error);
            return false;
        }
    }

    // 엔진에서 받은 값에서 시작해 페이지가 고친 값을 얹는다.
    AppSettings edited(AppSettings::Detached);
    QString ignored;
    edited.applyEngineJson(m_engineSettings, nullptr, &ignored);
    for (SettingsPage* page : std::as_const(m_pages)) {
        page->save(edited);
    }

    // 화면마다 다른 항목은 이 PC 의 파일에 둔다.
    {
        AppSettings local;
        edited.copyClientValuesTo(local);
        local.sync();
    }

    m_busy = true;
    updateButtons();
    m_statusLabel->setText(tr("system_settings_widget.saving"));
    m_client->put("/settings", edited.engineJson(), this, [this](const ApiResult& result) {
        m_busy = false;
        if (!result.ok) {
            qWarning() << "System settings: the engine refused the settings:" << result.errorCode << result.errorMessage;
            updateButtons();
            m_statusLabel->setText(tr("system_settings_widget.unapplied_changes"));
            QMessageBox::warning(this, tr("common.system_settings"),
                                 tr("system_settings_widget.apply_failed").arg(result.errorCode, result.errorMessage));
            return;
        }
        const bool restartRequired = result.body.value("restartRequired").toBool();
        qInfo() << "System settings saved to the engine. changed:" << result.body.value("changed").toVariant().toStringList()
                << "restart required:" << restartRequired;
        showSettings(result.body.value("settings").toObject());   // 엔진이 보정한 값으로 화면을 다시 맞춘다
        m_statusLabel->setText(restartRequired ? tr("system_settings_widget.settings_saved_restart")
                                               : tr("system_settings_widget.settings_saved"));
        emit settingsApplied();
    });
    return true;
}

void SystemSettingsWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // 탭으로 돌아올 때 엔진의 값과 드라이브 용량을 다시 읽는다. 고치던 중이면 건드리지 않는다.
    if (!m_dirty && !m_busy && !event->spontaneous()) {
        reload();
    }
}

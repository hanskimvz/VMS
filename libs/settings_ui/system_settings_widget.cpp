#include "system_settings_widget.h"
#include "app_settings.h"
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
    m_resetBtn = new QPushButton(tr("Reset"), this);
    m_resetBtn->setToolTip(tr("Discard the changes that have not been applied."));
    m_applyBtn = new QPushButton(tr("Apply"), this);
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
    addPage(tr("General"), m_generalPage);
    addPage(tr("Users & Login"), m_userPage);
    addPage(tr("Storage"), m_storagePage);
    addPage(tr("Network / ONVIF"), m_protocolPage);

    connect(m_pageList, &QListWidget::currentRowChanged, this, &SystemSettingsWidget::onPageChanged);
    connect(m_resetBtn, &QPushButton::clicked, this, &SystemSettingsWidget::reload);
    connect(m_applyBtn, &QPushButton::clicked, this, &SystemSettingsWidget::apply);

    m_pageList->setCurrentRow(0);
    reload();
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

void SystemSettingsWidget::setDatabase(Database* database) {
    m_userPage->setDatabase(database);
    m_storagePage->setDatabase(database);
}

void SystemSettingsWidget::setCurrentUser(const UserAccount& user) {
    m_userPage->setCurrentUser(user);
}

void SystemSettingsWidget::onPageChanged() {
    m_pageStack->setCurrentIndex(m_pageList->currentRow());
}

void SystemSettingsWidget::setDirty(bool dirty) {
    m_dirty = dirty;
    m_applyBtn->setEnabled(dirty);
    m_resetBtn->setEnabled(dirty);
    if (dirty) {
        m_statusLabel->setText(tr("There are changes that have not been applied."));
    }
}

void SystemSettingsWidget::reload() {
    {
        QScopedValueRollback<bool> loading(m_loading, true);
        const AppSettings settings;
        for (SettingsPage* page : std::as_const(m_pages)) {
            page->load(settings);
        }
    }
    setDirty(false);
    m_statusLabel->clear();
}

bool SystemSettingsWidget::apply() {
    for (int i = 0; i < m_pages.size(); ++i) {
        QString error;
        if (!m_pages[i]->validate(&error)) {
            m_pageList->setCurrentRow(i);
            QMessageBox::warning(this, tr("System Settings"), error);
            return false;
        }
    }

    AppSettings settings;
    for (SettingsPage* page : std::as_const(m_pages)) {
        page->save(settings);
    }
    settings.sync();
    qInfo() << "System settings saved to" << AppSettings::filePath();

    reload();   // 저장된 값(범위 보정 등이 적용된)으로 화면을 다시 맞춘다
    m_statusLabel->setText(tr("Settings saved."));
    emit settingsApplied();
    return true;
}

void SystemSettingsWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    // 탭으로 돌아올 때 다른 프로그램이 바꾼 값과 드라이브 용량을 다시 읽는다. 고치던 중이면 건드리지 않는다.
    if (!m_dirty && !event->spontaneous()) {
        reload();
    }
}

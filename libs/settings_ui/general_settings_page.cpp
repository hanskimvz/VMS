#include "general_settings_page.h"
#include "app_language.h"
#include "app_settings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

GeneralSettingsPage::GeneralSettingsPage(QWidget* parent)
    : SettingsPage(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(15);

    // --- System ---
    QGroupBox* systemGroup = createGroup(tr("System"), this);
    auto* systemForm = new QFormLayout(systemGroup);
    systemForm->setContentsMargins(15, 20, 15, 15);
    systemForm->setSpacing(10);

    m_systemNameEdit = new QLineEdit(systemGroup);
    m_systemNameEdit->setMaxLength(64);
    m_systemNameEdit->setPlaceholderText(tr("e.g. Main Office"));
    m_systemNameEdit->setToolTip(tr("Shown in the window title to tell this installation apart from others."));
    systemForm->addRow(tr("System name:"), m_systemNameEdit);

    m_languageCombo = new QComboBox(systemGroup);
    m_languageCombo->addItem(tr("System default"), "system");
    m_languageCombo->addItem("English", "en");
    // 언어 이름은 그 언어로 적는다(번역하지 않는다). 지금 화면이 읽을 수 없는 언어여도 자기 언어를 찾을 수 있다.
    m_languageCombo->addItem(QString::fromUtf8("한국어"), "ko");
    m_languageCombo->addItem(QString::fromUtf8("简体中文"), "zh");
    systemForm->addRow(tr("Language:"), m_languageCombo);

    m_languageHint = createHint(QString(), systemGroup);
    systemForm->addRow(QString(), m_languageHint);

    layout->addWidget(systemGroup);

    // --- Startup ---
    QGroupBox* startupGroup = createGroup(tr("Startup"), this);
    auto* startupLayout = new QVBoxLayout(startupGroup);
    startupLayout->setContentsMargins(15, 20, 15, 15);

    m_startMaximizedCheck = new QCheckBox(tr("Start with the main window maximized"), startupGroup);
    startupLayout->addWidget(m_startMaximizedCheck);

    layout->addWidget(startupGroup);

    // --- Information (읽기 전용. 디버깅할 때 파일 위치를 바로 찾기 위한 것) ---
    QGroupBox* infoGroup = createGroup(tr("Information"), this);
    auto* infoForm = new QFormLayout(infoGroup);
    infoForm->setContentsMargins(15, 20, 15, 15);
    infoForm->setSpacing(8);

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const auto addInfo = [&](const QString& label, const QString& value) {
        auto* valueLabel = new QLabel(value, infoGroup);
        valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        infoForm->addRow(label, valueLabel);
    };
    addInfo(tr("Version:"), QCoreApplication::applicationVersion());
    addInfo(tr("Qt version:"), QString::fromLatin1(qVersion()));
    addInfo(tr("Settings file:"), QDir::toNativeSeparators(AppSettings::filePath()));
    addInfo(tr("Database:"), QDir::toNativeSeparators(QDir(dataDir).filePath("vms.db")));
    addInfo(tr("Log folder:"), QDir::toNativeSeparators(dataDir));

    auto* openFolderBtn = new QPushButton(tr("Open Data Folder"), infoGroup);
    openFolderBtn->setFixedWidth(160);
    infoForm->addRow(QString(), openFolderBtn);

    layout->addWidget(infoGroup);
    layout->addStretch();

    connect(m_systemNameEdit, &QLineEdit::textEdited, this, &SettingsPage::changed);
    connect(m_languageCombo, &QComboBox::currentIndexChanged, this, &GeneralSettingsPage::onLanguageChanged);
    connect(m_startMaximizedCheck, &QCheckBox::toggled, this, &SettingsPage::changed);
    connect(openFolderBtn, &QPushButton::clicked, this, &GeneralSettingsPage::onOpenDataFolder);
}

void GeneralSettingsPage::load(const AppSettings& settings) {
    m_systemNameEdit->setText(settings.systemName());
    m_languageCombo->setCurrentIndex(qMax(0, m_languageCombo->findData(settings.language())));
    m_startMaximizedCheck->setChecked(settings.startMaximized());
    onLanguageChanged();
}

void GeneralSettingsPage::save(AppSettings& settings) {
    settings.setSystemName(m_systemNameEdit->text());
    settings.setLanguage(m_languageCombo->currentData().toString());
    settings.setStartMaximized(m_startMaximizedCheck->isChecked());
}

void GeneralSettingsPage::onLanguageChanged() {
    const QString code = resolveLanguageCode(m_languageCombo->currentData().toString());
    const QString qmPath = translationFilePath(code);

    if (code != "en" && !QFileInfo::exists(qmPath)) {
        m_languageHint->setText(
            tr("No translation file was found for this language (%1). "
               "The interface stays in English until that file is provided.")
                .arg(QDir::toNativeSeparators(qmPath)));
    } else {
        m_languageHint->setText(tr("A language change takes effect after the program is restarted."));
    }
    emit changed();
}

void GeneralSettingsPage::onOpenDataFolder() {
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dataDir));
}

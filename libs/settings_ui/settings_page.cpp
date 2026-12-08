#include "settings_page.h"

#include <QGroupBox>
#include <QLabel>

SettingsPage::SettingsPage(QWidget* parent)
    : QWidget(parent)
{
}

bool SettingsPage::validate(QString* error) {
    Q_UNUSED(error);
    return true;
}

QGroupBox* SettingsPage::createGroup(const QString& title, QWidget* parent) {
    auto* group = new QGroupBox(title, parent);
    group->setStyleSheet(
        "QGroupBox { "
        "   border: 1px solid #3a3a3a; "
        "   border-radius: 5px; "
        "   margin-top: 10px; "
        "   padding-top: 12px; "
        "} "
        "QGroupBox::title { "
        "   subcontrol-origin: margin; "
        "   left: 10px; "
        "   padding: 0 5px; "
        "   color: #4da6ff; "
        "}"
    );
    return group;
}

QLabel* SettingsPage::createHint(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setStyleSheet("color: #888888;");
    return label;
}

#ifndef SYSTEM_SETTINGS_WIDGET_H
#define SYSTEM_SETTINGS_WIDGET_H

#include <QList>
#include <QWidget>

class Database;
class GeneralSettingsPage;
class ProtocolSettingsPage;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class SettingsPage;
class StorageSettingsPage;
class UserSettingsPage;
struct UserAccount;

// "Sys. Settings" 탭의 내용. 왼쪽 목록에서 페이지를 고르고 아래의 Apply 로 settings.ini 에 저장한다.
// VMS.exe 의 탭과 system_settings.exe 가 같은 위젯을 쓴다.
class SystemSettingsWidget : public QWidget {
    Q_OBJECT

public:
    explicit SystemSettingsWidget(QWidget* parent = nullptr);

    // 사용자 목록과 녹화 인덱스 합계에 쓴다. 소유권은 넘겨받지 않는다. 열리지 않은 DB 여도 된다.
    void setDatabase(Database* database);
    // 지금 로그인한 사용자 (없으면 빈 값). 자기 자신을 지우지 못하게 하는 데 쓴다.
    void setCurrentUser(const UserAccount& user);

    bool hasUnsavedChanges() const { return m_dirty; }

public slots:
    // settings.ini 를 다시 읽어 화면을 채운다. 저장하지 않은 변경은 버린다.
    void reload();
    // 모든 페이지를 검사하고 저장한다. 검사에 걸리면 그 페이지를 보여 주고 false.
    bool apply();

signals:
    // Apply 로 저장이 끝났다. 받는 쪽은 AppSettings 를 다시 읽어 반영한다.
    void settingsApplied();

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void onPageChanged();

private:
    void addPage(const QString& title, SettingsPage* page);
    void setDirty(bool dirty);

    QListWidget* m_pageList = nullptr;
    QStackedWidget* m_pageStack = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_resetBtn = nullptr;
    QPushButton* m_applyBtn = nullptr;

    GeneralSettingsPage* m_generalPage = nullptr;
    UserSettingsPage* m_userPage = nullptr;
    StorageSettingsPage* m_storagePage = nullptr;
    ProtocolSettingsPage* m_protocolPage = nullptr;
    QList<SettingsPage*> m_pages;

    bool m_dirty = false;
    bool m_loading = false;   // reload() 가 화면을 채우는 동안의 changed() 는 사용자의 변경이 아니다
};

#endif // SYSTEM_SETTINGS_WIDGET_H

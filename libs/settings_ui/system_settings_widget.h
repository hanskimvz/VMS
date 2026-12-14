#ifndef SYSTEM_SETTINGS_WIDGET_H
#define SYSTEM_SETTINGS_WIDGET_H

#include <QJsonObject>
#include <QList>
#include <QWidget>

class EngineClient;
class EngineStatusPage;
class GeneralSettingsPage;
class ProtocolSettingsPage;
class AnalysisSettingsPage;
class QLabel;
class QListWidget;
class QPushButton;
class QStackedWidget;
class SettingsPage;
class StorageSettingsPage;
class UserSettingsPage;
struct UserAccount;

// "Sys. Settings" 탭의 내용. 왼쪽 목록에서 페이지를 고르고 아래의 Apply 로 저장한다.
// VMS.exe 의 탭과 system_settings.exe 가 같은 위젯을 쓴다.
//
// 설정의 주인은 엔진이다: 값은 GET /settings 로 받아 보여 주고 Apply 는 PUT /settings 로 보낸다.
// 사용자 목록(/users)과 드라이브 용량(/system/storage)도 엔진에서 온다. 엔진에 붙어 있지 않으면 화면이 잠긴다.
// 이 PC 의 settings.ini 에 쓰는 것은 화면마다 다른 항목(언어, 시작 시 최대화)뿐이다.
// 페이지는 여전히 AppSettings 를 읽고 쓰지만, 그것은 엔진 값을 담은 메모리 사본(AppSettings::Detached)이다.
class SystemSettingsWidget : public QWidget {
    Q_OBJECT

public:
    explicit SystemSettingsWidget(QWidget* parent = nullptr);

    // 설정과 사용자를 읽고 쓸 엔진 연결. 소유권은 넘겨받지 않는다. 이 위젯보다 오래 살아야 한다.
    void setEngineClient(EngineClient* client);
    // 지금 로그인한 사용자 (없으면 빈 값). 자기 자신을 지우지 못하게 하는 데 쓴다.
    void setCurrentUser(const UserAccount& user);

    bool hasUnsavedChanges() const { return m_dirty; }

public slots:
    // 엔진에서 설정을 다시 받아 화면을 채운다. 저장하지 않은 변경은 버린다.
    void reload();
    // 모든 페이지를 검사하고 엔진에 보낸다. 검사에 걸리면 그 페이지를 보여 주고 false.
    // true 는 "보냈다"는 뜻이다. 결과는 나중에 오고, 성공하면 settingsApplied() 가 난다.
    bool apply();

signals:
    // 엔진에서 받은 설정을 화면에 채웠다 (처음, 다시 읽기, 다른 화면이 바꿨을 때, Apply 뒤).
    void settingsLoaded();
    // Apply 한 값을 엔진이 받아들였다.
    void settingsApplied();

protected:
    void showEvent(QShowEvent* event) override;

private slots:
    void onPageChanged();

private:
    void addPage(const QString& title, SettingsPage* page);
    void setDirty(bool dirty);
    // 엔진이 준 설정(6.4절의 Settings)으로 모든 페이지를 채운다.
    void showSettings(const QJsonObject& engineSettings);
    void lockPages(const QString& reason);
    void updateButtons();

    EngineClient* m_client = nullptr;
    QJsonObject m_engineSettings;   // 마지막으로 받은 엔진 설정
    bool m_loaded = false;          // 엔진 값을 받아 화면에 보여 주고 있다
    bool m_busy = false;            // Apply 의 응답을 기다리는 중
    int m_loadSerial = 0;

    QListWidget* m_pageList = nullptr;
    QStackedWidget* m_pageStack = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_resetBtn = nullptr;
    QPushButton* m_applyBtn = nullptr;

    GeneralSettingsPage* m_generalPage = nullptr;
    UserSettingsPage* m_userPage = nullptr;
    StorageSettingsPage* m_storagePage = nullptr;
    ProtocolSettingsPage* m_protocolPage = nullptr;
    AnalysisSettingsPage* m_analysisPage = nullptr;
    EngineStatusPage* m_statusPage = nullptr;
    QList<SettingsPage*> m_pages;

    bool m_dirty = false;
    bool m_loading = false;   // reload() 가 화면을 채우는 동안의 changed() 는 사용자의 변경이 아니다
};

#endif // SYSTEM_SETTINGS_WIDGET_H

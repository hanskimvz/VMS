#ifndef ENGINE_STATUS_PAGE_H
#define ENGINE_STATUS_PAGE_H

#include "settings_page.h"

#include <QHash>
#include <QString>

class EngineClient;
class QFormLayout;
class QJsonObject;
class QLabel;
class QTimer;

// 엔진 상태: 엔진이 어떻게 돌고 있는지(버전, 가동 시간, 녹화·라이브·재생 세션 수, 접속한 클라이언트,
// 데이터 위치)를 읽기 전용으로 보여 준다. 보이는 동안 2초마다 GET /system/status 를 다시 읽는다.
// 설정 값이 없으므로 load/save 는 하는 일이 없고 changed() 도 내지 않는다.
class EngineStatusPage : public SettingsPage {
    Q_OBJECT

public:
    explicit EngineStatusPage(QWidget* parent = nullptr);

    void setEngineClient(EngineClient* client);

    void load(const AppSettings& settings) override;
    void save(AppSettings& settings) override;

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QLabel* addRow(QFormLayout* form, const QString& key, const QString& title);
    void setValue(const QString& key, const QString& text);
    void refresh();
    void showStatus(const QJsonObject& status);
    void showOffline();
    static QString uptimeText(qint64 seconds);

    EngineClient* m_client = nullptr;
    QTimer* m_timer = nullptr;
    QHash<QString, QLabel*> m_values;
    int m_requestSerial = 0;
    bool m_waiting = false;    // 요청을 보내고 답을 기다리는 중 (겹쳐 보내지 않는다)
    bool m_logged = false;     // 처음 받은 상태만 로그에 남긴다
};

#endif // ENGINE_STATUS_PAGE_H

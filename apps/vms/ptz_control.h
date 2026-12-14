#ifndef PTZ_CONTROL_H
#define PTZ_CONTROL_H

#include <QFrame>
#include <QList>
#include <QString>
#include "onvif_types.h"

class EngineClient;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

// 라이브 화면 위에 뜨는 PTZ 조작 패널 (라이브 칸의 오른쪽 클릭 메뉴 "PTZ Control").
//
// 카메라와 직접 통신하지 않는다: setCamera 로 카메라를 정하면 엔진에 그 카메라가 PTZ 를 할 수 있는지 묻고
// (GET /cameras/{id}/ptz), 버튼을 누르고 있는 동안 움직이라는 명령을, 떼면 정지를 보낸다 (POST /cameras/{id}/ptz).
// 엔진은 8초 동안 명령이 없으면 스스로 멈추므로(버튼을 누른 채 프로그램이 죽어도 카메라가 끝까지 돌지 않게)
// 누르고 있는 동안에는 REPEAT_MS 마다 같은 명령을 다시 보낸다.
// 패널을 닫거나 다른 카메라로 바꾸면 움직이던 카메라에 정지를 보낸다.
class PtzControl : public QFrame {
    Q_OBJECT

public:
    static constexpr int REPEAT_MS = 3000;

    explicit PtzControl(EngineClient* client, QWidget* parent = nullptr);
    ~PtzControl();

    // 빈 id 는 "카메라 없음"이다 (움직이던 것은 멈춘다).
    void setCamera(const QString& cameraId, const QString& cameraName);
    QString cameraId() const { return m_cameraId; }
    // 카메라의 이름이 바뀌었을 때 제목만 고친다.
    void setCameraName(const QString& cameraName);
    // 시험용 (--ptz-hold): 조작할 수 있게 되면 1초 뒤 "오른쪽" 버튼을 이만큼 누르고 있다가 뗀다.
    void holdRightForTesting(int milliseconds) { m_testHoldMs = milliseconds; }

signals:
    void closeRequested();

protected:
    void hideEvent(QHideEvent* event) override;

private slots:
    void onButtonPressed();
    void onButtonReleased();

private:
    enum class State { None, Checking, Ready, Unsupported, Failed };

    void setupUi();
    QPushButton* createPtzButton(const QString& text, PtzAction action);
    void setState(State state, const QString& text = QString());
    void checkCamera();
    void sendMove();
    void stopMoving();

    EngineClient* m_client;
    QString m_cameraId;
    State m_state = State::None;
    PtzAction m_action = PtzAction::Stop;   // 지금 누르고 있는 버튼. Stop = 없음
    QTimer* m_repeatTimer = nullptr;
    int m_testHoldMs = 0;

    QLabel* m_titleLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_retryButton = nullptr;
    QSlider* m_speedSlider = nullptr;
    QList<QPushButton*> m_buttons;
};

#endif // PTZ_CONTROL_H

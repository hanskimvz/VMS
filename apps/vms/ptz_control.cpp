#include "ptz_control.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include "engine_client.h"

PtzControl::PtzControl(EngineClient* client, QWidget* parent)
    : QFrame(parent)
    , m_client(client)
{
    m_repeatTimer = new QTimer(this);
    m_repeatTimer->setInterval(REPEAT_MS);
    connect(m_repeatTimer, &QTimer::timeout, this, &PtzControl::sendMove);
    setupUi();
    setState(State::None);

    // 엔진에 다시 붙으면 엔진이 기억하던 것이 없을 수 있다(엔진을 다시 띄웠다). 다시 묻는다.
    connect(m_client, &EngineClient::connected, this, [this]() {
        if (isVisible() && !m_cameraId.isEmpty() && m_state != State::Ready) {
            checkCamera();
        }
    });
}

PtzControl::~PtzControl() {
}

void PtzControl::setupUi() {
    setObjectName("ptzPanel");
    setStyleSheet(
        "QFrame#ptzPanel { background: #2d2d30; border: 1px solid #007acc; }"
        "QLabel { color: #cccccc; }"
        "QPushButton#ptzButton { background-color: #3e3e42; border: 1px solid #555; border-radius: 4px;"
        "  font-size: 16px; font-weight: bold; color: #dddddd; }"
        "QPushButton#ptzButton:hover { background-color: #505050; }"
        "QPushButton#ptzButton:pressed { background-color: #007acc; }"
        "QPushButton#ptzButton:disabled { color: #666666; background-color: #333336; border-color: #444; }"
    );

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(8, 6, 8, 8);
    mainLayout->setSpacing(6);

    QHBoxLayout* titleLayout = new QHBoxLayout();
    m_titleLabel = new QLabel(this);
    m_titleLabel->setStyleSheet("color: #3794ff; font-weight: bold;");
    QPushButton* closeButton = new QPushButton("✕", this);
    closeButton->setFlat(true);
    closeButton->setFixedSize(22, 22);
    closeButton->setToolTip(tr("ptz_control.close"));
    connect(closeButton, &QPushButton::clicked, this, &PtzControl::closeRequested);
    titleLayout->addWidget(m_titleLabel, 1);
    titleLayout->addWidget(closeButton);
    mainLayout->addLayout(titleLayout);

    QHBoxLayout* statusLayout = new QHBoxLayout();
    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    // 두 줄까지의 자리를 늘 잡아 둔다 (상태가 바뀔 때 패널의 크기가 달라지지 않게).
    m_statusLabel->setMinimumHeight(2 * m_statusLabel->fontMetrics().lineSpacing() + 2);
    m_statusLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_retryButton = new QPushButton(tr("ptz_control.retry"), this);
    connect(m_retryButton, &QPushButton::clicked, this, &PtzControl::checkCamera);
    statusLayout->addWidget(m_statusLabel, 1);
    statusLayout->addWidget(m_retryButton);
    mainLayout->addLayout(statusLayout);

    // 방향 3×3 (가운데는 비움), 오른쪽에 줌.
    QGridLayout* grid = new QGridLayout();
    grid->setSpacing(3);
    grid->addWidget(createPtzButton("↖", PtzAction::UpLeft), 0, 0);
    grid->addWidget(createPtzButton("↑", PtzAction::Up), 0, 1);
    grid->addWidget(createPtzButton("↗", PtzAction::UpRight), 0, 2);
    grid->addWidget(createPtzButton("←", PtzAction::Left), 1, 0);
    grid->addWidget(createPtzButton("→", PtzAction::Right), 1, 2);
    grid->addWidget(createPtzButton("↙", PtzAction::DownLeft), 2, 0);
    grid->addWidget(createPtzButton("↓", PtzAction::Down), 2, 1);
    grid->addWidget(createPtzButton("↘", PtzAction::DownRight), 2, 2);
    grid->setColumnMinimumWidth(3, 14);
    QPushButton* zoomIn = createPtzButton("+", PtzAction::ZoomIn);
    QPushButton* zoomOut = createPtzButton("−", PtzAction::ZoomOut);
    zoomIn->setToolTip(tr("ptz_control.zoom_in"));
    zoomOut->setToolTip(tr("ptz_control.zoom_out"));
    grid->addWidget(zoomIn, 0, 4);
    QLabel* zoomLabel = new QLabel(tr("ptz_control.zoom"), this);
    zoomLabel->setAlignment(Qt::AlignCenter);
    grid->addWidget(zoomLabel, 1, 4);
    grid->addWidget(zoomOut, 2, 4);
    mainLayout->addLayout(grid);

    QHBoxLayout* speedLayout = new QHBoxLayout();
    speedLayout->addWidget(new QLabel(tr("ptz_control.slow"), this));
    m_speedSlider = new QSlider(Qt::Horizontal, this);
    m_speedSlider->setRange(1, 10);
    m_speedSlider->setValue(5);
    m_speedSlider->setToolTip(tr("ptz_control.speed"));
    speedLayout->addWidget(m_speedSlider, 1);
    speedLayout->addWidget(new QLabel(tr("ptz_control.fast"), this));
    mainLayout->addLayout(speedLayout);

    setFixedWidth(250);
}

QPushButton* PtzControl::createPtzButton(const QString& text, PtzAction action) {
    QPushButton* button = new QPushButton(text, this);
    button->setObjectName("ptzButton");
    button->setFixedSize(42, 42);
    button->setFocusPolicy(Qt::NoFocus);
    button->setProperty("ptzAction", static_cast<int>(action));
    connect(button, &QPushButton::pressed, this, &PtzControl::onButtonPressed);
    connect(button, &QPushButton::released, this, &PtzControl::onButtonReleased);
    m_buttons.append(button);
    return button;
}

void PtzControl::setCamera(const QString& cameraId, const QString& cameraName) {
    if (cameraId != m_cameraId) {
        stopMoving();
        m_cameraId = cameraId;
    }
    setCameraName(cameraName);
    if (m_cameraId.isEmpty()) {
        setState(State::None);
    } else {
        checkCamera();
    }
}

void PtzControl::setCameraName(const QString& cameraName) {
    m_titleLabel->setText(tr("ptz_control.title").arg(cameraName));
}

void PtzControl::setState(State state, const QString& text) {
    m_state = state;
    for (QPushButton* button : m_buttons) {
        button->setEnabled(state == State::Ready);
    }
    m_speedSlider->setEnabled(state == State::Ready);
    m_retryButton->setVisible(state == State::Failed);
    m_statusLabel->setText(text);
    m_statusLabel->setStyleSheet(state == State::Failed || state == State::Unsupported ? "color: #ffaa00;" : "color: #9d9d9d;");
    if (state == State::Ready && m_testHoldMs > 0) {
        // 시험: 오른쪽 버튼을 누른 것처럼 한다.
        const int holdMs = m_testHoldMs;
        m_testHoldMs = 0;
        for (QPushButton* button : m_buttons) {
            if (static_cast<PtzAction>(button->property("ptzAction").toInt()) == PtzAction::Right) {
                QTimer::singleShot(1000, button, [button]() { button->setDown(true); emit button->pressed(); });
                QTimer::singleShot(1000 + holdMs, button, [button]() { button->setDown(false); emit button->released(); });
            }
        }
    }
}

// 엔진에 이 카메라가 PTZ 를 할 수 있는지 묻는다. 엔진이 처음에는 카메라에 물어보므로 몇 초 걸릴 수 있다.
void PtzControl::checkCamera() {
    if (m_cameraId.isEmpty()) {
        return;
    }
    setState(State::Checking, tr("ptz_control.checking"));
    const QString asked = m_cameraId;
    m_client->fetchPtzStatus(asked, this, [this, asked](const ApiResult& result) {
        if (asked != m_cameraId) {
            return;   // 그사이 다른 카메라로 바꿨다
        }
        if (!result.ok) {
            setState(State::Failed, tr("ptz_control.failed").arg(result.errorCode));
            return;
        }
        if (result.body.value("supported").toBool()) {
            setState(State::Ready, tr("ptz_control.ready"));
            return;
        }
        const QString reason = result.body.value("reason").toString();
        if (reason == "not_onvif") {
            setState(State::Unsupported, tr("ptz_control.reason_not_onvif"));
        } else {
            setState(State::Unsupported, tr("ptz_control.reason_no_ptz"));
        }
    });
}

void PtzControl::onButtonPressed() {
    QPushButton* button = qobject_cast<QPushButton*>(sender());
    if (!button || m_state != State::Ready) {
        return;
    }
    m_action = static_cast<PtzAction>(button->property("ptzAction").toInt());
    sendMove();
    m_repeatTimer->start();
}

void PtzControl::onButtonReleased() {
    stopMoving();
}

void PtzControl::sendMove() {
    if (m_action == PtzAction::Stop || m_cameraId.isEmpty()) {
        return;
    }
    const QString asked = m_cameraId;
    m_client->sendPtz(asked, m_action, m_speedSlider->value() / 10.0f, this, [this, asked](const ApiResult& result) {
        if (result.ok || asked != m_cameraId) {
            return;
        }
        // 엔진이 기억을 버렸거나(카메라 수정) 카메라가 답하지 않는다. 누르고 있어도 더 보내지 않는다.
        m_repeatTimer->stop();
        m_action = PtzAction::Stop;
        if (result.errorCode == "ptz_not_supported") {
            setState(State::Unsupported, tr("ptz_control.reason_no_ptz"));
        } else {
            setState(State::Failed, tr("ptz_control.failed").arg(result.errorCode));
        }
    });
}

// 누르고 있던 것이 있으면 정지를 보낸다. 응답은 기다리지 않는다 (패널이 없어져도 요청은 나간다: context 가 엔진 연결이다).
void PtzControl::stopMoving() {
    m_repeatTimer->stop();
    if (m_action == PtzAction::Stop || m_cameraId.isEmpty()) {
        return;
    }
    m_action = PtzAction::Stop;
    m_client->sendPtz(m_cameraId, PtzAction::Stop, 0.5f, m_client, [](const ApiResult&) {});
}

void PtzControl::hideEvent(QHideEvent* event) {
    stopMoving();
    QFrame::hideEvent(event);
}

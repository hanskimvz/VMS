#ifndef ENGINE_CONNECT_DIALOG_H
#define ENGINE_CONNECT_DIALOG_H

#include <QDialog>
#include <QNetworkAccessManager>
#include <QUrl>

class QLabel;
class QLineEdit;
class QPushButton;

// 접속할 엔진의 주소를 고르는 대화상자 (상태 표시줄의 엔진 표시를 누르면 열린다).
// 주소를 비워 두면 이 PC 의 엔진이다. Test 는 그 주소에 GET /system/info 를 보내 엔진이 답하는지만 본다.
// 저장과 재접속은 부른 쪽(MainWindow)이 한다.
class EngineConnectDialog : public QDialog {
    Q_OBJECT

public:
    explicit EngineConnectDialog(const QUrl& current, const QUrl& localDefault, QWidget* parent = nullptr);

    // 입력한 주소. 비워 두었으면 빈 QUrl (이 PC 의 엔진).
    QUrl enteredUrl() const;

    // "192.168.0.10", "192.168.0.10:8600", "http://host:8600" 을 받아 http://host:port 로 만든다.
    // 포트가 없으면 8600. 알아볼 수 없으면 빈 QUrl.
    static QUrl parseAddress(const QString& text);

private slots:
    void onTest();
    void onAccept();

private:
    QUrl m_localDefault;
    QLineEdit* m_addressEdit = nullptr;
    QPushButton* m_testButton = nullptr;
    QLabel* m_resultLabel = nullptr;
    QNetworkAccessManager m_network;
};

#endif // ENGINE_CONNECT_DIALOG_H

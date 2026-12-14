#ifndef EVENT_LOG_VIEW_H
#define EVENT_LOG_VIEW_H

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QTimer>
#include <QWidget>
#include "camera_event.h"

class CameraDirectory;
class EngineClient;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

// 이벤트 목록 화면. 모든 카메라의 이벤트(북마크, AI 이상 상황, AI 이벤트, 카메라가 보낸 이벤트)를 최근 것부터
// 표로 보여 주고, 줄을 두 번 누르면 그 시각의 재생으로 간다. 재생 탭의 타임라인 표시는 카메라 하나의 하루만
// 보여 주므로, "어제 어디서 무슨 일이 있었나"는 여기서 본다.
//
// 엔진에는 GET /events (cameraId 없이: 모든 카메라, 최근 것부터 많아야 1000건, topic 접두사)로 묻는다.
// 줄을 고르면 오른쪽에 그 이벤트의 내용 전체와, AI 분석이 낸 이벤트이면 그 캡처의 썸네일을 보여 준다
// (source 가 "capture=<id>": GET /captures/{id}/thumbnail).
// 카메라와 글자로 거르는 일은 받은 목록에서 한다. 보이는 동안 새 이벤트가 오면 2초 뒤에 다시 읽는다.
class EventLogView : public QWidget {
    Q_OBJECT

public:
    explicit EventLogView(QWidget* parent = nullptr);

    // 엔진 연결과 카메라 목록. 둘 다 이 화면보다 오래 살아야 한다.
    void setEngine(EngineClient* client, CameraDirectory* cameras);
    // 기간 목록의 index 번째(0: 1시간, 1: 24시간, 2: 7일, 3: 30일)를 고르고 읽는다. 실행 옵션 --events 용 (시험용).
    void showPeriod(int index);
    // 표에 보이는 줄(거른 결과)을 CSV 파일로 쓴다: 시각(현지), 카메라, 종류, 내용. Excel 이 한글을 읽도록
    // UTF-8 BOM 을 붙이고 줄 끝은 CRLF 다. 쓴 줄 수를 돌려주고, 실패하면 -1 과 error.
    int saveCsv(const QString& filePath, QString* error = nullptr) const;
    // 다음에 목록을 읽은 뒤 이 파일로 저장한다. 실행 옵션 --events-csv 용 (시험용).
    void saveCsvWhenLoaded(const QString& filePath) { m_pendingCsv = filePath; }

signals:
    // 이 카메라의 이 시각(이벤트보다 조금 앞)부터 재생해 달라.
    void playbackRequested(const QString& cameraId, const QDateTime& time);

protected:
    void showEvent(QShowEvent* event) override;

private:
    void reload();
    void fillTable();
    void refreshCameraList();
    void activateRow(int row);
    void onSaveCsv();
    void showDetail();
    void showPicture(const QByteArray& jpeg);
    QString kindText(const CameraEvent& event) const;

    static constexpr int MAX_EVENTS = 1000;   // 엔진이 한 번에 주는 최대

    EngineClient* m_client = nullptr;
    CameraDirectory* m_cameras = nullptr;
    QComboBox* m_periodCombo = nullptr;
    QComboBox* m_kindCombo = nullptr;
    QComboBox* m_cameraCombo = nullptr;
    QLineEdit* m_filterEdit = nullptr;
    QLabel* m_statusLabel = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_detailPicture = nullptr;
    QLabel* m_detailTitle = nullptr;
    QLabel* m_detailText = nullptr;
    QPushButton* m_detailPlay = nullptr;
    QPushButton* m_csvButton = nullptr;
    QString m_pendingCsv;             // --events-csv
    QString m_selectedId;             // 고른 이벤트 (다시 읽은 뒤에도 같은 줄을 고른다)
    qint64 m_detailCapture = 0;       // 지금 오른쪽에 보이는(또는 받고 있는) 캡처. 0 = 없음
    QHash<qint64, QByteArray> m_thumbnails;   // 받은 썸네일 (캡처 id → JPEG)
    QList<CameraEvent> m_events;      // 엔진에서 받은 것 (최근 것부터)
    QList<CameraEvent> m_shown;       // 표에 보이는 것 (줄 번호와 같은 순서)
    QTimer m_reloadTimer;             // 새 이벤트가 왔을 때 조금 모았다가 한 번 읽는다
    int m_serial = 0;
};

#endif // EVENT_LOG_VIEW_H

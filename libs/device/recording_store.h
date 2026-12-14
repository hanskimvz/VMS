#ifndef RECORDING_STORE_H
#define RECORDING_STORE_H

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include "recording_info.h"

// recordings 테이블: 녹화 세그먼트(파일 하나에 한 행)의 인덱스. 시각은 UTC.
// SQL 은 이 클래스 안에만 둔다. Database 가 연결을 열고 이 객체를 만들어 준다(Database::recordings()).
// 연결을 만든 스레드(엔진의 메인 스레드)에서만 쓴다.
class RecordingStore {
public:
    // Database 가 열려 있는 동안 true.
    bool isOpen() const { return m_db.isOpen(); }

    bool saveRecording(const RecordingInfo& recording);
    bool removeRecording(const QString& id);
    // 구간과 겹치는 세그먼트 전부(녹화 중인 것 포함), 시작 시각 순.
    QList<RecordingInfo> searchRecordings(const QString& cameraId,
                                           const QDateTime& startTime,
                                           const QDateTime& endTime);
    QList<RecordingInfo> getRecordingsForCamera(const QString& cameraId);
    // from 시각에 걸쳐 있거나 그 뒤에 시작하는 세그먼트를 시작 시각 순으로 limit 개. 재생이 다음에 읽을 파일을 찾는 데 쓴다.
    QList<RecordingInfo> nextRecordings(const QString& cameraId, const QDateTime& from, int limit);
    // 세그먼트 하나. 없으면 id 가 빈 값.
    RecordingInfo getRecording(const QString& id);
    // end_time 이 비어 있는 행. 녹화 중이거나, 엔진이 비정상 종료해 닫지 못한 세그먼트다.
    QList<RecordingInfo> getUnfinishedRecordings();

    // 저장 공간 관리용. 닫힌(end_time 이 있는) 세그먼트만 대상으로 한다.
    qint64 totalRecordingSize();
    int recordingCount();
    // 가장 오래된 것부터 limit 개. before 가 유효하면 그 시각보다 먼저 시작한 것만.
    QList<RecordingInfo> getOldestRecordings(int limit, const QDateTime& before = QDateTime());
    // 남아 있는 녹화 가운데 가장 이른 시작 시각 (녹화 중인 것도 센다). 녹화가 하나도 없으면 빈 값.
    QDateTime oldestRecordingStart();

private:
    friend class Database;
    RecordingStore() = default;
    void attach(const QSqlDatabase& db) { m_db = db; }
    void detach() { m_db = QSqlDatabase(); }

    QSqlDatabase m_db;
};

#endif // RECORDING_STORE_H

#ifndef CAPTURE_STORE_H
#define CAPTURE_STORE_H

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include "capture_info.h"

// captures 테이블(analysis.db): 주기적으로 남긴 프레임 한 장에 한 행. 키는 정수, 시각은 UTC 밀리초 정수.
// SQL 은 이 클래스 안에만 둔다. Database 가 연결을 열고 이 객체를 만들어 준다(Database::captures()).
// 연결을 만든 스레드(엔진의 메인 스레드)에서만 쓴다.
class CaptureStore {
public:
    bool isOpen() const { return m_db.isOpen(); }

    // 새 행을 넣고 DB 가 정한 키를 capture->id 에 적는다.
    bool addCapture(CaptureInfo* capture);
    // 없으면 id 가 0.
    CaptureInfo getCapture(qint64 id);
    // 구간 안의 캡처, 최근 것부터 limit 개. cameraId 가 비어 있으면 모든 카메라.
    QList<CaptureInfo> searchCaptures(const QString& cameraId, const QDateTime& from, const QDateTime& to, int limit);
    int captureCount();

    // --- 검색 ---
    static constexpr int MAX_SEARCH_ROWS = 5000;
    // 조건에 맞는 분석된(status = done) 캡처, 최근 것부터 maxRows 개.
    // 키워드는 captures_fts(FTS5)에서 찾는다: 낱말 단위이고 영어 어형은 줄여 맞춘다(walking = walks). 여러 낱말로 된
    // 키워드("air conditioner")는 그 순서로 붙어 있어야 한다. 키워드가 있으면 score(BM25, 클수록 잘 맞는다)를 채운다.
    // TODO(search): 벡터 검색을 넣으면 여기의 점수와 RRF 로 합친다.
    QList<CaptureInfo> findCaptures(const CaptureQuery& query, int maxRows);
    // 분석 결과 JSON 에서 키워드로 찾을 글을 뽑는다: 태그, 이벤트, 객체의 종류·행동·방향·속성 값, 장면의 장소·조명.
    static QString searchText(const QString& analysisJson);
    // 검색 조건으로 쓸 수 있는 객체 속성 이름 (objects 표의 열).
    static bool isSearchableAttribute(const QString& name);
    static QStringList searchableAttributes();

    // --- 분석 ---
    // 분석을 기다리는 캡처(status = queued 이고 분석용 이미지가 남아 있는 것), 오래된 것부터 limit 개.
    QList<CaptureInfo> queuedCaptures(int limit);
    int queuedCount();
    // 분석 결과를 적고 status 를 done 으로 바꾼다. objects 행도 함께 넣는다(한 트랜잭션).
    // 분석용 이미지 경로는 비운다(파일은 부른 쪽이 지운다).
    bool saveAnalysis(qint64 id, const CaptureAnalysis& analysis);
    bool setStatus(qint64 id, const QString& status);
    // captures.json (분석 결과 전체). 분석 전이면 빈 값.
    QString analysisJson(qint64 id);

    // 정리용. before 보다 오래된 행을 오래된 것부터 limit 개.
    QList<CaptureInfo> capturesBefore(const QDateTime& before, int limit);
    // before 보다 오래되었고 분석용 이미지가 아직 남아 있는 행.
    QList<CaptureInfo> capturesWithImageBefore(const QDateTime& before, int limit);
    bool removeCapture(qint64 id);
    // 분석용 이미지를 지웠음을 적는다. 아직 분석 전(queued)이었다면 status 는 skipped 가 된다.
    bool clearImagePath(qint64 id);

private:
    friend class Database;
    CaptureStore() = default;
    void attach(const QSqlDatabase& db) { m_db = db; }
    void detach() { m_db = QSqlDatabase(); }

    QSqlDatabase m_db;
};

#endif // CAPTURE_STORE_H

#ifndef QUERY_PARSE_H
#define QUERY_PARSE_H

#include <QJsonObject>
#include <QString>
#include <functional>

// 자연어 질의("어제 노란 옷 입은 남자")를 검색 조건으로 바꾼 결과. API 쪽(vms_engine_api)은 Analyzer 를 모르므로
// 이 값과 아래 함수 타입으로만 해석을 부탁한다(해석하는 쪽은 vms_analysis 의 QueryParser).
struct QueryParseResult {
    bool ok = false;
    int httpStatus = 502;       // 실패했을 때 API 가 답할 상태 코드
    QString errorCode;          // analyzer_off / analyzer_unreachable / analyzer_bad_answer / query_busy
    QString errorMessage;
    QJsonObject conditions;     // POST /search 의 본문과 같은 모양: from, to, cameraIds, objects, keywords
    QString freeText;           // 조건으로 옮기지 못한 나머지 뜻 (임베딩 검색용, 아직 쓰지 않는다)
    double confidence = -1;     // Analyzer 가 준 값 (0~1), 없으면 -1
    int latencyMs = 0;
};

using QueryParseCallback = std::function<void(const QueryParseResult&)>;
// query 를 해석하고, 끝나면 부른 스레드(메인)에서 callback 을 한 번 부른다.
using QueryParseFunction = std::function<void(const QString& query, QueryParseCallback callback)>;

#endif // QUERY_PARSE_H

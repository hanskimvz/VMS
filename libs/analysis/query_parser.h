#ifndef QUERY_PARSER_H
#define QUERY_PARSER_H

#include <QDateTime>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QStringList>

#include "query_parse.h"

class DeviceRegistry;

// 자연어 질의를 Analyzer 서비스의 /v1/parse_query 로 보내 검색 조건으로 바꾼다
// (doc/intelligent-vms-concept.md 5.4절, 계약은 7절).
//
//   요청: POST <analysis/analyzerUrl>/v1/parse_query
//         { query, now (ISO 8601, 이 PC 의 시간대), tz (IANA 이름), channels: [ { id, name } ] }
//   응답: { time: { from, to }, channel_ids: [], objects: [ { type, attributes, action, direction, region } ],
//           keywords: [], free_text, confidence }
//
// 답은 그대로 믿지 않고 readAnswer 가 POST /search 의 본문 모양으로 고쳐 쓴다:
//   - 시각이 없거나 틀리면 최근 DEFAULT_RANGE_DAYS 일, 92일보다 길면 끝에서부터 92일로 줄인다.
//   - 모르는 카메라 id, 검색할 수 없는 속성, "unknown" 값, 조건이 하나도 없는 객체는 뺀다(질의를 실패시키지 않는다).
// 주소가 비어 있으면 analyzer_off, 접속 실패·시간 초과·5xx 는 analyzer_unreachable, 읽을 수 없는 답은 analyzer_bad_answer.
//
// TODO(analyzer): 실제 Analyzer(LLM)가 준비되면 확인하고 정할 것.
//   1. 시간 제한. 질의 해석은 사람이 기다리는 요청이다. REQUEST_TIMEOUT_MS(30초)는 계약의 기본값이고,
//      텍스트 전용 작은 모델이면 2~3초가 목표다. 분석(analyze)이 GPU 를 차지하고 있을 때 얼마나 밀리는지 재 본다.
//   2. 어휘 검사. 지금은 type / action / 색 값이 enum 어휘(concept 6.1절)에 있는지 보지 않는다.
//      어휘 밖의 값은 매치가 0건이 될 뿐이지만, 모델이 자주 틀리면 여기서 걸러 keywords 로 돌린다.
//   3. free_text. /v1/embed 로 벡터를 받아 벡터 검색에 쓴다 (TODO(search)).
//   4. confidence 가 낮을 때 사용자에게 되묻거나 조건을 느슨하게 하는 일.
//   5. 같은 질의의 캐시 (now 가 들어가므로 "어제" 같은 말이 있으면 날짜가 바뀔 때 버려야 한다).
//
// 메인 스레드에서만 쓴다. registry 는 이 객체보다 오래 살아야 한다.
class QueryParser : public QObject {
    Q_OBJECT

public:
    static constexpr int REQUEST_TIMEOUT_MS = 30 * 1000;
    static constexpr int MAX_IN_FLIGHT = 4;
    static constexpr int DEFAULT_RANGE_DAYS = 30;
    static constexpr int MAX_RANGE_DAYS = 92;      // POST /search 의 한도와 같다

    explicit QueryParser(DeviceRegistry* registry, QObject* parent = nullptr);

    void parse(const QString& query, QueryParseCallback callback);

    // Analyzer 의 답을 검색 조건으로 바꾼다. knownCameraIds 에 없는 channel_ids 는 뺀다.
    static QueryParseResult readAnswer(const QJsonObject& answer, const QStringList& knownCameraIds, const QDateTime& now);

private:
    DeviceRegistry* m_registry;
    QNetworkAccessManager m_network;
    int m_inFlight = 0;
};

#endif // QUERY_PARSER_H

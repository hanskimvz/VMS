// ApiServer 의 검색 엔드포인트: 분석된 캡처를 조건으로 찾아 이벤트로 묶어 돌려준다 (doc/intelligent-vms-concept.md 5.4절).
#include "api_server.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QPromise>
#include <algorithm>
#include <memory>

#include "api_json.h"
#include "capture_store.h"
#include "database.h"
#include "device_registry.h"

namespace {

using Status = QHttpServerResponse::StatusCode;

constexpr int kDefaultLimit = 50;
constexpr int kMaxLimit = 200;
constexpr int kDefaultGroupSeconds = 90;     // 기본 캡처 간격(30초)의 3배: 한두 장 빠져도 같은 이벤트로 본다
constexpr int kMaxGroupSeconds = 3600;
constexpr int kMaxGroupCaptureIds = 200;   // 이벤트 하나가 응답에 싣는 캡처 id 의 수 (count 는 전체 수 그대로)
constexpr qint64 kMaxRangeMs = 92LL * 24 * 3600 * 1000;   // 한 번에 약 3개월까지

// 객체 조건 하나를 읽는다. 틀리면 error 를 채우고 false.
bool readObjectFilter(const QJsonValue& value, int index, CaptureObjectFilter* filter, QString* error) {
    const QString where = QString("objects[%1]").arg(index);
    if (!value.isObject()) {
        *error = where + " must be an object";
        return false;
    }
    const QJsonObject json = value.toObject();
    static const QStringList known{"type", "action", "direction", "region", "attributes"};
    for (auto it = json.constBegin(); it != json.constEnd(); ++it) {
        if (!known.contains(it.key())) {
            *error = QString("%1.%2 is not a known condition").arg(where, it.key());
            return false;
        }
        if (it.key() != "attributes" && !it.value().isString() && !it.value().isNull()) {
            *error = QString("%1.%2 must be a string").arg(where, it.key());
            return false;
        }
    }
    filter->type = json.value("type").toString().trimmed().toLower();
    filter->action = json.value("action").toString().trimmed().toLower();
    filter->direction = json.value("direction").toString().trimmed().toLower();
    filter->region = json.value("region").toString().trimmed().toLower();
    const QJsonObject attributes = json.value("attributes").toObject();
    for (auto it = attributes.constBegin(); it != attributes.constEnd(); ++it) {
        if (!CaptureStore::isSearchableAttribute(it.key())) {
            *error = QString("%1.attributes.%2 cannot be searched (use %3)")
                         .arg(where, it.key(), CaptureStore::searchableAttributes().join(", "));
            return false;
        }
        if (it.value().isNull()) {
            continue;
        }
        if (!it.value().isString()) {
            *error = QString("%1.attributes.%2 must be a string").arg(where, it.key());
            return false;
        }
        const QString wanted = it.value().toString().trimmed().toLower();
        // "unknown" 은 parse_query 가 모를 때 채우는 값이다. 조건으로 쓰지 않는다.
        if (!wanted.isEmpty() && wanted != "unknown") {
            filter->attributes.insert(it.key(), wanted);
        }
    }
    if (filter->type.isEmpty() && filter->action.isEmpty() && filter->direction.isEmpty()
        && filter->region.isEmpty() && filter->attributes.isEmpty()) {
        *error = where + " has no condition";
        return false;
    }
    return true;
}

} // namespace

// POST /api/v1/search
//
//   { "from": "...", "to": "...",                  필수 (ISO 8601). 한 번에 약 3개월까지
//     "cameraIds": ["..."],                         없거나 비면 모든 카메라
//     "objects": [ { "type": "person", "action": "walking", "direction": "...", "region": "...",
//                    "attributes": { "upper_color": "yellow", "gender": "male" } } ],
//                                                   조건마다 그것을 만족하는 객체가 그 캡처에 하나는 있어야 한다.
//                                                   attributes.color 는 차량 색과 사람의 상·하의 색 어디에든 맞으면 된다
//     "keywords": ["backpack"],                     모두 요약이나 태그·속성 값에 들어 있어야 한다 (낱말 단위, 영어 어형은
//                                                   줄여 맞춘다: walking = walks. "air conditioner" 처럼 여러 낱말이면 붙어 있어야 한다)
//     "sort": "time",                               "time"(기본, 최근 이벤트부터) | "relevance"(키워드에 잘 맞는 이벤트부터.
//                                                   키워드가 없으면 time 과 같다)
//     "lighting": "night", "locationType": "...", "crowdLevel": "...", "anomaly": true,   장면 조건 (선택)
//     "limit": 50, "groupSeconds": 90 }             이벤트 수 한도, 같은 카메라에서 이 간격 안의 매치는 한 이벤트로 묶는다 (0 = 묶지 않음)
//
// 응답: { "items": [ { cameraId, start, end, count, capture: {대표 캡처}, objects: [대표 캡처의 객체들(bbox 포함)],
//                      captureIds: [묶인 캡처의 id, 이른 것부터. 많으면 앞의 kMaxGroupCaptureIds 개만; 전체 수는 count],
//                      score (키워드가 있을 때만: 그 이벤트의 캡처 가운데 가장 높은 BM25 점수, 클수록 잘 맞는다) } ],
//         "matchedCaptures": n, "truncated": bool }   truncated: 매치가 너무 많아 오래된 쪽이 잘렸다
//
// 요청의 모양은 Analyzer 의 /v1/parse_query 응답(time, channel_ids, objects, keywords)을 따랐다.
// 자연어 질의는 아래의 POST /search/query 가 받아 조건으로 바꾼 뒤 같은 검색(searchResponse)을 돌린다.
// TODO(search): 점수는 키워드(FTS5 BM25)뿐이다. 벡터 검색을 넣으면 RRF 로 합친 값을 score 에 넣고,
//   객체 조건만 있는 질의에도 점수(조건이 얼마나 맞는지)를 준다.
QHttpServerResponse ApiServer::handleSearch(const QHttpServerRequest& request) {
    if (auto denied = authorize(request, UserRole::Operator)) {
        return std::move(*denied);
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        return std::move(*bodyError);
    }
    return searchResponse(*body);
}

// POST /api/v1/search/query   자연어 검색
//
//   { "query": "어제 노란 옷 입고 걸어가는 남자",   필수, 500자까지
//     "limit": 50, "groupSeconds": 90, "sort": "time" }   POST /search 와 같다 (선택)
//
// 질의를 Analyzer 의 /v1/parse_query 로 조건으로 바꾸고(QueryParser) 같은 검색을 돌린다.
// 응답: POST /search 의 응답 + "query" + "interpreted": { from, to, cameraIds, objects, keywords } (실제로 쓴 조건.
//       화면이 "이렇게 이해했다"를 보여 주고 사용자가 고쳐 다시 찾을 수 있게) + "freeText", "confidence"(없으면 빠진다).
// 오류: analyzer_off (503, Analyzer 주소가 없다), analyzer_unreachable (502), analyzer_bad_answer (502), query_busy (503).
//
// TODO(analyzer): 해석된 조건이 0건이면 조건을 느슨하게(색만 빼기 등) 다시 찾아 보는 일, free_text 의 임베딩 검색,
//   상위 결과를 /v1/verify 로 다시 확인하는 일은 실제 Analyzer 가 생긴 뒤에 붙인다.
QFuture<QHttpServerResponse> ApiServer::handleSearchQuery(const QHttpServerRequest& request) {
    auto promise = std::make_shared<QPromise<QHttpServerResponse>>();
    promise->start();
    QFuture<QHttpServerResponse> future = promise->future();
    const auto respond = [promise](QHttpServerResponse&& response) {
        promise->addResult(std::move(response));
        promise->finish();
    };

    if (auto denied = authorize(request, UserRole::Operator)) {
        respond(std::move(*denied));
        return future;
    }
    std::optional<QHttpServerResponse> bodyError;
    const auto body = readJsonBody(request, &bodyError);
    if (!body) {
        respond(std::move(*bodyError));
        return future;
    }
    const QString query = body->value("query").toString().trimmed();
    if (query.isEmpty() || query.size() > 500) {
        respond(errorResponse(Status::BadRequest, "invalid_search", "query is required (at most 500 characters)"));
        return future;
    }
    if (!m_queryParser) {
        respond(errorResponse(Status::NotFound, "not_available", "Natural-language search is not available in this engine"));
        return future;
    }
    const QJsonObject options = *body;
    m_queryParser(query, [this, respond, query, options](const QueryParseResult& parsed) {
        if (!parsed.ok) {
            respond(errorResponse(static_cast<Status>(parsed.httpStatus), parsed.errorCode, parsed.errorMessage));
            return;
        }
        QJsonObject conditions = parsed.conditions;
        for (const char* key : {"limit", "groupSeconds", "sort"}) {
            if (options.contains(QLatin1String(key))) {
                conditions.insert(QLatin1String(key), options.value(QLatin1String(key)));
            }
        }
        QJsonObject extra{{"query", query}, {"interpreted", parsed.conditions}};
        if (!parsed.freeText.isEmpty()) {
            extra.insert("freeText", parsed.freeText);
        }
        if (parsed.confidence >= 0) {
            extra.insert("confidence", parsed.confidence);
        }
        respond(searchResponse(conditions, extra));
    });
    return future;
}

QHttpServerResponse ApiServer::searchResponse(const QJsonObject& conditions, const QJsonObject& extra) {
    const QJsonObject* body = &conditions;
    const auto bad = [](const QString& message) {
        return errorResponse(Status::BadRequest, "invalid_search", message);
    };

    CaptureQuery query;
    query.from = ApiJson::parseTime(body->value("from").toString());
    query.to = ApiJson::parseTime(body->value("to").toString());
    if (!query.from.isValid() || !query.to.isValid() || query.to <= query.from) {
        return errorResponse(Status::BadRequest, "invalid_time_range",
                             "from and to are required (ISO 8601), to later than from");
    }
    if (query.from.msecsTo(query.to) > kMaxRangeMs) {
        return errorResponse(Status::BadRequest, "invalid_time_range", "the range can be at most 92 days");
    }
    const QJsonArray cameraIds = body->value("cameraIds").toArray();
    for (const QJsonValue& id : cameraIds) {
        if (!id.toString().isEmpty()) {
            query.cameraIds.append(id.toString());
        }
    }
    if (body->contains("objects") && !body->value("objects").isArray()) {
        return bad("objects must be an array");
    }
    const QJsonArray objects = body->value("objects").toArray();
    if (objects.size() > 8) {
        return bad("at most 8 object conditions");
    }
    for (int i = 0; i < objects.size(); ++i) {
        CaptureObjectFilter filter;
        QString error;
        if (!readObjectFilter(objects.at(i), i, &filter, &error)) {
            return bad(error);
        }
        query.objects.append(filter);
    }
    const QJsonArray keywords = body->value("keywords").toArray();
    if (keywords.size() > 16) {
        return bad("at most 16 keywords");
    }
    for (const QJsonValue& keyword : keywords) {
        const QString word = keyword.toString().trimmed();
        if (!word.isEmpty()) {
            query.keywords.append(word);
        }
    }
    query.lighting = body->value("lighting").toString().trimmed().toLower();
    query.locationType = body->value("locationType").toString().trimmed().toLower();
    query.crowdLevel = body->value("crowdLevel").toString().trimmed().toLower();
    if (body->value("anomaly").isBool()) {
        query.anomaly = body->value("anomaly").toBool() ? 1 : 0;
    }

    const int limit = body->contains("limit") ? body->value("limit").toInt(-1) : kDefaultLimit;
    const int groupSeconds = body->contains("groupSeconds") ? body->value("groupSeconds").toInt(-1) : kDefaultGroupSeconds;
    if (limit < 1 || limit > kMaxLimit) {
        return bad(QString("limit must be a number from 1 to %1").arg(kMaxLimit));
    }
    const QString sort = body->value("sort").toString("time");
    if (sort != "time" && sort != "relevance") {
        return bad("sort must be \"time\" or \"relevance\"");
    }
    if (groupSeconds < 0 || groupSeconds > kMaxGroupSeconds) {
        return bad(QString("groupSeconds must be a number from 0 to %1").arg(kMaxGroupSeconds));
    }

    CaptureStore* store = m_registry->database()->captures();
    const QList<CaptureInfo> matches = store->findCaptures(query, CaptureStore::MAX_SEARCH_ROWS);   // 최근 것부터

    // 같은 카메라에서 시간이 이어지는 매치를 이벤트 하나로 묶는다. 대표는 그 이벤트의 첫(가장 이른) 캡처다:
    // 눌렀을 때 일이 시작되는 곳부터 재생되도록.
    struct Group {
        QString cameraId;
        CaptureInfo first;     // 가장 이른 캡처
        QDateTime end;         // 가장 늦은 캡처의 시각
        int count = 0;
        double score = 0;      // 묶인 캡처 가운데 가장 높은 점수
        QList<qint64> ids;     // 묶인 캡처, 늦은 것부터 (matches 의 순서)
    };
    QList<Group> groups;
    QHash<QString, int> openGroup;   // 카메라 → 지금 이어 붙이고 있는 이벤트
    const qint64 gapMs = qint64(groupSeconds) * 1000;
    for (const CaptureInfo& capture : matches) {
        const auto open = openGroup.constFind(capture.cameraId);
        if (open != openGroup.constEnd() && gapMs > 0
            && capture.time.msecsTo(groups[*open].first.time) <= gapMs) {
            Group& group = groups[*open];
            group.first = capture;   // 최근 것부터 오므로 뒤에 오는 것이 더 이르다
            group.score = qMax(group.score, capture.score);
            group.ids.append(capture.id);
            ++group.count;
            continue;
        }
        Group group;
        group.cameraId = capture.cameraId;
        group.first = capture;
        group.end = capture.time;
        group.count = 1;
        group.score = capture.score;
        group.ids.append(capture.id);
        openGroup.insert(capture.cameraId, int(groups.size()));
        groups.append(group);
    }
    // 이벤트의 끝 시각이 늦은 것부터 (groups 는 이미 그 순서로 만들어졌다).
    const bool scored = !query.keywords.isEmpty();
    if (scored && sort == "relevance") {
        // 점수가 같으면 최근 것이 먼저 남도록 순서를 지키는 정렬을 쓴다.
        std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.score > b.score; });
    }

    QJsonArray items;
    for (const Group& group : std::as_const(groups)) {
        if (items.size() >= limit) {
            break;
        }
        const QJsonObject analysis = QJsonDocument::fromJson(store->analysisJson(group.first.id).toUtf8()).object();
        QJsonObject item{
            {"cameraId", group.cameraId},
            {"start", ApiJson::time(group.first.time)},
            {"end", ApiJson::time(group.end)},
            {"count", group.count},
            {"capture", ApiJson::capture(group.first)},
            {"objects", analysis.value("objects").toArray()},
        };
        // 상세 화면이 이벤트의 캡처를 차례로 넘겨 볼 수 있게 id 를 이른 것부터 준다 (그림과 분석은 GET /captures/{id}).
        QJsonArray ids;
        for (qsizetype i = group.ids.size() - 1; i >= 0 && ids.size() < kMaxGroupCaptureIds; --i) {
            ids.append(group.ids.at(i));
        }
        item.insert("captureIds", ids);
        if (scored) {
            item.insert("score", group.score);
        }
        items.append(item);
    }
    QJsonObject response = extra;
    response.insert("items", items);
    response.insert("matchedCaptures", int(matches.size()));
    response.insert("truncated", matches.size() >= CaptureStore::MAX_SEARCH_ROWS || groups.size() > limit);
    return QHttpServerResponse(response);
}

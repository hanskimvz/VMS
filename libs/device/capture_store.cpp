#include "capture_store.h"
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QTimeZone>
#include <QVariant>

namespace {

const char kColumns[] = "id, camera_id, ts_ms, frame_w, frame_h, source, image_path, thumb_path, status, summary";

// captures 를 c 로 부르는 질의용 (captures_fts 에도 summary 열이 있어 이름만으로는 가릴 수 없다).
const char kColumnsC[] = "c.id, c.camera_id, c.ts_ms, c.frame_w, c.frame_h, c.source, c.image_path, c.thumb_path, c.status, c.summary";

// 키워드들을 FTS5 질의로: 낱말(구)마다 따옴표로 싸고 AND 로 잇는다. 따옴표 안에서는 FTS5 의 연산자가 뜻을 잃는다.
QString ftsQuery(const QStringList& keywords) {
    QStringList phrases;
    for (const QString& keyword : keywords) {
        QString text = keyword.trimmed();
        text.remove('"');
        if (!text.isEmpty()) {
            phrases << ('"' + text + '"');
        }
    }
    return phrases.join(" AND ");
}

CaptureInfo readRow(const QSqlQuery& query) {
    CaptureInfo info;
    info.id = query.value(0).toLongLong();
    info.cameraId = query.value(1).toString();
    info.time = QDateTime::fromMSecsSinceEpoch(query.value(2).toLongLong(), QTimeZone::UTC);
    info.width = query.value(3).toInt();
    info.height = query.value(4).toInt();
    info.source = query.value(5).toString();
    info.imagePath = query.value(6).toString();
    info.thumbPath = query.value(7).toString();
    info.status = query.value(8).toString();
    info.summary = query.value(9).toString();
    return info;
}

QList<CaptureInfo> readAll(QSqlQuery& query) {
    QList<CaptureInfo> captures;
    if (!query.exec()) {
        qWarning() << "Capture query failed:" << query.lastError().text();
        return captures;
    }
    while (query.next()) {
        captures.append(readRow(query));
    }
    return captures;
}

} // namespace

bool CaptureStore::addCapture(CaptureInfo* capture) {
    QSqlQuery query(m_db);
    query.prepare("INSERT INTO captures (camera_id, ts_ms, frame_w, frame_h, source, image_path, thumb_path, status) "
                  "VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    query.addBindValue(capture->cameraId);
    query.addBindValue(capture->time.toMSecsSinceEpoch());
    query.addBindValue(capture->width);
    query.addBindValue(capture->height);
    query.addBindValue(capture->source);
    query.addBindValue(capture->imagePath.isEmpty() ? QVariant() : QVariant(capture->imagePath));
    query.addBindValue(capture->thumbPath);
    query.addBindValue(capture->status.isEmpty() ? QStringLiteral("queued") : capture->status);
    if (!query.exec()) {
        qWarning() << "Failed to save capture:" << query.lastError().text();
        return false;
    }
    capture->id = query.lastInsertId().toLongLong();
    return true;
}

CaptureInfo CaptureStore::getCapture(qint64 id) {
    QSqlQuery query(m_db);
    query.prepare(QString("SELECT %1 FROM captures WHERE id = ?").arg(kColumns));
    query.addBindValue(id);
    return query.exec() && query.next() ? readRow(query) : CaptureInfo();
}

QList<CaptureInfo> CaptureStore::searchCaptures(const QString& cameraId, const QDateTime& from, const QDateTime& to, int limit) {
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    query.prepare(QString("SELECT %1 FROM captures WHERE ts_ms >= ? AND ts_ms < ? %2 ORDER BY ts_ms DESC, id DESC LIMIT ?")
                      .arg(kColumns, cameraId.isEmpty() ? QString() : QStringLiteral("AND camera_id = ?")));
    query.addBindValue(from.toMSecsSinceEpoch());
    query.addBindValue(to.toMSecsSinceEpoch());
    if (!cameraId.isEmpty()) {
        query.addBindValue(cameraId);
    }
    query.addBindValue(limit);
    return readAll(query);
}

int CaptureStore::captureCount() {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM captures") && query.next() ? query.value(0).toInt() : 0;
}

QStringList CaptureStore::searchableAttributes() {
    return {"gender", "age_group", "upper_color", "upper_type", "lower_color", "lower_type", "vehicle_type", "color"};
}

bool CaptureStore::isSearchableAttribute(const QString& name) {
    return searchableAttributes().contains(name);
}

QString CaptureStore::searchText(const QString& analysisJson) {
    const QJsonObject root = QJsonDocument::fromJson(analysisJson.toUtf8()).object();
    QStringList words;
    const auto add = [&words](const QJsonValue& value) {
        QString text = value.toString().trimmed();
        if (text.isEmpty() || text == "unknown" || text == "none") {
            return;
        }
        text.replace('_', ' ');   // left_to_right, parking_lot
        if (!words.contains(text)) {
            words << text;
        }
    };
    const auto addAll = [&add](const QJsonValue& value) {
        if (value.isArray()) {
            const QJsonArray array = value.toArray();
            for (const QJsonValue& item : array) {
                add(item);
            }
        } else {
            add(value);
        }
    };
    addAll(root.value("tags"));
    addAll(root.value("events"));
    const QJsonObject scene = root.value("scene").toObject();
    add(scene.value("location_type"));
    add(scene.value("lighting"));
    const QJsonArray objects = root.value("objects").toArray();
    for (const QJsonValue& value : objects) {
        const QJsonObject object = value.toObject();
        add(object.value("type"));
        add(object.value("action"));
        add(object.value("direction"));
        const QJsonObject attributes = object.value("attributes").toObject();
        for (auto it = attributes.constBegin(); it != attributes.constEnd(); ++it) {
            addAll(it.value());   // 글자 하나이거나 목록(accessories)
        }
    }
    return words.join(' ');
}

QList<CaptureInfo> CaptureStore::findCaptures(const CaptureQuery& search, int maxRows) {
    // 열 이름은 모두 이 함수 안의 고정 글자다(속성 이름은 searchableAttributes 로 걸렀다). 값은 전부 바인딩한다.
    const QString match = ftsQuery(search.keywords);
    QString sql;
    QVariantList values;
    if (match.isEmpty()) {
        sql = QString("SELECT %1, 0 FROM captures c WHERE c.status = 'done'").arg(kColumnsC);
    } else {
        // bm25: 작을수록(더 음수일수록) 잘 맞는다. 요약에 든 낱말에 태그의 두 배 무게를 준다.
        sql = QString("SELECT %1, -bm25(captures_fts, 2.0, 1.0) FROM captures_fts JOIN captures c ON c.id = captures_fts.rowid "
                      "WHERE captures_fts MATCH ? AND c.status = 'done'").arg(kColumnsC);
        values << match;
    }
    sql += " AND c.ts_ms >= ? AND c.ts_ms < ?";
    values << search.from.toMSecsSinceEpoch() << search.to.toMSecsSinceEpoch();

    if (!search.cameraIds.isEmpty()) {
        sql += QString(" AND c.camera_id IN (%1)").arg(QStringList(search.cameraIds.size(), "?").join(','));
        for (const QString& id : search.cameraIds) {
            values << id;
        }
    }
    const auto sceneCondition = [&](const char* column, const QString& value) {
        if (!value.isEmpty()) {
            sql += QString(" AND c.%1 = ?").arg(QLatin1String(column));
            values << value;
        }
    };
    sceneCondition("lighting", search.lighting);
    sceneCondition("location_type", search.locationType);
    sceneCondition("crowd_level", search.crowdLevel);
    if (search.anomaly >= 0) {
        sql += " AND c.anomaly = ?";
        values << search.anomaly;
    }
    for (const CaptureObjectFilter& filter : search.objects) {
        QString inner = "SELECT 1 FROM objects o WHERE o.capture_id = c.id";
        const auto objectCondition = [&](const char* column, const QString& value) {
            if (!value.isEmpty()) {
                inner += QString(" AND o.%1 = ?").arg(QLatin1String(column));
                values << value;
            }
        };
        objectCondition("type", filter.type);
        objectCondition("action", filter.action);
        objectCondition("direction", filter.direction);
        objectCondition("region", filter.region);
        for (auto it = filter.attributes.constBegin(); it != filter.attributes.constEnd(); ++it) {
            if (!isSearchableAttribute(it.key())) {
                continue;
            }
            if (it.key() == "color") {
                // "노란 옷"처럼 어느 색인지 가리지 않는 조건: 차량 색, 상의, 하의 어디에든 맞으면 된다.
                inner += " AND (o.color = ? OR o.upper_color = ? OR o.lower_color = ?)";
                values << it.value() << it.value() << it.value();
            } else {
                inner += QString(" AND o.%1 = ?").arg(it.key());
                values << it.value();
            }
        }
        sql += QString(" AND EXISTS (%1)").arg(inner);
    }
    sql += " ORDER BY c.ts_ms DESC, c.id DESC LIMIT ?";
    values << maxRows;

    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    query.prepare(sql);
    for (const QVariant& value : std::as_const(values)) {
        query.addBindValue(value);
    }
    QList<CaptureInfo> captures;
    if (!query.exec()) {
        qWarning() << "Capture search failed:" << query.lastError().text();
        return captures;
    }
    while (query.next()) {
        CaptureInfo info = readRow(query);
        info.score = query.value(10).toDouble();
        captures.append(info);
    }
    return captures;
}

QList<CaptureInfo> CaptureStore::queuedCaptures(int limit) {
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    query.prepare(QString("SELECT %1 FROM captures WHERE status = 'queued' AND image_path IS NOT NULL "
                          "ORDER BY ts_ms, id LIMIT ?").arg(kColumns));
    query.addBindValue(limit);
    return readAll(query);
}

int CaptureStore::queuedCount() {
    QSqlQuery query(m_db);
    return query.exec("SELECT COUNT(*) FROM captures WHERE status = 'queued' AND image_path IS NOT NULL") && query.next()
        ? query.value(0).toInt() : 0;
}

bool CaptureStore::saveAnalysis(qint64 id, const CaptureAnalysis& analysis) {
    if (!m_db.transaction()) {
        qWarning() << "Failed to save analysis:" << m_db.lastError().text();
        return false;
    }
    const auto text = [](const QString& value) { return value.isEmpty() ? QVariant() : QVariant(value); };
    QSqlQuery query(m_db);
    query.prepare("UPDATE captures SET status = 'done', image_path = NULL, summary = ?, location_type = ?, lighting = ?, "
                  "crowd_level = ?, anomaly = ?, json = ?, schema_version = ?, model = ?, prompt_version = ?, latency_ms = ? "
                  "WHERE id = ?");
    query.addBindValue(analysis.summary);
    query.addBindValue(text(analysis.locationType));
    query.addBindValue(text(analysis.lighting));
    query.addBindValue(text(analysis.crowdLevel));
    query.addBindValue(analysis.anomaly ? 1 : 0);
    query.addBindValue(analysis.json);
    query.addBindValue(analysis.schemaVersion);
    query.addBindValue(text(analysis.model));
    query.addBindValue(text(analysis.promptVersion));
    query.addBindValue(analysis.latencyMs);
    query.addBindValue(id);
    bool ok = query.exec() && query.numRowsAffected() == 1;
    if (ok) {
        query.prepare("DELETE FROM objects WHERE capture_id = ?");   // 다시 분석한 경우
        query.addBindValue(id);
        ok = query.exec();
    }
    if (ok) {
        query.prepare("DELETE FROM captures_fts WHERE rowid = ?");
        query.addBindValue(id);
        ok = query.exec();
    }
    if (ok) {
        query.prepare("INSERT INTO captures_fts (rowid, summary, tags) VALUES (?, ?, ?)");
        query.addBindValue(id);
        query.addBindValue(analysis.summary);
        query.addBindValue(searchText(analysis.json));
        ok = query.exec();
    }
    if (ok) {
        query.prepare("INSERT INTO objects (capture_id, type, count, action, direction, region, bbox_x, bbox_y, bbox_w, bbox_h, "
                      "gender, age_group, upper_color, upper_type, lower_color, lower_type, vehicle_type, color, attrs_json) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        for (const CaptureObject& object : analysis.objects) {
            const auto box = [&object](int value) { return object.hasBox ? QVariant(value) : QVariant(); };
            query.addBindValue(id);
            query.addBindValue(object.type);
            query.addBindValue(object.count);
            query.addBindValue(text(object.action));
            query.addBindValue(text(object.direction));
            query.addBindValue(text(object.region));
            query.addBindValue(box(object.x));
            query.addBindValue(box(object.y));
            query.addBindValue(box(object.w));
            query.addBindValue(box(object.h));
            query.addBindValue(text(object.gender));
            query.addBindValue(text(object.ageGroup));
            query.addBindValue(text(object.upperColor));
            query.addBindValue(text(object.upperType));
            query.addBindValue(text(object.lowerColor));
            query.addBindValue(text(object.lowerType));
            query.addBindValue(text(object.vehicleType));
            query.addBindValue(text(object.color));
            query.addBindValue(text(object.attributesJson));
            ok = query.exec();
            if (!ok) {
                break;
            }
        }
    }
    if (!ok) {
        qWarning() << "Failed to save analysis of capture" << id << ":" << query.lastError().text();
        query.finish();
        m_db.rollback();
        return false;
    }
    query.finish();
    return m_db.commit();
}

bool CaptureStore::setStatus(qint64 id, const QString& status) {
    QSqlQuery query(m_db);
    query.prepare("UPDATE captures SET status = ? WHERE id = ?");
    query.addBindValue(status);
    query.addBindValue(id);
    return query.exec();
}

QString CaptureStore::analysisJson(qint64 id) {
    QSqlQuery query(m_db);
    query.prepare("SELECT json FROM captures WHERE id = ?");
    query.addBindValue(id);
    return query.exec() && query.next() ? query.value(0).toString() : QString();
}

QList<CaptureInfo> CaptureStore::capturesBefore(const QDateTime& before, int limit) {
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    query.prepare(QString("SELECT %1 FROM captures WHERE ts_ms < ? ORDER BY ts_ms LIMIT ?").arg(kColumns));
    query.addBindValue(before.toMSecsSinceEpoch());
    query.addBindValue(limit);
    return readAll(query);
}

QList<CaptureInfo> CaptureStore::capturesWithImageBefore(const QDateTime& before, int limit) {
    QSqlQuery query(m_db);
    query.setForwardOnly(true);
    query.prepare(QString("SELECT %1 FROM captures WHERE ts_ms < ? AND image_path IS NOT NULL ORDER BY ts_ms LIMIT ?").arg(kColumns));
    query.addBindValue(before.toMSecsSinceEpoch());
    query.addBindValue(limit);
    return readAll(query);
}

bool CaptureStore::removeCapture(qint64 id) {
    QSqlQuery query(m_db);
    // 파일이 달라질 일은 없지만 외래 키 설정에 기대지 않고 직접 지운다.
    query.prepare("DELETE FROM objects WHERE capture_id = ?");
    query.addBindValue(id);
    query.exec();
    query.prepare("DELETE FROM captures_fts WHERE rowid = ?");
    query.addBindValue(id);
    query.exec();
    query.prepare("DELETE FROM captures WHERE id = ?");
    query.addBindValue(id);
    return query.exec();
}

bool CaptureStore::clearImagePath(qint64 id) {
    QSqlQuery query(m_db);
    query.prepare("UPDATE captures SET image_path = NULL, "
                  "status = CASE WHEN status = 'queued' THEN 'skipped' ELSE status END WHERE id = ?");
    query.addBindValue(id);
    return query.exec();
}

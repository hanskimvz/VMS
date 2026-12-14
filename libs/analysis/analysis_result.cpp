#include "analysis_result.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

QString word(const QJsonValue& value) {
    return value.toString().trimmed().toLower();
}

bool wholeNumber(const QJsonValue& value, int* out) {
    if (!value.isDouble()) {
        return false;
    }
    *out = int(value.toDouble() + (value.toDouble() >= 0 ? 0.5 : -0.5));
    return true;
}

} // namespace

QString AnalysisResult::regionOf(int x, int y, int w, int h, int frameWidth, int frameHeight) {
    static const char* const names[3][3] = {
        {"top_left", "top", "top_right"},
        {"left", "center", "right"},
        {"bottom_left", "bottom", "bottom_right"},
    };
    const int column = qBound(0, (x + w / 2) * 3 / qMax(1, frameWidth), 2);
    const int row = qBound(0, (y + h / 2) * 3 / qMax(1, frameHeight), 2);
    return QString::fromLatin1(names[row][column]);
}

bool AnalysisResult::parse(const QByteArray& body, int frameWidth, int frameHeight, CaptureAnalysis* analysis, QString* error) {
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(body, &parseError);
    if (!document.isObject()) {
        *error = "the answer is not a JSON object: " + parseError.errorString();
        return false;
    }
    QJsonObject root = document.object();
    if (root.value("schema_version").toInt() != SCHEMA_VERSION) {
        *error = QString("schema_version must be %1").arg(SCHEMA_VERSION);
        return false;
    }
    const QJsonObject frame = root.value("frame").toObject();
    if (frame.value("width").toInt() != frameWidth || frame.value("height").toInt() != frameHeight) {
        // bbox 좌표의 기준이 보낸 이미지가 아니면 좌표를 쓸 수 없다.
        *error = QString("frame is %1x%2 but the image sent was %3x%4")
                     .arg(frame.value("width").toInt()).arg(frame.value("height").toInt()).arg(frameWidth).arg(frameHeight);
        return false;
    }
    const QJsonObject scene = root.value("scene").toObject();
    CaptureAnalysis result;
    result.summary = scene.value("summary").toString().trimmed();
    if (result.summary.isEmpty()) {
        *error = "scene.summary is missing";
        return false;
    }
    if (!root.value("objects").isArray()) {
        *error = "objects must be an array";
        return false;
    }
    result.locationType = word(scene.value("location_type"));
    result.lighting = word(scene.value("lighting"));
    result.crowdLevel = word(scene.value("crowd_level"));
    result.anomaly = root.value("anomaly").toObject().value("flag").toBool();
    result.schemaVersion = SCHEMA_VERSION;
    const QJsonObject model = root.value("model").toObject();
    result.model = model.value("name").toString();
    result.promptVersion = model.value("prompt_version").toString();
    result.latencyMs = model.value("latency_ms").toInt();

    QJsonArray objects = root.value("objects").toArray();
    for (int i = 0; i < objects.size(); ++i) {
        QJsonObject item = objects.at(i).toObject();
        CaptureObject object;
        object.type = word(item.value("type"));
        if (object.type.isEmpty()) {
            *error = QString("objects[%1].type is missing").arg(i);
            return false;
        }
        object.count = qMax(1, item.value("count").toInt(1));
        object.action = word(item.value("action"));
        object.direction = word(item.value("direction"));
        object.region = word(item.value("region"));

        const QJsonObject box = item.value("bbox").toObject();
        int x = 0, y = 0, w = 0, h = 0;
        if (wholeNumber(box.value("x"), &x) && wholeNumber(box.value("y"), &y)
            && wholeNumber(box.value("w"), &w) && wholeNumber(box.value("h"), &h)
            && w > 0 && h > 0 && x >= 0 && y >= 0 && x + w <= frameWidth && y + h <= frameHeight) {
            object.hasBox = true;
            object.x = x;
            object.y = y;
            object.w = w;
            object.h = h;
            object.region = regionOf(x, y, w, h, frameWidth, frameHeight);
            item.insert("region", object.region);
        } else if (!item.value("bbox").isNull() && !item.value("bbox").isUndefined()) {
            item.insert("bbox", QJsonValue::Null);   // 이미지 밖이거나 형식이 틀린 좌표는 쓰지 않는다
        }

        const QJsonObject attributes = item.value("attributes").toObject();
        object.gender = word(attributes.value("gender"));
        object.ageGroup = word(attributes.value("age_group"));
        object.upperColor = word(attributes.value("upper_color"));
        object.upperType = word(attributes.value("upper_type"));
        object.lowerColor = word(attributes.value("lower_color"));
        object.lowerType = word(attributes.value("lower_type"));
        object.vehicleType = word(attributes.value("vehicle_type"));
        object.color = word(attributes.value("color"));
        if (!attributes.isEmpty()) {
            object.attributesJson = QString::fromUtf8(QJsonDocument(attributes).toJson(QJsonDocument::Compact));
        }
        objects.replace(i, item);
        result.objects.append(object);
    }
    root.insert("objects", objects);
    result.json = QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
    *analysis = result;
    return true;
}

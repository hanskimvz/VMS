#include "onvif_metadata_parser.h"
#include <QTimeZone>
#include <QXmlStreamReader>

namespace {

const QByteArray kRootName = QByteArrayLiteral("MetadataStream");

bool isNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
        || c == '_' || c == '-' || c == '.';
}

// "</tt:MetadataStream>" 또는 "</MetadataStream>" 의 끝(닫는 '>' 다음) 위치. 없으면 -1.
// 네임스페이스 접두사는 카메라마다 다르므로 고정 문자열로 찾지 않는다.
int findDocumentEnd(const QByteArray& buf) {
    int from = 0;
    while (true) {
        const int at = buf.indexOf(kRootName, from);
        if (at < 0) {
            return -1;
        }
        int after = at + kRootName.size();
        from = after;

        // 이름 뒤: 공백 후 '>' 여야 한다.
        while (after < buf.size() && (buf[after] == ' ' || buf[after] == '\t' || buf[after] == '\r' || buf[after] == '\n')) {
            ++after;
        }
        if (after >= buf.size() || buf[after] != '>') {
            continue;
        }

        // 이름 앞: [접두사:] 를 건너뛰면 "</" 여야 한다.
        int before = at - 1;
        if (before >= 0 && buf[before] == ':') {
            --before;
            while (before >= 0 && isNameChar(buf[before])) {
                --before;
            }
        }
        if (before >= 1 && buf[before] == '/' && buf[before - 1] == '<') {
            return after + 1;
        }
    }
}

// 여는 루트 태그("<tt:MetadataStream ...>")의 '<' 위치. 없으면 -1.
int findDocumentStart(const QByteArray& buf, int end) {
    int from = 0;
    while (true) {
        const int at = buf.indexOf(kRootName, from);
        if (at < 0 || at >= end) {
            return -1;
        }
        from = at + kRootName.size();

        int before = at - 1;
        if (before >= 0 && buf[before] == ':') {
            --before;
            while (before >= 0 && isNameChar(buf[before])) {
                --before;
            }
        }
        if (before >= 0 && buf[before] == '<') {
            return before;
        }
    }
}

void appendItem(QString& target, const QXmlStreamAttributes& attrs) {
    const QString name = attrs.value(QLatin1String("Name")).toString();
    const QString value = attrs.value(QLatin1String("Value")).toString();
    if (name.isEmpty()) {
        return;
    }
    if (!target.isEmpty()) {
        target += QLatin1Char(';');
    }
    target += name + QLatin1Char('=') + value;
}

} // namespace

void OnvifMetadataParser::reset() {
    m_buffer.clear();
}

QList<CameraEvent> OnvifMetadataParser::feed(const QByteArray& chunk) {
    QList<CameraEvent> events;
    m_buffer.append(chunk);

    while (true) {
        const int end = findDocumentEnd(m_buffer);
        if (end < 0) {
            break;
        }
        const int start = findDocumentStart(m_buffer, end);
        if (start >= 0) {
            ++m_documentCount;
            events.append(parseDocument(m_buffer.mid(start, end - start)));
        }
        m_buffer.remove(0, end);
    }

    if (m_buffer.size() > MAX_BUFFER_BYTES) {
        ++m_parseErrorCount;
        m_buffer.clear();
    }

    return events;
}

QList<CameraEvent> OnvifMetadataParser::parseDocument(const QByteArray& xml) {
    QList<CameraEvent> events;
    const QDateTime now = QDateTime::currentDateTimeUtc();

    enum class Section { None, Source, Data };
    Section section = Section::None;
    bool inNotification = false;
    CameraEvent current;

    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        const QXmlStreamReader::TokenType token = reader.readNext();

        if (token == QXmlStreamReader::StartElement) {
            // 접두사는 카메라마다 다르므로 로컬 이름만 본다.
            const QStringView name = reader.name();

            if (name == QLatin1String("NotificationMessage")) {
                inNotification = true;
                section = Section::None;
                current = CameraEvent();
                current.time = now;
            } else if (!inNotification) {
                continue;
            } else if (name == QLatin1String("Topic")) {
                current.topic = reader.readElementText(QXmlStreamReader::SkipChildElements).trimmed();
            } else if (name == QLatin1String("Message")) {
                // 바깥 wsnt:Message 에는 속성이 없고 안쪽 tt:Message 에 UtcTime, PropertyOperation 이 있다.
                const QXmlStreamAttributes attrs = reader.attributes();
                if (attrs.hasAttribute(QLatin1String("UtcTime"))) {
                    QDateTime t = QDateTime::fromString(attrs.value(QLatin1String("UtcTime")).toString(), Qt::ISODateWithMs);
                    if (t.isValid()) {
                        if (t.timeSpec() == Qt::LocalTime) {
                            t.setTimeZone(QTimeZone::UTC);   // 'Z' 를 빼고 보내는 카메라
                        }
                        current.deviceTime = t.toUTC();
                    }
                }
                if (attrs.hasAttribute(QLatin1String("PropertyOperation"))) {
                    current.operation = attrs.value(QLatin1String("PropertyOperation")).toString();
                }
            } else if (name == QLatin1String("Source") || name == QLatin1String("Key")) {
                section = Section::Source;
            } else if (name == QLatin1String("Data")) {
                section = Section::Data;
            } else if (name == QLatin1String("SimpleItem")) {
                if (section == Section::Source) {
                    appendItem(current.source, reader.attributes());
                } else if (section == Section::Data) {
                    appendItem(current.data, reader.attributes());
                }
            }
        } else if (token == QXmlStreamReader::EndElement) {
            const QStringView name = reader.name();
            if (name == QLatin1String("Source") || name == QLatin1String("Key") || name == QLatin1String("Data")) {
                section = Section::None;
            } else if (name == QLatin1String("NotificationMessage")) {
                if (inNotification && !current.topic.isEmpty()) {
                    events.append(current);
                }
                inNotification = false;
            }
        }
    }

    if (reader.hasError()) {
        // 조각이 유실되어 깨진 문서. 그 전까지 완성된 이벤트는 살린다.
        ++m_parseErrorCount;
    }

    return events;
}

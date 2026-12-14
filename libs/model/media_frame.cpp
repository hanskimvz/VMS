#include "media_frame.h"

#include <QJsonArray>
#include <QtEndian>

namespace MediaFrame {

QByteArray encode(const MediaFrameHeader& header, const QByteArray& payload) {
    QByteArray frame;
    frame.resize(HEADER_SIZE + payload.size());
    uchar* p = reinterpret_cast<uchar*>(frame.data());
    p[0] = header.version;
    p[1] = header.track;
    p[2] = header.flags;
    p[3] = 0;
    qToLittleEndian<quint32>(header.sequence, p + 4);
    qToLittleEndian<qint64>(header.pts, p + 8);
    qToLittleEndian<qint64>(header.wallClock, p + 16);
    if (!payload.isEmpty()) {
        memcpy(p + HEADER_SIZE, payload.constData(), static_cast<size_t>(payload.size()));
    }
    return frame;
}

bool decode(const QByteArray& frame, MediaFrameHeader* header, QByteArray* payload) {
    if (frame.size() < HEADER_SIZE) {
        return false;
    }
    const uchar* p = reinterpret_cast<const uchar*>(frame.constData());
    if (p[0] != VERSION) {
        return false;
    }
    if (header) {
        header->version = p[0];
        header->track = p[1];
        header->flags = p[2];
        header->sequence = qFromLittleEndian<quint32>(p + 4);
        header->pts = qFromLittleEndian<qint64>(p + 8);
        header->wallClock = qFromLittleEndian<qint64>(p + 16);
    }
    if (payload) {
        *payload = frame.mid(HEADER_SIZE);
    }
    return true;
}

QJsonObject infoMessage(const QList<MediaTrackInfo>& tracks) {
    QJsonArray array;
    for (const MediaTrackInfo& track : tracks) {
        QJsonObject json{
            {"index", track.index},
            {"kind", track.kind},
            {"codec", track.codec},
            {"extradata", QString::fromLatin1(track.extradata.toBase64())},
        };
        if (track.kind == "video") {
            json.insert("width", track.width);
            json.insert("height", track.height);
        } else {
            json.insert("sampleRate", track.sampleRate);
            json.insert("channels", track.channels);
        }
        array.append(json);
    }
    return QJsonObject{{"type", "info"}, {"tracks", array}};
}

QList<MediaTrackInfo> tracksFromInfo(const QJsonObject& message) {
    QList<MediaTrackInfo> tracks;
    const QJsonArray array = message.value("tracks").toArray();
    for (const QJsonValue& value : array) {
        const QJsonObject json = value.toObject();
        MediaTrackInfo track;
        track.index = json.value("index").toInt();
        track.kind = json.value("kind").toString();
        track.codec = json.value("codec").toString();
        track.width = json.value("width").toInt();
        track.height = json.value("height").toInt();
        track.sampleRate = json.value("sampleRate").toInt();
        track.channels = json.value("channels").toInt();
        track.extradata = QByteArray::fromBase64(json.value("extradata").toString().toLatin1());
        tracks.append(track);
    }
    return tracks;
}

} // namespace MediaFrame

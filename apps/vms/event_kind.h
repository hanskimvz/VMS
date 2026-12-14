#ifndef EVENT_KIND_H
#define EVENT_KIND_H

#include <QColor>
#include <QString>

// 이벤트의 topic 을 화면에 보일 종류 이름과 색으로 바꾼다. 이벤트 탭의 표와 재생 탭의 타임라인·필터가
// 같은 이름과 색을 쓰도록 한곳에 둔다.
//   user:Bookmark            북마크              노랑
//   ai:Analysis/Anomaly      AI 이상 상황        빨강
//   ai:Analysis/Event/<이름> AI: <이름>          주황
//   sys:Camera/Disconnected, sys:Storage/Full        보라 (문제)
//   sys:Camera/Connected, sys:Storage/Recovered      초록 (회복)
//   그 밖 (카메라가 보낸 ONVIF 이벤트)  topic 의 마지막 마디   하늘색
namespace EventKind {

QString name(const QString& topic);
QColor color(const QString& topic);

} // namespace EventKind

#endif // EVENT_KIND_H

#ifndef RECORD_SCHEDULE_H
#define RECORD_SCHEDULE_H

#include <QDateTime>
#include <QString>

// 카메라의 주간 녹화 일정 (CameraInfo::recordSchedule).
// 글자 168개: 요일 7개 x 시간 24개, 자리 = 요일 x 24 + 시, 요일 0 = 월요일, '1' = 그 시간대에 녹화.
// 빈 글자는 "항상"이다 (일정을 두지 않은 카메라). 시각은 엔진 PC 의 지역 시각으로 본다.
namespace RecordSchedule {

constexpr int kDays = 7;
constexpr int kHours = 24;
constexpr int kCells = kDays * kHours;

inline bool isValid(const QString& schedule) {
    if (schedule.isEmpty()) {
        return true;
    }
    if (schedule.size() != kCells) {
        return false;
    }
    for (const QChar c : schedule) {
        if (c != QLatin1Char('0') && c != QLatin1Char('1')) {
            return false;
        }
    }
    return true;
}

// 모든 칸이 켜진 일정은 "항상"과 같다: 빈 글자로 바꾼다.
inline QString normalized(const QString& schedule) {
    return schedule.contains(QLatin1Char('0')) ? schedule : QString();
}

inline bool allows(const QString& schedule, int day, int hour) {
    if (schedule.size() != kCells) {
        return true;    // 일정이 없거나 읽을 수 없으면 녹화한다 (녹화를 놓치는 쪽보다 낫다)
    }
    return schedule.at(day * kHours + hour) == QLatin1Char('1');
}

inline bool allows(const QString& schedule, const QDateTime& localTime) {
    return allows(schedule, localTime.date().dayOfWeek() - 1, localTime.time().hour());
}

// 한 주에 녹화하는 시간 수 (0~168).
inline int hoursPerWeek(const QString& schedule) {
    return schedule.size() == kCells ? int(schedule.count(QLatin1Char('1'))) : kCells;
}

} // namespace RecordSchedule

#endif // RECORD_SCHEDULE_H

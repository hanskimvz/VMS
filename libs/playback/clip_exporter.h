#ifndef CLIP_EXPORTER_H
#define CLIP_EXPORTER_H

#include <QList>
#include <QObject>
#include <QString>
#include "clip_export.h"
#include "recording_info.h"

class RecordingStore;

// 녹화의 한 구간을 MKV 파일 하나로 만든다(GET /recordings/export). 구간에 걸친 닫힌 세그먼트들을
// 디코드 없이 다시 묶는다: 시작은 요청 시각 바로 앞의 키프레임, 끝은 요청 시각. 세그먼트 사이가
// 이어져 있으면 시각을 이어 붙이고, 비어 있으면 그만큼 건너뛴 시각으로 넣는다.
// 녹화 중인(아직 닫히지 않은) 세그먼트는 넣지 않는다. 중간에 코덱이 바뀌면 거기서 끝낸다.
// 파일 읽기·쓰기는 작업 스레드가 하고, DB 조회와 콜백은 메인 스레드에서 한다.
// 메인 스레드에서만 쓴다. store 는 이 객체보다 오래 살아야 한다.
class ClipExporter : public QObject {
    Q_OBJECT

public:
    static constexpr qint64 MAX_RANGE_MS = 60 * 60 * 1000;   // 한 번에 1시간까지
    static constexpr int MAX_JOBS = 2;                        // 동시에 만드는 수

    explicit ClipExporter(RecordingStore* store, QObject* parent = nullptr);
    ~ClipExporter() override;

    void exportClip(const QString& cameraId, qint64 fromMs, qint64 toMs, ClipCallback callback);

    int jobCount() const { return m_jobs; }
    // 임시 파일을 두는 폴더(시스템 임시 폴더 아래). 시작할 때 지난 실행이 남긴 파일을 지운다.
    static QString workFolder();

private:
    RecordingStore* m_store;
    int m_jobs = 0;
};

#endif // CLIP_EXPORTER_H

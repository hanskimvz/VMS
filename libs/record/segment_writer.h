#ifndef SEGMENT_WRITER_H
#define SEGMENT_WRITER_H

#include <QString>
#include <vector>

extern "C" {
#include <libavformat/avformat.h>
}

// 세그먼트 파일(MKV) 하나를 쓴다. 입력 패킷을 디코드하지 않고 그대로 옮겨 담는다(remux).
// 타임스탬프는 세그먼트의 첫 패킷이 0 이 되도록 옮긴다. QObject 가 아니며 한 스레드에서만 쓴다.
class SegmentWriter {
public:
    SegmentWriter() = default;
    ~SegmentWriter();
    SegmentWriter(const SegmentWriter&) = delete;
    SegmentWriter& operator=(const SegmentWriter&) = delete;

    // streamMap[입력 스트림 번호] = 출력 스트림 번호, 담지 않을 스트림은 -1.
    // 출력 번호는 0 부터 빈틈없이 매겨져 있어야 한다.
    bool open(const QString& path, AVFormatContext* input, const std::vector<int>& streamMap, QString* error);

    // 패킷의 타임스탬프와 stream_index 를 고쳐 쓴다(호출자의 패킷이 바뀐다).
    // 담지 않는 스트림의 패킷이나 타임스탬프가 없는 패킷은 조용히 건너뛴다.
    bool write(AVPacket* packet, const AVStream* inputStream, QString* error);

    // 트레일러를 쓰고 닫는다. 열려 있지 않으면 아무 일도 하지 않는다.
    void close();

    bool isOpen() const { return m_ctx != nullptr; }

private:
    void cleanup();

    AVFormatContext* m_ctx = nullptr;
    std::vector<int> m_streamMap;
    std::vector<int64_t> m_lastDts;      // 출력 스트림별 마지막 dts (출력 time_base)
    int64_t m_startUs = AV_NOPTS_VALUE;  // 세그먼트 첫 패킷의 입력 dts (µs)
    bool m_headerWritten = false;
};

#endif // SEGMENT_WRITER_H

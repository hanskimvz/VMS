#ifndef FRAME_GRABBER_H
#define FRAME_GRABBER_H

#include <QByteArray>
#include <QString>

// 압축된 키프레임 한 장을 그림(JPEG)으로 바꾼다. 상태가 없어 어느 스레드에서 불러도 된다.
// FFmpeg 컨텍스트는 호출 안에서 만들고 모두 놓는다(한 장에 한 번, 수십 초에 한 번이라 재사용하지 않는다).
namespace FrameGrabber {

struct Result {
    bool ok = false;
    QString error;
    int sourceWidth = 0;     // 디코드한 프레임의 크기
    int sourceHeight = 0;
    int width = 0;           // image 의 크기
    int height = 0;
    QByteArray image;        // 분석용 JPEG (긴 변이 maxImageSide 이하. 원본이 더 작으면 원본 크기)
    QByteArray thumbnail;    // 썸네일 JPEG (폭 thumbWidth)
    QByteArray signature;    // 장면 비교용: SIGNATURE_WIDTH x SIGNATURE_HEIGHT 칸의 밝기 평균 (칸마다 1바이트)
    int changedCells = -1;   // previousSignature 와 견주어 달라진 칸 수(mask 제외). 견줄 것이 없었으면 -1
    bool unchanged = false;  // 장면이 그대로라 그림을 만들지 않았다 (ok 는 true, image 와 thumbnail 은 비어 있다)
};

// 장면 비교 (변화가 없는 캡처를 건너뛰기 위함. doc/intelligent-vms-research.md 의 "게이팅").
// 프레임을 64 x 36 칸으로 줄여 칸마다 밝기 평균을 내고, 지난번 것과 견주어 CELL_DELTA 넘게 달라진 칸을 센다.
// 화면 전체가 함께 밝아지거나 어두워진 만큼(자동 노출)은 빼고 본다. MIN_CHANGED_CELLS 칸 이상이면 "변했다".
// 1280 x 720 에서 한 칸은 20 x 20 픽셀이다: 멀리 있는 사람 한 명(30 x 80 픽셀쯤)이 서너 칸을 바꾼다.
// 화면에 박힌 시계 글자는 매번 바뀌므로 CaptureScheduler 가 그 띠를 mask 로 넘겨 비교에서 뺀다.
// 값은 실제 카메라 7대로 재어 정했다(2026-12-12, 새벽의 실내·실외): 움직임이 없는 장면은 시계 글자를 빼면 0~2칸,
// 사람이 앉아 움직이는 장면은 7~128칸이었다. 한 카메라에 세로줄 모양으로 +-13~16 의 흔들림이 있어 CELL_DELTA 는 16 이다.
// TODO(analyzer): 평가셋이 생기면 놓친 장면(작은 객체, 어두운 곳의 사람)과 아낀 분석 수를 같이 보고 다시 맞춘다.
//   카메라마다 다르게 둘 필요가 있는지(야간 잡음이 큰 카메라)도 그때 본다.
constexpr int SIGNATURE_WIDTH = 64;
constexpr int SIGNATURE_HEIGHT = 36;
constexpr int CELL_DELTA = 16;
constexpr int MIN_CHANGED_CELLS = 3;

// 칸마다 달라졌는지(1) 아닌지(0): 밝기 차이가 delta 를 넘는 칸. 두 서명의 크기가 다르면(해상도 설정이 바뀜 등) 빈 값.
QByteArray changeMap(const QByteArray& previous, const QByteArray& current, int delta = CELL_DELTA);
// map 에서 달라진 칸 수. mask 가 있으면(같은 크기, 1 = 보지 않는 칸) 그 칸은 세지 않는다.
int countChanged(const QByteArray& map, const QByteArray& mask = QByteArray());

// codec: FFmpeg 디코더 이름(h264, hevc, mjpeg). packet: 키프레임 한 장(H.264/H.265 는 파라미터 세트가 든 Annex B).
// previousSignature 가 비어 있지 않고 장면이 그것과 같으면(mask 의 칸은 빼고) 그림을 만들지 않고 unchanged 로 돌려준다.
Result grab(const QString& codec, const QByteArray& packet, const QByteArray& previousSignature = QByteArray(),
            const QByteArray& mask = QByteArray(), int maxImageSide = 1280, int thumbWidth = 320);

} // namespace FrameGrabber

#endif // FRAME_GRABBER_H

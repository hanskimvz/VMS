#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include <QDateTime>
#include <QImage>
#include <QString>

// 화면에 나온 그림 한 장을 JPEG 파일로 남긴다 (라이브 칸의 메뉴 "스냅샷 저장", 재생 탭의 "스냅샷" 버튼).
// 디코드된 그림을 그대로 쓰므로 해상도는 보고 있던 스트림의 것이다 (분할 화면의 라이브는 서브 스트림).
//
// 파일: <폴더>/<카메라 이름>_<yyyyMMdd_HHmmss_zzz>.jpg, 시각은 그 그림의 시각(이 PC 의 지역 시각)이다.
// 폴더: 사용자의 사진 폴더 아래 "VMS". 묻지 않고 바로 저장한다.
namespace Snapshot {

QString folder();
// 이 실행에서만 다른 폴더를 쓴다 (실행 옵션 --snapshot-dir, 시험용). 저장하지 않는다.
void setFolderForThisRun(const QString& folder);

// 성공하면 *path 에 저장한 파일, 실패하면 *error 에 까닭(영어)을 넣는다.
bool save(const QImage& image, const QString& cameraName, const QDateTime& time, QString* path, QString* error);

}

#endif // SNAPSHOT_H

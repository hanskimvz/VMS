#ifndef ANALYSIS_RESULT_H
#define ANALYSIS_RESULT_H

#include <QByteArray>
#include <QString>
#include "capture_info.h"

// Analyzer 의 POST /v1/analyze 응답(doc/intelligent-vms-concept.md 6.1절, schema_version 1)을 검사하고 풀어 놓는다.
// Analyzer 가 스키마를 강제하더라도 저장 전에 엔진이 다시 검사한다(계약 7절).
namespace AnalysisResult {

constexpr int SCHEMA_VERSION = 1;

// 검사하는 것: JSON 객체일 것, schema_version, frame 이 보낸 이미지 크기와 같을 것, scene.summary 가 있을 것,
// objects 가 배열이고 각 항목에 type 이 있을 것. bbox 가 이미지 밖이면 그 객체의 bbox 만 버린다(null 로 본다).
// region 은 bbox 가 있으면 그 중심을 3x3 격자에 대어 다시 계산해 덮어쓴다.
// 틀리면 false 와 사유.
//
// TODO(analyzer): enum 어휘(색, 행동, 객체 종류 등 6.1절의 표)는 아직 검사하지 않고 받은 글자를 소문자로만 바꿔
// 저장한다. 실제 모델(Gemma)의 출력 분포를 본 뒤에, 어휘 밖의 값을 unknown 으로 바꿀지 실패로 볼지 정한다.
bool parse(const QByteArray& body, int frameWidth, int frameHeight, CaptureAnalysis* analysis, QString* error);

// bbox 중심 → top_left / top / top_right / left / center / right / bottom_left / bottom / bottom_right
QString regionOf(int x, int y, int w, int h, int frameWidth, int frameHeight);

} // namespace AnalysisResult

#endif // ANALYSIS_RESULT_H

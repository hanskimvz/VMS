#ifndef AI_SEARCH_VIEW_H
#define AI_SEARCH_VIEW_H

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QRect>
#include <QString>
#include <QWidget>

class CameraDirectory;
class EngineClient;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTextBrowser;

// AI 검색 탭: 엔진이 분석해 둔 캡처를 조건으로 찾는다 (POST /search, doc/intelligent-vms-concept.md 8절).
// 조건(기간, 카메라, 객체 종류, 색, 행동, 키워드)과 정렬(최근 순 / 키워드에 잘 맞는 순)을 고르면 결과가 이벤트 단위로 나오고(썸네일에 객체 상자),
// 항목을 두 번 누르면 playbackRequested 로 그 카메라의 그 시각을 알린다(MainWindow 가 재생 탭으로 넘긴다).
// 결과를 고르면 오른쪽에 그 캡처의 분석 전체(GET /captures/{id}: 장면, 객체마다의 속성, 이벤트, 모델)가 나온다.
// 여러 장이 묶인 이벤트는 그림 아래의 ◀ n / N ▶ 로 한 장씩 넘겨 본다 (검색 응답의 captureIds).
// 이 화면은 조건을 보내고 결과를 그릴 뿐이다. 찾는 일은 모두 엔진이 한다.
//
//
// 맨 위의 질문 칸은 문장으로 찾는다 (POST /search/query): 엔진이 Analyzer 로 문장을 조건으로 바꿔 찾고, 이 화면은
// 돌아온 조건(interpreted)을 "이렇게 이해했습니다" 줄과 아래 조건 칸에 채워 보여 준다. 사용자는 그 조건을 고쳐
// "검색"으로 다시 찾을 수 있다. Analyzer 주소가 없으면 질문 칸은 안내만 한다(조건 검색은 Analyzer 없이도 된다).
// TODO(analyzer): 조건 칸은 객체 조건 하나(종류·색·행동)만 나타낸다. 실제 LLM 이 성별, 상·하의 구분, 객체 둘 이상을
//   내기 시작하면 concept 8절의 칩 편집으로 바꾼다. 지금은 그런 조건이 이해 줄에만 보이고 "검색"을 다시 누르면 빠진다.
class AiSearchView : public QWidget {
    Q_OBJECT

public:
    explicit AiSearchView(QWidget* parent = nullptr);

    // 엔진 연결과 카메라 목록. 둘 다 이 화면보다 오래 살아야 한다.
    void setEngine(EngineClient* client, CameraDirectory* cameras);
    // 기간을 최근 30일로 놓고 이 키워드로 바로 찾는다 (실행 옵션 --ai-search, 시험용).
    void searchNow(const QString& keyword);
    // 이 문장으로 바로 찾는다 (실행 옵션 --ai-query, 시험용).
    void askNow(const QString& question);
    // 정렬을 관련도 순으로 (실행 옵션 --ai-sort relevance, 시험용). searchNow / askNow 앞에 부른다.
    void setSortByRelevance(bool on);
    // 검색이 끝나면 첫 결과의 n 번째(1부터) 캡처를 상세에 보인다 (실행 옵션 --ai-capture, 시험용).
    void setDetailCaptureAtStartup(int number) { m_startDetailIndex = number - 1; }

signals:
    void playbackRequested(const QString& cameraId, const QDateTime& time);

private:
    void refreshCameraList();
    void onPeriodChanged();
    void onSearch();
    void onAsk();
    void showInterpreted(const QJsonObject& conditions);
    QString colorWord(const QString& value) const;
    void showResults(const QJsonObject& body);
    void loadThumbnail(QListWidgetItem* item, qint64 captureId, int frameWidth, int frameHeight, const QList<QRect>& boxes);
    void showDetail(QListWidgetItem* item);
    void loadDetail();
    void stepDetail(int delta);
    void drawDetailPicture(const QByteArray& jpeg, const QJsonObject& analysis);
    QString detailHtml(const QString& cameraId, const QDateTime& time, const QJsonObject& analysis) const;
    QString enumWord(const char* group, const QString& value) const;
    void showStatus(const QString& text);
    QString cameraName(const QString& cameraId) const;

    EngineClient* m_client = nullptr;
    CameraDirectory* m_cameras = nullptr;

    QLineEdit* m_questionEdit = nullptr;
    QPushButton* m_askButton = nullptr;
    QLabel* m_interpretedLabel = nullptr;
    QComboBox* m_periodCombo = nullptr;
    QDateTimeEdit* m_fromEdit = nullptr;
    QDateTimeEdit* m_toEdit = nullptr;
    QComboBox* m_cameraCombo = nullptr;
    QComboBox* m_typeCombo = nullptr;
    QComboBox* m_colorCombo = nullptr;
    QComboBox* m_actionCombo = nullptr;
    QLineEdit* m_keywordEdit = nullptr;
    QComboBox* m_sortCombo = nullptr;
    QPushButton* m_searchButton = nullptr;
    QLabel* m_statusLabel = nullptr;
    QListWidget* m_results = nullptr;
    QLabel* m_detailPicture = nullptr;     // 고른 결과의 썸네일 (객체 상자에 번호)
    QTextBrowser* m_detailText = nullptr;  // 고른 결과의 분석 전체
    QPushButton* m_playButton = nullptr;
    // 여러 장이 묶인 이벤트에서 캡처를 넘겨 본다 (한 장이면 숨긴다)
    QWidget* m_detailNav = nullptr;
    QPushButton* m_detailPrev = nullptr;
    QPushButton* m_detailNext = nullptr;
    QLabel* m_detailPosition = nullptr;
    int m_startDetailIndex = 0;
    int m_detailIndex = 0;       // 고른 이벤트의 captureIds 에서 지금 보는 자리
    QDateTime m_detailTime;      // 지금 보는 캡처의 시각 ("이 시각부터 재생")
    int m_detailSerial = 0;      // 늦게 온 지난 상세 응답을 버리기 위함
    int m_searchSerial = 0;      // 늦게 온 지난 검색의 답을 버리기 위함
};

#endif // AI_SEARCH_VIEW_H

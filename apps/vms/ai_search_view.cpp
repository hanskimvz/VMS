#include "ai_search_view.h"

#include <QComboBox>
#include <QDateTimeEdit>
#include <QDebug>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QTextBrowser>
#include <QVBoxLayout>

#include "api_json.h"
#include "camera_directory.h"
#include "engine_client.h"

namespace {

const QSize kThumbSize(256, 144);
constexpr int kCameraIdRole = Qt::UserRole + 1;
constexpr int kTimeRole = Qt::UserRole + 2;
constexpr int kCaptureIdRole = Qt::UserRole + 3;
constexpr int kCaptureIdsRole = Qt::UserRole + 5;   // 묶인 캡처의 id (QVariantList, 이른 것부터)
constexpr int kJpegRole = Qt::UserRole + 4;      // 받은 썸네일 JPEG (상세 그림에 다시 쓴다)
constexpr int kDetailWidth = 340;

// 엔진이 쓰는 enum 글자(영어)와 그 번역 키. 값은 그대로 조건으로 보낸다 (concept 6.1절의 어휘).
const char* const kTypes[] = {"person", "vehicle", "bicycle", "motorcycle", "animal", "bag", "package"};
const char* const kColors[] = {"black", "white", "gray", "red", "orange", "yellow", "green", "blue",
                               "purple", "pink", "brown", "beige"};
const char* const kActions[] = {"standing", "walking", "running", "sitting", "lying", "carrying", "loitering",
                                "entering", "exiting", "parked", "moving", "stopped"};

} // namespace

AiSearchView::AiSearchView(QWidget* parent)
    : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);

    // --- 질문 (문장으로 찾기) ---
    auto* questionRow = new QHBoxLayout();
    questionRow->addWidget(new QLabel(tr("ai_search_view.question_label"), this));
    m_questionEdit = new QLineEdit(this);
    m_questionEdit->setPlaceholderText(tr("ai_search_view.question_placeholder"));
    m_questionEdit->setMaxLength(500);
    questionRow->addWidget(m_questionEdit, 1);
    m_askButton = new QPushButton(tr("ai_search_view.ask"), this);
    questionRow->addWidget(m_askButton);
    layout->addLayout(questionRow);
    m_interpretedLabel = new QLabel(this);
    m_interpretedLabel->setWordWrap(true);
    m_interpretedLabel->hide();
    layout->addWidget(m_interpretedLabel);

    // --- 조건 ---
    auto* periodRow = new QHBoxLayout();
    periodRow->addWidget(new QLabel(tr("ai_search_view.period_label"), this));
    m_periodCombo = new QComboBox(this);
    m_periodCombo->addItem(tr("ai_search_view.period_hour"), 3600);
    m_periodCombo->addItem(tr("ai_search_view.period_day"), 24 * 3600);
    m_periodCombo->addItem(tr("ai_search_view.period_week"), 7 * 24 * 3600);
    m_periodCombo->addItem(tr("ai_search_view.period_month"), 30 * 24 * 3600);
    m_periodCombo->addItem(tr("ai_search_view.period_custom"), 0);
    m_periodCombo->setCurrentIndex(1);
    periodRow->addWidget(m_periodCombo);
    const QDateTime now = QDateTime::currentDateTime();
    m_fromEdit = new QDateTimeEdit(now.addDays(-1), this);
    m_toEdit = new QDateTimeEdit(now, this);
    for (QDateTimeEdit* edit : {m_fromEdit, m_toEdit}) {
        edit->setDisplayFormat("yyyy-MM-dd HH:mm");
        edit->setCalendarPopup(true);
    }
    periodRow->addWidget(m_fromEdit);
    periodRow->addWidget(new QLabel("~", this));
    periodRow->addWidget(m_toEdit);
    periodRow->addSpacing(16);
    periodRow->addWidget(new QLabel(tr("ai_search_view.camera_label"), this));
    m_cameraCombo = new QComboBox(this);
    m_cameraCombo->setMinimumWidth(160);
    periodRow->addWidget(m_cameraCombo);
    periodRow->addStretch();
    layout->addLayout(periodRow);

    auto* conditionRow = new QHBoxLayout();
    const auto addCombo = [this, conditionRow](const QString& label, const char* group, const char* const* values, int count) {
        conditionRow->addWidget(new QLabel(label, this));
        auto* combo = new QComboBox(this);
        combo->addItem(tr("ai_search_view.any"), QString());
        for (int i = 0; i < count; ++i) {
            const QString value = QString::fromLatin1(values[i]);
            combo->addItem(tr(qPrintable(QString("ai_search_view.%1_%2").arg(QLatin1String(group), value))), value);
        }
        conditionRow->addWidget(combo);
        conditionRow->addSpacing(8);
        return combo;
    };
    m_typeCombo = addCombo(tr("ai_search_view.type_label"), "type", kTypes, int(std::size(kTypes)));
    m_colorCombo = addCombo(tr("ai_search_view.color_label"), "color", kColors, int(std::size(kColors)));
    m_colorCombo->setToolTip(tr("ai_search_view.color_tooltip"));
    m_actionCombo = addCombo(tr("ai_search_view.action_label"), "action", kActions, int(std::size(kActions)));
    conditionRow->addWidget(new QLabel(tr("ai_search_view.keyword_label"), this));
    m_keywordEdit = new QLineEdit(this);
    m_keywordEdit->setPlaceholderText(tr("ai_search_view.keyword_placeholder"));
    m_keywordEdit->setToolTip(tr("ai_search_view.keyword_tooltip"));
    conditionRow->addWidget(m_keywordEdit, 1);
    // 정렬: 최근 순(기본) 또는 키워드에 잘 맞는 순. 점수는 키워드에서만 나오므로 키워드가 없으면 엔진이 최근 순으로 준다.
    m_sortCombo = new QComboBox(this);
    m_sortCombo->addItem(tr("ai_search_view.sort_time"), "time");
    m_sortCombo->addItem(tr("ai_search_view.sort_relevance"), "relevance");
    m_sortCombo->setToolTip(tr("ai_search_view.sort_tooltip"));
    conditionRow->addWidget(m_sortCombo);
    m_searchButton = new QPushButton(tr("ai_search_view.search"), this);
    m_searchButton->setDefault(true);
    conditionRow->addWidget(m_searchButton);
    layout->addLayout(conditionRow);

    m_statusLabel = new QLabel(tr("ai_search_view.hint"), this);
    m_statusLabel->setWordWrap(true);
    layout->addWidget(m_statusLabel);

    // --- 결과 ---
    m_results = new QListWidget(this);
    m_results->setIconSize(kThumbSize);
    m_results->setSpacing(4);
    m_results->setWordWrap(true);
    m_results->setUniformItemSizes(false);
    m_results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);

    // --- 고른 결과의 상세 (오른쪽) ---
    auto* detail = new QWidget(this);
    auto* detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(8, 0, 0, 0);
    m_detailPicture = new QLabel(detail);
    m_detailPicture->setAlignment(Qt::AlignCenter);
    m_detailPicture->setMinimumHeight(kDetailWidth * 9 / 16);
    m_detailPicture->setStyleSheet("background: #282828;");
    detailLayout->addWidget(m_detailPicture);
    m_detailNav = new QWidget(detail);
    auto* navLayout = new QHBoxLayout(m_detailNav);
    navLayout->setContentsMargins(0, 0, 0, 0);
    m_detailPrev = new QPushButton(QStringLiteral("◀"), m_detailNav);
    m_detailNext = new QPushButton(QStringLiteral("▶"), m_detailNav);
    m_detailPrev->setFixedWidth(40);
    m_detailNext->setFixedWidth(40);
    m_detailPrev->setToolTip(tr("ai_search_view.detail_prev"));
    m_detailNext->setToolTip(tr("ai_search_view.detail_next"));
    m_detailPosition = new QLabel(m_detailNav);
    m_detailPosition->setAlignment(Qt::AlignCenter);
    navLayout->addWidget(m_detailPrev);
    navLayout->addWidget(m_detailPosition, 1);
    navLayout->addWidget(m_detailNext);
    m_detailNav->hide();
    detailLayout->addWidget(m_detailNav);
    m_detailText = new QTextBrowser(detail);
    m_detailText->setOpenLinks(false);
    m_detailText->setHtml(tr("ai_search_view.detail_hint"));
    detailLayout->addWidget(m_detailText, 1);
    m_playButton = new QPushButton(tr("ai_search_view.detail_play"), detail);
    m_playButton->setEnabled(false);
    detailLayout->addWidget(m_playButton);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(m_results);
    splitter->addWidget(detail);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 0);
    splitter->setSizes({1000, kDetailWidth + 40});
    layout->addWidget(splitter, 1);

    connect(m_periodCombo, &QComboBox::currentIndexChanged, this, &AiSearchView::onPeriodChanged);
    connect(m_searchButton, &QPushButton::clicked, this, &AiSearchView::onSearch);
    connect(m_keywordEdit, &QLineEdit::returnPressed, this, &AiSearchView::onSearch);
    connect(m_askButton, &QPushButton::clicked, this, &AiSearchView::onAsk);
    connect(m_questionEdit, &QLineEdit::returnPressed, this, &AiSearchView::onAsk);
    connect(m_results, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        const QString cameraId = item->data(kCameraIdRole).toString();
        const QDateTime time = item->data(kTimeRole).toDateTime();
        if (!cameraId.isEmpty() && time.isValid()) {
            emit playbackRequested(cameraId, time);
        }
    });
    connect(m_results, &QListWidget::currentItemChanged, this, [this](QListWidgetItem* item) { showDetail(item); });
    connect(m_playButton, &QPushButton::clicked, this, [this]() {
        if (QListWidgetItem* item = m_results->currentItem()) {
            // 넘겨 보던 캡처의 시각부터. 아직 받지 못했으면 이벤트의 시작부터.
            emit playbackRequested(item->data(kCameraIdRole).toString(),
                                   m_detailTime.isValid() ? m_detailTime : item->data(kTimeRole).toDateTime());
        }
    });
    connect(m_detailPrev, &QPushButton::clicked, this, [this]() { stepDetail(-1); });
    connect(m_detailNext, &QPushButton::clicked, this, [this]() { stepDetail(1); });
    onPeriodChanged();
}

// 어휘의 글자(영어)를 화면 말로. 어휘 밖의 값은 받은 글자 그대로, 비었거나 unknown / none 이면 빈 글자.
QString AiSearchView::enumWord(const char* group, const QString& value) const {
    if (value.isEmpty() || value == "unknown" || value == "none") {
        return QString();
    }
    const QString key = QString("ai_search_view.%1_%2").arg(QLatin1String(group), value);
    const QString text = tr(qPrintable(key));
    return text == key ? value : text;
}

// 고른 결과의 분석 전체를 오른쪽에 보여 준다. 분석 문서는 그때 엔진에서 받는다 (GET /captures/{id}).
void AiSearchView::showDetail(QListWidgetItem* item) {
    Q_UNUSED(item);
    m_detailIndex = 0;   // 이벤트의 첫(가장 이른) 캡처부터
    loadDetail();
}

// 묶인 이벤트 안에서 앞 / 뒤 캡처로.
void AiSearchView::stepDetail(int delta) {
    QListWidgetItem* item = m_results->currentItem();
    if (!item) {
        return;
    }
    const int count = int(item->data(kCaptureIdsRole).toList().size());
    const int index = qBound(0, m_detailIndex + delta, qMax(0, count - 1));
    if (index != m_detailIndex) {
        m_detailIndex = index;
        loadDetail();
    }
}

// 고른 결과의 m_detailIndex 번째 캡처를 오른쪽에 채운다.
void AiSearchView::loadDetail() {
    QListWidgetItem* item = m_results->currentItem();
    const int serial = ++m_detailSerial;
    m_playButton->setEnabled(item != nullptr);
    m_detailPicture->clear();
    m_detailPicture->setProperty("analysis", QVariant());   // 앞 결과의 상자가 새 그림에 그려지지 않게
    m_detailTime = QDateTime();
    m_detailPicture->setProperty("jpeg", QVariant());
    if (!item || !m_client) {
        m_detailNav->hide();
        m_detailText->setHtml(tr("ai_search_view.detail_hint"));
        return;
    }
    // 예전 엔진은 captureIds 를 주지 않는다: 그때는 대표 캡처 한 장뿐이다.
    QVariantList ids = item->data(kCaptureIdsRole).toList();
    if (ids.isEmpty()) {
        ids << item->data(kCaptureIdRole);
    }
    m_detailIndex = qBound(0, m_detailIndex, int(ids.size()) - 1);
    m_detailNav->setVisible(ids.size() > 1);
    m_detailPosition->setText(QString("%1 / %2").arg(m_detailIndex + 1).arg(ids.size()));
    m_detailPrev->setEnabled(m_detailIndex > 0);
    m_detailNext->setEnabled(m_detailIndex < ids.size() - 1);

    const qint64 captureId = ids.at(m_detailIndex).toLongLong();
    const bool first = m_detailIndex == 0;
    const QString cameraId = item->data(kCameraIdRole).toString();
    m_detailText->setHtml(tr("ai_search_view.detail_loading"));
    m_client->fetchCapture(captureId, this, [this, serial, cameraId, first](const ApiResult& result) {
        if (serial != m_detailSerial) {
            return;   // 그사이 다른 결과나 다른 장을 골랐다
        }
        if (!result.ok) {
            m_detailText->setHtml(tr("ai_search_view.detail_failed").arg(result.errorMessage.toHtmlEscaped()));
            return;
        }
        const QJsonObject analysis = result.body.value("analysis").toObject();
        m_detailTime = ApiJson::captureFromJson(result.body).time.toLocalTime();
        m_detailText->setHtml(detailHtml(cameraId, m_detailTime, analysis));
        m_detailPicture->setProperty("analysis", analysis.toVariantMap());
        // 첫 장의 썸네일은 목록이 이미 받아 두었다. 아직이면 그림 없이 둔다 (받고 나면 loadThumbnail 이 다시 부른다).
        QListWidgetItem* current = m_results->currentItem();
        if (first && current) {
            drawDetailPicture(current->data(kJpegRole).toByteArray(), analysis);
        } else if (!first) {
            drawDetailPicture(m_detailPicture->property("jpeg").toByteArray(), analysis);   // 그림이 먼저 와 있었으면
        }
    });
    if (!first) {
        // 다른 장의 썸네일은 그때 받는다. 분석보다 먼저 오면 상자 없이 그려 두고, 분석이 오면 다시 그린다.
        m_client->fetchCaptureThumbnail(captureId, this, [this, serial](const ApiResult& result, const QByteArray& jpeg) {
            if (serial != m_detailSerial || !result.ok) {
                return;
            }
            m_detailPicture->setProperty("jpeg", jpeg);
            drawDetailPicture(jpeg, QJsonObject::fromVariantMap(m_detailPicture->property("analysis").toMap()));
        });
    }
}

// 상세 그림: 썸네일에 객체 상자와 번호(아래 객체 목록의 번호)를 그린다.
void AiSearchView::drawDetailPicture(const QByteArray& jpeg, const QJsonObject& analysis) {
    QPixmap picture;
    if (jpeg.isEmpty() || !picture.loadFromData(jpeg, "JPG")) {
        return;
    }
    picture = picture.scaledToWidth(kDetailWidth, Qt::SmoothTransformation);
    const QJsonObject frame = analysis.value("frame").toObject();
    const int frameWidth = frame.value("width").toInt();
    const int frameHeight = frame.value("height").toInt();
    if (frameWidth > 0 && frameHeight > 0) {
        QPainter painter(&picture);
        const double sx = double(picture.width()) / frameWidth;
        const double sy = double(picture.height()) / frameHeight;
        const QJsonArray objects = analysis.value("objects").toArray();
        for (int i = 0; i < objects.size(); ++i) {
            const QJsonObject box = objects.at(i).toObject().value("bbox").toObject();
            if (box.isEmpty()) {
                continue;
            }
            const QRectF rect(box.value("x").toInt() * sx, box.value("y").toInt() * sy,
                              box.value("w").toInt() * sx, box.value("h").toInt() * sy);
            painter.setPen(QPen(QColor(255, 170, 0), 2));
            painter.drawRect(rect);
            const QRectF tag(rect.left(), rect.top(), 16, 16);
            painter.fillRect(tag, QColor(255, 170, 0));
            painter.setPen(Qt::black);
            painter.drawText(tag, Qt::AlignCenter, QString::number(i + 1));
        }
    }
    m_detailPicture->setPixmap(picture);
}

// 분석 문서(concept 6.1절)를 읽기 좋은 글로. 값은 어휘의 영어 글자이다. 정해진 어휘(종류, 색, 행동, 방향, 위치, 성별,
// 나이, 차종, 조명, 날씨, 혼잡도)는 화면 말로 바꾸고, 모델이 자유롭게 쓰는 낱말(장소, 옷 종류, 소지품, 이벤트 이름)과
// 어휘에 없는 값은 받은 그대로 보인다.
QString AiSearchView::detailHtml(const QString& cameraId, const QDateTime& time, const QJsonObject& analysis) const {
    const auto esc = [](const QString& text) { return text.toHtmlEscaped(); };
    QString html = QString("<p><b>%1</b><br>%2</p>").arg(esc(cameraName(cameraId)), time.toString("yyyy-MM-dd HH:mm:ss"));
    if (analysis.isEmpty()) {
        return html + "<p>" + tr("ai_search_view.detail_no_analysis") + "</p>";
    }
    const QJsonObject scene = analysis.value("scene").toObject();
    html += "<p>" + esc(scene.value("summary").toString()) + "</p>";

    // 장면: 알 수 없는 값(unknown)은 줄을 만들지 않는다.
    QStringList sceneParts;
    struct SceneField { const char* field; const char* label; const char* group; };   // group: 어휘의 번역 묶음 (없으면 자유 낱말)
    const SceneField sceneFields[] = {
        {"location_type", "detail_location", nullptr}, {"lighting", "detail_lighting", "lighting"},
        {"weather", "detail_weather", "weather"}, {"crowd_level", "detail_crowd", "crowd"}};
    for (const auto& [field, label, group] : sceneFields) {
        QString value = scene.value(QLatin1String(field)).toString();
        if (group) {
            value = enumWord(group, value);    // unknown / none 은 빈 글자가 된다
        }
        if (!value.isEmpty() && value != "unknown") {
            sceneParts << QString("%1: %2").arg(tr(qPrintable(QString("ai_search_view.%1").arg(QLatin1String(label)))), esc(value));
        }
    }
    if (!sceneParts.isEmpty()) {
        html += "<p style='color:#aaaaaa'>" + sceneParts.join(" &nbsp;·&nbsp; ") + "</p>";
    }

    // 객체: 번호는 그림의 상자 번호와 같다.
    const QJsonArray objects = analysis.value("objects").toArray();
    html += "<p><b>" + tr("ai_search_view.detail_objects").arg(objects.size()) + "</b></p>";
    for (int i = 0; i < objects.size(); ++i) {
        const QJsonObject object = objects.at(i).toObject();
        QString name = enumWord("type", object.value("type").toString());
        if (name.isEmpty()) {
            name = object.value("type").toString();
        }
        if (object.value("count").toInt(1) > 1) {
            name += QString(" x%1").arg(object.value("count").toInt());
        }
        QStringList facts;
        const QString action = enumWord("action", object.value("action").toString());
        if (!action.isEmpty()) {
            facts << action;
        }
        for (const char* field : {"direction", "region"}) {
            const QString value = enumWord(field, object.value(QLatin1String(field)).toString());
            if (!value.isEmpty()) {
                facts << esc(value);
            }
        }
        html += QString("<p><b>%1. %2</b>%3").arg(i + 1).arg(esc(name), facts.isEmpty() ? QString() : " &nbsp;(" + facts.join(", ") + ")");
        const QJsonObject attributes = object.value("attributes").toObject();
        for (auto it = attributes.begin(); it != attributes.end(); ++it) {
            QString value;
            if (it.value().isArray()) {
                QStringList values;
                for (const QJsonValue& entry : it.value().toArray()) {
                    values << entry.toString();
                }
                value = values.join(", ");
            } else {
                value = it.value().toVariant().toString();
            }
            if (value.isEmpty() || value == "unknown" || value == "none") {
                continue;
            }
            if (it.key().endsWith("color")) {
                value = enumWord("color", value);
            } else if (it.key() == "gender") {
                value = enumWord("gender", value);
            } else if (it.key() == "age_group") {
                value = enumWord("age", value);
            } else if (it.key() == "vehicle_type") {
                value = enumWord("vehicle", value);
            }
            // 속성 이름: 번역이 있으면 그 말, 없으면 받은 이름 그대로 (모델이 새 속성을 내도 보이게).
            const QString key = "ai_search_view.attr_" + it.key();
            const QString label = tr(qPrintable(key));
            html += QString("<br>&nbsp;&nbsp;&nbsp;%1: %2").arg(esc(label == key ? it.key() : label), esc(value));
        }
        html += "</p>";
    }

    QStringList events;
    for (const QJsonValue& entry : analysis.value("events").toArray()) {
        events << esc(entry.toString());
    }
    if (!events.isEmpty()) {
        html += "<p>" + tr("ai_search_view.detail_events").arg(events.join(", ")) + "</p>";
    }
    const QJsonObject anomaly = analysis.value("anomaly").toObject();
    if (anomaly.value("flag").toBool()) {
        html += "<p style='color:#ff6b6b'>" + tr("ai_search_view.detail_anomaly").arg(esc(anomaly.value("reason").toString())) + "</p>";
    }
    const QJsonObject model = analysis.value("model").toObject();
    if (!model.isEmpty()) {
        html += "<p style='color:#888888'>" + tr("ai_search_view.detail_model")
                    .arg(esc(model.value("name").toString()), esc(model.value("prompt_version").toString()))
                    .arg(model.value("latency_ms").toInt()) + "</p>";
    }
    return html;
}

void AiSearchView::setEngine(EngineClient* client, CameraDirectory* cameras) {
    m_client = client;
    m_cameras = cameras;
    if (cameras) {
        connect(cameras, &CameraDirectory::cameraAdded, this, &AiSearchView::refreshCameraList);
        connect(cameras, &CameraDirectory::cameraRemoved, this, &AiSearchView::refreshCameraList);
        connect(cameras, &CameraDirectory::cameraUpdated, this, &AiSearchView::refreshCameraList);
    }
    refreshCameraList();
}

void AiSearchView::refreshCameraList() {
    const QString selected = m_cameraCombo->currentData().toString();
    const QSignalBlocker blocker(m_cameraCombo);
    m_cameraCombo->clear();
    m_cameraCombo->addItem(tr("ai_search_view.all_cameras"), QString());
    if (m_cameras) {
        const QList<CameraInfo> cameras = m_cameras->getAllCameras();
        for (const CameraInfo& camera : cameras) {
            m_cameraCombo->addItem(camera.name, camera.id);
        }
    }
    m_cameraCombo->setCurrentIndex(qMax(0, m_cameraCombo->findData(selected)));
}

void AiSearchView::onPeriodChanged() {
    const bool custom = m_periodCombo->currentData().toInt() == 0;
    m_fromEdit->setEnabled(custom);
    m_toEdit->setEnabled(custom);
}

QString AiSearchView::cameraName(const QString& cameraId) const {
    if (m_cameras && m_cameras->contains(cameraId)) {
        return m_cameras->getCamera(cameraId).name;
    }
    return cameraId.left(8);   // 지워진 카메라의 캡처
}

void AiSearchView::showStatus(const QString& text) {
    m_statusLabel->setText(text);
}

void AiSearchView::searchNow(const QString& keyword) {
    m_periodCombo->setCurrentIndex(m_periodCombo->findData(30 * 24 * 3600));
    m_keywordEdit->setText(keyword);
    onSearch();
}

void AiSearchView::setSortByRelevance(bool on) {
    m_sortCombo->setCurrentIndex(m_sortCombo->findData(on ? "relevance" : "time"));
}

void AiSearchView::askNow(const QString& question) {
    m_questionEdit->setText(question);
    onAsk();
}

QString AiSearchView::colorWord(const QString& value) const {
    const QString key = "ai_search_view.color_" + value;
    const QString text = tr(qPrintable(key));
    return text == key ? value : text;
}

// 문장으로 찾기. 엔진이 문장을 조건으로 바꿔 찾고, 그 조건을 함께 돌려준다.
void AiSearchView::onAsk() {
    const QString question = m_questionEdit->text().trimmed();
    if (question.isEmpty()) {
        return;
    }
    if (!m_client || !m_client->isConnected()) {
        showStatus(tr("ai_search_view.engine_not_connected"));
        return;
    }
    const int serial = ++m_searchSerial;
    m_askButton->setEnabled(false);
    m_searchButton->setEnabled(false);
    m_interpretedLabel->hide();
    showStatus(tr("ai_search_view.interpreting"));
    qInfo().noquote() << "AI search: question" << question;
    m_client->searchByQuery(question, m_sortCombo->currentData().toString(), this, [this, serial](const ApiResult& result) {
        if (serial != m_searchSerial) {
            return;
        }
        m_askButton->setEnabled(true);
        m_searchButton->setEnabled(true);
        if (!result.ok) {
            qWarning() << "AI search: question failed:" << result.errorCode << result.errorMessage;
            m_results->clear();
            if (result.errorCode == "analyzer_off") {
                showStatus(tr("ai_search_view.analyzer_off"));
            } else if (result.errorCode == "analyzer_unreachable") {
                showStatus(tr("ai_search_view.analyzer_unreachable").arg(result.errorMessage));
            } else {
                showStatus(tr("ai_search_view.search_failed").arg(result.errorCode, result.errorMessage));
            }
            return;
        }
        qInfo().noquote() << "AI search: interpreted as"
                          << QJsonDocument(result.body.value("interpreted").toObject()).toJson(QJsonDocument::Compact);
        showInterpreted(result.body.value("interpreted").toObject());
        showResults(result.body);
    });
}

// 엔진이 문장을 어떻게 이해했는지 한 줄로 보여 주고, 나타낼 수 있는 만큼 아래 조건 칸에도 채운다.
void AiSearchView::showInterpreted(const QJsonObject& conditions) {
    const QDateTime from = ApiJson::parseTime(conditions.value("from").toString()).toLocalTime();
    const QDateTime to = ApiJson::parseTime(conditions.value("to").toString()).toLocalTime();
    const QJsonArray cameraIds = conditions.value("cameraIds").toArray();
    const QJsonArray objects = conditions.value("objects").toArray();
    const QJsonArray keywords = conditions.value("keywords").toArray();

    const auto translated = [this](const char* group, const QString& value) {
        const QString key = QString("ai_search_view.%1_%2").arg(QLatin1String(group), value);
        const QString text = tr(qPrintable(key));
        return text == key ? value : text;
    };

    QStringList parts;
    parts << QString("%1 ~ %2").arg(from.toString("yyyy-MM-dd HH:mm"), to.toString("yyyy-MM-dd HH:mm"));
    QStringList cameraNames;
    for (const QJsonValue& id : cameraIds) {
        cameraNames << cameraName(id.toString());
    }
    if (!cameraNames.isEmpty()) {
        parts << cameraNames.join(", ");
    }
    for (const QJsonValue& value : objects) {
        const QJsonObject object = value.toObject();
        const QJsonObject attributes = object.value("attributes").toObject();
        QStringList details;
        for (auto it = attributes.constBegin(); it != attributes.constEnd(); ++it) {
            const QString text = it.value().toString();
            if (it.key() == "color") {
                details << colorWord(text);
            } else if (it.key() == "upper_color") {
                details << tr("ai_search_view.upper_color").arg(colorWord(text));
            } else if (it.key() == "lower_color") {
                details << tr("ai_search_view.lower_color").arg(colorWord(text));
            } else if (it.key() == "gender") {
                details << translated("gender", text);
            } else {
                details << text;
            }
        }
        if (object.contains("action")) {
            details << translated("action", object.value("action").toString());
        }
        for (const char* key : {"direction", "region"}) {
            if (object.contains(QLatin1String(key))) {
                details << object.value(QLatin1String(key)).toString();
            }
        }
        const QString name = object.contains("type") ? translated("type", object.value("type").toString())
                                                     : tr("ai_search_view.any_object");
        parts << (details.isEmpty() ? name : QString("%1 (%2)").arg(name, details.join(", ")));
    }
    QStringList words;
    for (const QJsonValue& keyword : keywords) {
        words << keyword.toString();
    }
    if (!words.isEmpty()) {
        parts << tr("ai_search_view.interpreted_keywords").arg(words.join(", "));
    }
    m_interpretedLabel->setText(tr("ai_search_view.interpreted").arg(parts.join("  ·  ")));
    m_interpretedLabel->show();

    // 조건 칸: 기간은 직접 입력으로, 카메라는 하나일 때만, 객체 조건은 하나일 때만 옮긴다.
    m_periodCombo->setCurrentIndex(m_periodCombo->findData(0));
    m_fromEdit->setDateTime(from);
    m_toEdit->setDateTime(to);
    m_cameraCombo->setCurrentIndex(cameraIds.size() == 1 ? qMax(0, m_cameraCombo->findData(cameraIds.first().toString())) : 0);
    const QJsonObject object = objects.size() == 1 ? objects.first().toObject() : QJsonObject();
    const QJsonObject attributes = object.value("attributes").toObject();
    QString color = attributes.value("color").toString();
    if (color.isEmpty()) {
        color = attributes.value("upper_color").toString();
    }
    if (color.isEmpty()) {
        color = attributes.value("lower_color").toString();
    }
    m_typeCombo->setCurrentIndex(qMax(0, m_typeCombo->findData(object.value("type").toString())));
    m_colorCombo->setCurrentIndex(qMax(0, m_colorCombo->findData(color)));
    m_actionCombo->setCurrentIndex(qMax(0, m_actionCombo->findData(object.value("action").toString())));
    m_keywordEdit->setText(words.join(' '));
}

void AiSearchView::onSearch() {
    if (!m_client || !m_client->isConnected()) {
        showStatus(tr("ai_search_view.engine_not_connected"));
        return;
    }
    m_interpretedLabel->hide();   // 이제 조건 칸의 값으로 찾는다
    // 기간: 고른 길이만큼 지금부터 거슬러, 또는 직접 넣은 범위.
    const int seconds = m_periodCombo->currentData().toInt();
    QDateTime to = QDateTime::currentDateTime();
    QDateTime from = to.addSecs(-seconds);
    if (seconds == 0) {
        from = m_fromEdit->dateTime();
        to = m_toEdit->dateTime();
        if (to <= from) {
            showStatus(tr("ai_search_view.invalid_period"));
            return;
        }
    } else {
        m_fromEdit->setDateTime(from);
        m_toEdit->setDateTime(to);
    }

    QJsonObject body{
        {"from", from.toUTC().toString(Qt::ISODateWithMs)},
        {"to", to.toUTC().toString(Qt::ISODateWithMs)},
    };
    if (!m_cameraCombo->currentData().toString().isEmpty()) {
        body.insert("cameraIds", QJsonArray{m_cameraCombo->currentData().toString()});
    }
    // 종류·색·행동은 한 객체의 조건이다: "노란 옷을 입고 걷는 사람".
    QJsonObject object;
    if (!m_typeCombo->currentData().toString().isEmpty()) {
        object.insert("type", m_typeCombo->currentData().toString());
    }
    if (!m_actionCombo->currentData().toString().isEmpty()) {
        object.insert("action", m_actionCombo->currentData().toString());
    }
    if (!m_colorCombo->currentData().toString().isEmpty()) {
        object.insert("attributes", QJsonObject{{"color", m_colorCombo->currentData().toString()}});
    }
    if (!object.isEmpty()) {
        body.insert("objects", QJsonArray{object});
    }
    QJsonArray keywords;
    const QStringList words = m_keywordEdit->text().split(QRegularExpression(R"([\s,]+)"), Qt::SkipEmptyParts);
    for (const QString& word : words) {
        keywords.append(word);
    }
    if (!keywords.isEmpty()) {
        body.insert("keywords", keywords);
    }
    body.insert("sort", m_sortCombo->currentData().toString());

    const int serial = ++m_searchSerial;
    m_searchButton->setEnabled(false);
    showStatus(tr("ai_search_view.searching"));
    qInfo().noquote() << "AI search:" << QJsonDocument(body).toJson(QJsonDocument::Compact);
    m_client->searchCaptures(body, this, [this, serial](const ApiResult& result) {
        if (serial != m_searchSerial) {
            return;
        }
        m_searchButton->setEnabled(true);
        if (!result.ok) {
            qWarning() << "AI search failed:" << result.errorCode << result.errorMessage;
            m_results->clear();
            showStatus(tr("ai_search_view.search_failed").arg(result.errorCode, result.errorMessage));
            return;
        }
        showResults(result.body);
    });
}

void AiSearchView::showResults(const QJsonObject& body) {
    m_results->clear();
    const QJsonArray items = body.value("items").toArray();
    const int matched = body.value("matchedCaptures").toInt();
    qInfo() << "AI search:" << items.size() << "event(s) from" << matched << "capture(s)";
    if (items.isEmpty()) {
        showStatus(tr("ai_search_view.no_results"));
        return;
    }
    showStatus(body.value("truncated").toBool()
                   ? tr("ai_search_view.result_count_truncated").arg(items.size()).arg(matched)
                   : tr("ai_search_view.result_count").arg(items.size()).arg(matched));

    // 관련도 순으로 받았을 때만 점수를 보여 준다 (키워드가 없으면 엔진이 score 를 주지 않는다).
    const bool showScore = m_sortCombo->currentData().toString() == "relevance";
    QPixmap placeholder(kThumbSize);
    placeholder.fill(QColor(40, 40, 40));
    for (const QJsonValue& value : items) {
        const QJsonObject event = value.toObject();
        const CaptureInfo capture = ApiJson::captureFromJson(event.value("capture").toObject());
        const QString cameraId = event.value("cameraId").toString();
        const QDateTime start = ApiJson::parseTime(event.value("start").toString()).toLocalTime();
        const QDateTime end = ApiJson::parseTime(event.value("end").toString()).toLocalTime();
        const int count = event.value("count").toInt(1);

        // 객체를 한 줄로: "사람 (노랑, 걷기) · 가방 (빨강)". 상자는 썸네일에 그린다.
        QStringList described;
        QList<QRect> boxes;
        const QJsonArray objects = event.value("objects").toArray();
        for (const QJsonValue& objectValue : objects) {
            const QJsonObject object = objectValue.toObject();
            const QJsonObject attributes = object.value("attributes").toObject();
            const auto word = [this](const char* group, const QString& value) { return enumWord(group, value); };
            QString name = word("type", object.value("type").toString());
            if (name.isEmpty()) {
                name = object.value("type").toString();
            }
            if (object.value("count").toInt(1) > 1) {
                name += QString(" x%1").arg(object.value("count").toInt());
            }
            QStringList details;
            for (const char* attribute : {"color", "upper_color", "lower_color"}) {
                const QString text = word("color", attributes.value(QLatin1String(attribute)).toString());
                if (!text.isEmpty() && !details.contains(text)) {
                    details << text;
                }
            }
            const QString action = word("action", object.value("action").toString());
            if (!action.isEmpty()) {
                details << action;
            }
            described << (details.isEmpty() ? name : QString("%1 (%2)").arg(name, details.join(", ")));
            const QJsonObject box = object.value("bbox").toObject();
            if (!box.isEmpty()) {
                boxes << QRect(box.value("x").toInt(), box.value("y").toInt(), box.value("w").toInt(), box.value("h").toInt());
            }
        }

        QString when = start.toString("yyyy-MM-dd HH:mm:ss");
        if (count > 1) {
            when += QString(" ~ %1  (%2)").arg(end.toString("HH:mm:ss"), tr("ai_search_view.capture_count").arg(count));
        }
        if (showScore && event.contains("score")) {
            when += "    " + tr("ai_search_view.score").arg(event.value("score").toDouble(), 0, 'f', 2);
        }
        QString text = QString("%1    %2\n%3").arg(cameraName(cameraId), when, capture.summary);
        if (!described.isEmpty()) {
            text += "\n" + described.join("  ·  ");
        }
        auto* item = new QListWidgetItem(QIcon(placeholder), text, m_results);
        item->setData(kCameraIdRole, cameraId);
        item->setData(kTimeRole, start);
        item->setData(kCaptureIdRole, capture.id);
        item->setData(kCaptureIdsRole, event.value("captureIds").toArray().toVariantList());
        item->setToolTip(tr("ai_search_view.result_tooltip"));
        item->setSizeHint(QSize(0, kThumbSize.height() + 12));
        loadThumbnail(item, capture.id, capture.width, capture.height, boxes);
    }
    m_results->setCurrentRow(0);   // 첫 결과의 상세를 바로 보여 준다
    if (m_startDetailIndex > 0) {
        stepDetail(m_startDetailIndex);   // 시험용 (--ai-capture)
    }
}

// 썸네일을 받아 객체 상자를 그려 넣는다. 상자 좌표는 분석 이미지(frameWidth x frameHeight) 기준이라 비율로 줄인다.
void AiSearchView::loadThumbnail(QListWidgetItem* item, qint64 captureId, int frameWidth, int frameHeight,
                                 const QList<QRect>& boxes) {
    const int serial = m_searchSerial;
    m_client->fetchCaptureThumbnail(captureId, this,
        [this, item, serial, frameWidth, frameHeight, boxes](const ApiResult& result, const QByteArray& jpeg) {
            if (serial != m_searchSerial) {
                return;   // 새 검색으로 목록이 바뀌었다 (item 은 이미 지워졌다)
            }
            QPixmap picture;
            if (!result.ok || !picture.loadFromData(jpeg, "JPG")) {
                return;
            }
            item->setData(kJpegRole, jpeg);
            if (item == m_results->currentItem() && m_detailIndex == 0) {
                // 상세가 먼저 떴다: 그 분석 문서로 그림을 채운다.
                drawDetailPicture(jpeg, QJsonObject::fromVariantMap(m_detailPicture->property("analysis").toMap()));
            }
            picture = picture.scaled(kThumbSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            if (frameWidth > 0 && frameHeight > 0 && !boxes.isEmpty()) {
                QPainter painter(&picture);
                painter.setPen(QPen(QColor(255, 170, 0), 2));
                const double sx = double(picture.width()) / frameWidth;
                const double sy = double(picture.height()) / frameHeight;
                for (const QRect& box : boxes) {
                    painter.drawRect(QRectF(box.x() * sx, box.y() * sy, box.width() * sx, box.height() * sy));
                }
            }
            item->setIcon(QIcon(picture));
        });
}

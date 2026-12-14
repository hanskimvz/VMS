#include "app_language.h"
#include "app_settings.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

namespace {

using StringTable = QHash<QByteArray, QString>;

QLocale localeFor(const QString& code) {
    if (code == "ko") {
        return QLocale(QLocale::Korean, QLocale::SouthKorea);
    }
    if (code == "zh") {
        return QLocale(QLocale::Chinese, QLocale::SimplifiedHanScript, QLocale::China);
    }
    return QLocale(QLocale::English, QLocale::UnitedStates);
}

// { "group": { "key": "value" } } 를 "group.key" -> "value" 로 편다. 깊이는 제한하지 않는다.
void flatten(const QJsonObject& object, const QByteArray& prefix, StringTable& table) {
    for (auto it = object.begin(); it != object.end(); ++it) {
        const QByteArray key = prefix + it.key().toUtf8();
        if (it.value().isObject()) {
            flatten(it.value().toObject(), key + '.', table);
        } else if (it.value().isString()) {
            table.insert(key, it.value().toString());
        }
    }
}

// JSON 파일 하나를 table 에 덮어 쓴다. 파일이 없으면 false, 형식이 틀리면 경고를 남기고 false.
bool loadJson(const QString& path, StringTable& table) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!doc.isObject()) {
        qWarning() << "Language: cannot parse" << path << "-" << parseError.errorString()
                   << "at offset" << parseError.offset;
        return false;
    }
    flatten(doc.object(), QByteArray(), table);
    return true;
}

// 내장 리소스를 먼저 읽고, 실행 폴더의 같은 이름 파일로 덮어 쓴다.
StringTable loadLanguage(const QString& code) {
    StringTable table;
    if (!loadJson(QString(":/i18n/%1.json").arg(code), table)) {
        qWarning() << "Language: built-in strings for" << code << "are missing.";
    }
    const QString external = translationFilePath(code);
    if (loadJson(external, table)) {
        qInfo() << "Language: using" << external;
    }
    return table;
}

// tr("group.key") 의 키를 JSON 값으로 바꿔 주는 번역기. 컨텍스트(클래스 이름)는 보지 않는다.
class JsonTranslator : public QTranslator {
public:
    JsonTranslator(const StringTable& strings, const StringTable& fallback, QObject* parent)
        : QTranslator(parent), m_strings(strings), m_fallback(fallback) {}

    bool isEmpty() const override { return false; }

    QString translate(const char* context, const char* sourceText,
                      const char* disambiguation, int n) const override {
        Q_UNUSED(context);
        Q_UNUSED(disambiguation);
        Q_UNUSED(n);
        const QByteArray key = QByteArray::fromRawData(sourceText, static_cast<qsizetype>(qstrlen(sourceText)));
        auto it = m_strings.constFind(key);
        if (it != m_strings.constEnd()) {
            return it.value();
        }
        it = m_fallback.constFind(key);
        if (it != m_fallback.constEnd()) {
            return it.value();
        }
        return QString();   // 우리 키가 아니다(Qt 자체 문자열 등). 다음 번역기로 넘어간다.
    }

private:
    StringTable m_strings;
    StringTable m_fallback;
};

} // namespace

QString resolveLanguageCode(const QString& code) {
    if (code == "en" || code == "ko" || code == "zh") {
        return code;
    }
    switch (QLocale::system().language()) {
    case QLocale::Korean:  return QStringLiteral("ko");
    case QLocale::Chinese: return QStringLiteral("zh");
    default:               return QStringLiteral("en");
    }
}

QString translationFilePath(const QString& resolvedCode) {
    return QDir(QCoreApplication::applicationDirPath())
        .filePath(QString("translations/%1.json").arg(resolvedCode));
}

QString installAppLanguage() {
    const QString code = resolveLanguageCode(AppSettings().language());

    // 영어는 모든 키를 가진 기준 파일이고, 다른 언어에 빠진 키의 대체 값이다.
    const StringTable english = loadLanguage("en");
    const StringTable strings = code == "en" ? english : loadLanguage(code);

    if (code != "en") {
        int missing = 0;
        for (auto it = english.constBegin(); it != english.constEnd(); ++it) {
            if (!strings.contains(it.key())) {
                qWarning() << "Language:" << code << "has no value for key" << it.key();
                ++missing;
            }
        }
        if (missing > 0) {
            qWarning() << "Language:" << missing << "key(s) fall back to English.";
        }
    }

    qApp->installTranslator(new JsonTranslator(strings, english, qApp));

    // 숫자·날짜·용량 단위("GB", "바이트")는 QLocale 기본값을 따른다. 화면 글과 같은 언어로 맞춘다.
    const bool translated = code == "en" || !strings.isEmpty();
    QLocale::setDefault(localeFor(translated ? code : QStringLiteral("en")));
    qInfo() << "Language:" << code << "(" << strings.size() << "strings )";

    if (code == "en") {
        return code;
    }

    // Qt 가 만드는 표준 대화상자의 버튼(OK/Cancel 등) 번역. 배포 폴더 또는 Qt 설치 폴더에서 찾는다.
    auto* qtTranslator = new QTranslator(qApp);
    const QString qtName = QString("qtbase_%1").arg(code == "zh" ? QStringLiteral("zh_CN") : code);
    if (qtTranslator->load(qtName, QDir(QCoreApplication::applicationDirPath()).filePath("translations"))
        || qtTranslator->load(qtName, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        qApp->installTranslator(qtTranslator);
    } else {
        delete qtTranslator;
        qWarning() << "Language: Qt's own translation" << qtName << "was not found; standard buttons stay in English.";
    }

    return code;
}

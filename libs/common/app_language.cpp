#include "app_language.h"
#include "app_settings.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

namespace {

// 설정에 저장하는 언어 코드 → 번역 파일 이름에 쓰는 로캘 이름 (Qt 의 qtbase_*.qm 과 같은 규칙).
QString localeNameFor(const QString& code) {
    return code == "zh" ? QStringLiteral("zh_CN") : code;
}

QLocale localeFor(const QString& code) {
    if (code == "ko") {
        return QLocale(QLocale::Korean, QLocale::SouthKorea);
    }
    if (code == "zh") {
        return QLocale(QLocale::Chinese, QLocale::SimplifiedHanScript, QLocale::China);
    }
    return QLocale(QLocale::English, QLocale::UnitedStates);
}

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
        .filePath(QString("translations/vms_%1.qm").arg(localeNameFor(resolvedCode)));
}

QString installAppLanguage() {
    const QString code = resolveLanguageCode(AppSettings().language());

    // 숫자·날짜·용량 단위("GB", "바이트")는 QLocale 기본값을 따른다. 화면 글과 섞이지 않도록
    // 번역을 실제로 설치했을 때만 그 언어의 로캘로 바꾼다.
    QLocale::setDefault(localeFor("en"));

    if (code == "en") {
        qInfo() << "Language: en";
        return code;   // 소스 문자열이 영어다
    }

    // 우리 화면의 번역
    const QString appQm = translationFilePath(code);
    auto* appTranslator = new QTranslator(qApp);
    if (QFileInfo::exists(appQm) && appTranslator->load(appQm)) {
        qApp->installTranslator(appTranslator);
        QLocale::setDefault(localeFor(code));
        qInfo() << "Language:" << code << "(" << appQm << ")";
    } else {
        delete appTranslator;
        qWarning() << "Language:" << code << "selected but no translation file at" << appQm
                   << "- the UI stays in English.";
        return QStringLiteral("en");
    }

    // Qt 가 만드는 표준 대화상자의 버튼(OK/Cancel 등) 번역. 배포 폴더 또는 Qt 설치 폴더에서 찾는다.
    auto* qtTranslator = new QTranslator(qApp);
    const QString qtName = QString("qtbase_%1").arg(localeNameFor(code));
    if (qtTranslator->load(qtName, QDir(QCoreApplication::applicationDirPath()).filePath("translations"))
        || qtTranslator->load(qtName, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        qApp->installTranslator(qtTranslator);
    } else {
        delete qtTranslator;
        qWarning() << "Language: Qt's own translation" << qtName << "was not found; standard buttons stay in English.";
    }

    return code;
}

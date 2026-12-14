#include "snapshot.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
QString g_folderForThisRun;

// 파일 이름에 쓸 수 없는 글자를 바꾼다.
QString safeName(const QString& name) {
    QString safe;
    for (const QChar c : name.trimmed()) {
        safe += (c.unicode() < 0x20 || QStringLiteral("\\/:*?\"<>|").contains(c)) ? QChar('_') : c;
    }
    while (safe.endsWith('.') || safe.endsWith(' ')) {     // Windows 는 끝의 점과 공백을 떼어 버린다
        safe.chop(1);
    }
    return safe.isEmpty() ? QStringLiteral("camera") : safe.left(80);
}
}

namespace Snapshot {

QString folder() {
    if (!g_folderForThisRun.isEmpty()) {
        return g_folderForThisRun;
    }
    QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.isEmpty()) {
        pictures = QDir::homePath();
    }
    return QDir(pictures).filePath("VMS");
}

void setFolderForThisRun(const QString& folder) {
    g_folderForThisRun = folder;
}

bool save(const QImage& image, const QString& cameraName, const QDateTime& time, QString* path, QString* error) {
    if (image.isNull()) {
        *error = "no picture";
        return false;
    }
    const QDir dir(folder());
    if (!dir.mkpath(".")) {
        *error = "cannot create the folder " + QDir::toNativeSeparators(dir.absolutePath());
        return false;
    }
    const QDateTime stamp = time.isValid() ? time.toLocalTime() : QDateTime::currentDateTime();
    const QString base = safeName(cameraName) + "_" + stamp.toString("yyyyMMdd_HHmmss_zzz");
    // 멈춘 그림을 두 번 저장하면 같은 이름이 된다: 덮어쓰지 않고 번호를 붙인다.
    QString file = dir.filePath(base + ".jpg");
    for (int n = 2; QFileInfo::exists(file) && n < 1000; ++n) {
        file = dir.filePath(QString("%1_%2.jpg").arg(base).arg(n));
    }
    if (!image.save(file, "JPG", 92)) {
        *error = "cannot write " + QDir::toNativeSeparators(file);
        return false;
    }
    *path = QDir::toNativeSeparators(file);
    qInfo().noquote() << "Snapshot:" << *path << QString("%1x%2").arg(image.width()).arg(image.height());
    return true;
}

}

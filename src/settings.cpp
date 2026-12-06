#include "settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace Settings {

QString defaultPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/rinse/settings.json";
}

QJsonObject read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

bool save(const QString &path, const QString &key, const QJsonValue &value) {
    QFile existing(path);
    if (existing.exists() && existing.open(QIODevice::ReadOnly)) {
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(existing.readAll(), &error);
        existing.close();
        if (error.error != QJsonParseError::NoError || !doc.isObject()) {
            const QString aside = path + ".unreadable-" + QString::number(QDateTime::currentSecsSinceEpoch());
            if (!QFile::rename(path, aside))
                return false;
        }
    }
    QJsonObject settings = read(path);
    settings.insert(key, value);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(settings).toJson());
    return file.commit();
}

} // namespace Settings

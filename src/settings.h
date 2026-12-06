#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

// ~/.config/rinse/settings.json, shared with the Rust Rinse: the quote
// setting, the AI model and the saved tasks all live there.
namespace Settings {

QString defaultPath();
QJsonObject read(const QString &path);
// Rewrites the file with one key changed and every other key kept,
// atomically. A file that isn't readable JSON is set aside first as
// settings.json.unreadable-<time>, never silently replaced, so the tasks in
// it can be recovered. Returns false when the write failed.
bool save(const QString &path, const QString &key, const QJsonValue &value);

} // namespace Settings

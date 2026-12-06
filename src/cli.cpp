#include "cli.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTextStream>

#include <cstdio>
#include <unistd.h>

#include "backend.h"
#include "ops.h"

namespace {

const char *Usage = R"(Rinse: paste, rinse, copy.

Usage:
  rinse [FILE]             open the window, with FILE's text (also: rinse open [FILE])
  rinse clip [TOOL|TASK]   clean the clipboard in place (Smart Clean by default)
  rinse run TOOL... < in   clean standard input with tools or saved tasks, in order
  rinse ops                list the tools and saved tasks
  rinse --help | --version

Add --json to clip, run or ops for output a script can read.
Smart Clean's quote style comes from the window's setting.
)";

// A tool id, or the name of a saved task, run on the text. False when it's neither.
bool runOne(const Backend &settings, const QString &name, QString *text, QString *error) {
    if (Ops::exists(name)) {
        *text = Ops::apply(name, *text, settings.options(), error);
        return true;
    }
    const int task = settings.taskIndex(name);
    if (task < 0)
        return false;
    *text = Backend::runSteps(*text, settings.tasks()[task].toMap().value("steps").toList(), settings.options(), error);
    return true;
}

bool known(const Backend &settings, const QString &name) { return Ops::exists(name) || settings.taskIndex(name) >= 0; }

void out(const QString &text) {
    QTextStream(stdout) << text;
}

void err(const QString &text) {
    QTextStream(stderr) << "rinse: " << text << "\n";
}

void printJson(const QJsonObject &object) {
    out(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)) + "\n");
}

// A desktop notification, for `rinse clip` run from a key binding where no
// one sees a terminal; printed instead when notify-send isn't there.
void notify(const QString &summary, const QString &body) {
    const bool shown = QProcess::execute("notify-send", {"-a", "Rinse", "-t", "2500", summary, body}) == 0;
    if (!shown)
        QTextStream(stderr) << "rinse: " << summary << ": " << body << "\n";
}

// For an error that is also printed to stderr: shown on the desktop, unless
// a script asked for --json, and never printed a second time.
void notify(const QString &summary, const QString &body, bool json) {
    if (!json)
        QProcess::execute("notify-send", {"-a", "Rinse", "-t", "2500", summary, body});
}

bool clipboardTool(const QString &tool, QString *error) {
    if (QStandardPaths::findExecutable(tool).isEmpty()) {
        *error = "wl-clipboard isn't installed (on Omarchy: omarchy pkg add wl-clipboard).";
        return false;
    }
    return true;
}

int clip(const QString &tool, bool json) {
    QString error;
    const Backend settings;
    if (!known(settings, tool)) {
        err("unknown tool or task: " + tool + " (rinse ops lists them)");
        return 1;
    }
    if (!clipboardTool("wl-paste", &error) || !clipboardTool("wl-copy", &error)) {
        notify("Rinse couldn't clean the clipboard", error, json);
        err(error);
        return 1;
    }
    QProcess paste;
    paste.start("wl-paste", {"--no-newline", "--type", "text"});
    if (!paste.waitForFinished(5000) || paste.exitStatus() != QProcess::NormalExit) {
        error = "Couldn't read the clipboard: wl-paste didn't answer.";
        notify("Rinse couldn't clean the clipboard", error, json);
        err(error);
        return 1;
    }
    const QString before = QString::fromUtf8(paste.readAllStandardOutput());
    // wl-paste fails both for an empty clipboard and for no Wayland at all;
    // only the first is fine.
    const QString pasteError = QString::fromUtf8(paste.readAllStandardError()).trimmed();
    if (paste.exitCode() != 0 && !pasteError.contains("No selection", Qt::CaseInsensitive)
        && !pasteError.contains("Nothing is copied", Qt::CaseInsensitive)
        && !pasteError.contains("No suitable type", Qt::CaseInsensitive)) {
        error = "Couldn't read the clipboard. " + pasteError;
        notify("Rinse couldn't clean the clipboard", error, json);
        err(error);
        return 1;
    }
    if (before.isEmpty()) {
        if (json)
            printJson({{"changed", false}, {"reason", "empty"}});
        else
            notify("Rinse", "The clipboard has no text.");
        return 0;
    }
    QString after = before;
    runOne(settings, tool, &after, &error);
    if (!error.isEmpty()) {
        notify("Rinse couldn't clean the clipboard", error, json);
        err(error);
        return 1;
    }
    // A tool that keeps nothing (extract emails from text without any)
    // leaves the clipboard as it was instead of emptying it.
    if (after.isEmpty()) {
        if (json)
            printJson({{"changed", false}, {"reason", "nothing-left"}});
        else
            notify("Rinse", "Nothing was left after cleaning, so the clipboard is unchanged.");
        return 0;
    }
    const int removed = Ops::hiddenCount(before) - Ops::hiddenCount(after);
    if (after == before) {
        if (json)
            printJson({{"changed", false}, {"reason", "clean"}});
        else
            notify("Rinse", "Clipboard was already clean.");
        return 0;
    }
    QProcess copy;
    // Always offered as plain text: left to guess, wl-copy would offer
    // cleaned JSON as application/json only.
    copy.start("wl-copy", {"--type", "text/plain;charset=utf-8"});
    copy.write(after.toUtf8());
    copy.closeWriteChannel();
    if (!copy.waitForFinished(5000) || copy.exitStatus() != QProcess::NormalExit || copy.exitCode() != 0) {
        error = "Couldn't copy to the clipboard. " + QString::fromUtf8(copy.readAllStandardError()).trimmed();
        notify("Rinse couldn't clean the clipboard", error, json);
        err(error);
        return 1;
    }
    if (json) {
        printJson({{"changed", true}, {"characters", Ops::characterCount(after)}, {"hiddenRemoved", std::max(removed, 0)}});
    } else {
        QString extra;
        if (removed == 1)
            extra = " · 1 hidden character removed";
        else if (removed > 1)
            extra = QString(" · %1 hidden characters removed").arg(removed);
        notify("Clipboard rinsed ✨", QString("%1 characters%2").arg(Ops::characterCount(after)).arg(extra));
    }
    return 0;
}

int runTools(const QStringList &tools, bool json) {
    if (tools.isEmpty()) {
        err("name at least one tool (rinse ops lists them)");
        return 1;
    }
    const Backend settings;
    for (const QString &tool : tools)
        if (!known(settings, tool)) {
            err("unknown tool or task: " + tool + " (rinse ops lists them)");
            return 1;
        }
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly)) {
        err("couldn't read standard input");
        return 1;
    }
    const QString before = QString::fromUtf8(in.readAll());
    QString text = before;
    for (const QString &tool : tools) {
        QString error;
        runOne(settings, tool, &text, &error);
        if (!error.isEmpty()) {
            err(tool + ": " + error);
            return 1;
        }
    }
    if (json)
        printJson({{"text", text}, {"changed", text != before}});
    else
        out(text);
    return 0;
}

int listTools(bool json) {
    QJsonArray list;
    for (const QVariant &entry : Backend::catalog()) {
        const QVariantMap tool = entry.toMap();
        if (json)
            list.append(QJsonObject::fromVariantMap(tool));
        else
            out(tool["id"].toString().leftJustified(26) + tool["label"].toString() + "\n");
    }
    const Backend settings;
    QJsonArray tasks;
    for (const QVariant &task : settings.tasks()) {
        const QString name = task.toMap().value("name").toString();
        if (json)
            tasks.append(QJsonObject{{"name", name}, {"steps", task.toMap().value("steps").toList().size()}});
        else
            out("task: " + name + "\n");
    }
    if (json)
        out(QString::fromUtf8(QJsonDocument(QJsonObject{{"tools", list}, {"tasks", tasks}}).toJson(QJsonDocument::Compact)) + "\n");
    return 0;
}

} // namespace

namespace Cli {

bool wants(int argc, char *argv[]) {
    if (argc < 2)
        return false;
    const QByteArray command = argv[1];
    return command == "clip" || command == "run" || command == "ops" || command == "help" || command == "--help"
        || command == "-h" || command == "--version" || command == "-V";
}

int run(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("rinse");
    QStringList args = app.arguments().mid(1);
    const bool json = args.removeAll("--json") > 0;
    const QString command = args.takeFirst();
    if (command == "--version" || command == "-V") {
        out("rinse " + QString(RINSE_VERSION) + "\n");
        return 0;
    }
    if (command == "help" || command == "--help" || command == "-h") {
        out(Usage);
        return 0;
    }
    if (command == "ops")
        return listTools(json);
    if (command == "run")
        return runTools(args, json);
    return clip(args.value(0, "smart_clean"), json);
}

} // namespace Cli

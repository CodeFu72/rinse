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
  rinse                    open the window (also: rinse open)
  rinse clip [TOOL]        clean the clipboard in place (Smart Clean by default)
  rinse run TOOL... < in   clean standard input with one or more tools, in order
  rinse ops                list the tools
  rinse --help | --version

Add --json to clip, run or ops for output a script can read.
Smart Clean's quote style comes from the window's setting.
)";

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

bool clipboardTool(const QString &tool, QString *error) {
    if (QStandardPaths::findExecutable(tool).isEmpty()) {
        *error = "wl-clipboard isn't installed (on Omarchy: omarchy pkg add wl-clipboard).";
        return false;
    }
    return true;
}

int clip(const QString &tool, bool json) {
    QString error;
    if (!Ops::exists(tool)) {
        err("unknown tool: " + tool + " (rinse ops lists them)");
        return 1;
    }
    if (!clipboardTool("wl-paste", &error) || !clipboardTool("wl-copy", &error)) {
        notify("Rinse couldn't clean the clipboard", error);
        err(error);
        return 1;
    }
    QProcess paste;
    paste.start("wl-paste", {"--no-newline", "--type", "text"});
    paste.waitForFinished(5000);
    const QString before = QString::fromUtf8(paste.readAllStandardOutput());
    if (before.isEmpty()) {
        if (json)
            printJson({{"changed", false}, {"reason", "empty"}});
        else
            notify("Rinse", "The clipboard has no text.");
        return 0;
    }
    const Backend settings;
    const QString after = Ops::apply(tool, before, settings.options());
    const int removed = Ops::hiddenCount(before) - Ops::hiddenCount(after);
    if (after == before) {
        if (json)
            printJson({{"changed", false}, {"reason", "clean"}});
        else
            notify("Rinse", "Clipboard was already clean.");
        return 0;
    }
    QProcess copy;
    copy.start("wl-copy", {});
    copy.write(after.toUtf8());
    copy.closeWriteChannel();
    if (!copy.waitForFinished(5000) || copy.exitCode() != 0) {
        error = "Couldn't copy to the clipboard. " + QString::fromUtf8(copy.readAllStandardError()).trimmed();
        notify("Rinse couldn't clean the clipboard", error);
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
    for (const QString &tool : tools)
        if (!Ops::exists(tool)) {
            err("unknown tool: " + tool + " (rinse ops lists them)");
            return 1;
        }
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly)) {
        err("couldn't read standard input");
        return 1;
    }
    const QString before = QString::fromUtf8(in.readAll());
    const Backend settings;
    QString text = before;
    for (const QString &tool : tools)
        text = Ops::apply(tool, text, settings.options());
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
    if (json)
        out(QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)) + "\n");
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

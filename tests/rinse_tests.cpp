#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QTextCursor>
#include <QTextDocument>
#include <QtTest>

#include "ai.h"
#include "settings.h"
#include "backend.h"
#include "ops.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

QString run(const QString &id, const QString &text) { return Ops::apply(id, text); }

// A tiny stand-in for Ollama on 127.0.0.1: answers the four endpoints Rinse
// uses, streams its chat reply in pieces, and records what it was asked.
// Local requests finish in milliseconds, but a busy build machine can stall
// one for seconds; the AI tests wait this long before calling it a failure.
constexpr int Network = 30000;

class FakeOllama : public QObject {
public:
    QStringList installed{"qwen3:4b-instruct", "gpt-oss:120b-cloud"};
    QList<QByteArray> chatPieces{"{\"message\":{\"content\":\"<think>hmm</think>Here is the text:\\n\"}}\n",
                                 "{\"message\":{\"content\":\"Hello there.\"}}\n", "{\"done\":true}\n"};
    QByteArray lastChat;

    FakeOllama() {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = server.nextPendingConnection();
            auto *buffer = new QByteArray;
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
                *buffer += socket->readAll();
                const qsizetype headerEnd = buffer->indexOf("\r\n\r\n");
                if (headerEnd < 0)
                    return;
                const QByteArray head = buffer->left(headerEnd);
                static const QRegularExpression lengthHeader("content-length: *(\\d+)", QRegularExpression::CaseInsensitiveOption);
                const auto length = lengthHeader.match(QString::fromLatin1(head));
                const int bodySize = length.hasMatch() ? length.captured(1).toInt() : 0;
                if (buffer->size() < headerEnd + 4 + bodySize)
                    return;
                const QByteArray path = head.split(' ').value(1);
                const QByteArray body = buffer->mid(headerEnd + 4, bodySize);
                delete buffer;
                answer(socket, path, body);
            });
        });
    }
    QUrl url() const { return QUrl(QString("http://127.0.0.1:%1").arg(server.serverPort())); }

private:
    void answer(QTcpSocket *socket, const QByteArray &path, const QByteArray &body) {
        auto reply = [socket](const QByteArray &json) {
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                          + QByteArray::number(json.size()) + "\r\nConnection: close\r\n\r\n" + json);
            socket->disconnectFromHost();
        };
        if (path == "/api/version") {
            reply("{\"version\":\"0.0.0\"}");
        } else if (path == "/api/tags") {
            QJsonArray models;
            for (const QString &name : installed)
                models.append(QJsonObject{{"name", name}});
            reply(QJsonDocument(QJsonObject{{"models", models}}).toJson(QJsonDocument::Compact));
        } else if (path == "/api/show") {
            reply("{\"model_info\":{},\"remote_host\":null}");
        } else {
            lastChat = body;
            socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\nConnection: close\r\n\r\n");
            for (int i = 0; i < chatPieces.size(); ++i)
                QTimer::singleShot(30 * (i + 1), socket, [socket, piece = chatPieces[i]] { socket->write(piece); });
            QTimer::singleShot(30 * (chatPieces.size() + 1), socket, [socket] { socket->disconnectFromHost(); });
        }
    }
    QTcpServer server;
};

} // namespace

class RinseTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    // ---------- the tools, ported case for case from the Rust Rinse ----------

    void everyToolRuns() {
        const QString sample = QString::fromUtf8("Hello  “World”…​ visit https://x.com, mail a@b.co\n\n\n\tcall (281) 479-4277 😀\n");
        QCOMPARE(Ops::ids().size(), 55);
        QCOMPARE(Backend::catalog().size(), 55);
        for (const QString &id : Ops::ids()) {
            QString error;
            Ops::apply(id, sample, {}, &error);
            QVERIFY2(error.isEmpty(), qPrintable(id));
            Ops::apply(id, QString(), {}, &error);
            QVERIFY2(error.isEmpty(), qPrintable(id + " on empty text"));
        }
        QString error;
        QCOMPARE(Ops::apply("no_such_tool", "x", {}, &error), QString("x"));
        QVERIFY(!error.isEmpty());
    }

    void smartCleanBasics() {
        const QString dirty = QString::fromUtf8("﻿  \n Hello there​  friend \r\n\r\n\r\n“quoted” it’s­fine \n\n");
        QCOMPARE(Ops::smartClean(dirty), QString(" Hello there friend\n\n\"quoted\" it'sfine"));
    }

    void smartCleanQuoteModes() {
        const QString t = QString::fromUtf8("“Hi” it’s \"me\"");
        QCOMPARE(Ops::smartClean(t, Ops::QuoteMode::Straight), QString("\"Hi\" it's \"me\""));
        QCOMPARE(Ops::smartClean(t, Ops::QuoteMode::Keep), t);
        QCOMPARE(Ops::smartClean(t, Ops::QuoteMode::Curly), QString::fromUtf8("“Hi” it’s “me”"));
    }

    void quoteBars() {
        const QString pasted = QString::fromUtf8("ST,\n│\n│  Sorry for the slow reply.\n│\n│  A few things:\n│  1. Hold points.\n│     indented more\nThanks\n▌ other bar");
        QCOMPARE(run("remove_quote_bars", pasted),
                 QString("ST,\n\nSorry for the slow reply.\n\nA few things:\n1. Hold points.\n   indented more\nThanks\nother bar"));
        const QString tree = QString::fromUtf8("src\n│   ├── main.rs\n│   └── ops.rs\n└── ui");
        QCOMPARE(run("remove_quote_bars", tree), tree);
        QCOMPARE(run("smart_clean", QString::fromUtf8("│ Hello  there\n│ friend")), QString("Hello there\nfriend"));
    }

    void keepsTheJoinerInsideEmoji() {
        const QString family = QString::fromUtf8("👨‍👩‍👧");
        QCOMPARE(run("remove_invisible", family), family);
        QCOMPARE(run("remove_invisible", QString::fromUtf8("a‍b")), QString("ab"));
        QCOMPARE(Ops::hiddenCount(family), 0);
        QCOMPARE(Ops::hiddenCount(QString::fromUtf8("a‍b c​")), 3);
        QVERIFY(!Ops::isHiddenAt(family, 2));
        QVERIFY(Ops::isHiddenAt(QString::fromUtf8("a‍b"), 1));
    }

    void indentationSurvivesExtraSpaceRemoval() {
        QCOMPARE(run("remove_extra_spaces", "    x  =   1   "), QString("    x = 1"));
    }

    void joinsWrappedLines() {
        const QString t = "This is a long\nwrapped para-\ngraph here.\n\n- item one\n- item two\n# Head\nnext line";
        QCOMPARE(run("join_paragraphs", t),
                 QString("This is a long wrapped paragraph here.\n\n- item one\n- item two\n# Head\nnext line"));
    }

    void curlyQuotes() {
        QCOMPARE(run("quotes_curly", "\"Hi,\" she said. 'Don't' in the '90s"),
                 QString::fromUtf8("“Hi,” she said. ‘Don’t’ in the ’90s"));
        QCOMPARE(run("quotes_straight", QString::fromUtf8("“a” ‘b’ «c»")), QString("\"a\" 'b' \"c\""));
        QCOMPARE(run("quotes_angle", "\"hi\" don't"), QString::fromUtf8("«hi» don’t"));
        QCOMPARE(run("single_to_double", "'hi' don't"), QString("\"hi\" don't"));
    }

    void caseTools() {
        QCOMPARE(run("sentence_case", "HELLO THERE. i am here! ok"), QString("Hello there. I am here! Ok"));
        QCOMPARE(run("title_case", "the lord of the rings: the return of NASA"),
                 QString("The Lord of the Rings: The Return of NASA"));
        QCOMPARE(run("title_case", "A TALE OF TWO CITIES"), QString("A Tale of Two Cities"));
    }

    void duplicates() {
        QCOMPARE(run("remove_duplicate_words", "the the cat sat sat on The the mat"), QString("the cat sat on The mat"));
        QCOMPARE(run("remove_duplicate_lines", "a\nb\na\n\n\nb"), QString("a\nb\n\n"));
    }

    void lineNumbersAndQuotePrefixes() {
        QCOMPARE(run("add_line_numbers", "a\nb"), QString("1. a\n2. b"));
        QCOMPARE(run("remove_line_numbers", "1. a\n 2) b\n2026 was good"), QString("a\n b\n2026 was good"));
        QCOMPARE(run("remove_quote_prefix", "> > hi\n>there"), QString("hi\nthere"));
    }

    void naturalSort() {
        QCOMPARE(run("sort_lines", "item 10\nItem 2\nitem 1"), QString("item 1\nItem 2\nitem 10"));
        QCOMPARE(run("sort_words", "b10 a b2"), QString("a b2 b10"));
        QCOMPARE(run("reverse_lines", "a\nb\nc\n"), QString("c\nb\na\n"));
    }

    void tabs() {
        QCOMPARE(run("tabs_to_spaces", "\tx\ty"), QString("    x   y"));
        QCOMPARE(run("spaces_to_tabs", "      x"), QString("\t  x"));
        QCOMPARE(run("indent_less", "\tx\n  y\n      z"), QString("x\ny\n  z"));
    }

    void html() {
        const QString h = "<html><head><title>T</title><style>p{}</style></head><body><h1>Title</h1>\n<p>Fish &amp; chips&nbsp;&#8212; <b>bold</b></p><ul><li>one</li><li>two</li></ul><script>x()</script></body></html>";
        QCOMPARE(run("html_to_text", h), QString::fromUtf8("Title\n\nFish & chips — bold\n\n• one\n• two"));
        // A <style> inside <head> can't end the head early and leak the title.
        QCOMPARE(run("html_to_text", "<head><style>p{}</style><title>Secret</title></head><body>Hi</body>"), QString("Hi"));
        // An unclosed <style> doesn't swallow everything up to a later </script>.
        QVERIFY(run("html_to_text", "<style>p{} <p>Keep me</p><script>x()</script>").contains("Keep me"));
    }

    void convertTools() {
        QCOMPARE(run("url_encode", "a b&c"), QString("a%20b%26c"));
        QCOMPARE(run("url_decode", "a%20b%26c"), QString("a b&c"));
        QCOMPARE(run("rot13", "Hello"), QString("Uryyb"));
        QCOMPARE(run("emoji_to_text", QString::fromUtf8("hi 😀")), QString("hi [grinning face]"));
        QCOMPARE(run("upside_down", "hi"), QString::fromUtf8("ıɥ"));
        // Accents and emoji stay whole.
        QCOMPARE(run("upside_down", QString::fromUtf8("é👍🏽")), QString::fromUtf8("👍🏽é"));
        QCOMPARE(run("mirror", "(ab)"), QString("(ba)"));
    }

    void extraction() {
        const QString t = "See https://example.com/about). Or www.x.com, mail sam@example.com or SAM@example.com.\nCall 555-201-0147 or (555) 201-0199 on 2026-11-03.";
        QCOMPARE(run("extract_links", t), QString("https://example.com/about\nwww.x.com"));
        QCOMPARE(run("extract_emails", t), QString("sam@example.com"));
        QCOMPARE(run("extract_phones", t), QString("555-201-0147\n(555) 201-0199"));
        QCOMPARE(run("extract_unique_words", "a b A c"), QString("a\nb\nc"));
    }

    void compactAndLines() {
        QCOMPARE(run("compact", "Hello\nworld.\n\n\nNext  para\nhere."), QString("Hello world.\nNext para here."));
        QCOMPARE(run("single_to_double_returns", "a\nb\n\nc"), QString("a\n\nb\n\nc"));
        QCOMPARE(run("split_sentences", "One. Two! Three?"), QString("One.\nTwo!\nThree?"));
        QCOMPARE(run("dots_to_ellipsis", "wait..."), QString::fromUtf8("wait…"));
    }

    void counts() {
        QCOMPARE(Ops::wordCount("Hello, wide world."), 3);
        QCOMPARE(Ops::characterCount(QString::fromUtf8("é👍🏽")), 2);
        QCOMPARE(Ops::lineCount(""), 0);
        QCOMPARE(Ops::lineCount("a\nb"), 2);
    }

    // ---------- the backend ----------

    void quoteSettingKeepsTheOtherSettings() {
        // The Rust Rinse keeps its saved tasks in the same file.
        QTemporaryDir dir;
        const QString path = dir.filePath("rinse/settings.json");
        QVERIFY(QDir(dir.path()).mkpath("rinse"));
        QVERIFY(write(path, R"({"smart_quotes": "curly", "tasks": [{"name": "Web page"}]})"));
        Backend backend(path);
        QCOMPARE(backend.quoteMode(), QString("curly"));
        backend.setQuoteMode("keep");
        const QJsonObject saved = readCatalog(path);
        QCOMPARE(saved.value("smart_quotes").toString(), QString("keep"));
        QCOMPARE(saved.value("tasks").toArray().size(), 1);
        QCOMPARE(Backend(path).quoteMode(), QString("keep"));
    }

    void tasksRunSaveAndDelete() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        // No file yet: the three starter tasks, as the Rust Rinse had.
        Backend backend(path);
        QCOMPARE(backend.tasks().size(), 3);
        QCOMPARE(backend.taskIndex("web page → notes"), 1);

        // A find-and-replace step with a group, then a tool.
        const QVariantList steps{QVariantMap{{"op", "replace"}, {"find", "(\\w+)@example\\.com"}, {"replace", "$1 at work"}, {"regex", true}},
                                 QVariantMap{{"op", "upper_case"}}};
        QCOMPARE(Backend::runSteps("mail sam@example.com", steps, {}), QString("MAIL SAM AT WORK"));
        QString error;
        QCOMPARE(Backend::runSteps("x", {QVariantMap{{"op", "nope"}}}, {}, &error), QString("x"));
        QVERIFY(!error.isEmpty());

        QCOMPARE(backend.saveTask(-1, "Shout", {QVariantMap{{"op", "upper_case"}}}), QString());
        QVERIFY(!backend.saveTask(-1, "shout", {QVariantMap{{"op", "lower_case"}}}).isEmpty());  // the name is taken
        QVERIFY(!backend.saveTask(-1, "  ", {QVariantMap{{"op", "lower_case"}}}).isEmpty());
        QVERIFY(!backend.saveTask(-1, "Empty", {}).isEmpty());
        QCOMPARE(Backend(path).tasks().size(), 4);
        backend.deleteTask(0);
        const Backend reread(path);
        QCOMPARE(reread.tasks().size(), 3);
        QCOMPARE(reread.taskIndex("Email → Obsidian"), -1);
        QCOMPARE(reread.taskIndex("Shout"), 2);
    }

    void settingsThatCantBeReadAreLeftAlone() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        QVERIFY(write(path, "{\"tasks\": [], \"smart_quotes\": \"curly\"}"));
        QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner));
        QVERIFY(!Settings::save(path, "tab_width", 2));
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QCOMPARE(Settings::read(path).value("smart_quotes").toString(), QString("curly"));
    }

    void reviewFixes() {
        // Quotes just inside other quotes open, too.
        QCOMPARE(run("quotes_curly", "\"'Hello'\""), QString("“‘Hello’”"));
        QCOMPARE(run("quotes_curly", "'\"Hello\"'"), QString("‘“Hello”’"));
        QCOMPARE(run("quotes_curly", "“‘Hello’”"), QString("“‘Hello’”"));
        QCOMPARE(run("quotes_curly", "don't \"go\""), QString("don’t “go”"));
        // A doctype isn't text.
        QCOMPARE(run("html_to_text", "<!DOCTYPE html>\n<p>Hi</p>").trimmed(), QString("Hi"));
        // Punctuation outside a closing bracket.
        QCOMPARE(run("extract_links", "(see https://example.com/foo.)"), QString("https://example.com/foo"));
        // Persian keeps the non-joiner between letters; English loses it.
        const QString persian = QString::fromUtf8("می\u200Cخواهم");
        QCOMPARE(run("remove_invisible", persian), persian);
        QCOMPARE(Ops::hiddenCount(persian), 0);
        QCOMPARE(run("remove_invisible", QString::fromUtf8("ab\u200Ccd")), QString("abcd"));
        // $10 is group 1 and a 0 when there's no group 10.
        const auto m = QRegularExpression("(\\d+)").match("5");
        QCOMPARE(Backend::expandReplacement(m, "$10", true), QString("50"));
    }

    void unreadableSettingsAreSetAside() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        QVERIFY(write(path, "{ not json"));
        Backend backend(path);
        backend.setQuoteMode("curly");
        QCOMPARE(Backend(path).quoteMode(), QString("curly"));
        QCOMPARE(QDir(dir.path()).entryList({"settings.json.unreadable-*"}).size(), 1);
    }

    // ---------- the offline AI ----------

    void aiTidiesWhatTheModelSays() {
        QCOMPARE(Ai::tidy("<think>hmm</think>\n\nHello there.", "hi"), QString("Hello there."));
        QCOMPARE(Ai::tidy("```markdown\n# Title\n- a\n```", "x"), QString("# Title\n- a"));
        QCOMPARE(Ai::tidy("Here is the revised text:\nHello.", "x"), QString("Hello."));
        QCOMPARE(Ai::tidy("\"Hello.\"", "hello"), QString("Hello."));
        QCOMPARE(Ai::tidy("\"Quoted\" stays", "\"quoted\" stays"), QString("\"Quoted\" stays"));
        QCOMPARE(Ai::tidy("Hi", "hi\n"), QString("Hi\n"));
        QCOMPARE(Ai::tidy("\"Hi,\" she said. \"Bye.\"", "hi she said bye"), QString("\"Hi,\" she said. \"Bye.\""));
        QCOMPARE(Ai::tidy("Hello,  \n\nThanks.  ", "x"), QString("Hello,\n\nThanks."));
        QCOMPARE(Ai::visible("<think>partial"), QString());
        QVERIFY(Ai::modelNameOk("qwen3:4b"));
        QVERIFY(!Ai::modelNameOk("gpt-oss:120b-cloud"));
        QVERIFY(!Ai::modelNameOk("../../etc"));
        QCOMPARE(Ai::catalog().size(), 7);
    }

    void aiRewritesThroughALocalModel() {
        QTemporaryDir dir;
        FakeOllama ollama;
        Ai ai(dir.filePath("settings.json"), nullptr, ollama.url(), QString());
        ai.start("ai_grammar", "hello there.");
        QVERIFY(ai.busy());
        QTRY_VERIFY_WITH_TIMEOUT(ai.done(), Network);
        QCOMPARE(ai.error(), QString());
        QCOMPARE(ai.output(), QString("Hello there."));
        const QJsonObject asked = QJsonDocument::fromJson(ollama.lastChat).object();
        QCOMPARE(asked.value("model").toString(), QString("qwen3:4b-instruct"));
        QCOMPARE(asked.value("messages").toArray().last().toObject().value("content").toString(), QString("hello there."));
        // A cloud model is never offered.
        QTRY_COMPARE_WITH_TIMEOUT(ai.models(), QStringList{"qwen3:4b-instruct"}, Network);

        // The model choice is kept for next time; a model that isn't there says how to get it.
        ollama.installed = {"qwen3:4b-instruct", "llama3:8b"};
        ai.setModel("llama3:8b");
        QCOMPARE(Ai(dir.filePath("settings.json")).model(), QString("llama3:8b"));
        ollama.installed = {"qwen3:4b-instruct"};
        ai.start("ai_summary", "Some text.");
        QTRY_VERIFY_WITH_TIMEOUT(!ai.busy(), Network);
        QVERIFY(ai.error().contains("ollama pull llama3:8b"));

        // Stopping drops the reply.
        ai.setModel("qwen3:4b-instruct");
        ai.start("ai_summary", "Some text.");
        ai.stop();
        QVERIFY(!ai.busy());
        QTest::qWait(300);
        QVERIFY(!ai.done());
        QCOMPARE(ai.output(), QString());
    }

    void aiSaysWhenOllamaIsMissing() {
        QTemporaryDir dir;
        QTcpServer closed;
        QVERIFY(closed.listen(QHostAddress::LocalHost));
        const quint16 port = closed.serverPort();
        closed.close();
        Ai ai(dir.filePath("settings.json"), nullptr, QUrl(QString("http://127.0.0.1:%1").arg(port)), QString());
        ai.start("ai_grammar", "hello");
        QTRY_VERIFY_WITH_TIMEOUT(!ai.busy(), Network);
        QVERIFY(ai.error().contains("Ollama isn't installed"));
        ai.start("ai_grammar", "   ");
        QVERIFY(ai.error().contains("Nothing to rewrite"));
    }

    void replacementsExpandGroupsOnlyInRegexMode() {
        const QRegularExpression re("(?<first>\\w+) (\\w+)");
        const auto m = re.match("hello world");
        QCOMPARE(Backend::expandReplacement(m, "$2 $1", true), QString("world hello"));
        QCOMPARE(Backend::expandReplacement(m, "${first}!$$", true), QString("hello!$"));
        QCOMPARE(Backend::expandReplacement(m, "$2 $1", false), QString("$2 $1"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowCleansFindsAndUndoes() {
        // A temp language, theme and settings file, so the test never depends
        // on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.filePath("settings.json"));
        // Declared before the engine, so it outlives the window that reads it.
        Ai ai(dir.filePath("settings.json"), nullptr, QUrl("http://127.0.0.1:9"), QString());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("ai", &ai);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QVERIFY(backend.document());
        QVERIFY(backend.empty());

        // Pasted text keeps its non-breaking space and zero-width space: the
        // editor's own `text` would have turned the first into a plain space.
        QTextCursor cursor(backend.document());
        cursor.insertText(QString::fromUtf8("Hello  world​ and  “more”"));
        QCOMPARE(backend.hidden(), 2);
        auto *hidden = item(window->contentItem(), "hiddenCount");
        QVERIFY(hidden && hidden->isVisible());
        QCOMPARE(hidden->property("text").toString(), QString("2 hidden characters"));
        QCOMPARE(backend.words(), 4);

        // Show hidden only paints: the text and its undo history stay as they are.
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier | Qt::ShiftModifier);
        QVERIFY(backend.showHidden());
        QCOMPARE(backend.text(), QString::fromUtf8("Hello  world​ and  “more”"));

        QTest::keyClick(window, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(backend.text(), QString("Hello world and \"more\""));
        QCOMPARE(backend.hidden(), 0);
        QVERIFY(!hidden->isVisible());
        QVERIFY(item(window->contentItem(), "status")->property("text").toString().contains("2 hidden characters removed"));

        // One Ctrl+Z puts the whole clean back.
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.text(), QString::fromUtf8("Hello  world​ and  “more”"));
        QTest::keyClick(window, Qt::Key_Return, Qt::ControlModifier);

        // Find counts as you type; Replace all is one step too.
        QTest::keyClick(window, Qt::Key_H, Qt::ControlModifier);
        auto *findBar = item(window->contentItem(), "findBar");
        QVERIFY(findBar && findBar->isVisible());
        QTest::keyClick(window, Qt::Key_O);
        QCOMPARE(backend.matchCount(), 3);
        QCOMPARE(item(window->contentItem(), "matchCount")->property("text").toString(), QString("3 matches"));
        QCOMPARE(backend.replaceAll("0"), 3);
        QCOMPARE(backend.text(), QString("Hell0 w0rld and \"m0re\""));
        QCOMPARE(backend.matchCount(), 0);
        // An expression that only matches empty strings finds nothing and replaces nothing.
        backend.setFindRegex(true);
        backend.setFindText("x?");
        QCOMPARE(backend.matchCount(), 0);
        QCOMPARE(backend.replaceAll("!"), 0);
        QCOMPARE(backend.text(), QString("Hell0 w0rld and \"m0re\""));
        backend.setFindRegex(false);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!findBar->isVisible());

        // A tool on a selection changes only the selection, and the
        // selection stays, so a second tool works on the same words.
        QQuickItem *editor = item(window->contentItem(), "editor");
        QVERIFY(QMetaObject::invokeMethod(editor, "select", Q_ARG(int, 0), Q_ARG(int, 5)));
        QVERIFY(QMetaObject::invokeMethod(window, "runTool", Q_ARG(QVariant, "upper_case"), Q_ARG(QVariant, "UPPERCASE")));
        QCOMPARE(backend.text(), QString("HELL0 w0rld and \"m0re\""));
        QCOMPARE(editor->property("selectionStart").toInt(), 0);
        QCOMPARE(editor->property("selectionEnd").toInt(), 5);

        // The task editor opens on a saved task with its steps, and the
        // window's own keys rest while it's open.
        auto *tasks = window->findChild<QObject *>("taskDialog");
        QVERIFY(tasks);
        QVERIFY(QMetaObject::invokeMethod(tasks, "edit", Q_ARG(QVariant, 2)));
        QTRY_VERIFY(tasks->property("opened").toBool());
        QCOMPARE(tasks->property("steps").toList().size(), 4);
        const QString before = backend.text();
        QTest::keyClick(window, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(backend.text(), before);
        QVERIFY(QMetaObject::invokeMethod(tasks, "close"));
        QTRY_VERIFY(!tasks->property("visible").toBool());

        // The AI view says plainly when there's no Ollama (nothing listens on port 9).
        auto *review = window->findChild<QObject *>("aiReview");
        QVERIFY(QMetaObject::invokeMethod(review, "begin", Q_ARG(QVariant, "ai_grammar"), Q_ARG(QVariant, "Fix grammar"),
                                          Q_ARG(QVariant, 0), Q_ARG(QVariant, 0)));
        QTRY_VERIFY(review->property("opened").toBool());
        QTRY_VERIFY(ai.error().contains("Ollama isn't installed"));
        QVERIFY(QMetaObject::invokeMethod(review, "close"));
        QTRY_VERIFY(!review->property("visible").toBool());
        QCOMPARE(backend.text(), before);

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void commandLineRunsTools() {
        // The binary itself, with no display: `rinse run` and `rinse ops`.
        const QString binary = QCoreApplication::applicationDirPath() + "/rinse";
        QVERIFY2(!binary.isEmpty(), "build/rinse not found");
        QProcess process;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove("WAYLAND_DISPLAY");
        env.remove("DISPLAY");
        QTemporaryDir home;
        env.insert("XDG_CONFIG_HOME", home.path());
        process.setProcessEnvironment(env);
        process.start(binary, {"run", "smart_clean", "upper_case"});
        process.write(QString::fromUtf8("hi there​\n\n\n").toUtf8());
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 0);
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()), QString("HI THERE"));

        process.start(binary, {"run", "nope"});
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(process.readAllStandardError().contains("unknown tool"));

        process.start(binary, {"ops", "--json"});
        QVERIFY(process.waitForFinished(10000));
        const QJsonObject listed = QJsonDocument::fromJson(process.readAllStandardOutput()).object();
        QCOMPARE(listed.value("tools").toArray().size(), 55);
        QCOMPARE(listed.value("tasks").toArray().size(), 3);

        // A saved task runs by name, case ignored.
        process.start(binary, {"run", "list tidy-up"});
        process.write("b\n a\n\nb\n");
        process.closeWriteChannel();
        QVERIFY(process.waitForFinished(10000));
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()), QString("a\nb"));
    }
};

QTEST_MAIN(RinseTests)
#include "rinse_tests.moc"

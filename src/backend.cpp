#include "backend.h"
#include "settings.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickTextDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSyntaxHighlighter>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>

namespace {

// More matches than this are counted but not all painted, so a pattern like
// "e" in a long text doesn't stall the window.
constexpr int MaxHighlights = 5000;

} // namespace

// Paints hidden characters and find matches over the text without changing
// it, so marking never touches the undo history. A zero-width character
// gets a little letter spacing, or its mark would have no width to show in.
class Marks : public QSyntaxHighlighter {
public:
    Marks(Backend *backend, QTextDocument *document) : QSyntaxHighlighter(document), m_backend(backend) {}

protected:
    void highlightBlock(const QString &text) override {
        const int position = currentBlock().position();
        const QList<QPair<int, int>> matches = m_backend->matches();
        if (!matches.isEmpty()) {
            QTextCharFormat match;
            match.setBackground(m_backend->matchColor());
            const int blockEnd = position + int(text.size());
            auto it = std::lower_bound(matches.begin(), matches.end(), position,
                                       [](const QPair<int, int> &m, int pos) { return m.second <= pos; });
            for (; it != matches.end() && it->first < blockEnd; ++it) {
                const int start = std::max(it->first, position) - position;
                const int end = std::min(it->second, blockEnd) - position;
                if (end > start)
                    setFormat(start, end - start, match);
            }
        }
        if (!m_backend->showHidden())
            return;
        for (qsizetype i = 0; i < text.size(); ++i) {
            if (!Ops::isHiddenAt(text, i))
                continue;
            const char32_t c = text.at(i).isHighSurrogate() && i + 1 < text.size()
                ? QChar::surrogateToUcs4(text.at(i), text.at(i + 1))
                : text.at(i).unicode();
            const int length = c > 0xFFFF ? 2 : 1;
            QTextCharFormat mark = format(int(i));
            mark.setBackground(m_backend->hiddenColor());
            if (!Ops::isOddSpace(c)) {
                mark.setFontLetterSpacingType(QFont::AbsoluteSpacing);
                mark.setFontLetterSpacing(6);
            }
            setFormat(int(i), length, mark);
        }
    }

private:
    Backend *m_backend;
};

Backend::Backend(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_settingsPath(settingsPath.isEmpty() ? Settings::defaultPath() : settingsPath) {
    const QJsonObject settings = Settings::read(m_settingsPath);
    m_options.quotes = Ops::quoteModeFromString(settings.value("smart_quotes").toString());
    m_options.tabWidth = std::clamp(settings.value("tab_width").toInt(4), 1, 16);
    m_tasks = settings.contains("tasks") ? settings.value("tasks").toArray().toVariantList() : defaultTasks();
}

QVariantList Backend::defaultTasks() {
    auto steps = [](const QStringList &ops) {
        QVariantList list;
        for (const QString &op : ops)
            list << QVariantMap{{"op", op}};
        return list;
    };
    return {
        QVariantMap{{"name", QStringLiteral("Email → Obsidian")},
                    {"steps", steps({"remove_quote_prefix", "smart_clean", "join_paragraphs"})}},
        QVariantMap{{"name", QStringLiteral("Web page → notes")},
                    {"steps", steps({"html_to_text", "smart_clean", "collapse_blank_lines"})}},
        QVariantMap{{"name", QStringLiteral("List tidy-up")},
                    {"steps", steps({"trim_lines", "remove_empty_lines", "remove_duplicate_lines", "sort_lines"})}},
    };
}

int Backend::taskIndex(const QString &name) const {
    for (int i = 0; i < m_tasks.size(); ++i)
        if (m_tasks[i].toMap().value("name").toString().compare(name.trimmed(), Qt::CaseInsensitive) == 0)
            return i;
    return -1;
}

QString Backend::runSteps(const QString &text, const QVariantList &steps, const Ops::Options &options, QString *error) {
    QString t = text;
    for (const QVariant &entry : steps) {
        const QVariantMap step = entry.toMap();
        const QString op = step.value("op").toString();
        QString stepError;
        if (op == "replace") {
            const QRegularExpression re = buildPattern(step.value("find").toString(), step.value("regex").toBool(),
                                                       step.value("case").toBool(), step.value("word").toBool(),
                                                       &stepError);
            if (step.value("find").toString().isEmpty())
                continue;
            if (stepError.isEmpty()) {
                QString out;
                qsizetype last = 0;
                for (auto it = re.globalMatch(t); it.hasNext();) {
                    const auto m = it.next();
                    out += t.mid(last, m.capturedStart() - last);
                    out += expandReplacement(m, step.value("replace").toString(), step.value("regex").toBool());
                    last = m.capturedEnd();
                }
                t = out + t.mid(last);
            }
        } else {
            t = Ops::apply(op, t, options, &stepError);
        }
        if (!stepError.isEmpty()) {
            if (error)
                *error = stepError;
            return text;
        }
    }
    return t;
}

QVariantList Backend::catalog() {
    struct Entry {
        const char *id;
        QString group, label, hint;
    };
    const QString quick = tr("Quick clean"), lines = tr("Spaces & lines"), quotes = tr("Quotes & punctuation"),
                  caseGroup = tr("Case"), remove = tr("Remove"), add = tr("Add"), sort = tr("Sort & reverse"),
                  convert = tr("Convert"), extract = tr("Extract");
    const QList<Entry> entries = {
        {"smart_clean", quick, tr("Smart Clean"),
         tr("Hidden characters, quote bars, odd spaces, quotes, trailing spaces, extra blank lines")},
        {"compact", quick, tr("Clean & Compact"), tr("Smart Clean, then rejoin wrapped lines and drop blank lines")},
        {"remove_invisible", quick, tr("Remove hidden characters"),
         tr("Zero-width spaces, BOM, soft hyphens, direction marks, control codes")},
        {"normalize_spaces", quick, tr("Normalize odd spaces"),
         tr("Non-breaking and other Unicode spaces become plain spaces")},
        {"trim_lines", lines, tr("Trim lines"), tr("Remove leading and trailing spaces on every line")},
        {"remove_extra_spaces", lines, tr("Remove extra spaces"),
         tr("Collapse runs of spaces inside lines; keeps indentation")},
        {"remove_empty_lines", lines, tr("Remove empty lines"), tr("Delete blank and whitespace-only lines")},
        {"collapse_blank_lines", lines, tr("Collapse blank lines"), tr("At most one blank line between paragraphs")},
        {"join_paragraphs", lines, tr("Join wrapped lines"),
         tr("Rejoin hard-wrapped lines; paragraphs and lists stay separate")},
        {"remove_line_breaks", lines, tr("All on one line"), tr("Replace every line break with a space")},
        {"split_sentences", lines, tr("One sentence per line"), tr("Split paragraphs into sentences")},
        {"spaces_to_returns", lines, tr("One word per line"), tr("Replace spaces with line breaks")},
        {"single_to_double_returns", lines, tr("Single → double returns"), tr("Put a blank line between every line")},
        {"double_to_single_returns", lines, tr("Double → single returns"), tr("Remove the blank lines between lines")},
        {"fix_line_breaks", lines, tr("Fix line endings"),
         tr("Windows and old Mac line endings and Unicode separators become plain line breaks")},
        {"tabs_to_spaces", lines, tr("Tabs → spaces"), tr("Expand tabs to 4-column tab stops")},
        {"spaces_to_tabs", lines, tr("Spaces → tabs"), tr("Leading groups of 4 spaces become tabs")},
        {"indent_more", lines, tr("Indent more"), tr("Add 4 spaces to every line")},
        {"indent_less", lines, tr("Indent less"), tr("Remove up to 4 spaces (or a tab) from every line")},
        {"quotes_straight", quotes, tr("Straight quotes"), tr("“ ” ‘ ’ « » become \" '")},
        {"quotes_curly", quotes, tr("Curly quotes"), tr("\" ' become “ ” ‘ ’ (apostrophes too)")},
        {"quotes_angle", quotes, tr("Angle quotes"), tr("Quotes become « » and ‹ ›")},
        {"quotes_chinese", quotes, tr("Corner quotes"), tr("Quotes become 「 」 and 『 』")},
        {"single_to_double", quotes, tr("Single → double quotes"), tr("Apostrophes inside words are left alone")},
        {"double_to_single", quotes, tr("Double → single quotes"), tr("\" becomes ' and “ ” become ‘ ’")},
        {"dots_to_ellipsis", quotes, tr("... → …"), tr("Three periods become an ellipsis")},
        {"ellipsis_to_dots", quotes, tr("… → ..."), tr("An ellipsis becomes three periods")},
        {"sentence_case", caseGroup, tr("Sentence case"), tr("Capitalize the first letter of each sentence")},
        {"title_case", caseGroup, tr("Title Case"), tr("Capitalize words; small words stay lowercase")},
        {"upper_case", caseGroup, tr("UPPERCASE"), {}},
        {"lower_case", caseGroup, tr("lowercase"), {}},
        {"random_case", caseGroup, tr("rAnDoM cAsE"), {}},
        {"remove_duplicate_lines", remove, tr("Duplicate lines"), tr("Keep the first copy of each line")},
        {"remove_duplicate_words", remove, tr("Repeated words"), tr("\"the the\" becomes \"the\"")},
        {"remove_line_numbers", remove, tr("Line numbers"), tr("Strip \"1.\", \"2)\", \"3:\" at line starts")},
        {"remove_quote_prefix", remove, tr("Quote prefixes"), tr("Strip email-style \"> \" at line starts")},
        {"remove_quote_bars", remove, tr("Quote bars │ ▌"),
         tr("Strip the bars terminals and chat apps put in front of quoted lines")},
        {"add_line_numbers", add, tr("Line numbers"), tr("1. 2. 3. …")},
        {"add_quote_prefix", add, tr("Quote prefixes"), tr("Start every line with \"> \"")},
        {"sort_lines", sort, tr("Sort lines A → Z"), tr("Natural order: 2 before 10")},
        {"sort_lines_reverse", sort, tr("Sort lines Z → A"), {}},
        {"sort_words", sort, tr("Sort words in each line"), {}},
        {"reverse_lines", sort, tr("Reverse line order"), {}},
        {"reverse_text", sort, tr("Reverse text"), tr("Backwards, character by character")},
        {"html_to_text", convert, tr("HTML → plain text"), tr("Drop tags, scripts and styles; decode entities")},
        {"url_encode", convert, tr("URL encode"), tr("Percent-encode for use in a link")},
        {"url_decode", convert, tr("URL decode"), tr("%20 becomes a space, and so on")},
        {"emoji_to_text", convert, tr("Emoji → words"), tr("😀 becomes [grinning face]")},
        {"rot13", convert, tr("ROT13"), {}},
        {"upside_down", convert, tr("uʍop ǝpısdn"), tr("Upside-down text")},
        {"mirror", convert, tr("Mirror text"), tr("Each line reversed, brackets flipped")},
        {"extract_links", extract, tr("Links"), tr("Every web address, one per line")},
        {"extract_emails", extract, tr("Email addresses"), {}},
        {"extract_phones", extract, tr("Phone numbers"), {}},
        {"extract_unique_words", extract, tr("Unique words"), tr("Each distinct word once, in order of appearance")},
    };
    QVariantList out;
    for (const Entry &e : entries)
        out << QVariantMap{{"id", QString::fromLatin1(e.id)}, {"group", e.group}, {"label", e.label}, {"hint", e.hint}};
    return out;
}

void Backend::setQuoteMode(const QString &mode) {
    const Ops::QuoteMode next = Ops::quoteModeFromString(mode);
    if (next == m_options.quotes)
        return;
    m_options.quotes = next;
    saveSetting("smart_quotes", Ops::quoteModeName(next));
    emit quoteModeChanged();
}

bool Backend::saveSetting(const QString &key, const QJsonValue &value) {
    if (Settings::save(m_settingsPath, key, value))
        return true;
    emit problem(tr("Couldn't save the settings in %1").arg(m_settingsPath));
    return false;
}

void Backend::setShowHidden(bool on) {
    if (on == m_showHidden)
        return;
    m_showHidden = on;
    emit showHiddenChanged();
    repaint();
}

void Backend::setHiddenColor(const QColor &color) {
    if (color == m_hiddenColor)
        return;
    m_hiddenColor = color;
    emit marksChanged();
    if (m_showHidden)
        repaint();
}

void Backend::setMatchColor(const QColor &color) {
    if (color == m_matchColor)
        return;
    m_matchColor = color;
    emit marksChanged();
    if (!m_matches.isEmpty())
        repaint();
}

void Backend::repaint() {
    if (!m_marks)
        return;
    m_painting = true;
    m_marks->rehighlight();
    m_painting = false;
}

QTextDocument *Backend::document() const { return m_document ? m_document->textDocument() : nullptr; }

QString Backend::text() const {
    QTextDocument *doc = document();
    return doc ? doc->toRawText().replace(QChar::ParagraphSeparator, '\n') : QString();
}

void Backend::attach(QQuickTextDocument *document) {
    if (!document || document == m_document)
        return;
    m_document = document;
    QTextDocument *doc = document->textDocument();
    m_marks = new Marks(this, doc);
    // Painting marks doesn't change the text, but Qt still reports it as a
    // change to the document; only a real edit counts and re-finds.
    connect(doc, &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (!m_painting && (removed || added))
            refresh();
    });
    refresh();
}

void Backend::refresh() {
    const QString all = text();
    m_words = Ops::wordCount(all);
    m_characters = Ops::characterCount(all);
    m_lines = Ops::lineCount(all);
    m_hidden = Ops::hiddenCount(all);
    emit statsChanged();
    if (!m_findText.isEmpty())
        refind();
}

QRegularExpression Backend::buildPattern(const QString &find, bool regex, bool matchCase, bool word, QString *error) {
    QString p = regex ? find : QRegularExpression::escape(find);
    if (word)
        p = "\\b(?:" + p + ")\\b";
    QRegularExpression::PatternOptions options =
        QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::MultilineOption;
    if (!matchCase)
        options |= QRegularExpression::CaseInsensitiveOption;
    QRegularExpression re(p, options);
    if (!re.isValid() && error)
        *error = re.errorString();
    return re;
}

QRegularExpression Backend::pattern(QString *error) const {
    return buildPattern(m_findText, m_findRegex, m_findCase, m_findWord, error);
}

void Backend::refind() {
    QList<QPair<int, int>> matches;
    int count = 0;
    QString error;
    if (!m_findText.isEmpty()) {
        const QRegularExpression re = pattern(&error);
        if (error.isEmpty()) {
            // Empty matches (^, $, .*?) aren't counted or painted, so the
            // count always agrees with what's highlighted.
            for (auto it = re.globalMatch(text()); it.hasNext();) {
                const auto m = it.next();
                if (m.capturedLength() == 0)
                    continue;
                if (++count <= MaxHighlights)
                    matches.append({int(m.capturedStart()), int(m.capturedEnd())});
            }
        }
    }
    const bool repaint = !matches.isEmpty() || !m_matches.isEmpty();
    m_matches = matches;
    m_matchCount = count;
    m_findError = error;
    emit findChanged();
    // Repainted after this edit has finished, never from inside it.
    if (repaint)
        QMetaObject::invokeMethod(this, &Backend::repaint, Qt::QueuedConnection);
}

void Backend::setFindText(const QString &text) {
    if (text == m_findText)
        return;
    m_findText = text;
    refind();
}

void Backend::setFindRegex(bool on) {
    if (on == m_findRegex)
        return;
    m_findRegex = on;
    refind();
}

void Backend::setFindCase(bool on) {
    if (on == m_findCase)
        return;
    m_findCase = on;
    refind();
}

void Backend::setFindWord(bool on) {
    if (on == m_findWord)
        return;
    m_findWord = on;
    refind();
}

void Backend::replaceRange(int start, int end, const QString &with) {
    QTextDocument *doc = document();
    if (!doc)
        return;
    QTextCursor cursor(doc);
    cursor.beginEditBlock();
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    if (with.isEmpty())
        cursor.removeSelectedText();
    else
        cursor.insertText(with);
    cursor.endEditBlock();
}

QVariantMap Backend::transform(int selectionStart, int selectionEnd,
                               const std::function<QString(const QString &, QString *)> &change) {
    const QString all = text();
    int start = std::clamp(std::min(selectionStart, selectionEnd), 0, int(all.size()));
    int end = std::clamp(std::max(selectionStart, selectionEnd), 0, int(all.size()));
    if (start == end) {
        start = 0;
        end = int(all.size());
    }
    const QString before = all.mid(start, end - start);
    QString error;
    const QString after = change(before, &error);
    const bool changed = error.isEmpty() && after != before;
    if (changed)
        replaceRange(start, end, after);
    return {{"changed", changed}, {"start", start}, {"end", start + int(changed ? after.size() : before.size())},
            {"error", error}};
}

QVariantMap Backend::applyTool(const QString &id, int selectionStart, int selectionEnd) {
    return transform(selectionStart, selectionEnd,
                     [&](const QString &t, QString *error) { return Ops::apply(id, t, m_options, error); });
}

QVariantMap Backend::applyTask(int index, int selectionStart, int selectionEnd) {
    if (index < 0 || index >= m_tasks.size())
        return {{"changed", false}, {"error", tr("That task is gone")}};
    const QVariantList steps = m_tasks[index].toMap().value("steps").toList();
    return transform(selectionStart, selectionEnd,
                     [&](const QString &t, QString *error) { return runSteps(t, steps, m_options, error); });
}

QString Backend::saveTask(int index, const QString &name, const QVariantList &steps) {
    const QString trimmed = name.trimmed();
    const int same = taskIndex(trimmed);
    if (trimmed.isEmpty() || steps.isEmpty() || (same >= 0 && same != index))
        return tr("Give the task a name no other task has, and at least one step.");
    const QVariantMap task{{"name", trimmed}, {"steps", steps}};
    const QVariantList before = m_tasks;
    if (index >= 0 && index < m_tasks.size())
        m_tasks[index] = task;
    else
        m_tasks.append(task);
    if (!saveTasks()) {
        // Not saved means not kept: the list matches what's on disk.
        m_tasks = before;
        emit tasksChanged();
        return tr("Couldn't save the settings in %1").arg(m_settingsPath);
    }
    return {};
}

void Backend::deleteTask(int index) {
    if (index < 0 || index >= m_tasks.size())
        return;
    m_tasks.removeAt(index);
    saveTasks();
}

bool Backend::saveTasks() {
    const bool saved = saveSetting("tasks", QJsonArray::fromVariantList(m_tasks));
    emit tasksChanged();
    return saved;
}

QString Backend::textRange(int start, int end) const {
    const QString all = text();
    const int s = std::clamp(std::min(start, end), 0, int(all.size()));
    const int e = std::clamp(std::max(start, end), 0, int(all.size()));
    return all.mid(s, e - s);
}

void Backend::replaceText(int start, int end, const QString &with) {
    const int size = int(text().size());
    replaceRange(std::clamp(std::min(start, end), 0, size), std::clamp(std::max(start, end), 0, size), with);
}

int Backend::paste(int start, int end) {
    const QClipboard *clipboard = QGuiApplication::clipboard();
    QString incoming = clipboard ? clipboard->text() : QString();
    if (incoming.isEmpty())
        return -1;
    // Qt turns a carriage return into a line break of its own, so a Windows
    // line ending would arrive as two; one is what the sender meant.
    incoming.replace("\r\n", "\n");
    replaceRange(std::min(start, end), std::max(start, end), incoming);
    return std::min(start, end) + int(incoming.size());
}

bool Backend::copyAll() {
    const QString all = text();
    QClipboard *clipboard = QGuiApplication::clipboard();
    if (all.isEmpty() || !clipboard)
        return false;
    clipboard->setText(all);
    return true;
}

void Backend::clear() {
    if (document())
        replaceRange(0, int(text().size()), {});
}

QVariantMap Backend::nextMatch(int from, bool backwards) const {
    if (m_matches.isEmpty())
        return {};
    QPair<int, int> found = backwards ? m_matches.last() : m_matches.first();
    if (backwards) {
        for (auto it = m_matches.crbegin(); it != m_matches.crend(); ++it)
            if (it->first < from) {
                found = *it;
                break;
            }
    } else {
        for (const auto &m : m_matches)
            if (m.first >= from) {
                found = m;
                break;
            }
    }
    return {{"start", found.first}, {"end", found.second}};
}

QString Backend::expandReplacement(const QRegularExpressionMatch &match, const QString &with, bool regex) {
    if (!regex)
        return with;
    QString out;
    for (qsizetype i = 0; i < with.size(); ++i) {
        if (with.at(i) != '$' || i + 1 >= with.size()) {
            out += with.at(i);
            continue;
        }
        const QChar next = with.at(i + 1);
        if (next == '$') {
            out += '$';
            ++i;
        } else if (next >= '0' && next <= '9') {
            // $10 is group 10 only when there is one; otherwise group 1 and a 0.
            int n = next.unicode() - '0';
            ++i;
            if (i + 1 < with.size() && with.at(i + 1) >= '0' && with.at(i + 1) <= '9') {
                const int two = n * 10 + (with.at(i + 1).unicode() - '0');
                if (two <= match.lastCapturedIndex()) {
                    n = two;
                    ++i;
                }
            }
            out += match.captured(n);
        } else if (next == '{' && with.indexOf('}', i + 2) > 0) {
            const qsizetype close = with.indexOf('}', i + 2);
            const QString name = with.mid(i + 2, close - i - 2);
            bool number = false;
            const int n = name.toInt(&number);
            out += number ? match.captured(n) : match.captured(name);
            i = close;
        } else {
            out += '$';
        }
    }
    return out;
}

int Backend::replaceOne(int start, int end, const QString &with) {
    const bool isMatch = std::find(m_matches.cbegin(), m_matches.cend(), QPair<int, int>(start, end)) != m_matches.cend();
    if (!isMatch)
        return 0;
    const QRegularExpression re = pattern(nullptr);
    const QRegularExpressionMatch m = re.match(text(), start);
    if (!m.hasMatch() || m.capturedStart() != start || m.capturedEnd() != end)
        return 0;
    replaceRange(start, end, expandReplacement(m, with, m_findRegex));
    return 1;
}

int Backend::replaceAll(const QString &with) {
    if (m_findText.isEmpty() || !m_findError.isEmpty())
        return 0;
    const QString all = text();
    const QRegularExpression re = pattern(nullptr);
    QString out;
    qsizetype last = 0;
    int count = 0;
    for (auto it = re.globalMatch(all); it.hasNext();) {
        const auto m = it.next();
        // Empty matches aren't counted or shown by Find, so they aren't replaced either.
        if (m.capturedLength() == 0)
            continue;
        out += all.mid(last, m.capturedStart() - last);
        out += expandReplacement(m, with, m_findRegex);
        last = m.capturedEnd();
        ++count;
    }
    out += all.mid(last);
    if (count && out != all)
        replaceRange(0, int(all.size()), out);
    return count;
}

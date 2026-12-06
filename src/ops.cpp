#include "ops.h"

#include <QFile>
#include <QHash>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QTextBoundaryFinder>
#include <QUrl>

#include <algorithm>
#include <functional>

namespace Ops {
namespace {

using Chars = QList<char32_t>;

Chars chars(const QString &text) {
    const QList<uint> ucs4 = text.toUcs4();
    return Chars(ucs4.cbegin(), ucs4.cend());
}
QString str(const Chars &c) { return QString::fromUcs4(c.constData(), c.size()); }
QString str(char32_t c) { return QString::fromUcs4(&c, 1); }

bool isAlnum(char32_t c) { return QChar::isLetterOrNumber(c); }
bool isAlpha(char32_t c) { return QChar::isLetter(c); }
bool isLower(char32_t c) { return QChar::isLower(c); }
bool isUpper(char32_t c) { return QChar::isUpper(c); }
bool isSpace(char32_t c) { return QChar::isSpace(c); }

// Every pattern is Unicode-aware, as the Rust regex crate's are by default.
QRegularExpression re(const QString &pattern, QRegularExpression::PatternOptions extra = {}) {
    return QRegularExpression(pattern, QRegularExpression::UseUnicodePropertiesOption | extra);
}

// The pieces of the text between one boundary and the next: graphemes,
// words (including the spaces and punctuation between them) or sentences.
QStringList segments(const QString &text, QTextBoundaryFinder::BoundaryType type) {
    QStringList out;
    QTextBoundaryFinder finder(type, text);
    qsizetype last = 0;
    while (finder.toNextBoundary() != -1) {
        const qsizetype at = finder.position();
        if (at > last)
            out << text.mid(last, at - last);
        last = at;
    }
    if (last < text.size())
        out << text.mid(last);
    return out;
}

bool hasAlnum(const QString &s) {
    for (char32_t c : s.toUcs4())
        if (isAlnum(c))
            return true;
    return false;
}

// Words in the Unicode sense: the word segments that hold a letter or digit.
QStringList words(const QString &text) {
    QStringList out;
    for (const QString &piece : segments(text, QTextBoundaryFinder::Word))
        if (hasAlnum(piece))
            out << piece;
    return out;
}

QString rtrim(const QString &s) {
    qsizetype end = s.size();
    while (end > 0 && s.at(end - 1).isSpace())
        --end;
    return s.left(end);
}

QString ltrimSpacesTabs(const QString &s) {
    qsizetype start = 0;
    while (start < s.size() && (s.at(start) == ' ' || s.at(start) == '\t'))
        ++start;
    return s.mid(start);
}

int leadingSpaces(const QString &s) {
    int n = 0;
    while (n < s.size() && s.at(n) == ' ')
        ++n;
    return n;
}

QString mapLines(const QString &text, const std::function<QString(const QString &)> &f) {
    QStringList lines = text.split('\n');
    for (QString &line : lines)
        line = f(line);
    return lines.join('\n');
}

bool isEmojiish(char32_t c) {
    return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF) || (c >= 0x2B00 && c <= 0x2BFF) || c == 0xFE0F
        || (c >= 0x2194 && c <= 0x21FF) || (c >= 0x2300 && c <= 0x23FF);
}

// A zero-width joiner belongs inside an emoji sequence like 👨‍👩‍👧, and nowhere else.
bool joinerInEmoji(const Chars &c, qsizetype i) {
    return i > 0 && i + 1 < c.size() && isEmojiish(c[i - 1]) && isEmojiish(c[i + 1]);
}

// Persian, Arabic-script and Indic writing need the zero-width non-joiner
// (U+200C) between letters: می‌خواهم. Elsewhere it's leftover junk.
bool joinerScript(char32_t c) {
    switch (QChar::script(c)) {
    case QChar::Script_Arabic: case QChar::Script_Syriac: case QChar::Script_Thaana: case QChar::Script_Nko:
    case QChar::Script_Devanagari: case QChar::Script_Bengali: case QChar::Script_Gurmukhi:
    case QChar::Script_Gujarati: case QChar::Script_Oriya: case QChar::Script_Tamil: case QChar::Script_Telugu:
    case QChar::Script_Kannada: case QChar::Script_Malayalam: case QChar::Script_Sinhala:
        return true;
    default:
        return false;
    }
}

bool nonJoinerInWord(const Chars &c, qsizetype i) {
    return i > 0 && i + 1 < c.size() && joinerScript(c[i - 1]) && joinerScript(c[i + 1]);
}

// ---------- spaces and lines ----------

QString normalizeSpaces(const QString &text) {
    Chars c = chars(text);
    for (char32_t &ch : c)
        if (isOddSpace(ch))
            ch = ' ';
    return str(c);
}

QString removeInvisible(const QString &text) {
    const Chars c = chars(fixLineBreaks(text));
    Chars out;
    out.reserve(c.size());
    for (qsizetype i = 0; i < c.size(); ++i) {
        if (c[i] == 0x200D || c[i] == 0x200C) {
            if (c[i] == 0x200D ? joinerInEmoji(c, i) : nonJoinerInWord(c, i))
                out << c[i];
            continue;
        }
        if (!isInvisible(c[i]))
            out << c[i];
    }
    return str(out);
}

const QRegularExpression &spaceRun() {
    static const QRegularExpression r = re(R"((\S)[ \t]{2,})");
    return r;
}

QString removeExtraSpaces(const QString &text) {
    return mapLines(text, [](const QString &l) { return rtrim(QString(l).replace(spaceRun(), "\\1 ")); });
}

QString removeEmptyLines(const QString &text) {
    QStringList kept;
    for (const QString &l : text.split('\n'))
        if (!l.trimmed().isEmpty())
            kept << l;
    return kept.join('\n');
}

QString collapseBlankLines(const QString &text) {
    QStringList out;
    bool blank = false;
    for (const QString &l : text.split('\n')) {
        const bool isBlank = l.trimmed().isEmpty();
        if (isBlank && blank)
            continue;
        blank = isBlank;
        out << (isBlank ? QString() : l);
    }
    return out.join('\n');
}

// Blank lines off both ends of the document; spaces at the start of the first line stay.
QString trimDocument(const QString &text) {
    const QStringList lines = text.split('\n');
    qsizetype start = -1, end = -1;
    for (qsizetype i = 0; i < lines.size(); ++i)
        if (!lines[i].trimmed().isEmpty()) {
            if (start < 0)
                start = i;
            end = i;
        }
    return start < 0 ? QString() : lines.mid(start, end - start + 1).join('\n');
}

const QRegularExpression &listStart() {
    static const QRegularExpression r = re(R"(^\s*([-*+•◦▪‣·–—]\s|\d{1,3}[.)]\s|[a-zA-Z][.)]\s|#{1,6}\s|>|\|))");
    return r;
}

// Rejoins hard-wrapped lines. A line stays on its own if it (or the next) is
// blank, a list item, a heading, a quote or a table row.
QString joinParagraphs(const QString &text) {
    QString out;
    bool prevJoinable = false;
    const QStringList lines = text.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString &line = lines[i];
        const QString trimmed = line.trimmed();
        const bool startsBlock = trimmed.isEmpty() || listStart().match(line).hasMatch();
        if (i > 0) {
            if (prevJoinable && !startsBlock) {
                // "exam-" + "ple" → "example" when the break looks like hyphenation.
                const Chars tail = chars(out.right(4));
                const Chars head = chars(trimmed.left(2));
                const bool hyphenated = out.endsWith('-') && tail.size() >= 2 && isAlpha(tail[tail.size() - 2])
                    && !head.isEmpty() && isLower(head[0]);
                if (hyphenated) {
                    out.chop(1);
                } else {
                    while (out.endsWith(' '))
                        out.chop(1);
                    out += ' ';
                }
                out += trimmed;
                prevJoinable = true;
                continue;
            }
            out += '\n';
        }
        out += line;
        prevJoinable = !trimmed.isEmpty() && !trimmed.startsWith('#') && !trimmed.startsWith('|');
    }
    return out;
}

QString splitSentences(const QString &text) {
    static const QRegularExpression end = re(R"(([.!?…]["'”’)\]]*)\s+)");
    return mapLines(text, [](const QString &l) { return rtrim(l).replace(end, "\\1\n"); });
}

QString spacesToReturns(const QString &text) {
    static const QRegularExpression space = re(R"(\s+)");
    return mapLines(text, [](const QString &l) { return l.split(space, Qt::SkipEmptyParts).join('\n'); });
}

QString singleToDoubleReturns(const QString &text) { return removeEmptyLines(text).replace('\n', "\n\n"); }

QString expandTabs(const QString &line, int width) {
    Chars out;
    int col = 0;
    for (char32_t c : chars(line)) {
        if (c == '\t') {
            const int n = width - col % width;
            for (int k = 0; k < n; ++k)
                out << ' ';
            col += n;
        } else {
            out << c;
            ++col;
        }
    }
    return str(out);
}

QString spacesToTabs(const QString &line, int width) {
    const int lead = leadingSpaces(line);
    return QString(lead / width, '\t') + QString(lead % width, ' ') + line.mid(lead);
}

QString indentLess(const QString &line, int width) {
    if (line.startsWith('\t'))
        return line.mid(1);
    return line.mid(std::min(leadingSpaces(line), width));
}

// ---------- quotes ----------

QString quotesStraight(const QString &text) {
    static const QString single = QStringLiteral("‘’‚‛′‹›");
    static const QString dbl = QStringLiteral("“”„‟″«»「」『』");
    Chars c = chars(text);
    for (char32_t &ch : c) {
        if (ch <= 0xFFFF && single.contains(QChar(char16_t(ch))))
            ch = '\'';
        else if (ch <= 0xFFFF && dbl.contains(QChar(char16_t(ch))))
            ch = '"';
    }
    return str(c);
}

bool opensQuote(const Chars &c, qsizetype i) {
    if (i == 0)
        return true;
    const char32_t p = c[i - 1];
    static const QString openers = QStringLiteral("([{<—–-/“‘«‹「『");
    return isSpace(p) || (p <= 0xFFFF && openers.contains(QChar(char16_t(p))));
}

// Typographer's quotes: “double”, ‘single’, and don’t → apostrophe.
QString quotesCurly(const QString &text) {
    const Chars c = chars(quotesStraight(text));
    Chars out;
    out.reserve(c.size());
    for (qsizetype i = 0; i < c.size(); ++i) {
        // Decided from what's already been written, so a quote just inside
        // another (“‘Hello’”) sees the curly opener before it.
        if (c[i] == '"') {
            out << (opensQuote(out, i) ? U'“' : U'”');
        } else if (c[i] == '\'') {
            const bool prevAlnum = i > 0 && isAlnum(c[i - 1]);
            const bool nextAlnum = i + 1 < c.size() && isAlnum(c[i + 1]);
            // ’90s, ’em: an apostrophe before digits at a word start.
            const bool elision = opensQuote(out, i) && i + 1 < c.size() && c[i + 1] >= '0' && c[i + 1] <= '9';
            out << ((prevAlnum && nextAlnum) || elision || !opensQuote(out, i) ? U'’' : U'‘');
        } else {
            out << c[i];
        }
    }
    return str(out);
}

// Curly quotes mapped to another style: double open, double close, single
// open, single close. Apostrophes inside words stay ’.
QString quotesMap(const QString &text, const char32_t style[4]) {
    const Chars c = chars(quotesCurly(text));
    Chars out;
    out.reserve(c.size());
    for (qsizetype i = 0; i < c.size(); ++i) {
        const bool inWord = i > 0 && i + 1 < c.size() && isAlnum(c[i - 1]) && isAlnum(c[i + 1]);
        switch (c[i]) {
        case U'“': out << style[0]; break;
        case U'”': out << style[1]; break;
        case U'‘': out << style[2]; break;
        case U'’': out << (inWord ? U'’' : style[3]); break;
        default: out << c[i];
        }
    }
    return str(out);
}

QString singleToDouble(const QString &text) {
    const Chars c = chars(text);
    Chars out;
    out.reserve(c.size());
    for (qsizetype i = 0; i < c.size(); ++i) {
        const bool apostrophe = i > 0 && i + 1 < c.size() && isAlnum(c[i - 1]) && isAlnum(c[i + 1]);
        if (c[i] == '\'' && !apostrophe)
            out << '"';
        else if (c[i] == U'‘')
            out << U'“';
        else if (c[i] == U'’' && !apostrophe)
            out << U'”';
        else
            out << c[i];
    }
    return str(out);
}

// ---------- case ----------

QString capitalized(const QString &word) {
    Chars c = chars(word);
    if (!c.isEmpty())
        c[0] = QChar::toUpper(c[0]);
    return str(c);
}

QString sentenceCase(const QString &text) {
    const Chars c = chars(text.toLower());
    Chars out;
    out.reserve(c.size());
    bool capNext = true;
    for (qsizetype i = 0; i < c.size(); ++i) {
        const char32_t ch = c[i];
        if (capNext && isAlpha(ch)) {
            out << QChar::toUpper(ch);
            capNext = false;
            continue;
        }
        // A standalone "i", and the one in "i'm".
        if (ch == 'i' && !(i > 0 && isAlnum(c[i - 1])) && !(i + 1 < c.size() && isAlnum(c[i + 1]))) {
            out << 'I';
            continue;
        }
        out << ch;
        if (ch == '.' || ch == '!' || ch == '?' || ch == U'…' || (ch == '\n' && i + 1 < c.size() && c[i + 1] == '\n'))
            capNext = true;
    }
    return str(out);
}

QString titleLine(const QString &line) {
    static const QSet<QString> small = {"a", "an", "the", "and", "but", "or", "nor", "for", "so", "yet",
                                        "as", "at", "by", "in", "of", "off", "on", "per", "to", "up",
                                        "via", "vs", "vs.", "with", "from", "into", "onto", "over"};
    const QStringList pieces = segments(line, QTextBoundaryFinder::Word);
    qsizetype first = -1, last = -1;
    for (qsizetype i = 0; i < pieces.size(); ++i)
        if (hasAlnum(pieces[i])) {
            if (first < 0)
                first = i;
            last = i;
        }
    QString out;
    bool afterColon = false;
    for (qsizetype i = 0; i < pieces.size(); ++i) {
        const QString &w = pieces[i];
        if (!hasAlnum(w)) {
            if (w.contains(':') || w.contains(QStringLiteral("—")))
                afterColon = true;
            out += w;
            continue;
        }
        const Chars c = chars(w);
        bool allUpper = true, anyLower = false, laterUpper = false;
        for (qsizetype k = 0; k < c.size(); ++k) {
            if (isAlpha(c[k]) && !isUpper(c[k]))
                allUpper = false;
            if (isLower(c[k]))
                anyLower = true;
            if (k > 0 && isUpper(c[k]))
                laterUpper = true;
        }
        const bool acronym = allUpper && c.size() > 1;
        const bool mixed = laterUpper && anyLower;
        const bool edge = i == first || i == last || afterColon;
        afterColon = false;
        if (acronym || mixed)
            out += w;
        else if (!edge && small.contains(w.toLower()))
            out += w.toLower();
        else
            out += capitalized(w);
    }
    return out;
}

QString titleCase(const QString &text) {
    bool shouting = true;
    for (char32_t c : chars(text))
        if (isLower(c)) {
            shouting = false;
            break;
        }
    return mapLines(shouting ? text.toLower() : text, titleLine);
}

QString randomCase(const QString &text) {
    Chars c = chars(text);
    for (char32_t &ch : c)
        ch = QRandomGenerator::global()->bounded(2) ? QChar::toUpper(ch) : QChar::toLower(ch);
    return str(c);
}

// ---------- remove and add ----------

QString removeDuplicateLines(const QString &text) {
    QSet<QString> seen;
    QStringList kept;
    for (const QString &l : text.split('\n')) {
        if (l.trimmed().isEmpty()) {
            kept << l;
            continue;
        }
        const QString key = rtrim(l);
        if (!seen.contains(key)) {
            seen.insert(key);
            kept << l;
        }
    }
    return kept.join('\n');
}

// "the the" → "the": case-insensitive, only when the words are next to each other.
QString removeDuplicateWords(const QString &text) {
    QString out, pendingSpace, lastWord;
    bool haveLast = false;
    for (const QString &piece : segments(text, QTextBoundaryFinder::Word)) {
        bool spaces = true;
        for (QChar ch : piece)
            if (ch != ' ' && ch != '\t')
                spaces = false;
        if (spaces) {
            pendingSpace += piece;
            continue;
        }
        const bool isWord = hasAlnum(piece);
        if (isWord && haveLast && lastWord == piece.toLower() && !pendingSpace.isEmpty()) {
            pendingSpace.clear();
            continue;
        }
        out += pendingSpace;
        pendingSpace.clear();
        out += piece;
        haveLast = isWord;
        lastWord = isWord ? piece.toLower() : QString();
    }
    return out + pendingSpace;
}

// Bars a terminal or chat app draws in front of quoted lines (│ ▌ ┃ ▎ …).
// Folder-tree diagrams (`│   ├── src`) use the same bar on purpose, so a bar
// followed by more box-drawing is left alone. The quoted block is then
// dedented together, which keeps lists inside quotes aligned.
QString removeQuoteBars(const QString &text) {
    static const QString bars = QStringLiteral("│┃║▌▍▎▏▐┆┇┊┋╎╏❘❙❚⎸⎹▕｜");
    const QStringList lines = text.split('\n');
    QStringList out;
    QList<bool> barred;
    for (const QString &line : lines) {
        QString rest = ltrimSpacesTabs(line);
        bool stripped = false;
        while (!rest.isEmpty() && bars.contains(rest.at(0))) {
            const QString after = rest.mid(1);
            const QString visible = after.trimmed();
            if (!visible.isEmpty() && visible.at(0).unicode() >= 0x2500 && visible.at(0).unicode() <= 0x257F)
                break; // a tree or table drawing, not a quote
            rest = after.startsWith(' ') ? after.mid(1) : after;
            stripped = true;
        }
        out << (stripped ? rest : line);
        barred << stripped;
    }
    for (qsizetype i = 0; i < out.size();) {
        if (!barred[i]) {
            ++i;
            continue;
        }
        qsizetype end = i;
        while (end < out.size() && barred[end])
            ++end;
        int common = -1;
        for (qsizetype j = i; j < end; ++j)
            if (!out[j].trimmed().isEmpty())
                common = common < 0 ? leadingSpaces(out[j]) : std::min(common, leadingSpaces(out[j]));
        for (qsizetype j = i; j < end; ++j)
            out[j] = out[j].trimmed().isEmpty() ? QString() : out[j].mid(std::max(common, 0));
        i = end;
    }
    return out.join('\n');
}

QString addLineNumbers(const QString &text) {
    QStringList lines = text.split('\n');
    const int width = int(QString::number(lines.size()).size());
    for (qsizetype i = 0; i < lines.size(); ++i)
        lines[i] = QString::number(i + 1).rightJustified(width) + ". " + lines[i];
    return lines.join('\n');
}

// ---------- sort and reverse ----------

// Natural, case-insensitive order: "item 2" before "item 10". Each line's
// runs of digits and non-digits are worked out once, not on every comparison.
struct NaturalKey {
    QList<QPair<bool, QString>> chunks;
    QString original;

    explicit NaturalKey(const QString &s) : original(s) {
        for (QChar c : s.toLower()) {
            const bool digit = c >= '0' && c <= '9';
            if (!chunks.isEmpty() && chunks.last().first == digit)
                chunks.last().second += c;
            else
                chunks.append({digit, QString(c)});
        }
    }

    bool operator<(const NaturalKey &other) const {
        const qsizetype n = std::min(chunks.size(), other.chunks.size());
        for (qsizetype i = 0; i < n; ++i) {
            const auto &x = chunks[i], &y = other.chunks[i];
            int ord;
            if (x.first && y.first) {
                QString xt = x.second, yt = y.second;
                while (xt.startsWith('0'))
                    xt.remove(0, 1);
                while (yt.startsWith('0'))
                    yt.remove(0, 1);
                ord = xt.size() != yt.size() ? (xt.size() < yt.size() ? -1 : 1) : xt.compare(yt);
            } else {
                ord = x.second.compare(y.second);
            }
            if (ord != 0)
                return ord < 0;
        }
        if (chunks.size() != other.chunks.size())
            return chunks.size() < other.chunks.size();
        return original < other.original;
    }
};

QStringList naturalSorted(const QStringList &items) {
    QList<NaturalKey> keys;
    for (const QString &s : items)
        keys.append(NaturalKey(s));
    std::stable_sort(keys.begin(), keys.end());
    QStringList out;
    for (const NaturalKey &k : keys)
        out << k.original;
    return out;
}

QString withoutTrailingNewlines(const QString &text) {
    qsizetype end = text.size();
    while (end > 0 && text.at(end - 1) == '\n')
        --end;
    return text.left(end);
}

QString sortLines(const QString &text, bool reverse) {
    QStringList lines = naturalSorted(withoutTrailingNewlines(text).split('\n'));
    if (reverse)
        std::reverse(lines.begin(), lines.end());
    return lines.join('\n') + (text.endsWith('\n') ? "\n" : "");
}

QString sortWords(const QString &line) {
    static const QRegularExpression space = re(R"(\s+)");
    return naturalSorted(line.split(space, Qt::SkipEmptyParts)).join(' ');
}

QString reverseLines(const QString &text) {
    QStringList lines = withoutTrailingNewlines(text).split('\n');
    std::reverse(lines.begin(), lines.end());
    return lines.join('\n') + (text.endsWith('\n') ? "\n" : "");
}

QString reverseGraphemes(const QString &text) {
    QStringList g = segments(text, QTextBoundaryFinder::Grapheme);
    std::reverse(g.begin(), g.end());
    return g.join(QString());
}

// ---------- convert ----------

char32_t rot13(char32_t c) {
    if (c >= 'a' && c <= 'z')
        return 'a' + (c - 'a' + 13) % 26;
    if (c >= 'A' && c <= 'Z')
        return 'A' + (c - 'A' + 13) % 26;
    return c;
}

// Unicode's own emoji names, exported once from the Rust emojis crate's table.
const QHash<QString, QString> &emojiNames() {
    static const QHash<QString, QString> names = [] {
        QHash<QString, QString> map;
        QFile file(":/emoji.tsv");
        if (file.open(QIODevice::ReadOnly))
            for (const QByteArray &line : file.readAll().split('\n')) {
                const qsizetype tab = line.indexOf('\t');
                if (tab > 0)
                    map.insert(QString::fromUtf8(line.left(tab)), QString::fromUtf8(line.mid(tab + 1)));
            }
        return map;
    }();
    return names;
}

QString emojiToText(const QString &text) {
    QString out;
    for (const QString &g : segments(text, QTextBoundaryFinder::Grapheme)) {
        bool ascii = true;
        for (QChar c : g)
            if (c.unicode() > 0x7F)
                ascii = false;
        QString name = emojiNames().value(g);
        if (name.isEmpty())
            name = emojiNames().value(QString(g).remove(QChar(0xFE0F)));
        out += !ascii && !name.isEmpty() ? "[" + name + "]" : g;
    }
    return out;
}

QString upsideDown(const QString &text) {
    static const QHash<char32_t, char32_t> flip = [] {
        const char32_t pairs[][2] = {
            {'a', U'ɐ'}, {'b', 'q'}, {'c', U'ɔ'}, {'d', 'p'}, {'e', U'ǝ'}, {'f', U'ɟ'}, {'g', U'ƃ'}, {'h', U'ɥ'},
            {'i', U'ı'}, {'j', U'ɾ'}, {'k', U'ʞ'}, {'l', 'l'}, {'m', U'ɯ'}, {'n', 'u'}, {'o', 'o'}, {'p', 'd'},
            {'q', 'b'}, {'r', U'ɹ'}, {'s', 's'}, {'t', U'ʇ'}, {'u', 'n'}, {'v', U'ʌ'}, {'w', U'ʍ'}, {'x', 'x'},
            {'y', U'ʎ'}, {'z', 'z'}, {'A', U'∀'}, {'B', U'ᗺ'}, {'C', U'Ɔ'}, {'D', U'ᗡ'}, {'E', U'Ǝ'}, {'F', U'Ⅎ'},
            {'G', U'⅁'}, {'H', 'H'}, {'I', 'I'}, {'J', U'ſ'}, {'K', U'ꓘ'}, {'L', U'˥'}, {'M', 'W'}, {'N', 'N'},
            {'O', 'O'}, {'P', U'Ԁ'}, {'Q', U'Ὁ'}, {'R', U'ᴚ'}, {'S', 'S'}, {'T', U'⊥'}, {'U', U'∩'}, {'V', U'Λ'},
            {'W', 'M'}, {'X', 'X'}, {'Y', U'⅄'}, {'Z', 'Z'}, {'1', U'Ɩ'}, {'2', U'ᄅ'}, {'3', U'Ɛ'}, {'4', U'ㄣ'},
            {'5', U'ϛ'}, {'6', '9'}, {'7', U'ㄥ'}, {'8', '8'}, {'9', '6'}, {'0', '0'}, {'.', U'˙'}, {',', '\''},
            {'\'', ','}, {'"', U'„'}, {'!', U'¡'}, {'?', U'¿'}, {'(', ')'}, {')', '('}, {'[', ']'}, {']', '['},
            {'{', '}'}, {'}', '{'}, {'<', '>'}, {'>', '<'}, {'_', U'‾'}, {'&', U'⅋'}, {';', U'؛'}};
        QHash<char32_t, char32_t> map;
        for (const auto &p : pairs)
            map.insert(p[0], p[1]);
        return map;
    }();
    QStringList lines = text.split('\n');
    for (QString &line : lines) {
        QStringList g = segments(line, QTextBoundaryFinder::Grapheme);
        std::reverse(g.begin(), g.end());
        for (QString &piece : g) {
            // Whole graphemes, so accents and emoji stay in one piece.
            const Chars c = chars(piece);
            if (c.size() == 1)
                piece = str(flip.value(c[0], c[0]));
        }
        line = g.join(QString());
    }
    std::reverse(lines.begin(), lines.end());
    return lines.join('\n');
}

QString mirrorLine(const QString &line) {
    static const QHash<QString, QString> swap = {{"(", ")"}, {")", "("}, {"[", "]"}, {"]", "["}, {"{", "}"},
                                                 {"}", "{"}, {"<", ">"}, {">", "<"}, {"/", "\\"}, {"\\", "/"}};
    QStringList g = segments(line, QTextBoundaryFinder::Grapheme);
    std::reverse(g.begin(), g.end());
    for (QString &piece : g)
        piece = swap.value(piece, piece);
    return g.join(QString());
}

QString decodeEntity(const QString &name, bool *ok) {
    *ok = true;
    if (name.startsWith('#')) {
        const bool hex = name.size() > 1 && (name.at(1) == 'x' || name.at(1) == 'X');
        bool parsed = false;
        const uint n = hex ? name.mid(2).toUInt(&parsed, 16) : name.mid(1).toUInt(&parsed, 10);
        if (parsed && n <= 0x10FFFF && !(n >= 0xD800 && n <= 0xDFFF))
            return str(char32_t(n));
        *ok = false;
        return {};
    }
    static const QHash<QString, QString> named = {
        {"amp", "&"}, {"lt", "<"}, {"gt", ">"}, {"quot", "\""}, {"apos", "'"}, {"nbsp", " "}, {"ensp", " "},
        {"emsp", " "}, {"thinsp", " "}, {"ndash", "–"}, {"mdash", "—"}, {"hellip", "…"}, {"lsquo", "‘"},
        {"rsquo", "’"}, {"ldquo", "“"}, {"rdquo", "”"}, {"laquo", "«"}, {"raquo", "»"}, {"bull", "•"},
        {"middot", "·"}, {"copy", "©"}, {"reg", "®"}, {"trade", "™"}, {"deg", "°"}, {"plusmn", "±"},
        {"times", "×"}, {"divide", "÷"}, {"frac12", "½"}, {"frac14", "¼"}, {"frac34", "¾"}, {"cent", "¢"},
        {"pound", "£"}, {"euro", "€"}, {"yen", "¥"}, {"sect", "§"}, {"para", "¶"}, {"shy", ""}, {"zwj", ""},
        {"zwnj", ""}, {"lrm", ""}, {"rlm", ""}, {"rarr", "→"}, {"larr", "←"}, {"uarr", "↑"}, {"darr", "↓"},
        {"check", "✓"}, {"eacute", "é"}, {"egrave", "è"}, {"aacute", "á"}, {"agrave", "à"}, {"iacute", "í"},
        {"oacute", "ó"}, {"uacute", "ú"}, {"ntilde", "ñ"}, {"uuml", "ü"}, {"ouml", "ö"}, {"auml", "ä"},
        {"ccedil", "ç"}, {"szlig", "ß"}, {"prime", "′"}};
    const auto it = named.constFind(name);
    if (it == named.cend()) {
        *ok = false;
        return {};
    }
    return *it;
}

QString htmlToText(const QString &input) {
    // One pattern per element, so <style>…</style> can't run on to a later
    // </head>. Comments go first; <head> last, after what can sit inside it.
    static const QList<QRegularExpression> dropped = [] {
        QList<QRegularExpression> list{re("<!--.*?-->", QRegularExpression::DotMatchesEverythingOption),
                                       re("<![a-zA-Z][^>]*>"), re(R"(<\?[^>]*\?>)")};
        for (const char *tag : {"script", "style", "noscript", "template", "head"})
            list << re(QString(R"(<%1\b[^>]*>.*?</%1\s*>)").arg(tag),
                       QRegularExpression::DotMatchesEverythingOption | QRegularExpression::CaseInsensitiveOption);
        return list;
    }();
    static const QRegularExpression tag = re(R"(<(/?)([a-zA-Z][a-zA-Z0-9]*)\b[^>]*>)",
                                             QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression entity = re(R"(&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|[a-zA-Z][a-zA-Z0-9]{1,31});)");
    static const QSet<QString> blocks = {"p",  "div", "section", "article", "header", "footer", "main",   "aside",
                                         "nav", "blockquote", "pre", "ul", "ol", "table", "h1", "h2", "h3", "h4",
                                         "h5", "h6", "form", "figure", "figcaption", "hr", "dl", "dt", "dd", "address"};

    QString html = fixLineBreaks(input);
    for (const QRegularExpression &r : dropped)
        html.remove(r);
    // Source line breaks are only whitespace in HTML.
    html.replace('\n', ' ');

    QString out;
    qsizetype last = 0;
    for (auto it = tag.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        out += html.mid(last, m.capturedStart() - last);
        last = m.capturedEnd();
        const bool closing = m.captured(1) == "/";
        const QString name = m.captured(2).toLower();
        if (name == "br")
            out += '\n';
        else if (name == "li" && !closing)
            out += QStringLiteral("\n• ");
        else if (name == "tr")
            out += '\n';
        else if ((name == "td" || name == "th") && closing)
            out += '\t';
        else if (blocks.contains(name))
            out += "\n\n";
    }
    out += html.mid(last);

    QString decoded;
    last = 0;
    for (auto it = entity.globalMatch(out); it.hasNext();) {
        const auto m = it.next();
        decoded += out.mid(last, m.capturedStart() - last);
        bool ok = false;
        const QString value = decodeEntity(m.captured(1), &ok);
        decoded += ok ? value : m.captured(0);
        last = m.capturedEnd();
    }
    decoded += out.mid(last);

    const QString lines = mapLines(decoded, [](const QString &l) {
        return l.trimmed().replace(spaceRun(), "\\1 ").replace("\t ", "\t");
    });
    return trimDocument(collapseBlankLines(removeInvisible(normalizeSpaces(lines))));
}

// ---------- extract ----------

QString trimLink(QString s) {
    static const QString trailing = QStringLiteral(".,;:!?'\"’”");
    // Punctuation and an unbalanced closing bracket the sentence wrapped
    // around the link, in any order: "(see https://x.org/a.)".
    for (qsizetype before = -1; before != s.size();) {
        before = s.size();
        while (!s.isEmpty() && trailing.contains(s.back()))
            s.chop(1);
        while ((s.endsWith(')') && s.count('(') < s.count(')')) || (s.endsWith(']') && s.count('[') < s.count(']')))
            s.chop(1);
    }
    return s;
}

QString extract(const QString &text, const QRegularExpression &pattern, int minDigits,
                const std::function<QString(const QString &)> &clean) {
    QSet<QString> seen;
    QStringList found;
    for (auto it = pattern.globalMatch(text); it.hasNext();) {
        const QString s = clean(it.next().captured(0));
        int digits = 0;
        for (QChar c : s)
            if (c >= '0' && c <= '9')
                ++digits;
        if (s.isEmpty() || digits < minDigits || seen.contains(s.toLower()))
            continue;
        seen.insert(s.toLower());
        found << s;
    }
    return found.join('\n');
}

QString uniqueWords(const QString &text) {
    QSet<QString> seen;
    QStringList out;
    for (const QString &w : words(text))
        if (!seen.contains(w.toLower())) {
            seen.insert(w.toLower());
            out << w;
        }
    return out.join('\n');
}

QString trimLines(const QString &text) {
    return mapLines(text, [](const QString &l) { return l.trimmed(); });
}

} // namespace

QuoteMode quoteModeFromString(const QString &mode) {
    if (mode == "keep")
        return QuoteMode::Keep;
    if (mode == "curly")
        return QuoteMode::Curly;
    return QuoteMode::Straight;
}

QString quoteModeName(QuoteMode mode) {
    switch (mode) {
    case QuoteMode::Keep: return "keep";
    case QuoteMode::Curly: return "curly";
    default: return "straight";
    }
}

bool isInvisible(char32_t c) {
    switch (c) {
    case 0x200B: case 0x200C: case 0x200E: case 0x200F: case 0xFEFF: case 0x00AD: case 0x180E: case 0xFFFC:
    case 0x061C: case 0x115F: case 0x1160: case 0x3164: case 0xFFA0:
        return true;
    default:
        break;
    }
    if ((c >= 0x2060 && c <= 0x2064) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069))
        return true;
    return QChar::category(c) == QChar::Other_Control && c != '\n' && c != '\t';
}

bool isOddSpace(char32_t c) {
    return c == 0x00A0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F || c == 0x205F || c == 0x3000;
}

bool isHiddenAt(const QString &text, qsizetype index) {
    if (index < 0 || index >= text.size())
        return false;
    const QChar unit = text.at(index);
    if (unit.isLowSurrogate())
        return false;
    char32_t c = unit.unicode();
    if (unit.isHighSurrogate() && index + 1 < text.size())
        c = QChar::surrogateToUcs4(unit, text.at(index + 1));
    if (c == 0x200D) {
        // Look at the whole characters on either side, which may be emoji outside the BMP.
        const qsizetype from = std::max<qsizetype>(0, index - 2);
        const Chars b = chars(text.mid(from, index - from)), a = chars(text.mid(index + 1, 2));
        return !(!b.isEmpty() && !a.isEmpty() && isEmojiish(b.last()) && isEmojiish(a.first()));
    }
    if (c == 0x200C) {
        const qsizetype from = std::max<qsizetype>(0, index - 2);
        const Chars b = chars(text.mid(from, index - from)), a = chars(text.mid(index + 1, 2));
        return !(!b.isEmpty() && !a.isEmpty() && joinerScript(b.last()) && joinerScript(a.first()));
    }
    return isInvisible(c) || c == '\r' || isOddSpace(c);
}

int hiddenCount(const QString &text) {
    const Chars c = chars(text);
    int n = 0;
    for (qsizetype i = 0; i < c.size(); ++i) {
        if (c[i] == 0x200D)
            n += joinerInEmoji(c, i) ? 0 : 1;
        else if (c[i] == 0x200C)
            n += nonJoinerInWord(c, i) ? 0 : 1;
        else if (isInvisible(c[i]) || c[i] == '\r' || isOddSpace(c[i]))
            ++n;
    }
    return n;
}

QString fixLineBreaks(const QString &text) {
    QString out = text;
    out.replace("\r\n", "\n");
    for (QChar c : {QChar('\r'), QChar(0x2028), QChar(0x2029), QChar(0x0085), QChar(0x000B), QChar(0x000C)})
        out.replace(c, '\n');
    return out;
}

QString smartClean(const QString &text, QuoteMode quotes) {
    QString t = normalizeSpaces(removeInvisible(text));
    if (quotes == QuoteMode::Straight)
        t = quotesStraight(t);
    else if (quotes == QuoteMode::Curly)
        t = quotesCurly(t);
    return trimDocument(collapseBlankLines(removeExtraSpaces(removeQuoteBars(t))));
}

QStringList ids() {
    return {"smart_clean", "compact", "remove_invisible", "normalize_spaces",
            "trim_lines", "remove_extra_spaces", "remove_empty_lines", "collapse_blank_lines", "join_paragraphs",
            "remove_line_breaks", "split_sentences", "spaces_to_returns", "single_to_double_returns",
            "double_to_single_returns", "fix_line_breaks", "tabs_to_spaces", "spaces_to_tabs", "indent_more",
            "indent_less",
            "quotes_straight", "quotes_curly", "quotes_angle", "quotes_chinese", "single_to_double", "double_to_single",
            "dots_to_ellipsis", "ellipsis_to_dots",
            "sentence_case", "title_case", "upper_case", "lower_case", "random_case",
            "remove_duplicate_lines", "remove_duplicate_words", "remove_line_numbers", "remove_quote_prefix",
            "remove_quote_bars",
            "add_line_numbers", "add_quote_prefix",
            "sort_lines", "sort_lines_reverse", "sort_words", "reverse_lines", "reverse_text",
            "html_to_text", "url_encode", "url_decode", "emoji_to_text", "rot13", "upside_down", "mirror",
            "extract_links", "extract_emails", "extract_phones", "extract_unique_words"};
}

bool exists(const QString &id) { return ids().contains(id); }

QString apply(const QString &id, const QString &text, const Options &options, QString *error) {
    static const QRegularExpression lineNumber = re(R"(^(\s*)(?:\d{1,6}[.):\]](?:\s+|$)|\d{1,6}\t))");
    static const QRegularExpression quotePrefix = re(R"(^(\s*)(?:>\s?)+)");
    static const QRegularExpression link = re(R"((?:\b(?:https?://|ftp://)|\bwww\.)[^\s<>"'`{}|\\^]+)",
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression email = re(R"(\b[a-z0-9._%+-]+@[a-z0-9-]+(?:\.[a-z0-9-]+)*\.[a-z]{2,}\b)",
                                               QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression phone = re(
        R"((?:\+\d{1,3}[\s.-]?)?(?:\(\d{2,4}\)|\b\d{2,4})[\s.-]?\d{3,4}[\s.-]?\d{3,4}\b(?:\s?(?:x|ext\.?)\s?\d{1,5})?)");
    static const char32_t angle[4] = {U'«', U'»', U'‹', U'›'};
    static const char32_t corner[4] = {U'「', U'」', U'『', U'』'};

    const int tab = std::clamp(options.tabWidth, 1, 16);
    const QuoteMode quotes = options.quotes;

    if (id == "smart_clean") return smartClean(text, quotes);
    if (id == "compact") return removeEmptyLines(joinParagraphs(smartClean(text, quotes)));
    if (id == "remove_invisible") return removeInvisible(text);
    if (id == "normalize_spaces") return normalizeSpaces(text);
    if (id == "trim_lines") return trimLines(text);
    if (id == "remove_extra_spaces") return removeExtraSpaces(text);
    if (id == "remove_empty_lines" || id == "double_to_single_returns") return removeEmptyLines(text);
    if (id == "collapse_blank_lines") return collapseBlankLines(text);
    if (id == "join_paragraphs") return joinParagraphs(text);
    if (id == "remove_line_breaks") return text.simplified();
    if (id == "split_sentences") return splitSentences(text);
    if (id == "spaces_to_returns") return spacesToReturns(text);
    if (id == "single_to_double_returns") return singleToDoubleReturns(text);
    if (id == "fix_line_breaks") return fixLineBreaks(text);
    if (id == "tabs_to_spaces") return mapLines(text, [tab](const QString &l) { return expandTabs(l, tab); });
    if (id == "spaces_to_tabs") return mapLines(text, [tab](const QString &l) { return spacesToTabs(l, tab); });
    if (id == "indent_more")
        return mapLines(text, [tab](const QString &l) { return l.trimmed().isEmpty() ? l : QString(tab, ' ') + l; });
    if (id == "indent_less") return mapLines(text, [tab](const QString &l) { return indentLess(l, tab); });
    if (id == "quotes_straight") return quotesStraight(text);
    if (id == "quotes_curly") return quotesCurly(text);
    if (id == "quotes_angle") return quotesMap(text, angle);
    if (id == "quotes_chinese") return quotesMap(text, corner);
    if (id == "single_to_double") return singleToDouble(text);
    if (id == "double_to_single")
        return QString(text).replace('"', '\'').replace(QChar(u'“'), QChar(u'‘')).replace(QChar(u'”'), QChar(u'’'));
    if (id == "dots_to_ellipsis") return QString(text).replace("...", QStringLiteral("…"));
    if (id == "ellipsis_to_dots") return QString(text).replace(QChar(u'…'), "...");
    if (id == "sentence_case") return sentenceCase(text);
    if (id == "title_case") return titleCase(text);
    if (id == "upper_case") return text.toUpper();
    if (id == "lower_case") return text.toLower();
    if (id == "random_case") return randomCase(text);
    if (id == "remove_duplicate_lines") return removeDuplicateLines(text);
    if (id == "remove_duplicate_words") return removeDuplicateWords(text);
    if (id == "remove_line_numbers")
        return mapLines(text, [](const QString &l) { return QString(l).replace(lineNumber, "\\1"); });
    if (id == "remove_quote_prefix")
        return mapLines(text, [](const QString &l) { return QString(l).replace(quotePrefix, "\\1"); });
    if (id == "remove_quote_bars") return removeQuoteBars(text);
    if (id == "add_line_numbers") return addLineNumbers(text);
    if (id == "add_quote_prefix")
        return mapLines(text, [](const QString &l) { return l.isEmpty() ? QString(">") : "> " + l; });
    if (id == "sort_lines") return sortLines(text, false);
    if (id == "sort_lines_reverse") return sortLines(text, true);
    if (id == "sort_words") return mapLines(text, sortWords);
    if (id == "reverse_lines") return reverseLines(text);
    if (id == "reverse_text") return reverseGraphemes(text);
    if (id == "html_to_text") return htmlToText(text);
    if (id == "url_encode") return QString::fromLatin1(QUrl::toPercentEncoding(text));
    if (id == "url_decode") return QUrl::fromPercentEncoding(text.toUtf8());
    if (id == "emoji_to_text") return emojiToText(text);
    if (id == "rot13") {
        Chars c = chars(text);
        for (char32_t &ch : c)
            ch = rot13(ch);
        return str(c);
    }
    if (id == "upside_down") return upsideDown(text);
    if (id == "mirror") return mapLines(text, mirrorLine);
    if (id == "extract_links") return extract(text, link, 0, trimLink);
    if (id == "extract_emails")
        return extract(text, email, 0, [](const QString &s) {
            QString t = s;
            while (t.endsWith('.'))
                t.chop(1);
            return t;
        });
    // At least seven digits, so dates and IDs don't sneak in.
    if (id == "extract_phones") return extract(text, phone, 7, [](const QString &s) { return s.trimmed(); });
    if (id == "extract_unique_words") return uniqueWords(text);

    if (error)
        *error = "unknown tool: " + id;
    return text;
}

// Counted by walking the boundaries, without copying each piece: these run
// on every keystroke.
int wordCount(const QString &text) {
    int n = 0;
    QTextBoundaryFinder finder(QTextBoundaryFinder::Word, text);
    qsizetype last = 0;
    while (finder.toNextBoundary() != -1) {
        const qsizetype at = finder.position();
        for (qsizetype i = last; i < at; ++i) {
            const QChar ch = text.at(i);
            if (ch.isLetterOrNumber() || (ch.isHighSurrogate() && i + 1 < at
                                          && QChar::isLetterOrNumber(QChar::surrogateToUcs4(ch, text.at(i + 1))))) {
                ++n;
                break;
            }
        }
        last = at;
    }
    return n;
}

int characterCount(const QString &text) {
    int n = 0;
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    qsizetype last = 0;
    while (finder.toNextBoundary() != -1) {
        n += finder.position() > last;
        last = finder.position();
    }
    return n + (last < text.size());
}

int lineCount(const QString &text) { return text.isEmpty() ? 0 : int(text.count('\n')) + 1; }

} // namespace Ops

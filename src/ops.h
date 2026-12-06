#pragma once

#include <QString>
#include <QStringList>

// Every text tool Rinse offers, as pure functions of (text, options), so the
// window, the command line and `rinse clip` behave exactly the same. Ported
// from the Rust Rinse's ops.rs, tests included.
namespace Ops {

enum class QuoteMode { Straight, Keep, Curly };

struct Options {
    QuoteMode quotes = QuoteMode::Straight;
    int tabWidth = 4;
};

QuoteMode quoteModeFromString(const QString &mode);
QString quoteModeName(QuoteMode mode);

// The tool ids in the order the sidebar shows them.
QStringList ids();
bool exists(const QString &id);

// Runs one tool. An unknown id leaves the text alone and sets *error.
QString apply(const QString &id, const QString &text, const Options &options = {}, QString *error = nullptr);

// How many hidden characters and odd spaces the text holds: exactly what
// Smart Clean removes or replaces, a zero-width joiner inside an emoji aside.
int hiddenCount(const QString &text);
bool isInvisible(char32_t c);
bool isOddSpace(char32_t c);
// Whether the character at `index` (a UTF-16 offset) is one hiddenCount
// counts, so the highlighter and the count always agree.
bool isHiddenAt(const QString &text, qsizetype index);

QString smartClean(const QString &text, QuoteMode quotes = QuoteMode::Straight);
QString fixLineBreaks(const QString &text);

// Counts for the status line.
int wordCount(const QString &text);
int characterCount(const QString &text);
int lineCount(const QString &text);

} // namespace Ops

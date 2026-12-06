#pragma once

#include <QColor>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <QVariantList>
#include <QVariantMap>

#include "ops.h"

class QQuickTextDocument;
class QTextDocument;
class Marks;

// Rinse's state and work: runs the tools on the editor's text, keeps the
// counts the status line shows, highlights hidden characters and find
// matches, and remembers the quote setting in ~/.config/rinse/settings.json
// (the same file and key the Rust Rinse used).
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tools READ tools NOTIFY toolsChanged)
    Q_PROPERTY(QString quoteMode READ quoteMode WRITE setQuoteMode NOTIFY quoteModeChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY showHiddenChanged)
    Q_PROPERTY(QColor hiddenColor READ hiddenColor WRITE setHiddenColor NOTIFY marksChanged)
    Q_PROPERTY(QColor matchColor READ matchColor WRITE setMatchColor NOTIFY marksChanged)
    Q_PROPERTY(int words READ words NOTIFY statsChanged)
    Q_PROPERTY(int characters READ characters NOTIFY statsChanged)
    Q_PROPERTY(int lines READ lines NOTIFY statsChanged)
    Q_PROPERTY(int hidden READ hidden NOTIFY statsChanged)
    Q_PROPERTY(bool empty READ empty NOTIFY statsChanged)
    Q_PROPERTY(QString findText READ findText WRITE setFindText NOTIFY findChanged)
    Q_PROPERTY(bool findRegex READ findRegex WRITE setFindRegex NOTIFY findChanged)
    Q_PROPERTY(bool findCase READ findCase WRITE setFindCase NOTIFY findChanged)
    Q_PROPERTY(bool findWord READ findWord WRITE setFindWord NOTIFY findChanged)
    Q_PROPERTY(int matchCount READ matchCount NOTIFY findChanged)
    Q_PROPERTY(QString findError READ findError NOTIFY findChanged)

public:
    // Tests pass a temp settings file; the app uses ~/.config/rinse/settings.json.
    explicit Backend(const QString &settingsPath = {}, QObject *parent = nullptr);

    // The sidebar's list, labels in the current language: one entry per tool
    // ({id, group, label, hint}), in display order.
    static QVariantList catalog();
    QVariantList tools() const { return catalog(); }

    QString quoteMode() const { return Ops::quoteModeName(m_options.quotes); }
    void setQuoteMode(const QString &mode);
    Ops::Options options() const { return m_options; }

    bool showHidden() const { return m_showHidden; }
    void setShowHidden(bool on);
    QColor hiddenColor() const { return m_hiddenColor; }
    void setHiddenColor(const QColor &color);
    QColor matchColor() const { return m_matchColor; }
    void setMatchColor(const QColor &color);

    int words() const { return m_words; }
    int characters() const { return m_characters; }
    int lines() const { return m_lines; }
    int hidden() const { return m_hidden; }
    bool empty() const { return m_characters == 0; }

    QString findText() const { return m_findText; }
    void setFindText(const QString &text);
    bool findRegex() const { return m_findRegex; }
    void setFindRegex(bool on);
    bool findCase() const { return m_findCase; }
    void setFindCase(bool on);
    bool findWord() const { return m_findWord; }
    void setFindWord(bool on);
    int matchCount() const { return m_matchCount; }
    QString findError() const { return m_findError; }

    // The editor's text exactly as typed or pasted. TextArea's `text` turns
    // non-breaking spaces into plain ones, which would hide what Rinse is for.
    QString text() const;
    // Where the document's find matches are, as [start, end) UTF-16 offsets.
    QList<QPair<int, int>> matches() const { return m_matches; }
    QTextDocument *document() const;

    Q_INVOKABLE void attach(QQuickTextDocument *document);
    // Runs a tool on the selection, or on everything when nothing is
    // selected, as one undoable step. Returns {changed, start, end}: the
    // range the result now covers, so the window can select it again.
    Q_INVOKABLE QVariantMap applyTool(const QString &id, int selectionStart, int selectionEnd);
    // Replaces [start, end) with the clipboard's text, as one undoable step.
    Q_INVOKABLE int paste(int start, int end);
    Q_INVOKABLE bool copyAll();
    Q_INVOKABLE void clear();
    // The next match after `from` (or before it, going back), wrapping
    // around: {start, end}, or an empty map when there is none.
    Q_INVOKABLE QVariantMap nextMatch(int from, bool backwards = false) const;
    // Replaces the match at [start, end) if it is one; returns how many it replaced.
    Q_INVOKABLE int replaceOne(int start, int end, const QString &with);
    Q_INVOKABLE int replaceAll(const QString &with);

    // The text a replacement puts in place of a match: in regex mode $1,
    // ${name} and $$ refer to groups; otherwise it is taken as written.
    static QString expandReplacement(const QRegularExpressionMatch &match, const QString &with, bool regex);

signals:
    void toolsChanged();
    void quoteModeChanged();
    void showHiddenChanged();
    void marksChanged();
    void statsChanged();
    void findChanged();

public slots:
    // The window's language changed: the tool labels follow.
    void retranslate() { emit toolsChanged(); }

private:
    void replaceRange(int start, int end, const QString &with);
    void refresh();
    void repaint();
    void refind();
    void saveSetting(const QString &key, const QJsonValue &value);
    QRegularExpression pattern(QString *error) const;

    QString m_settingsPath;
    Ops::Options m_options;
    QPointer<QQuickTextDocument> m_document;
    Marks *m_marks = nullptr;
    bool m_showHidden = false;
    bool m_painting = false;
    QColor m_hiddenColor = QColor(255, 80, 80, 110);
    QColor m_matchColor = QColor(255, 214, 10, 90);
    int m_words = 0, m_characters = 0, m_lines = 0, m_hidden = 0;
    QString m_findText;
    bool m_findRegex = false, m_findCase = false, m_findWord = false;
    int m_matchCount = 0;
    QString m_findError;
    QList<QPair<int, int>> m_matches;
};

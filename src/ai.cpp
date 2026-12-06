#include "ai.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

#include "settings.h"

namespace {

const char *Rules =
    "You are a careful text editor. Apply the instruction to the user's text.\n"
    "Output ONLY the resulting text: no introduction, no explanation, no notes, no quotation marks around it, no code fences.\n"
    "Keep names, numbers, dates, prices, URLs and email addresses exactly as written.\n"
    "Never add facts, details or promises that are not in the text.\n"
    "Write in the same language as the text.";

QString rtrimmed(const QString &s) {
    qsizetype end = s.size();
    while (end > 0 && s.at(end - 1).isSpace())
        --end;
    return s.left(end);
}

QString ltrimmed(const QString &s) {
    qsizetype start = 0;
    while (start < s.size() && s.at(start).isSpace())
        ++start;
    return s.mid(start);
}

} // namespace

Ai::Ai(const QString &settingsPath, QObject *parent, const QUrl &host, const QString &ollama)
    : QObject(parent), m_settingsPath(settingsPath.isEmpty() ? Settings::defaultPath() : settingsPath), m_host(host),
      m_ollama(ollama) {
    // Only ever this computer: no proxy may carry the text elsewhere.
    m_net.setProxy(QNetworkProxy::NoProxy);
    // Nor a redirect: a 307 from port 11434 would carry the text elsewhere.
    m_net.setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
    const QString saved = Settings::read(m_settingsPath).value("ai_model").toString();
    m_model = modelNameOk(saved) ? saved : defaultModel();
    m_wait.setInterval(300);
}

QVariantList Ai::catalog() {
    const QList<QStringList> tools = {
        {"ai_grammar", tr("Fix grammar & spelling"), tr("Typos, grammar and punctuation; your words otherwise stay")},
        {"ai_professional", tr("Make it professional"), tr("Clear, polite business writing for a client")},
        {"ai_friendly", tr("Make it friendly"), tr("Warm and casual, like a note to an old friend")},
        {"ai_shorter", tr("Make it shorter"), tr("Tighter, every important fact kept")},
        {"ai_bullets", tr("Turn into bullets"), tr("A tidy Markdown list, one idea per line")},
        {"ai_summary", tr("Summarize"), tr("The gist in 2–4 sentences")},
        {"ai_obsidian", tr("Notes → Obsidian"), tr("Title, sections, bullets and to-do checkboxes")},
    };
    QVariantList out;
    for (const QStringList &t : tools)
        out << QVariantMap{{"id", t[0]}, {"label", t[1]}, {"hint", t[2]}};
    return out;
}

QString Ai::instruction(const QString &toolId) {
    static const QHash<QString, QString> instructions = {
        {"ai_grammar",
         "Proofread it like a careful copy editor: fix spelling, grammar, punctuation and capitalization (capitalize the first word of each sentence, the word I, and names of people and places), subject-verb agreement, and commonly confused words (there/their/they're, your/you're, its/it's). Keep the author's own words, tone, paragraphs and line breaks; change only what is wrong."},
        {"ai_professional",
         "Rewrite it as clear, polite, professional business writing, suitable for an email to a client. Keep it about the same length."},
        {"ai_friendly",
         "Rewrite it in a warm, friendly, casual tone, like a note to a longtime friend and colleague. Keep it about the same length."},
        {"ai_shorter", "Make it noticeably shorter and more direct. Keep every important fact, name, number and request."},
        {"ai_bullets",
         "Turn it into a concise Markdown bulleted list using '- ', one idea per bullet. Keep every important fact."},
        {"ai_summary", "Summarize it in 2 to 4 plain sentences."},
        {"ai_obsidian",
         "Turn these rough notes into a tidy Obsidian Markdown note: a '# ' title, '## ' sections where they help, '- ' bullets, and '- [ ] ' checkboxes for action items and to-dos."},
    };
    return instructions.value(toolId);
}

bool Ai::modelNameOk(const QString &name) {
    static const QRegularExpression allowed("^[A-Za-z0-9_.:-]{1,100}$");
    return allowed.match(name).hasMatch() && !name.contains("cloud", Qt::CaseInsensitive);
}

QString Ai::visible(const QString &raw) {
    QString s = raw;
    for (qsizetype start = s.indexOf("<think>"); start >= 0; start = s.indexOf("<think>")) {
        const qsizetype end = s.indexOf("</think>", start);
        if (end < 0) {
            s.truncate(start);
            break;
        }
        s.remove(start, end - start + 8);
    }
    return ltrimmed(s);
}

QString Ai::tidy(const QString &raw, const QString &original) {
    QString s = visible(raw).trimmed();
    if (s.startsWith("```") && s.endsWith("```") && s.size() > 6) {
        while (s.startsWith('`'))
            s.remove(0, 1);
        while (s.endsWith('`'))
            s.chop(1);
        const qsizetype nl = s.indexOf('\n');
        if (nl >= 0 && !s.left(nl).contains(' '))
            s = s.mid(nl + 1);
        s = s.trimmed();
    }
    const QString lower = s.toLower();
    if ((lower.startsWith("here is") || lower.startsWith("here's") || lower.startsWith("sure")) && s.contains('\n')) {
        const qsizetype nl = s.indexOf('\n');
        if (rtrimmed(s.left(nl)).endsWith(':'))
            s = ltrimmed(s.mid(nl + 1));
    }
    // Only a single wrapping pair: "Hi," she said. "Bye." keeps its quotes.
    auto wrapped = [&](QChar open, QChar close) {
        if (s.size() <= 2 || !s.startsWith(open) || !s.endsWith(close) || ltrimmed(original).startsWith(open))
            return false;
        const QString inner = s.mid(1, s.size() - 2);
        return !inner.contains(open) && !inner.contains(close);
    };
    if (wrapped('"', '"') || wrapped(QChar(u'“'), QChar(u'”')))
        s = s.mid(1, s.size() - 2);
    // Models like Markdown hard breaks (two spaces at a line's end); drop them.
    QStringList lines = s.split('\n');
    for (QString &line : lines)
        line = rtrimmed(line);
    s = lines.join('\n');
    if (original.endsWith('\n') && !s.endsWith('\n'))
        s += '\n';
    return s;
}

void Ai::setModel(const QString &model) {
    if (model == m_model || !modelNameOk(model))
        return;
    m_model = model;
    Settings::save(m_settingsPath, "ai_model", model);
    emit modelChanged();
}

QNetworkReply *Ai::get(const QString &path, int timeoutMs) {
    QNetworkRequest request(m_host.resolved(QUrl(path)));
    request.setTransferTimeout(timeoutMs);
    return m_net.get(request);
}

QNetworkReply *Ai::post(const QString &path, const QByteArray &body, int timeoutMs) {
    QNetworkRequest request(m_host.resolved(QUrl(path)));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(timeoutMs);
    return m_net.post(request, body);
}

void Ai::setStatus(const QString &status) {
    m_status = status;
    emit stateChanged();
}

void Ai::fail(const QString &message) {
    m_wait.stop();
    m_busy = false;
    m_done = false;
    m_error = message;
    m_status.clear();
    emit stateChanged();
}

void Ai::refreshModels() {
    const int asked = ++m_modelRequests;
    QNetworkReply *reply = get("/api/tags", 3000);
    connect(reply, &QNetworkReply::finished, this, [this, reply, asked] {
        reply->deleteLater();
        // Only the newest answer counts, and a failed one changes nothing.
        if (asked != m_modelRequests || reply->error() != QNetworkReply::NoError)
            return;
        QStringList models;
        for (const QJsonValue &m : QJsonDocument::fromJson(reply->readAll()).object().value("models").toArray())
                if (const QString name = m.toObject().value("name").toString(); modelNameOk(name))
                    models << name;
        if (models != m_models) {
            m_models = models;
            emit modelsChanged();
        }
    });
}

void Ai::start(const QString &toolId, const QString &text) {
    stop();
    m_tool = toolId;
    m_input = text;
    m_raw.clear();
    m_output.clear();
    m_error.clear();
    m_done = false;
    emit outputChanged();
    if (instruction(toolId).isEmpty())
        return fail(tr("There's no AI tool called %1").arg(toolId));
    if (text.trimmed().isEmpty())
        return fail(tr("Nothing to rewrite yet"));
    if (text.size() > MaxInput)
        return fail(tr("That's a lot of text for the local AI. Select up to %1 characters and try again.")
                        .arg(QLocale().toString(MaxInput)));
    m_busy = true;
    setStatus(tr("Starting the local AI…"));
    ensureServer(Next::Rewrite);
}

void Ai::stop() {
    ++m_generation;
    m_wait.stop();
    m_wait.disconnect();
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
    if (m_busy) {
        m_busy = false;
        m_status = tr("Stopped");
        emit stateChanged();
    }
}

// Ollama's own switch that keeps it from offering cloud models, the same one
// the Rust Rinse and FormForge set: ~/.ollama/server.json.
void Ai::ensureLocalOnly() {
    const QString path = QDir::homePath() + "/.ollama/server.json";
    QFile existing(path);
    QJsonObject config;
    if (existing.exists()) {
        // Someone else's settings: never replace a file that can't be read
        // or parsed. The model check still refuses cloud models.
        if (!existing.open(QIODevice::ReadOnly))
            return;
        QJsonParseError error;
        const QJsonDocument doc = QJsonDocument::fromJson(existing.readAll(), &error);
        if (error.error != QJsonParseError::NoError || !doc.isObject())
            return;
        config = doc.object();
    }
    if (config.value("disable_ollama_cloud").toBool())
        return;
    config.insert("disable_ollama_cloud", true);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(config).toJson());
        file.commit();
    }
}

void Ai::ensureServer(Next next) {
    const int generation = m_generation;
    QNetworkReply *reply = get("/api/version", 3000);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, next, generation] {
        reply->deleteLater();
        if (generation != m_generation)
            return;
        if (reply->error() == QNetworkReply::NoError)
            return serverReady(next);
        const QString ollama = m_ollama.isEmpty() ? QString() : QStandardPaths::findExecutable(m_ollama);
        if (ollama.isEmpty())
            return fail(tr("Ollama isn't installed. On Omarchy: omarchy pkg add ollama, then ollama pull %1")
                            .arg(defaultModel()));
        ensureLocalOnly();
        setStatus(tr("Starting the local AI server…"));
        // Started on its own, so it keeps the model loaded after Rinse closes
        // and the next rewrite is quick. Its log goes beside Rinse's state.
        const QString logDir = QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/rinse";
        QDir().mkpath(logDir);
        QProcess server;
        server.setProgram(ollama);
        server.setArguments({"serve"});
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("OLLAMA_HOST", m_host.authority());
        env.insert("OLLAMA_NO_CLOUD", "1");
        env.insert("OLLAMA_NUM_PARALLEL", "1");
        env.insert("OLLAMA_MAX_LOADED_MODELS", "1");
        server.setProcessEnvironment(env);
        server.setStandardOutputFile(logDir + "/ollama.log");
        server.setStandardErrorFile(logDir + "/ollama.log", QIODevice::Append);
        server.setStandardInputFile(QProcess::nullDevice());
        if (!server.startDetached())
            return fail(tr("Couldn't start Ollama"));
        // A server that is starting has no event to wait on, so this asks
        // every 300 ms, for 20 seconds at most, and only while starting.
        m_waited.start();
        m_wait.disconnect();
        connect(&m_wait, &QTimer::timeout, this, [this, next, generation] {
            if (generation != m_generation)
                return m_wait.stop();
            if (m_waited.elapsed() > 20000)
                return fail(tr("The local AI server didn't start. Its log is in ~/.local/state/rinse/ollama.log"));
            QNetworkReply *check = get("/api/version", 1000);
            connect(check, &QNetworkReply::finished, this, [this, check, next, generation] {
                check->deleteLater();
                if (generation == m_generation && check->error() == QNetworkReply::NoError && m_wait.isActive()) {
                    m_wait.stop();
                    serverReady(next);
                }
            });
        });
        m_wait.start();
    });
}

void Ai::serverReady(Next next) {
    refreshModels();
    if (next == Next::Rewrite)
        checkModel();
}

// Only a model with its weights on this computer may see the text.
void Ai::checkModel() {
    const int generation = m_generation;
    setStatus(tr("Checking the model…"));
    QNetworkReply *tags = get("/api/tags", 5000);
    m_reply = tags;
    connect(tags, &QNetworkReply::finished, this, [this, tags, generation] {
        tags->deleteLater();
        if (generation != m_generation)
            return;
        if (tags->error() != QNetworkReply::NoError)
            return fail(tr("Couldn't reach the local AI server"));
        bool installed = false;
        for (const QJsonValue &m : QJsonDocument::fromJson(tags->readAll()).object().value("models").toArray())
            installed = installed || m.toObject().value("name").toString() == m_model;
        if (!installed)
            return fail(tr("The model %1 isn't installed. Run ollama pull %1 in a terminal.").arg(m_model));
        QNetworkReply *show = post("/api/show", QJsonDocument(QJsonObject{{"model", m_model}}).toJson(), 10000);
        m_reply = show;
        connect(show, &QNetworkReply::finished, this, [this, show, generation] {
            show->deleteLater();
            if (generation != m_generation)
                return;
            const QJsonObject info = QJsonDocument::fromJson(show->readAll()).object();
            if (show->error() != QNetworkReply::NoError)
                return fail(tr("Couldn't read the model details"));
            auto present = [&](const char *key) {
                const QJsonValue value = info.value(key);
                return !value.isNull() && !value.isUndefined();
            };
            if (present("remote_host") || present("remote_model") || !present("model_info"))
                return fail(tr("Remote models are turned off. Choose a model with its weights on this computer."));
            stream();
        });
    });
}

void Ai::stream() {
    const int generation = m_generation;
    setStatus(tr("Loading %1… The first run takes a little while.").arg(m_model));
    const QJsonObject body{
        {"model", m_model},
        {"stream", true},
        {"think", false},
        {"keep_alive", "10m"},
        {"options", QJsonObject{{"temperature", 0.2}, {"num_ctx", 8192}}},
        {"messages", QJsonArray{QJsonObject{{"role", "system"},
                                            {"content", QString(Rules) + "\n\nInstruction: " + instruction(m_tool)}},
                                QJsonObject{{"role", "user"}, {"content", m_input}}}},
    };
    m_pending.clear();
    QNetworkReply *reply = post("/api/chat", QJsonDocument(body).toJson(QJsonDocument::Compact), 0);
    m_reply = reply;
    // Each line Ollama sends is one JSON object with the next piece of text.
    connect(reply, &QNetworkReply::readyRead, this, [this, reply, generation] {
        if (generation != m_generation)
            return;
        m_pending += reply->readAll();
        qsizetype nl;
        while ((nl = m_pending.indexOf('\n')) >= 0) {
            const QByteArray line = m_pending.left(nl).trimmed();
            m_pending.remove(0, nl + 1);
            if (line.isEmpty())
                continue;
            const QJsonObject piece = QJsonDocument::fromJson(line).object();
            if (piece.contains("error")) {
                ++m_generation;
                reply->disconnect(this);
                reply->abort();
                return fail(tr("Ollama: %1").arg(piece.value("error").toString()));
            }
            if (m_status != tr("Writing…"))
                setStatus(tr("Writing…"));
            m_raw += piece.value("message").toObject().value("content").toString();
            m_output = visible(m_raw);
            emit outputChanged();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_generation || !m_busy)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            const QString said = QJsonDocument::fromJson(m_pending).object().value("error").toString();
            return fail(tr("The local AI stopped unexpectedly. %1").arg(said.isEmpty() ? reply->errorString() : said));
        }
        // A last line without its newline still counts.
        if (const QByteArray rest = m_pending.trimmed(); !rest.isEmpty()) {
            const QJsonObject piece = QJsonDocument::fromJson(rest).object();
            if (piece.contains("error"))
                return fail(tr("Ollama: %1").arg(piece.value("error").toString()));
            m_raw += piece.value("message").toObject().value("content").toString();
        }
        m_output = tidy(m_raw, m_input);
        emit outputChanged();
        m_busy = false;
        m_done = true;
        setStatus(tr("Done"));
    });
}

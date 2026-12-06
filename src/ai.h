#pragma once

#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

class QNetworkReply;

// Offline rewrites through Ollama on this computer, set up the way the Rust
// Rinse did: 127.0.0.1 only, cloud models refused, one model loaded at a
// time. The reply streams into `output` as it's written and can be stopped.
// Nothing here blocks the window: every step is an asynchronous request.
class Ai : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList tools READ tools NOTIFY toolsChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool done READ done NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString output READ output NOTIFY outputChanged)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QStringList models READ models NOTIFY modelsChanged)

public:
    static constexpr int MaxInput = 16000;
    static QString defaultModel() { return QStringLiteral("qwen3:4b-instruct"); }

    // Tests pass a temp settings file and a fake Ollama's address, and leave
    // `ollama` empty so nothing is started.
    explicit Ai(const QString &settingsPath = {}, QObject *parent = nullptr,
                const QUrl &host = QUrl("http://127.0.0.1:11434"), const QString &ollama = "ollama");

    // [{id, label, hint}] in the current language.
    static QVariantList catalog();
    QVariantList tools() const { return catalog(); }

    bool busy() const { return m_busy; }
    bool done() const { return m_done; }
    QString status() const { return m_status; }
    QString error() const { return m_error; }
    QString output() const { return m_output; }
    QString model() const { return m_model; }
    void setModel(const QString &model);
    QStringList models() const { return m_models; }

    Q_INVOKABLE void start(const QString &toolId, const QString &text);
    Q_INVOKABLE void stop();
    // Lists the installed local models (Ollama must already be running).
    Q_INVOKABLE void refreshModels();

    // What a reply shows while it streams: a <think> block hidden.
    static QString visible(const QString &raw);
    // The final text: no thinking, no wrapping code fence or quotes, no
    // "Here is…" line, no Markdown hard breaks, and the original's trailing
    // newline kept.
    static QString tidy(const QString &raw, const QString &original);
    // A name an installed local model can have; cloud models are refused.
    static bool modelNameOk(const QString &name);
    static QString instruction(const QString &toolId);

signals:
    void toolsChanged();
    void stateChanged();
    void outputChanged();
    void modelChanged();
    void modelsChanged();

public slots:
    void retranslate() { emit toolsChanged(); }

private:
    enum class Next { Models, Rewrite };
    void ensureServer(Next next);
    void serverReady(Next next);
    void checkModel();
    void stream();
    void fail(const QString &message);
    void setStatus(const QString &status);
    void ensureLocalOnly();
    QNetworkReply *get(const QString &path, int timeoutMs);
    QNetworkReply *post(const QString &path, const QByteArray &body, int timeoutMs);

    QString m_settingsPath;
    QUrl m_host;
    QString m_ollama;
    QNetworkAccessManager m_net;
    QPointer<QNetworkReply> m_reply;
    QTimer m_wait;
    QElapsedTimer m_waited;
    int m_generation = 0;
    int m_modelRequests = 0;

    bool m_busy = false, m_done = false;
    QString m_status, m_error, m_raw, m_output, m_model;
    QStringList m_models;
    QString m_tool, m_input;
    QByteArray m_pending;
};

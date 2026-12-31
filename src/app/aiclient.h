// Talks to an AI provider: Claude, OpenAI, Gemini, a local one such as Ollama, or any other
// that understands OpenAI's chat format.
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <functional>
#include <vector>

class QNetworkReply;

struct AiProvider {
    enum Format { Claude, Responses, Chat, Ollama };  // how requests are written
    QString id, name;
    Format format = Chat;
    QString url;
    QString model;     // a good one to start with, if there is one
    QString keyPage;   // where to get a key. Empty: works without one
    bool ownUrl = false;  // the person can change the address
};
const std::vector<AiProvider>& aiProviders();
const AiProvider* aiProvider(const QString& id);

struct AiSettings {
    AiProvider provider;  // with the address in use
    QString model, key;
    int context = 16384;  // Ollama only. 0: whatever Ollama is set to
    bool ready() const { return !provider.id.isEmpty() && !model.isEmpty() && !provider.url.isEmpty() && (provider.keyPage.isEmpty() || !key.isEmpty()); }
    bool cloud() const { return provider.format == AiProvider::Ollama && model.endsWith("cloud"); }  // Ollama runs these on its own servers
    bool local() const;   // nothing leaves this computer
    static AiSettings load();              // the provider in use, without its key
    static AiSettings load(const QString& provider);
    void save() const;                     // all but the key
};

// API keys live in the system's password store. Without one they last until Cells closes.
namespace AiKeys {
extern bool memoryOnly;
void read(const QString& provider, QObject* who, std::function<void(const QString& key)> done);
void write(const QString& provider, const QString& key, QObject* who, std::function<void(bool kept)> done);
}

struct AiCall { QString id, name; QJsonObject input; bool readable = true; };  // the model wants a tool run
struct AiResult { AiCall call; QString text; bool error = false; };

class AiClient : public QObject {
    Q_OBJECT
public:
    explicit AiClient(QObject* parent = nullptr);
    // Tools: {name, description, parameters}, where parameters is a JSON schema.
    void setUp(const QString& instructions, const QJsonArray& tools) { instructions_ = instructions; tools_ = tools; }
    void setSettings(const AiSettings& s);
    const AiSettings& settings() const { return settings_; }
    bool busy() const { return busy_; }

    void ask(const QString& text);
    void answer(const std::vector<AiResult>& results);  // after called()
    void retry();  // sends again what failed
    void stop();
    void clear();
    bool canRetry() const { return !busy_ && !turns_.empty() && turns_.back().open; }

    // Lists the models that can be used. Also shows whether the address and key work.
    static void listModels(const AiSettings& s, QObject* who, std::function<void(const QStringList& models, const QString& problem)> done);

signals:
    void said(const QString& more);
    void called(const std::vector<AiCall>& calls);
    void finished();
    void failed(const QString& why);

private:
    // One question with everything that led to its answer. `items` is written in the provider's own
    // format and sent back as it came: providers put notes in there that must not change.
    struct Turn {
        QString from;         // which provider and model
        QString asked, said;
        QStringList done;     // names of the tools that ran
        QJsonArray items;
        bool open = true;     // no final answer yet
    };
    struct Part { QString type, id, name, json; QJsonObject raw; };

    QString origin() const;
    void send();
    QJsonObject body() const;
    void read(bool end);
    void event(const QJsonObject& e);
    void claudeEvent(const QJsonObject& e);
    void responsesEvent(const QJsonObject& e);
    void chatEvent(const QJsonObject& e);
    void ollamaEvent(const QJsonObject& e);
    void say(const QString& more);
    void complete();
    void fail(const QString& why, bool close = false);
    void drop();  // forgets the request that is running
    static void flatten(Turn& t);

    QNetworkAccessManager net_;
    QPointer<QNetworkReply> reply_;
    AiSettings settings_;
    QString instructions_;
    QJsonArray tools_;
    std::vector<Turn> turns_;
    bool busy_ = false;

    // The answer being received
    QByteArray buffer_;
    QString text_, stop_, problem_;
    std::vector<Part> parts_;
    QJsonObject extra_;   // fields to send back with the message
    QJsonArray output_;
    bool ended_ = false;
    bool noReasoning_ = false;  // OpenAI's older models can't return their notes
};

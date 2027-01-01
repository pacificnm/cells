#include "aiclient.h"

#include <QCryptographicHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>
#ifdef CELLS_KEYCHAIN
#include <qt6keychain/keychain.h>
#endif

// ---- providers and settings ----

const std::vector<AiProvider>& aiProviders() {
    static const std::vector<AiProvider> v = {
        {"claude", "Claude (Anthropic)", AiProvider::Claude, "https://api.anthropic.com/v1", "claude-opus-5-6", "https://platform.claude.com/settings/keys"},
        {"openai", "OpenAI", AiProvider::Responses, "https://api.openai.com/v1", "", "https://platform.openai.com/api-keys"},
        {"gemini", "Google Gemini", AiProvider::Chat, "https://generativelanguage.googleapis.com/v1beta/openai", "", "https://aistudio.google.com/apikey"},
        {"mistral", "Mistral", AiProvider::Chat, "https://api.mistral.ai/v1", "", "https://console.mistral.ai/api-keys"},
        {"openrouter", "OpenRouter", AiProvider::Chat, "https://openrouter.ai/api/v1", "", "https://openrouter.ai/keys"},
        {"ollama", "Ollama", AiProvider::Ollama, "http://localhost:11434", "", "", true},
        {"lmstudio", "LM Studio", AiProvider::Chat, "http://localhost:1234/v1", "", "", true},
        {"other", "Other (OpenAI-compatible)", AiProvider::Chat, "", "", "", true},
    };
    return v;
}
const AiProvider* aiProvider(const QString& id) {
    for (auto& p : aiProviders()) if (p.id == id) return &p;
    return nullptr;
}
static bool loopback(const QUrl& u) {
    const QString h = u.host();
    return h == "localhost" || h.endsWith(".localhost") || QHostAddress(h).isLoopback();
}

bool AiSettings::local() const { return loopback(QUrl(provider.url)) && !cloud(); }
AiSettings AiSettings::load(const QString& id) {
    AiSettings s;
    const AiProvider* p = aiProvider(id);
    if (!p) return s;
    const QSettings q;
    s.provider = *p;
    if (p->ownUrl) s.provider.url = q.value("assistant/" + id + "/address", p->url).toString();
    s.model = q.value("assistant/" + id + "/model", p->model).toString();
    s.context = q.value("assistant/context", s.context).toInt();
    return s;
}
AiSettings AiSettings::load() { return load(QSettings().value("assistant/provider").toString()); }
void AiSettings::save() const {
    QSettings q;
    q.setValue("assistant/provider", provider.id);
    q.setValue("assistant/" + provider.id + "/model", model);
    if (provider.ownUrl) q.setValue("assistant/" + provider.id + "/address", provider.url);
    q.setValue("assistant/context", context);
}

// ---- keys ----

bool AiKeys::memoryOnly = false;
static QHash<QString, QString>& knownKeys() { static QHash<QString, QString> h; return h; }

void AiKeys::read(const QString& id, QObject* who, std::function<void(const QString&)> done) {
    if (knownKeys().contains(id) || memoryOnly) { done(knownKeys().value(id)); return; }
#ifdef CELLS_KEYCHAIN
    auto* job = new QKeychain::ReadPasswordJob("Cells");
    job->setKey("assistant-" + id);
    QObject::connect(job, &QKeychain::Job::finished, who, [job, id, done] {
        if (!job->error()) knownKeys()[id] = job->textData();
        done(knownKeys().value(id));
    });
    job->start();
#else
    Q_UNUSED(who);
    done({});
#endif
}
void AiKeys::write(const QString& id, const QString& key, QObject* who, std::function<void(bool)> done) {
    if (knownKeys().value(id) == key) { done(true); return; }
    knownKeys()[id] = key;
    if (memoryOnly) { done(false); return; }
#ifdef CELLS_KEYCHAIN
    QKeychain::Job* job;
    if (key.isEmpty()) job = new QKeychain::DeletePasswordJob("Cells");
    else { auto* w = new QKeychain::WritePasswordJob("Cells"); w->setTextData(key); job = w; }
    job->setKey("assistant-" + id);
    QObject::connect(job, &QKeychain::Job::finished, who, [job, done] { done(!job->error() || job->error() == QKeychain::EntryNotFound); });
    job->start();
#else
    Q_UNUSED(who);
    done(key.isEmpty());
#endif
}

// ---- requests ----

static QNetworkRequest request(const AiSettings& s, const QString& path) {
    QNetworkRequest r(QUrl(s.provider.url + path));
    r.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    r.setHeader(QNetworkRequest::UserAgentHeader, "Cells");
    // A redirect could send the key to another site
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    r.setTransferTimeout(10 * 60 * 1000);  // with nothing received. Loading a local model can take minutes
    if (s.provider.format == AiProvider::Claude) {
        r.setRawHeader("x-api-key", s.key.toUtf8());
        r.setRawHeader("anthropic-version", "2026-10-21");
    } else if (!s.key.isEmpty()) r.setRawHeader("Authorization", "Bearer " + s.key.toUtf8());
    return r;
}
static void setProxy(QNetworkAccessManager& n, const AiSettings& s) {
    n.setProxy(loopback(QUrl(s.provider.url)) ? QNetworkProxy(QNetworkProxy::NoProxy) : QNetworkProxy(QNetworkProxy::DefaultProxy));
}
static QString messageIn(const QByteArray& body) {
    const auto d = QJsonDocument::fromJson(body);
    const QJsonObject o = d.isArray() ? d.array().at(0).toObject() : d.object();
    const QJsonValue e = o["error"];
    if (e.isString()) return e.toString();
    if (e.isObject()) return e.toObject()["message"].toString();
    return o["message"].isString() ? o["message"].toString() : o["detail"].toString();
}
// What went wrong, in words the person can act on.
static QString explain(const AiSettings& s, int status, QNetworkReply::NetworkError error, const QString& errorText, const QByteArray& body) {
    const QString who = s.provider.name, said = messageIn(body).left(400);
    const QString low = said.toLower();
    if (!status) {
        if (s.provider.id == "ollama" && error == QNetworkReply::ConnectionRefusedError) return QObject::tr("Ollama isn't running at %1. Start it, then try again.").arg(s.provider.url);
        if (error == QNetworkReply::ConnectionRefusedError) return QObject::tr("Nothing is answering at %1. Check that it is running and that the address is right.").arg(s.provider.url);
        return QObject::tr("%1 can't be reached: %2").arg(who, errorText);
    }
    QString t;
    if (low.contains("does not support tools") || low.contains("no endpoints found that support tool")) return QObject::tr("The model %1 can't work with cells, because it doesn't support tools. Choose another model in the settings.").arg(s.model);
    if (status == 401 || status == 403 || low.contains("api key")) t = QObject::tr("%1 didn't accept the API key.").arg(who);
    else if (status == 404) t = s.provider.ownUrl && said.isEmpty() ? QObject::tr("The address %1 didn't work. It usually ends with /v1.").arg(s.provider.url) : QObject::tr("%1 doesn't know this model or address.").arg(who);
    else if (status == 402 || low.contains("quota") || low.contains("credit balance")) t = QObject::tr("Your %1 account is out of credit or over its limit.").arg(who);
    else if (status == 429) t = QObject::tr("%1 is getting too many requests from you. Wait a little, then try again.").arg(who);
    else if (status == 413 || low.contains("context length") || low.contains("too long") || low.contains("maximum context")) t = QObject::tr("This chat is too long for the model. Start a new chat.");
    else if (status >= 500) t = QObject::tr("%1 is having trouble right now. Try again in a moment.").arg(who);
    else if (status >= 300 && status < 400) t = QObject::tr("The address %1 points somewhere else. Enter the final address in the settings.").arg(s.provider.url);
    else t = QObject::tr("%1 couldn't answer.").arg(who);
    return said.isEmpty() ? t : t + "\n" + QObject::tr("It said: %1").arg(said);
}

void AiClient::listModels(const AiSettings& s, QObject* who, std::function<void(const QStringList&, const QString&)> done) {
    auto* net = new QNetworkAccessManager(who);
    setProxy(*net, s);
    const auto f = s.provider.format;
    auto req = request(s, f == AiProvider::Ollama ? "/api/tags" : f == AiProvider::Claude ? "/models?limit=1000" : "/models");
    req.setTransferTimeout(20000);
    auto* r = net->get(req);
    connect(r, &QNetworkReply::finished, who, [=] {
        net->deleteLater();
        const QByteArray body = r->readAll();
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (r->error() || status != 200) { done({}, explain(s, status, r->error(), r->errorString(), body)); return; }
        const auto d = QJsonDocument::fromJson(body);
        const QJsonArray all = d.isArray() ? d.array() : d.object()[f == AiProvider::Ollama ? "models" : "data"].toArray();
        QStringList l;
        for (const auto& v : all) {
            const QJsonObject o = v.toObject();
            QString id = o[f == AiProvider::Ollama ? "name" : "id"].toString();
            if (id.startsWith("models/")) id = id.mid(7);
            // Leave out the ones that can't chat or use tools, where that is known
            if (o.contains("supported_parameters") && !o["supported_parameters"].toArray().contains("tools")) continue;
            const QJsonObject can = o["capabilities"].toObject();
            if (can.contains("function_calling") && !can["function_calling"].toBool()) continue;
            static const QRegularExpression other("embed|whisper|tts|audio|realtime|transcribe|image|imagen|veo|dall-e|moderation|sora|instruct|babbage|davinci|aqa|computer-use|search|robotics|live|lyria");
            if ((s.provider.id == "openai" || s.provider.id == "gemini") && id.contains(other)) continue;
            if (!id.isEmpty() && !l.contains(id)) l << id;
        }
        if (l.isEmpty()) { done({}, s.provider.id == "ollama" ? tr("Ollama is running but has no models yet. Get one with \"ollama pull\" and the model's name.") : tr("No models were found at this address.")); return; }
        if (f != AiProvider::Claude) l.sort(Qt::CaseInsensitive);  // Claude's come newest first
        done(l, {});
    });
}

AiClient::AiClient(QObject* parent) : QObject(parent) {}

void AiClient::setSettings(const AiSettings& s) {
    if (busy_) stop();
    settings_ = s;
    noReasoning_ = false;
    setProxy(net_, s);
}
// Notes inside a turn only mean something to the model and account that wrote them.
QString AiClient::origin() const {
    return settings_.provider.id + "|" + settings_.provider.url + "|" + settings_.model + "|" + QCryptographicHash::hash(settings_.key.toUtf8(), QCryptographicHash::Sha256).toHex();
}
// Keeps what was said, and drops the provider's own format.
void AiClient::flatten(Turn& t) {
    if (t.open) t.said += (t.said.isEmpty() ? "" : "\n\n") + QString("(This answer was not finished.%1)").arg(t.done.isEmpty() ? "" : " Tools that had run: " + t.done.join(", ") + ".");
    t.open = false;
    t.from.clear();
    t.items = {};
}
static QJsonObject said(const char* role, const QString& text) { return {{"role", role}, {"content", text}}; }

void AiClient::ask(const QString& text) {
    if (busy_) return;
    if (!turns_.empty() && turns_.back().open) flatten(turns_.back());
    Turn t;
    t.from = origin();
    t.asked = text;
    t.items.append(::said("user", text));
    turns_.push_back(t);
    busy_ = true;
    send();
}
void AiClient::answer(const std::vector<AiResult>& results) {
    if (!busy_ || turns_.empty()) return;
    Turn& t = turns_.back();
    QJsonArray together;
    for (auto& r : results) {
        t.done << r.call.name;
        const QString text = r.text.isEmpty() ? QString("(nothing)") : r.text;
        switch (settings_.provider.format) {
        case AiProvider::Claude: {
            QJsonObject o{{"type", "tool_result"}, {"tool_use_id", r.call.id}, {"content", text}};
            if (r.error) o["is_error"] = true;
            together.append(o);
            break;
        }
        case AiProvider::Responses: t.items.append(QJsonObject{{"type", "function_call_output"}, {"call_id", r.call.id}, {"output", text}}); break;
        case AiProvider::Chat: t.items.append(QJsonObject{{"role", "tool"}, {"tool_call_id", r.call.id}, {"content", text}}); break;
        case AiProvider::Ollama: t.items.append(QJsonObject{{"role", "tool"}, {"tool_name", r.call.name}, {"content", text}}); break;
        }
    }
    if (!together.isEmpty()) t.items.append(QJsonObject{{"role", "user"}, {"content", together}});
    send();
}
void AiClient::retry() {
    if (!canRetry()) return;
    if (turns_.back().from != origin()) { const QString q = turns_.back().asked; turns_.pop_back(); ask(q); return; }
    busy_ = true;
    send();
}
void AiClient::drop() {
    if (reply_) { reply_->disconnect(this); reply_->abort(); reply_->deleteLater(); reply_ = nullptr; }
}
void AiClient::stop() {
    if (reply_ && !text_.isEmpty()) turns_.back().said += (turns_.back().said.isEmpty() ? "" : "\n\n") + text_;
    drop();
    busy_ = false;
    if (!turns_.empty() && turns_.back().open) flatten(turns_.back());
}
void AiClient::clear() { stop(); turns_.clear(); }

QJsonObject AiClient::body() const {
    QJsonArray m;
    const auto f = settings_.provider.format;
    if (f == AiProvider::Chat || f == AiProvider::Ollama) m.append(::said("system", instructions_));
    for (auto& t : turns_) {
        if (t.from == origin()) { for (const auto& i : t.items) m.append(i); continue; }
        m.append(::said("user", t.asked));
        m.append(::said("assistant", t.said.trimmed().isEmpty() ? QString("(no answer)") : t.said));
    }
    QJsonArray tools;
    for (const auto& v : tools_) {
        QJsonObject o = v.toObject();
        if (f == AiProvider::Claude) { const QJsonValue schema = o.take("parameters"); o["input_schema"] = schema; }  // not in one step: adding a key moves the others
        else if (f == AiProvider::Responses) { o["type"] = "function"; o["strict"] = false; }
        else o = {{"type", "function"}, {"function", o}};
        tools.append(o);
    }
    QJsonObject b{{"model", settings_.model}, {"stream", true}, {"tools", tools}};
    if (f == AiProvider::Responses) {
        b["instructions"] = instructions_;
        b["input"] = m;
        b["store"] = false;
        if (!noReasoning_) b["include"] = QJsonArray{"reasoning.encrypted_content"};
        return b;
    }
    b["messages"] = m;
    if (f == AiProvider::Claude) {
        b["system"] = instructions_;
        b["max_tokens"] = 32000;
        b["cache_control"] = QJsonObject{{"type", "ephemeral"}};
    }
    if (f == AiProvider::Ollama && settings_.context > 0) b["options"] = QJsonObject{{"num_ctx", settings_.context}};
    return b;
}
void AiClient::send() {
    drop();
    buffer_.clear();
    text_.clear();
    stop_.clear();
    problem_.clear();
    parts_.clear();
    extra_ = {};
    output_ = {};
    ended_ = false;
    static const char* const paths[] = {"/messages", "/responses", "/chat/completions", "/api/chat"};
    auto* r = net_.post(request(settings_, paths[settings_.provider.format]), QJsonDocument(body()).toJson(QJsonDocument::Compact));
    reply_ = r;
    connect(r, &QNetworkReply::readyRead, this, [this] { read(false); });
    connect(r, &QNetworkReply::finished, this, [this, r] {
        const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200) {
            const QByteArray body = r->readAll();
            if (status == 400 && settings_.provider.format == AiProvider::Responses && !noReasoning_ && messageIn(body).contains("encrypted", Qt::CaseInsensitive)) { noReasoning_ = true; send(); return; }
            fail(explain(settings_, status, r->error(), r->errorString(), body));
            return;
        }
        const auto error = r->error();
        const QString why = r->errorString();
        read(true);
        if (reply_ != r) return;  // it was stopped, or failed, while reading
        if (!problem_.isEmpty()) fail(problem_);
        else if (!ended_) fail(tr("The connection to %1 broke off before the answer was complete.").arg(settings_.provider.name) + (error ? "\n" + why : QString()));
        else complete();
    });
}
void AiClient::read(bool end) {
    if (!reply_ || reply_->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200) return;
    const QPointer<QNetworkReply> now = reply_;
    buffer_ += reply_->readAll();
    if (end) buffer_ += '\n';
    qsizetype from = 0;
    for (qsizetype n; (n = buffer_.indexOf('\n', from)) >= 0; from = n + 1) {
        QByteArray line = buffer_.mid(from, n - from).trimmed();
        // Ollama sends one JSON object on each line. The others send "data: " in front of it
        if (settings_.provider.format != AiProvider::Ollama) {
            if (!line.startsWith("data:")) continue;
            line = line.mid(5).trimmed();
            if (line == "[DONE]") { ended_ = true; continue; }
        }
        if (line.isEmpty()) continue;
        event(QJsonDocument::fromJson(line).object());
        if (reply_ != now || !now) return;
    }
    buffer_.remove(0, from);
}
void AiClient::say(const QString& more) {
    if (more.isEmpty()) return;
    text_ += more;
    emit said(more);
}
void AiClient::event(const QJsonObject& e) {
    if (e["error"].isObject() || e["error"].isString()) {
        problem_ = tr("%1 stopped with a problem: %2").arg(settings_.provider.name, e["error"].isString() ? e["error"].toString() : e["error"].toObject()["message"].toString());
        return;
    }
    switch (settings_.provider.format) {
    case AiProvider::Claude: claudeEvent(e); break;
    case AiProvider::Responses: responsesEvent(e); break;
    case AiProvider::Chat: chatEvent(e); break;
    case AiProvider::Ollama: ollamaEvent(e); break;
    }
}
void AiClient::claudeEvent(const QJsonObject& e) {
    const QString type = e["type"].toString();
    const size_t i = size_t(e["index"].toInt());
    if (type == "content_block_start") {
        if (i > 1000) return;
        if (parts_.size() <= i) parts_.resize(i + 1);
        parts_[i].raw = e["content_block"].toObject();
        parts_[i].type = parts_[i].raw["type"].toString();
        if (parts_[i].type == "text") say(parts_[i].raw["text"].toString());
    } else if (type == "content_block_delta" && i < parts_.size()) {
        const QJsonObject d = e["delta"].toObject();
        const QString k = d["type"].toString();
        auto add = [&](const char* f) { parts_[i].raw[f] = parts_[i].raw[f].toString() + d[f].toString(); };
        if (k == "text_delta") { add("text"); say(d["text"].toString()); }
        else if (k == "thinking_delta") add("thinking");
        else if (k == "signature_delta") add("signature");
        else if (k == "input_json_delta") parts_[i].json += d["partial_json"].toString();
    } else if (type == "message_delta") {
        if (const QString s = e["delta"].toObject()["stop_reason"].toString(); !s.isEmpty()) stop_ = s;
    } else if (type == "message_stop") ended_ = true;
}
void AiClient::responsesEvent(const QJsonObject& e) {
    const QString type = e["type"].toString();
    if (type == "response.output_text.delta" || type == "response.refusal.delta") say(e["delta"].toString());
    else if (type == "response.output_item.done") output_.append(e["item"]);
    else if (type == "response.completed") ended_ = true;
    else if (type == "response.incomplete") {
        ended_ = true;
        stop_ = e["response"].toObject()["incomplete_details"].toObject()["reason"].toString();
        if (stop_.isEmpty()) stop_ = "incomplete";
    } else if (type == "response.failed" || type == "error") {
        const QString m = type == "error" ? e["message"].toString() : e["response"].toObject()["error"].toObject()["message"].toString();
        problem_ = tr("%1 stopped with a problem: %2").arg(settings_.provider.name, m);
    }
}
void AiClient::chatEvent(const QJsonObject& e) {
    const QJsonObject c = e["choices"].toArray().at(0).toObject(), d = c["delta"].toObject();
    if (const QJsonValue t = d["content"]; t.isString()) say(t.toString());
    else for (const auto& v : t.toArray()) if (v.toObject()["type"] == "text") say(v.toObject()["text"].toString());
    if (d["refusal"].isString()) say(d["refusal"].toString());
    // Some providers want their notes back with the message
    if (d["reasoning_content"].isString()) extra_["reasoning_content"] = extra_["reasoning_content"].toString() + d["reasoning_content"].toString();
    if (d["reasoning_details"].isArray()) { auto a = extra_["reasoning_details"].toArray(); for (const auto& v : d["reasoning_details"].toArray()) a.append(v); extra_["reasoning_details"] = a; }
    if (d["extra_content"].isObject()) extra_["extra_content"] = d["extra_content"];
    for (const auto& v : d["tool_calls"].toArray()) {
        const QJsonObject o = v.toObject(), fn = o["function"].toObject();
        const QString id = o["id"].toString();
        // `raw` holds the place, because not every provider numbers its calls
        const int at = o["index"].toInt(-1);
        Part* p = nullptr;
        for (auto& x : parts_) if (at >= 0 ? x.raw["at"].toInt() == at && (id.isEmpty() || x.id == id) : !id.isEmpty() && x.id == id) p = &x;
        if (!p && id.isEmpty() && fn["name"].toString().isEmpty() && !parts_.empty()) p = &parts_.back();
        if (!p) { parts_.push_back({"tool", id.isEmpty() ? "call_" + QUuid::createUuid().toString(QUuid::Id128).left(12) : id, {}, {}, {{"at", at}}}); p = &parts_.back(); }
        if (p->name.isEmpty()) p->name = fn["name"].toString();
        p->json += fn["arguments"].isObject() ? QString::fromUtf8(QJsonDocument(fn["arguments"].toObject()).toJson(QJsonDocument::Compact)) : fn["arguments"].toString();
        if (o["extra_content"].isObject()) p->raw["extra_content"] = o["extra_content"];
    }
    if (const QString s = c["finish_reason"].toString(); !s.isEmpty()) { stop_ = s; ended_ = true; }
}
void AiClient::ollamaEvent(const QJsonObject& e) {
    const QJsonObject m = e["message"].toObject();
    say(m["content"].toString());
    if (m["thinking"].isString()) extra_["thinking"] = extra_["thinking"].toString() + m["thinking"].toString();
    for (const auto& v : m["tool_calls"].toArray()) output_.append(v);
    if (e["done"].toBool()) { ended_ = true; stop_ = e["done_reason"].toString(); }
}

// The whole message is here: remember it, then run its tools or finish.
void AiClient::complete() {
    reply_->deleteLater();
    reply_ = nullptr;
    Turn& t = turns_.back();
    if (!text_.isEmpty()) t.said += (t.said.isEmpty() ? "" : "\n\n") + text_;
    if (stop_ == "refusal" || stop_ == "content_filter") { fail(tr("%1 declined to answer this.").arg(settings_.provider.name), true); return; }
    if (stop_ == "max_tokens" || stop_ == "length" || stop_ == "max_output_tokens" || stop_ == "incomplete" || stop_ == "model_context_window_exceeded") {
        const bool small = settings_.provider.format == AiProvider::Ollama;
        fail(small ? tr("The answer was cut off because the model ran out of room. Start a new chat, or choose a larger memory in the settings.")
                   : tr("The answer was cut off because it got too long. Ask for a smaller step."), true);
        return;
    }
    std::vector<AiCall> calls;
    auto call = [&](const QString& id, const QString& name, const QString& json) {
        QJsonParseError bad;
        const auto d = QJsonDocument::fromJson(json.trimmed().isEmpty() ? QByteArray("{}") : json.toUtf8(), &bad);
        calls.push_back({id, name, d.object(), !bad.error && d.isObject()});
    };
    switch (settings_.provider.format) {
    case AiProvider::Claude: {
        QJsonArray content;
        for (auto& p : parts_) {
            if (p.type.isEmpty() || (p.type == "text" && p.raw["text"].toString().isEmpty())) continue;
            if (p.type == "tool_use") {
                if (p.json.isEmpty()) p.json = QString::fromUtf8(QJsonDocument(p.raw["input"].toObject()).toJson());
                call(p.raw["id"].toString(), p.raw["name"].toString(), p.json);
                p.raw["input"] = calls.back().input;
            }
            content.append(p.raw);
        }
        if (!content.isEmpty()) t.items.append(QJsonObject{{"role", "assistant"}, {"content", content}});
        break;
    }
    case AiProvider::Responses:
        for (const auto& v : output_) {
            const QJsonObject o = v.toObject();
            t.items.append(o);
            if (o["type"] == "function_call") call(o["call_id"].toString(), o["name"].toString(), o["arguments"].toString());
        }
        break;
    case AiProvider::Chat: {
        QJsonObject m = extra_;
        m["role"] = "assistant";
        m["content"] = text_;
        QJsonArray l;
        for (auto& p : parts_) {
            call(p.id, p.name, p.json);
            // Arguments that can't be read would make the provider refuse the whole chat
            QJsonObject o{{"id", p.id}, {"type", "function"}, {"function", QJsonObject{{"name", p.name}, {"arguments", calls.back().readable && !p.json.trimmed().isEmpty() ? p.json : "{}"}}}};
            if (p.raw.contains("extra_content")) o["extra_content"] = p.raw["extra_content"];
            l.append(o);
        }
        if (!l.isEmpty()) m["tool_calls"] = l;
        t.items.append(m);
        break;
    }
    case AiProvider::Ollama: {
        QJsonObject m = extra_;
        m["role"] = "assistant";
        m["content"] = text_;
        if (!output_.isEmpty()) m["tool_calls"] = output_;
        t.items.append(m);
        for (const auto& v : output_) { const QJsonObject f = v.toObject()["function"].toObject(); calls.push_back({v.toObject()["id"].toString(), f["name"].toString(), f["arguments"].toObject(), true}); }
        break;
    }
    }
    if (!calls.empty()) { emit called(calls); return; }
    if (text_.trimmed().isEmpty() && t.said.isEmpty()) { fail(tr("The model gave an empty answer. Try again, or choose another model."), true); return; }
    t.open = false;
    busy_ = false;
    emit finished();
}
void AiClient::fail(const QString& why, bool close) {
    drop();
    busy_ = false;
    if (close && !turns_.empty()) flatten(turns_.back());
    emit failed(why);
}

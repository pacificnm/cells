#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>

#include "aiclient.h"

// Stands in for an AI provider: gives prepared answers and keeps what it was asked.
struct FakeAi : QTcpServer {
    struct Answer { int status; QByteArray body; bool cut = false; };
    QList<Answer> answers;
    QList<QByteArray> heads;
    QList<QJsonObject> asked;
    FakeAi() {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto* s = nextPendingConnection();
            auto* in = new QByteArray;
            connect(s, &QObject::destroyed, [in] { delete in; });
            connect(s, &QTcpSocket::readyRead, this, [this, s, in] {
                *in += s->readAll();
                const auto h = in->indexOf("\r\n\r\n");
                if (h < 0) return;
                static const QRegularExpression len("content-length: (\\d+)", QRegularExpression::CaseInsensitiveOption);
                const auto m = len.match(QString::fromLatin1(in->left(h)));
                if (in->size() < h + 4 + m.captured(1).toInt()) return;
                heads << in->left(h);
                asked << QJsonDocument::fromJson(in->mid(h + 4)).object();
                in->clear();
                if (answers.isEmpty()) return;  // never answers
                const Answer a = answers.takeFirst();
                s->write("HTTP/1.1 " + QByteArray::number(a.status) + " X\r\nConnection: close\r\nContent-Length: " + QByteArray::number(a.body.size() + (a.cut ? 50 : 0)) + "\r\n\r\n");
                for (qsizetype i = 0; i < a.body.size(); i += 37) { s->write(a.body.mid(i, 37)); s->flush(); }  // lines arrive in pieces
                s->disconnectFromHost();
            });
        });
    }
    QString url() const { return QString("http://localhost:%1").arg(serverPort()); }
    void lines(std::initializer_list<const char*> l, const char* before = "data: ") { QByteArray b; for (auto x : l) b += QByteArray(before) + x + "\n\n"; answers << Answer{200, b}; }
};

// Ollama's format, which is the shortest.
inline QByteArray toolCall(const char* name, const char* args) { return QByteArray(R"({"message":{"content":"","tool_calls":[{"function":{"name":")") + name + R"(","arguments":)" + args + R"(}}]},"done":true})" + "\n"; }
inline FakeAi::Answer words(const char* t) { return {200, QByteArray(R"({"message":{"content":")") + t + "\"},\"done\":true}\n"}; }

// What is wrong with a tool's schema, or nothing. Stricter than JSON Schema: some providers refuse lists of types, objects without properties and empty choices.
inline QString schemaProblem(const QJsonValue& v, const QString& at) {
    if (!v.isObject()) return at + " is not an object";
    const QJsonObject o = v.toObject();
    for (auto& k : o.keys()) if (!QStringList{"type", "properties", "required", "items", "enum", "description"}.contains(k)) return at + " has " + k;
    const QString type = o["type"].toString();
    if (!QStringList{"object", "array", "string", "integer", "number", "boolean"}.contains(type)) return at + " has no single type";
    if (o.contains("enum")) {
        if (o["enum"].toArray().isEmpty()) return at + " has no choices";
        for (const auto& e : o["enum"].toArray()) if (e.toString().isEmpty()) return at + " has an empty choice";
    }
    for (auto& k : o.keys()) if (o[k].isNull() || (type != "object" && (k == "properties" || k == "required")) || (type != "array" && k == "items")) return at + " shouldn't have " + k;
    if (type == "array") return schemaProblem(o["items"], at + "[]");
    if (type != "object") return {};
    const QJsonObject p = o["properties"].toObject();
    if (p.isEmpty()) return at + " has no properties";
    if (o.contains("required") && o["required"].toArray().isEmpty()) return at + " has an empty list of required ones";
    for (const auto& r : o["required"].toArray()) if (!p.contains(r.toString())) return at + " requires " + r.toString();
    for (auto& k : p.keys()) if (const QString w = schemaProblem(p[k], at + "." + k); !w.isEmpty()) return w;
    return {};
}
// What is wrong with the tools in a request, going by each provider's documentation, or nothing.
inline QString toolProblem(const QJsonObject& body, AiProvider::Format f, const QJsonArray& expected) {
    const QJsonArray tools = body["tools"].toArray();
    if (tools.isEmpty() || tools.size() != expected.size()) return "tools are missing";
    static const QRegularExpression name("^[a-zA-Z_][a-zA-Z0-9_-]{0,63}$");
    for (int i = 0; i < tools.size(); ++i) {
        QJsonObject t = tools[i].toObject();
        const QJsonObject e = expected[i].toObject();
        const QString at = e["name"].toString();
        QStringList keys{"description", "name", "parameters"};
        const char* schema = "parameters";
        if (f == AiProvider::Claude) { schema = "input_schema"; keys = QStringList{"description", "input_schema", "name"}; }
        else if (f == AiProvider::Responses) { keys << "strict" << "type"; if (t["type"] != "function" || t["strict"] != false) return at + " has the wrong type"; }
        else {
            if (t["type"] != "function" || t.size() != 2) return at + " has the wrong type";
            t = t["function"].toObject();
        }
        if (t.keys() != keys) return at + " has " + t.keys().join(", ");
        if (t["name"] != e["name"] || !name.match(at).hasMatch()) return at + " has the wrong name";
        if (t["description"].toString().isEmpty() || t["description"] != e["description"]) return at + " has the wrong description";
        if (t[schema] != e["parameters"]) return at + " has the wrong schema: " + QString::fromUtf8(QJsonDocument(QJsonArray{t[schema]}).toJson(QJsonDocument::Compact)).left(80);
        if (const QString w = schemaProblem(t[schema], at); !w.isEmpty()) return w;
    }
    return {};
}

// Some words and two tool calls, then "Done", in each format. In a header because moc 6.4 stumbles over \" in raw strings.
inline void script(FakeAi& ai, AiProvider::Format f) {
    if (f == AiProvider::Claude) {
        ai.lines({R"({"type":"message_start","message":{}})", R"({"type":"content_block_start","index":0,"content_block":{"type":"thinking","thinking":"","signature":""}})",
            R"({"type":"content_block_delta","index":0,"delta":{"type":"signature_delta","signature":"SIG=="}})", R"({"type":"content_block_start","index":1,"content_block":{"type":"text","text":""}})",
            R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"Let me "}})", R"({"type":"content_block_delta","index":1,"delta":{"type":"text_delta","text":"look."}})",
            R"({"type":"content_block_start","index":2,"content_block":{"type":"tool_use","id":"t1","name":"read_cells","input":{}}})", R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"{\"range\":"}})",
            R"({"type":"content_block_delta","index":2,"delta":{"type":"input_json_delta","partial_json":"\"A1:B2\"}"}})", R"({"type":"content_block_start","index":3,"content_block":{"type":"tool_use","id":"t2","name":"describe_workbook","input":{}}})",
            R"({"type":"message_delta","delta":{"stop_reason":"tool_use"}})", R"({"type":"message_stop"})"});
        ai.lines({R"({"type":"content_block_start","index":0,"content_block":{"type":"text","text":"Done"}})", R"({"type":"message_delta","delta":{"stop_reason":"end_turn"}})", R"({"type":"message_stop"})"});
    } else if (f == AiProvider::Responses) {
        ai.lines({R"({"type":"response.output_text.delta","delta":"Let me look."})", R"({"type":"response.output_item.done","item":{"type":"reasoning","id":"r1","encrypted_content":"SIG==","summary":[]}})",
            R"({"type":"response.output_item.done","item":{"type":"function_call","call_id":"t1","name":"read_cells","arguments":"{\"range\":\"A1:B2\"}"}})",
            R"({"type":"response.output_item.done","item":{"type":"function_call","call_id":"t2","name":"describe_workbook","arguments":"{}"}})", R"({"type":"response.completed","response":{}})"});
        ai.lines({R"({"type":"response.output_text.delta","delta":"Done"})", R"({"type":"response.output_item.done","item":{"type":"message","role":"assistant","content":[{"type":"output_text","text":"Done"}]}})", R"({"type":"response.completed","response":{}})"});
    } else if (f == AiProvider::Chat) {  // no numbers on the calls, as some providers do
        ai.lines({R"({"choices":[{"delta":{"content":"Let me look."}}]})", R"({"choices":[{"delta":{"tool_calls":[{"id":"t1","function":{"name":"read_cells","arguments":"{\"range\":"},"extra_content":{"google":{"thought_signature":"SIG=="}}}]}}]})",
            R"({"choices":[{"delta":{"tool_calls":[{"function":{"arguments":"\"A1:B2\"}"}}]}}]})", R"({"choices":[{"delta":{"tool_calls":[{"id":"t2","function":{"name":"describe_workbook","arguments":"{}"}}]},"finish_reason":"tool_calls"}]})", "[DONE]"});
        ai.lines({R"({"choices":[{"delta":{"content":"Done"},"finish_reason":"stop"}]})", "[DONE]"});
    } else {
        ai.lines({R"({"message":{"role":"assistant","content":"","thinking":"SIG=="},"done":false})", R"({"message":{"content":"Let me look."},"done":false})",
            R"({"message":{"content":"","tool_calls":[{"function":{"name":"read_cells","arguments":{"range":"A1:B2"}}},{"function":{"name":"describe_workbook","arguments":{}}}]},"done":false})", R"({"message":{"content":""},"done":true,"done_reason":"stop"})"}, "");
        ai.lines({R"({"message":{"content":"Done"},"done":true,"done_reason":"stop"})"}, "");
    }
}

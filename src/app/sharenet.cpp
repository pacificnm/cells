#include "sharenet.h"

#include <sodium.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QWebSocket>
#include <QWebSocketCorsAuthenticator>
#include <QWebSocketServer>

#include "theme.h"

using cells::Pack;
using cells::Unpack;

static constexpr int kIdBytes = 8, kSecretBytes = 32, kVersion = 1;
static const QByteArray kHello("CELLS");
static constexpr int kBeat = 5000, kSilence = 20000, kGreeting = 10000;

static bool sodium() { static const bool ok = sodium_init() >= 0; return ok; }
static QByteArray random(int n) { sodium(); QByteArray b(n, Qt::Uninitialized); randombytes_buf(b.data(), size_t(n)); return b; }
static const unsigned char* u8(const QByteArray& b) { return reinterpret_cast<const unsigned char*>(b.constData()); }
static unsigned char* u8(QByteArray& b) { return reinterpret_cast<unsigned char*>(b.data()); }
static QByteArray bytes(const std::string& s) { return QByteArray(s.data(), qsizetype(s.size())); }

// ---- invites ----

QString Invite::text() const {
    Pack p;
    p.byte(kVersion).num(port).num(hosts.size());
    for (auto& h : hosts) p.str(h.toStdString());
    const QByteArray b = bytes(p.out) + id + secret;
    // A few letters that show whether all of it was copied
    return "cells:" + QString::fromLatin1((b + QCryptographicHash::hash(b, QCryptographicHash::Sha256).left(3)).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}
bool Invite::read(const QString& text, Invite& out) {
    QString t = text;
    t.remove(QRegularExpression("\\s"));  // mail programs break long lines
    const int at = int(t.indexOf("cells:", 0, Qt::CaseInsensitive));
    if (at < 0) return false;
    t = t.mid(at + 6);
    t = t.left(QRegularExpression("[^A-Za-z0-9_-]").match(t).capturedStart() < 0 ? t.size() : QRegularExpression("[^A-Za-z0-9_-]").match(t).capturedStart());
    QByteArray b = QByteArray::fromBase64(t.toLatin1(), QByteArray::Base64UrlEncoding);
    if (b.size() < kIdBytes + kSecretBytes + 6 || b.size() > 4000) return false;
    const QByteArray sum = b.right(3);
    b.chop(3);
    if (QCryptographicHash::hash(b, QCryptographicHash::Sha256).left(3) != sum) return false;
    out.secret = b.right(kSecretBytes);
    b.chop(kSecretBytes);
    out.id = b.right(kIdBytes);
    b.chop(kIdBytes);
    const std::string s = b.toStdString();
    Unpack u(s);
    if (u.byte() != kVersion) return false;
    out.port = quint16(u.num(1, 65535));
    out.hosts.clear();
    for (size_t n = u.count(20); n-- > 0 && u.ok;) out.hosts << QString::fromStdString(u.str());
    return u.done() && !out.hosts.isEmpty();
}

static QStringList myAddresses() {
    QStringList l;
    for (auto& i : QNetworkInterface::allInterfaces()) {
        const auto f = i.flags();
        if (!(f & QNetworkInterface::IsUp) || !(f & QNetworkInterface::IsRunning) || (f & QNetworkInterface::IsLoopBack)) continue;
        const QString n = i.humanReadableName();
        bool inside = false;  // networks between this computer and programs on it
        for (const char* x : {"docker", "br-", "veth", "virbr", "vmnet", "vboxnet", "vEthernet", "VirtualBox", "VMware"}) inside = inside || n.startsWith(x);
        if (inside) continue;
        for (auto& e : i.addressEntries()) if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLinkLocal() && l.size() < 6) l << e.ip().toString();
    }
    if (const QString n = QHostInfo::localHostName(); !n.isEmpty() && n != "localhost") l << n << (n.contains('.') ? QString() : n + ".local");  // for when the address changes
    l.removeAll(QString());
    l.removeDuplicates();
    if (l.isEmpty()) l << "127.0.0.1";
    return l;
}

// ---- the connection ----

struct SecureLink::Streams {
    crypto_secretstream_xchacha20poly1305_state out, in;
    bool reads = false;
    ~Streams() { sodium_memzero(this, sizeof *this); }
};

SecureLink::SecureLink(QWebSocket* socket, KeyFor keyFor, QObject* parent) : QObject(parent), host_(true), s_(socket), keyFor_(std::move(keyFor)), streams_(std::make_unique<Streams>()) {
    s_->setParent(this);
    watch();
}
SecureLink::SecureLink(const QUrl& to, const QByteArray& id, const QByteArray& secret, QObject* parent) : QObject(parent), host_(false), s_(new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this)), id_(id), secret_(secret), streams_(std::make_unique<Streams>()) {
    s_->setProxy(QNetworkProxy::NoProxy);  // it is on this network
    watch();
    connect(s_, &QWebSocket::connected, this, [this] {
        pk_.resize(crypto_box_PUBLICKEYBYTES); sk_.resize(crypto_box_SECRETKEYBYTES);
        crypto_box_keypair(u8(pk_), u8(sk_));
        s_->sendBinaryMessage(kHello + char(kVersion) + id_ + pk_);
    });
    s_->open(to);
}
SecureLink::~SecureLink() {
    s_->disconnect(this);
    for (auto* k : {&secret_, &sk_, &tx_, &rx_}) if (!k->isEmpty()) sodium_memzero(k->data(), size_t(k->size()));
}
void SecureLink::watch() {
    sodium();
    setLimit(4096);  // until it is clear who it is
    heard_.start();
    since_.start();
    connect(s_, &QWebSocket::binaryMessageReceived, this, &SecureLink::binary);
    connect(s_, &QWebSocket::textMessageReceived, this, [this] { fail(1003); });
    connect(s_, &QWebSocket::binaryFrameReceived, this, [this] { heard_.restart(); });
    connect(s_, &QWebSocket::pong, this, [this] { heard_.restart(); });
    connect(s_, &QWebSocket::bytesWritten, this, [this] { if (s_->bytesToWrite() > 1 << 20) heard_.restart(); });  // a large workbook that is still going out
    connect(s_, &QWebSocket::disconnected, this, [this] { if (state_ == Closed) return; state_ = Closed; beat_.stop(); emit closed(int(s_->closeCode())); });
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto wrong = &QWebSocket::errorOccurred;
#else
    const auto wrong = qOverload<QAbstractSocket::SocketError>(&QWebSocket::error);
#endif
    connect(s_, wrong, this, [this] { if (state_ == Closed || s_->state() == QAbstractSocket::ConnectedState || s_->state() == QAbstractSocket::ClosingState) return; state_ = Closed; beat_.stop(); emit closed(0); });
    beat_.setInterval(kBeat);
    connect(&beat_, &QTimer::timeout, this, [this] {
        if (state_ == Open && heard_.elapsed() < kSilence) { s_->ping(); return; }
        if (state_ != Open && since_.elapsed() < kGreeting) return;
        fail(0);
    });
    beat_.start();
}
void SecureLink::setLimit(size_t n) {
    s_->setMaxAllowedIncomingMessageSize(n);
    s_->setMaxAllowedIncomingFrameSize(std::min<quint64>(n, QWebSocket::maxIncomingFrameSize()));
}
qint64 SecureLink::waiting() const { return s_->bytesToWrite(); }
void SecureLink::fail(int code) {
    if (state_ == Closed) return;
    state_ = Closed;
    beat_.stop();
    if (code) s_->close(QWebSocketProtocol::CloseCode(code)); else s_->abort();
    emit closed(code);
}
void SecureLink::finish(int code, bool theyClose) {
    if (state_ == Closed) { deleteLater(); return; }
    state_ = Closed;
    beat_.stop();
    disconnect(s_, nullptr, this, nullptr);
    connect(s_, &QWebSocket::disconnected, this, &QObject::deleteLater);
    QTimer::singleShot(5000, this, &QObject::deleteLater);
    // Closing while something of theirs is unread resets the connection, and Windows then drops what they hadn't read yet
    if (theyClose) QTimer::singleShot(2000, s_, [s = s_, code] { s->close(QWebSocketProtocol::CloseCode(code)); });
    else s_->close(QWebSocketProtocol::CloseCode(code));
}
bool SecureLink::keys(const QByteArray& theirs) {
    QByteArray dh(crypto_scalarmult_BYTES, 0), both(64, 0);
    if (theirs.size() != int(crypto_box_PUBLICKEYBYTES) || secret_.size() != kSecretBytes || crypto_scalarmult(u8(dh), u8(sk_), u8(theirs)) != 0) return false;
    const QByteArray in = kHello + char(kVersion) + id_ + (host_ ? theirs + pk_ : pk_ + theirs) + dh;
    crypto_generichash(u8(both), 64, u8(in), size_t(in.size()), u8(secret_), size_t(secret_.size()));
    rx_ = both.left(32); tx_ = both.right(32);
    if (!host_) std::swap(rx_, tx_);
    sodium_memzero(dh.data(), size_t(dh.size()));
    sodium_memzero(both.data(), size_t(both.size()));
    sodium_memzero(sk_.data(), size_t(sk_.size()));
    return true;
}
QByteArray SecureLink::seal(const char* data, size_t n) {
    QByteArray o(qsizetype(n + crypto_secretstream_xchacha20poly1305_ABYTES), Qt::Uninitialized);
    crypto_secretstream_xchacha20poly1305_push(&streams_->out, u8(o), nullptr, reinterpret_cast<const unsigned char*>(data), n, nullptr, 0, 0);
    return o;
}
bool SecureLink::unseal(const QByteArray& m, QByteArray& out) {
    if (!streams_->reads || m.size() < qsizetype(crypto_secretstream_xchacha20poly1305_ABYTES)) return false;
    out.resize(m.size() - qsizetype(crypto_secretstream_xchacha20poly1305_ABYTES));
    unsigned char tag = 0;
    return crypto_secretstream_xchacha20poly1305_pull(&streams_->in, u8(out), nullptr, &tag, u8(m), size_t(m.size()), nullptr, 0) == 0;
}
void SecureLink::binary(const QByteArray& m) {
    constexpr int header = crypto_secretstream_xchacha20poly1305_HEADERBYTES, pk = crypto_box_PUBLICKEYBYTES;
    heard_.restart();
    QByteArray text;
    auto begin = [&](const QByteArray& h) { streams_->reads = crypto_secretstream_xchacha20poly1305_init_pull(&streams_->in, u8(h), u8(rx_)) == 0; };
    auto greet = [&] { QByteArray h(header, 0); crypto_secretstream_xchacha20poly1305_init_push(&streams_->out, u8(h), u8(tx_)); return h + seal(kHello.constData(), size_t(kHello.size())); };
    if (host_ && state_ == Greeting) {
        if (!m.startsWith(kHello)) { fail(1002); return; }
        if (m.size() != kHello.size() + 1 + kIdBytes + pk || m[kHello.size()] != char(kVersion)) { fail(kOtherVersion); return; }
        id_ = m.mid(kHello.size() + 1, kIdBytes);
        secret_ = keyFor_(id_);
        if (secret_.isEmpty()) { fail(kUnknown); return; }
        pk_.resize(pk); sk_.resize(crypto_box_SECRETKEYBYTES);
        crypto_box_keypair(u8(pk_), u8(sk_));
        if (!keys(m.right(pk))) { fail(1002); return; }
        state_ = Proving;
        s_->sendBinaryMessage(pk_ + greet());
        return;
    }
    if (host_ && state_ == Proving) {
        begin(m.left(header));
        if (m.size() <= header || !unseal(m.mid(header), text) || text != kHello) { fail(1002); return; }
        state_ = Open;
        setLimit(cells::kMaxChangeBytes + (1 << 20));
        emit opened();
        return;
    }
    if (!host_ && state_ == Greeting) {
        if (m.size() <= pk + header || !keys(m.left(pk))) { fail(1002); return; }
        begin(m.mid(pk, header));
        if (!unseal(m.mid(pk + header), text) || text != kHello) { fail(1002); return; }
        tx_.detach();
        state_ = Proved;
        since_.restart();
        emit proved();
        return;
    }
    if (state_ != Open || !unseal(m, text)) { fail(1002); return; }
    emit message(text);
}
void SecureLink::start() {
    if (state_ != Proved) return;
    QByteArray h(crypto_secretstream_xchacha20poly1305_HEADERBYTES, 0);
    crypto_secretstream_xchacha20poly1305_init_push(&streams_->out, u8(h), u8(tx_));
    setLimit(cells::kMaxWorkbookBytes + (1 << 20));
    state_ = Open;
    s_->sendBinaryMessage(h + seal(kHello.constData(), size_t(kHello.size())));
    emit opened();
}
void SecureLink::send(const std::string& m) { if (state_ == Open) s_->sendBinaryMessage(seal(m.data(), m.size())); }

// ---- what comes in ----

void ShareSession::later(std::function<void()> fn, bool changes) {
    queue_.emplace_back(std::move(fn), changes);
    if (!waiting_) { waiting_ = true; QTimer::singleShot(0, this, &ShareSession::drain); }
}
void ShareSession::drain() {
    waiting_ = false;
    if (draining_ || queue_.empty()) return;
    draining_ = true;
    QElapsedTimer t;
    t.start();
    bool ready = false, held = false;
    while (!queue_.empty() && t.elapsed() < 150) {
        if (queue_.front().second && !ready) {
            if (hold && hold()) { held = true; break; }
            ready = true;
            if (before) before();
        }
        const auto fn = std::move(queue_.front().first);
        queue_.pop_front();
        fn();
    }
    draining_ = false;
    if (!queue_.empty()) { waiting_ = true; QTimer::singleShot(held ? 80 : 0, this, &ShareSession::drain); }
    if (std::exchange(changed_, false)) { const bool f = std::exchange(functions_, false); if (after) after(f); }
}

// ---- where it is kept ----

static QString storeFile(const QString& workbook) {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/sharing";
#ifdef Q_OS_WIN
    const QByteArray key = workbook.toLower().toUtf8();
#else
    const QByteArray key = workbook.toUtf8();
#endif
    return d + "/" + QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(32) + ".json";
}
QJsonObject ShareStore::read(const QString& workbook) {
    QFile f(storeFile(workbook));
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
}
bool ShareStore::write(const QString& workbook, const QJsonObject& o) {
    const QString to = storeFile(workbook);
    const auto mine = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QDir().mkpath(QFileInfo(to).path());
    QFile::setPermissions(QFileInfo(to).path(), mine | QFileDevice::ExeOwner);
    QSaveFile f(to);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.setPermissions(mine);
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    return f.commit();
}
QList<int> ShareStore::ports() {
    QList<int> l;
    const QDir d(QFileInfo(storeFile({})).path());
    for (const QString& n : d.entryList({"*.json"}, QDir::Files)) {
        QFile f(d.filePath(n));
        if (!f.open(QIODevice::ReadOnly)) continue;
        if (const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object(); o["role"].toString() == "host") l << o["port"].toInt();
    }
    return l;
}
void ShareStore::forget(const QString& workbook) { QFile::remove(storeFile(workbook)); }
void ShareStore::move(const QString& from, const QString& to) { const QJsonObject o = read(from); if (!o.isEmpty() && write(to, o)) forget(from); }

static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }
static QByteArray unb64(const QJsonValue& v) { return QByteArray::fromBase64(v.toString().toLatin1()); }

// Lets the network work for a moment without letting the person do anything
static bool waitFor(int ms, const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents | QEventLoop::WaitForMoreEvents, 20);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return true;
}

// ---- the computer that shares ----

static constexpr quint16 kPort = 47821;  // the first one it tries, so that a firewall can be told

ShareServer::ShareServer(cells::Workbook& wb, const QString& path, const QString& me, QObject* parent) : ShareSession(parent), host_(wb), path_(path), server_(new QWebSocketServer("Cells", QWebSocketServer::NonSecureMode, this)) {
    sodium();
    server_->setProxy(QNetworkProxy::NoProxy);
    setName(me);
    host_.send = [this](int p, const std::string& m) { if (const auto i = links_.find(p); i != links_.end()) i->second->send(std::string(1, '\0') + m); };
    host_.drop = [this](int p, const std::string& why) {
        const auto i = links_.find(p);
        if (i == links_.end()) return;
        i->second->send(std::string(1, '\0') + Pack().byte('X').str(why).out);
        letGo(i->second);
        links_.erase(i);
        QMetaObject::invokeMethod(this, [this, p] { gone(p); }, Qt::QueuedConnection);  // it may be in the middle of a message from them
    };
    host_.changed = [this](bool f) { changed_ = true; functions_ = functions_ || f; };
    host_.people = [this] {
        bool named = false;
        for (auto& p : host_.everyone()) for (auto& m : members_) if (m.person == p.id) {
            const QString n = qs(p.name);
            m.color = p.color;
            if (m.name != n) { const bool first = m.name.isEmpty(); m.name = n; named = true; if (first) emit said(tr("%1 joined").arg(n.isEmpty() ? tr("Somebody") : n)); }
        }
        if (named) save();
        emit people();
    };
    connect(server_, &QWebSocketServer::originAuthenticationRequired, this, [](QWebSocketCorsAuthenticator* a) { a->setAllowed(a->origin().isEmpty()); });  // not from a web page
    connect(server_, &QWebSocketServer::newConnection, this, [this] {
        while (QWebSocket* s = server_->nextPendingConnection()) {
            if (greeting_ >= 32) { s->abort(); s->deleteLater(); continue; }
            ++greeting_;
            auto* l = new SecureLink(s, [this](const QByteArray& id) {
                for (auto& k : invites_) if (k.id == id) return k.secret;
                for (auto& m : members_) if (m.id == id) return m.secret;
                return QByteArray();
            }, this);
            connect(l, &SecureLink::opened, this, [this, l] { --greeting_; arrived(l); });
            connect(l, &SecureLink::closed, this, [this, l] { --greeting_; QTimer::singleShot(2000, l, &QObject::deleteLater); });  // when it has said why
        }
    });
    tick_.setInterval(20000);
    connect(&tick_, &QTimer::timeout, this, [this] { host_.tick(); });
    const QJsonObject o = ShareStore::read(path_);
    if (o["role"].toString() != "host") return;
    wanted_ = quint16(o["port"].toInt());
    for (const auto& v : o["invites"].toArray()) { const QJsonObject k = v.toObject(); invites_.push_back({unb64(k["id"]), unb64(k["secret"]), k["edits"].toBool()}); }
    for (const auto& v : o["people"].toArray()) { const QJsonObject k = v.toObject(); members_.push_back({unb64(k["id"]), unb64(k["secret"]), unb64(k["invite"]), k["name"].toString(), k["edits"].toBool()}); }
    std::erase_if(invites_, [](auto& k) { return k.id.size() != kIdBytes || k.secret.size() != kSecretBytes; });
    std::erase_if(members_, [](auto& k) { return k.id.size() != kIdBytes || k.secret.size() != kSecretBytes; });
}
ShareServer::~ShareServer() {
    server_->disconnect(this);
    server_->close();
    for (auto& [p, l] : links_) { l->disconnect(this); l->setParent(qApp); l->finish(); }  // they go on trying to come back
    host_.people = nullptr;
}
void ShareServer::letGo(SecureLink* l) {
    l->disconnect(this);
    l->setParent(qApp);  // sharing may end before they have read it
    l->finish(1000, true);
    std::erase_if(leaving_, [](auto& x) { return !x; });
    leaving_.push_back(l);
}
bool ShareServer::start(QString* why) {
    if (server_->isListening()) return true;
    auto listen = [this](quint16 at) { return server_->listen(QHostAddress::Any, at) || server_->listen(QHostAddress::AnyIPv4, at); };  // the second where IPv6 is off
    bool ok = wanted_ && listen(wanted_);
    const auto taken = ShareStore::ports();  // the guests of another workbook come back to those
    for (int k = 0; !ok && k < 40; ++k) ok = !taken.contains(kPort + k) && listen(quint16(kPort + k));
    if (!ok) ok = listen(0);
    if (!ok) { if (why) *why = server_->errorString(); return false; }
    tick_.start();
    save();
    return true;
}
quint16 ShareServer::port() const { return server_->serverPort(); }
void ShareServer::save() {
    if (stopped_) return;
    QJsonArray i, m;
    for (auto& k : invites_) i.append(QJsonObject{{"id", b64(k.id)}, {"secret", b64(k.secret)}, {"edits", k.edits}});
    for (auto& k : members_) m.append(QJsonObject{{"id", b64(k.id)}, {"secret", b64(k.secret)}, {"invite", b64(k.invite)}, {"name", k.name}, {"edits", k.edits}});
    if (!ShareStore::write(path_, {{"role", "host"}, {"port", int(server_->isListening() ? port() : wanted_)}, {"invites", i}, {"people", m}})) emit said(tr("The list of people couldn't be saved, so this workbook won't be shared after Cells closes"));
}
void ShareServer::moved(const QString& path) { if (path == path_) return; ShareStore::forget(path_); path_ = path; save(); }
ShareServer::Key* ShareServer::inviteOf(bool edits) { for (auto& k : invites_) if (k.edits == edits) return &k; return nullptr; }
Invite ShareServer::invite(bool edits) {
    if (!inviteOf(edits)) { invites_.push_back({random(kIdBytes), random(kSecretBytes), edits}); save(); }
    const Key* k = inviteOf(edits);
    return {myAddresses(), port(), k->id, k->secret};
}
void ShareServer::renew(bool edits) {
    std::erase_if(invites_, [&](auto& k) { return k.edits == edits; });
    invite(edits);
}
void ShareServer::arrived(SecureLink* l) {
    Member* m = nullptr;
    for (auto& x : members_) if (x.id == l->id()) m = &x;
    if (!m) {
        // From here on they use a key of their own, so that one person can be removed
        const Key* k = nullptr;
        for (auto& x : invites_) if (x.id == l->id()) k = &x;
        if (!k) { l->disconnect(this); l->finish(SecureLink::kUnknown); return; }
        members_.push_back({random(kIdBytes), random(kSecretBytes), k->id, {}, k->edits});
        m = &members_.back();
        save();
    }
    if (m->person) {  // the same one again: the old connection is dead
        const int old = m->person;
        if (const auto i = links_.find(old); i != links_.end()) { i->second->disconnect(this); i->second->finish(); links_.erase(i); }
        m->person = 0;
        later([this, old] { host_.leave(old); });
    }
    const int p = m->person = ++next_;
    links_[p] = l;
    l->disconnect(this);
    connect(l, &SecureLink::closed, this, [this, p, l] { links_.erase(p); l->deleteLater(); gone(p); });
    connect(l, &SecureLink::message, this, [this, p](const QByteArray& b) {
        if (b.isEmpty()) return;
        if (b[0] == 1) { later([this, p] { for (auto& x : members_) if (x.person == p) { const QByteArray id = x.id; if (const auto i = links_.find(p); i != links_.end()) { i->second->disconnect(this); i->second->finish(); links_.erase(i); } host_.leave(p); std::erase_if(members_, [&](auto& y) { return y.id == id; }); save(); emit people(); return; } }); return; }  // they left for good
        const char kind = b.size() > 1 ? b[1] : 0;
        later([this, p, m = b.mid(1).toStdString()] { host_.receive(p, m); }, kind == 'C' || kind == 'V');
    });
    l->send(Pack().byte(1).str(m->id.toStdString()).str(m->secret.toStdString()).str(ss(QFileInfo(path_).completeBaseName())).byte(m->edits).out);
    later([this, p, edits = m->edits] { host_.join(p, edits); });
}
void ShareServer::gone(int p) {
    later([this, p] {
        host_.leave(p);
        for (auto& m : members_) if (m.person == p) { m.person = 0; m.color = 0; }
        emit people();
    });
}
void ShareServer::remove(const QByteArray& id) {
    const auto i = std::find_if(members_.begin(), members_.end(), [&](auto& m) { return m.id == id; });
    if (i == members_.end()) return;
    const Member m = *i;
    members_.erase(i);
    if (m.person) host_.drop(m.person, ss(tr("You no longer have access to this workbook.")));
    const Key* k = inviteOf(m.edits);
    if (k && k->id == m.invite) renew(m.edits);  // or they could use it again
    save();
    emit people();
}
void ShareServer::stop() {
    for (auto l = links_; auto& [p, x] : l) { (void)x; host_.drop(p, ss(tr("This workbook is no longer shared."))); }
    server_->close();
    tick_.stop();
    invites_.clear();
    members_.clear();
    stopped_ = true;
    ShareStore::forget(path_);
}
bool ShareServer::settle(int ms) { return waitFor(ms, [this] { return std::all_of(links_.begin(), links_.end(), [](auto& l) { return !l.second->waiting(); }) && std::none_of(leaving_.begin(), leaving_.end(), [](auto& l) { return bool(l); }); }); }

// ---- somebody who joined ----

ShareClient::ShareClient(const Invite& i, const QString& me, QObject* parent) : ShareSession(parent), key_(i) { init(me); }
ShareClient::ShareClient(const QJsonObject& o, const QString& me, QObject* parent) : ShareSession(parent) {
    for (const auto& h : o["hosts"].toArray()) key_.hosts << h.toString();
    key_.port = quint16(o["port"].toInt());
    key_.id = unb64(o["id"]);
    key_.secret = unb64(o["secret"]);
    hostName_ = o["host"].toString();
    book_ = o["name"].toString();
    may_ = o["edits"].toBool(true);
    init(me);
}
void ShareClient::init(const QString& me) {
    setName(me);
    state_ = Away;
    guest_.send = [this](const std::string& m) { if (link_) link_->send(std::string(1, '\0') + m); };
    guest_.open = [this](const std::string& file) { const auto fn = open; return fn ? fn(QByteArray::fromRawData(file.data(), qsizetype(file.size()))) : nullptr; };  // a copy, because the window that takes over puts another in its place
    guest_.changed = [this](bool f) { changed_ = true; functions_ = functions_ || f; };
    guest_.people = [this] {
        if (const auto all = guest_.everyone(); !all.empty() && guest_.ready()) if (const QString n = qs(all.front().name); n != hostName_) { hostName_ = n; save(); }
        emit people();
    };
    guest_.problem = [this](const std::string& m, bool over) {
        const QString t = qs(m);
        QMetaObject::invokeMethod(this, [this, t, over] {
            if (link_) { link_->disconnect(this); link_->finish(); link_ = nullptr; }
            retry_.stop();
            guest_.disconnected();
            if (over) { enter(Over, t); return; }
            emit said(t);
            start();
        }, Qt::QueuedConnection);
    };
    guest_.lost = [this](int n) {
        const QString t = n == 1 ? tr("Somebody deleted the row or column you typed in, so that cell wasn't saved") : tr("Somebody deleted rows or columns you changed, so %1 cells weren't saved").arg(n);
        QMetaObject::invokeMethod(this, [this, t] { emit said(t); }, Qt::QueuedConnection);
    };
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &ShareClient::start);
    limit_.setSingleShot(true);
    limit_.setInterval(8000);
    look_.setInterval(1000);
    connect(&look_, &QTimer::timeout, this, [this] {
        const int was = slow_;
        slow_ = state_ == Live && guest_.edits() && guest_.waiting() ? slow_ + 1 : 0;
        if ((was >= 3) != (slow_ >= 3)) emit people();
    });
    look_.start();
    connect(&limit_, &QTimer::timeout, this, [this] { if (!link_) lost(0); });
}
ShareClient::~ShareClient() {
    for (auto& l : trying_) if (l) l->disconnect(this);
    if (link_) { link_->disconnect(this); link_->setParent(qApp); link_->finish(); }
    guest_.people = nullptr;
}
QString ShareClient::hostName() const { return hostName_.isEmpty() ? tr("the computer that shares it") : hostName_; }
void ShareClient::enter(State s, const QString& why) { state_ = s; why_ = why; emit people(); }
void ShareClient::save() {
    if (path_.isEmpty()) return;
    ShareStore::write(path_, {{"role", "guest"}, {"hosts", QJsonArray::fromStringList(key_.hosts)}, {"port", key_.port}, {"id", b64(key_.id)}, {"secret", b64(key_.secret)}, {"host", hostName_}, {"name", book_}, {"edits", may_}});
}
void ShareClient::again() { tries_ = 0; if (state_ != Live && state_ != Connecting) start(); }
void ShareClient::start() {
    retry_.stop();
    if (link_) return;
    enter(Connecting, why_);
    for (auto& l : trying_) if (l) { l->disconnect(this); l->deleteLater(); }
    trying_.clear();
    // All addresses at once. The first computer that proves it knows the secret is the right one
    for (const QString& h : key_.hosts) {
        QUrl u;
        u.setScheme("ws");
        u.setHost(h);
        u.setPort(key_.port);
        auto* l = new SecureLink(u, key_.id, key_.secret, this);
        trying_.push_back(l);
        connect(l, &SecureLink::proved, this, [this, l] {
            if (link_) return;
            link_ = l;
            limit_.stop();
            for (auto& x : trying_) if (x && x != l) { x->disconnect(this); x->deleteLater(); }
            trying_.clear();
            tries_ = 0;
            l->disconnect(this);
            connect(l, &SecureLink::closed, this, [this, l](int code) {
                later([this, l = QPointer<SecureLink>(l), code] { if (!l || l != link_) return; l->deleteLater(); link_ = nullptr; lost(code); });  // after what it said last
            });
            connect(l, &SecureLink::message, this, [this, l](const QByteArray& b) {
                if (b.isEmpty()) return;
                if (b[0] == 1) {
                    const std::string s = b.toStdString();
                    Unpack k(s, 1);
                    const std::string id = k.str(), secret = k.str(), book = k.str();
                    const bool edits = k.byte();
                    if (!k.done() || id.size() != kIdBytes || secret.size() != kSecretBytes) return;
                    key_.id = bytes(id); key_.secret = bytes(secret); book_ = qs(book); may_ = edits;
                    save();
                    return;
                }
                // A message that waited until after the connection broke says nothing any more
                later([this, at = QPointer<SecureLink>(l), m = b.mid(1).toStdString()] { if (!at || at != link_) return; guest_.receive(m); if (guest_.ready() && state_ != Live) enter(Live); }, b.size() > 1 && (b[1] == 'W' || b[1] == 'C' || b[1] == 'V'));
            });
            l->start();
            guest_.connected();
        });
        connect(l, &SecureLink::closed, this, [this, l](int code) {
            l->deleteLater();
            std::erase_if(trying_, [&](auto& x) { return !x || x == l; });
            if (code == SecureLink::kUnknown || code == SecureLink::kOtherVersion) code_ = code;
            if (trying_.empty() && !link_) lost(0);
        });
    }
    limit_.start();
}
void ShareClient::lost(int) {
    limit_.stop();
    for (auto& l : trying_) if (l) { l->disconnect(this); l->deleteLater(); }
    trying_.clear();
    const bool was = state_ == Live;
    guest_.disconnected();
    const int code = std::exchange(code_, 0);
    if (code == SecureLink::kUnknown) { enter(Over, tr("This invite doesn't work any more. Ask %1 for a new one.").arg(hostName_.isEmpty() ? tr("the person who sent it") : hostName_)); return; }
    if (code == SecureLink::kOtherVersion) { enter(Over, tr("This computer and the one that shares the workbook have different versions of Cells. Update both.")); return; }
    enter(Away, tr("The computer that shares this workbook can't be reached."));
    retry_.start(was ? 300 : std::min(15000, 1000 << std::min(tries_++, 4)));
}
void ShareClient::leave() {
    retry_.stop();
    limit_.stop();
    if (link_) { link_->send(std::string(1, '\1')); link_->disconnect(this); link_->setParent(qApp); link_->finish(1000, true); link_ = nullptr; }
    for (auto& l : trying_) if (l) { l->disconnect(this); l->deleteLater(); }
    trying_.clear();
    guest_.disconnected();
    if (!path_.isEmpty()) ShareStore::forget(path_);
    path_.clear();
    enter(Over, tr("You left this shared workbook."));
}
bool ShareClient::settle(int ms) {
    // Changes that the host hasn't taken only count as lost if it was there to take them
    if (!guest_.waiting()) return true;
    return state_ == Live && waitFor(ms, [this] { return !guest_.waiting() || state_ != Live; }) && !guest_.waiting();
}
QString ShareClient::status() const {
    switch (state_) {
        case Connecting: case Away: return tr("Read only until %1 is back").arg(hostName());
        case Over: return tr("No longer shared");
        case Live: return !guest_.edits() ? tr("View only") : slow_ >= 3 ? tr("Waiting for %1").arg(hostName()) : QString();
    }
    return {};
}

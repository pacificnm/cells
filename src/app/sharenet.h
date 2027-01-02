// Sharing a workbook over the network: invites, the encrypted connection, and the two ends of it. What is sent, and how
// copies stay the same, is in core/sharing.h.
#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "sharing.h"

class QUrl;
class QWebSocket;
class QWebSocketServer;

// What somebody needs to join: where the computer is, and a secret that proves they were asked.
struct Invite {
    QStringList hosts;  // addresses, and the computer's name
    quint16 port = 0;
    QByteArray id, secret;
    QString text() const;
    static bool read(const QString& text, Invite& out);
};

// One connection. Both ends have to know the same secret, and make new keys from it each time. Nobody else can read or
// change what goes over it, also not with the secret afterwards.
class SecureLink : public QObject {
    Q_OBJECT
public:
    static constexpr int kUnknown = 4001, kOtherVersion = 4002;  // why the host ended it
    using KeyFor = std::function<QByteArray(const QByteArray& id)>;  // the secret, or nothing
    SecureLink(QWebSocket* socket, KeyFor keyFor, QObject* parent);                       // the host's end
    SecureLink(const QUrl& to, const QByteArray& id, const QByteArray& secret, QObject* parent);  // the other
    ~SecureLink() override;
    void start();  // the other end, after proved()
    void send(const std::string& message);
    void finish(int code = 1000, bool theyClose = false);  // theyClose: they will after the last message, which could get lost if this end did
    bool isOpen() const { return state_ == Open; }
    const QByteArray& id() const { return id_; }
    qint64 waiting() const;  // bytes that haven't left yet
    void setLimit(size_t bytes);  // the longest message that may come

signals:
    void proved();  // the computer at the other end is the right one
    void opened();
    void message(const QByteArray& m);
    void closed(int code);

private:
    enum State { Greeting, Proving, Proved, Open, Closed };
    void watch();
    void binary(const QByteArray& m);
    bool keys(const QByteArray& theirs);
    QByteArray seal(const char* data, size_t n);
    bool unseal(const QByteArray& m, QByteArray& out);
    void fail(int code);
    bool host_;
    State state_ = Greeting;
    QWebSocket* s_;
    KeyFor keyFor_;
    QByteArray id_, secret_, pk_, sk_, tx_, rx_;
    struct Streams;
    std::unique_ptr<Streams> streams_;
    QTimer beat_;
    QElapsedTimer heard_, since_;
};

// A workbook that is shared, seen from the window it is open in.
class ShareSession : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // What comes in waits while this says so, such as while a window asks the person something about a row
    std::function<bool()> hold;
    std::function<void()> before;                // something may change
    std::function<void(bool functions)> after;   // it did
    virtual std::vector<cells::Person> others() const = 0;
    virtual void setPlace(int sheet, int row, int col) = 0;
    virtual void sendView(int sheet) = 0;
    virtual bool edits() const = 0;  // whether this person can change things now
    virtual bool settle(int ms) = 0;  // waits until everything made here has gone; false if it didn't
    virtual QString status() const = 0;  // a few words: that it is shared, or what is out of the ordinary

signals:
    void people();            // who is there, where they are, or what status() says
    void said(const QString& t);

protected:
    void later(std::function<void()> fn, bool changes = false);  // changes: it may change the workbook
    void drain();
    bool changed_ = false, functions_ = false;

private:
    std::deque<std::pair<std::function<void()>, bool>> queue_;
    bool waiting_ = false, draining_ = false;
};

// Kept apart from the workbook, so that a copy of the file doesn't hold the way in.
namespace ShareStore {
QJsonObject read(const QString& workbook);
bool write(const QString& workbook, const QJsonObject& o);
QList<int> ports();  // of all workbooks shared from here, open or not
void forget(const QString& workbook);
void move(const QString& from, const QString& to);
}

class ShareServer : public ShareSession {
    Q_OBJECT
public:
    struct Member { QByteArray id, secret, invite; QString name; bool edits = true; int person = 0, color = 0; };  // person: 0 while away
    ShareServer(cells::Workbook& wb, const QString& path, const QString& me, QObject* parent = nullptr);
    ~ShareServer() override;
    bool start(QString* why);
    void stop();  // for good: invites stop working, and everybody is told
    Invite invite(bool edits);  // makes one the first time
    void renew(bool edits);     // the old one lets nobody in any more
    const std::vector<Member>& members() const { return members_; }
    void remove(const QByteArray& member);
    void moved(const QString& path);
    void setName(const QString& me) { host_.setMyself(me.toStdString()); }
    quint16 port() const;
    std::vector<cells::Person> others() const override { return host_.everyone(); }
    void setPlace(int sheet, int row, int col) override { host_.setPlace(sheet, row, col); }
    void sendView(int sheet) override { host_.sendView(sheet); }
    bool edits() const override { return true; }
    bool settle(int ms) override;
    QString status() const override { return tr("Shared"); }

private:
    struct Key { QByteArray id, secret; bool edits = true; };
    void arrived(SecureLink* l);
    void gone(int person);
    void letGo(SecureLink* l);
    void save();
    Key* inviteOf(bool edits);
    cells::ShareHost host_;
    QString path_;
    QWebSocketServer* server_;
    quint16 wanted_ = 0;
    std::vector<Key> invites_;
    std::vector<Member> members_;
    std::map<int, SecureLink*> links_;
    std::vector<QPointer<SecureLink>> leaving_;  // being told why it ends
    int next_ = 0, greeting_ = 0;
    bool stopped_ = false;
    QTimer tick_;
};

class ShareClient : public ShareSession {
    Q_OBJECT
public:
    enum State { Connecting, Live, Away, Over };
    ShareClient(const Invite& i, const QString& me, QObject* parent = nullptr);
    ShareClient(const QJsonObject& record, const QString& me, QObject* parent = nullptr);
    ~ShareClient() override;
    std::function<cells::Workbook*(const QByteArray& file)> open;  // the whole workbook came; see ShareGuest
    void start();
    void again();  // tries now
    void leave();  // for good
    void setPath(const QString& p) { path_ = p; save(); }  // where the copy is
    void setName(const QString& me) { guest_.setMyself(me.toStdString()); }
    State state() const { return state_; }
    QString bookName() const { return book_; }
    QString hostName() const;
    QString problem() const { return why_; }
    bool canEdit() const { return may_; }
    std::vector<cells::Person> others() const override { return state_ == Live ? guest_.everyone() : std::vector<cells::Person>(); }
    void setPlace(int sheet, int row, int col) override { guest_.setPlace(sheet, row, col); }
    void sendView(int sheet) override { guest_.sendView(sheet); }
    bool edits() const override { return state_ == Live && guest_.edits(); }
    bool settle(int ms) override;
    QString status() const override;

private:
    void init(const QString& me);
    void lost(int code);
    void enter(State s, const QString& why = {});
    void save();
    cells::ShareGuest guest_;
    Invite key_;
    QString path_, book_, hostName_, why_;
    State state_ = Connecting;
    bool may_ = true;
    std::vector<QPointer<SecureLink>> trying_;
    QPointer<SecureLink> link_;
    QTimer retry_, limit_, look_;
    int slow_ = 0;  // seconds that the host has owed an answer
    int tries_ = 0, code_ = 0;  // code_: why the host refused
};

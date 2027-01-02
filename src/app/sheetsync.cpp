#include "sheetsync.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QThread>
#include <QTimer>

#include "theme.h"
#include "xlsx.h"

using namespace cells;

QString SourceFile::name() const { return QFileInfo(path).fileName(); }
static QString stampOf(const QFileInfo& f) { return QString("%1|%2|%3").arg(f.fileName()).arg(f.lastModified().toMSecsSinceEpoch()).arg(f.size()); }
SourceFile SourceFile::find(const Sync& s) {
    SourceFile o;
    const QString place = qs(s.path);
    if (s.pattern.empty()) {
        QFileInfo f(place);
        if (!f.isFile()) { o.path = place; o.problem = QObject::tr("The file isn't there."); return o; }
        o.path = place;
        o.stamp = stampOf(f);
        return o;
    }
    const QDir dir(place);
    if (!dir.exists()) { o.problem = QObject::tr("The folder isn't there."); return o; }
    QFileInfo best;
    for (const QFileInfo& f : dir.entryInfoList(QDir::Files)) {
        const std::string n = ss(f.fileName());
        if (n.rfind("~$", 0) == 0 || !isExcelFile(n) || !matchesPattern(n, s.pattern)) continue;  // ~$: Excel has it open
        if (best.filePath().isEmpty() || f.lastModified() > best.lastModified() || (f.lastModified() == best.lastModified() && f.fileName() > best.fileName())) best = f;
    }
    if (best.filePath().isEmpty()) { o.problem = QObject::tr("No Excel file in the folder has a name like %1.").arg(qs(s.pattern)); return o; }
    o.path = best.filePath();
    o.stamp = stampOf(best);
    return o;
}
QString syncPlace(const Sync& s) { return QDir::toNativeSeparators(qs(s.path) + (s.pattern.empty() ? QString() : "/" + qs(s.pattern))); }

static QString placeMark(const Sync& s) { return QCryptographicHash::hash(QByteArray::fromStdString(s.place()), QCryptographicHash::Sha256).toHex(); }
bool SheetSync::allowed(const Sync& s) { return QSettings().value("syncFiles").toStringList().contains(placeMark(s)); }
void SheetSync::allow(const Sync& s) {
    QSettings q;
    QStringList l = q.value("syncFiles").toStringList();
    l.removeAll(placeMark(s));
    l.prepend(placeMark(s));
    q.setValue("syncFiles", l.mid(0, 500));
}

SheetSync::SheetSync(QObject* parent) : QObject(parent), timer_(new QTimer(this)), again_(new QTimer(this)) {
    connect(timer_, &QTimer::timeout, this, [this] { check(); });
    again_->setSingleShot(true);
    again_->setInterval(400);
    connect(again_, &QTimer::timeout, this, &SheetSync::deliver);
}
SheetSync::~SheetSync() { setWorkbook(nullptr); }
void SheetSync::setWorkbook(Workbook* wb) {
    if (thread_) {  // a folder on a network that is gone can take minutes, so nobody waits for it
        *stop_ = true;
        thread_->disconnect(this);
        connect(thread_, &QThread::finished, thread_, &QObject::deleteLater);
        if (thread_->wait(300)) { thread_->disconnect(); delete thread_; }
        thread_ = nullptr;
    }
    timer_->stop();
    again_->stop();
    found_.reset();
    seen_.clear(); failed_.clear(); states_.clear(); wanted_.clear();
    wb_ = wb;
    if (!wb_) return;
    timer_->start(every);
    QTimer::singleShot(0, this, [this] { check(); });
}
void SheetSync::check(int sheet) {
    if (!wb_ || (off && off())) return;
    if (sheet) { wanted_.push_back(sheet); states_[sheet].reading = true; emit changed(); }
    if (thread_ || found_) return;  // and then again
    std::vector<Found> jobs;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int id : wb_->order()) {
        const Sync& s = wb_->sheet(id)->sync;
        const bool asked = std::find(wanted_.begin(), wanted_.end(), id) != wanted_.end();
        if (!s.on() || !allowed(s) || (!s.automatic && !asked)) { states_[id].reading = false; continue; }
        Found f;
        f.sheet = id;
        f.from = s;
        if (!asked) {
            const auto i = seen_.find(id);
            f.from.stamp = i == seen_.end() ? s.stamp : ss(i->second);
            if (const auto x = failed_.find(id); x != failed_.end() && now - x->second.second < 60000) f.file.stamp = x->second.first;  // the same version again isn't worth it yet
        } else f.from.stamp.clear();
        jobs.push_back(std::move(f));
    }
    wanted_.clear();
    if (!jobs.empty()) start(std::move(jobs));
}
void SheetSync::start(std::vector<Found> jobs) {
    stop_ = std::make_shared<std::atomic<bool>>(false);
    auto work = std::make_shared<std::vector<Found>>(std::move(jobs));
    thread_ = QThread::create([work, stop = stop_, wait = patience] {
        for (Found& f : *work) {
            const QString failed = f.file.stamp;
            f.file = SourceFile::find(f.from);
            if (!f.file.problem.isEmpty()) { f.problem = ss(f.file.problem); continue; }
            if (ss(f.file.stamp) == f.from.stamp || (!failed.isEmpty() && f.file.stamp == failed)) { f.same = true; continue; }
            // The other program may still be writing it
            bool still = false;
            for (int i = 0; i < 20 && !still; ++i) {
                for (int ms = 0; ms < wait; ms += 50) { if (*stop) return; QThread::msleep(std::min(50, wait)); }
                const SourceFile now = SourceFile::find(f.from);
                still = now.problem.isEmpty() && now.stamp == f.file.stamp;
                f.file = now;
                if (!now.problem.isEmpty()) break;
            }
            if (*stop) return;
            if (!still) { f.problem = f.file.problem.isEmpty() ? "It is still being written." : ss(f.file.problem); continue; }
            Workbook book;
            if (readSource(ss(f.file.path), book, &f.problem)) { f.problem.clear(); findTable(book, f.from, f.table, &f.problem); }
            else if (f.problem.empty()) f.problem = "It can't be read.";
        }
    });
    thread_->setStackSize(8 << 20);  // as the window has: formulas without a saved answer are worked out
    connect(thread_, &QThread::finished, this, [this, work] {
        thread_->deleteLater();
        thread_ = nullptr;
        found_ = work;
        deliver();
    });
    thread_->start();
}
void SheetSync::deliver() {
    if (!found_ || !wb_) return;
    const bool news = std::any_of(found_->begin(), found_->end(), [](auto& f) { return !f.same && f.problem.empty(); });
    if (news && hold && hold()) { again_->start(); return; }
    const auto all = std::move(found_);
    found_.reset();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (Found& f : *all) {
        const Sheet* s = wb_->sheet(f.sheet);
        State& t = states_[f.sheet];
        t.reading = false;
        Sync a = s ? s->sync : Sync(), b = f.from;
        for (Sync* x : {&a, &b}) { x->stamp.clear(); x->when = 0; x->note.clear(); }
        if (!s || !(a == b)) continue;  // other settings since then
        t.checked = now;
        if (f.same) { if (ss(f.file.stamp) == f.from.stamp) failed_.erase(f.sheet); if (!failed_.count(f.sheet)) t.problem.clear(); continue; }
        if (f.problem.empty()) f.problem = ss(bring ? bring(f) : QString());
        if (!wb_) return;
        if (!f.problem.empty()) {
            t.problem = qs(f.problem);
            if (!f.file.stamp.isEmpty()) failed_[f.sheet] = {f.file.stamp, now};
            continue;
        }
        t.problem.clear();
        failed_.erase(f.sheet);
        seen_[f.sheet] = f.file.stamp;
    }
    emit changed();
    if (!wanted_.empty()) check();
}

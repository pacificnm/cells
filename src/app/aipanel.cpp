#include "aipanel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "theme.h"

using namespace cells;

static constexpr int kMaxRounds = 40;  // tool runs in one answer, in case a model goes round in circles

static void restyle(QWidget* w, const QString& name) { w->setObjectName(name); w->setStyleSheet(w->styleSheet()); }

// The answer is Markdown. HTML in it stays text, and links can't be followed: both could come from a cell.
static QString toHtml(const QString& markdown) {
    QTextDocument d;
    d.setMarkdown(markdown, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML));
    QString h = d.toHtml();
    static const QRegularExpression no("<img[^>]*>|</?a(\\s[^>]*)?>|text-decoration: underline;"), table("<table[^>]*>"), cell("<td[^>]*>");
    h.remove(no);
    h.replace(table, "<table border=\"0\" cellspacing=\"0\" cellpadding=\"4\" style=\"margin: 6px 0;\">");
    h.replace(cell, QString("<td style=\"border-bottom: 1px solid %1; padding-right: 14px;\">").arg(Theme::current().line.name()));
    return h;
}

AiPanel::AiPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("panel");
    setAttribute(Qt::WA_StyledBackground);
    setMinimumWidth(300);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 14);
    v->setSpacing(8);

    auto* head = new QHBoxLayout;
    head->setSpacing(2);
    auto* title = new QLabel("<b>" + tr("Assistant") + "</b>");
    auto small = [&](const char* name, const QString& ic, const QString& tip) {
        auto* b = new QToolButton;
        b->setObjectName(name);
        b->setIcon(icon(ic));
        b->setIconSize({18, 18});
        b->setToolTip(tip);
        b->setAccessibleName(tip);
        head->addWidget(b);
        return b;
    };
    head->addWidget(title);
    head->addStretch();
    fresh_ = small("newChat", "plus", tr("New chat"));
    auto* gear = small("assistantSettings", "gear", tr("Assistant settings"));
    auto* close = small("closeAssistant", "x", tr("Close"));
    v->addLayout(head);
    model_ = new QToolButton;
    model_->setObjectName("assistantModel");
    model_->setToolTip(tr("Change the provider or model"));
    v->addWidget(model_, 0, Qt::AlignLeft);

    chat_ = new QWidget;
    chat_->setObjectName("chat");
    list_ = new QVBoxLayout(chat_);
    list_->setContentsMargins(0, 4, 6, 4);
    list_->setSpacing(8);
    scroll_ = new QScrollArea;
    scroll_->setObjectName("chatScroll");
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setWidget(chat_);
    v->addWidget(scroll_, 1);

    setup_ = new QWidget;
    auto* sv = new QVBoxLayout(setup_);
    sv->setContentsMargins(0, 8, 0, 0);
    auto* st = new QLabel(tr("Ask questions about your workbook, or say what you want changed.\n\nChoose the AI to use: Claude, OpenAI, Gemini, Mistral, OpenRouter, or one that runs on your own computer, such as Ollama."));
    st->setWordWrap(true);
    auto* sb = new QPushButton(tr("Set up the assistant"));
    sb->setObjectName("setUpAssistant");
    sb->setProperty("primary", true);
    sv->addWidget(st);
    sv->addWidget(sb, 0, Qt::AlignLeft);
    list_->addWidget(setup_);

    empty_ = new QWidget;
    auto* ev = new QVBoxLayout(empty_);
    ev->setContentsMargins(0, 8, 0, 0);
    ev->setSpacing(6);
    auto* et = new QLabel(tr("Ask about this workbook, or say what you want changed. For example:"));
    et->setWordWrap(true);
    ev->addWidget(et);
    for (auto& t : {tr("Explain what this sheet does"), tr("Add totals under the numbers"), tr("Look for mistakes in the formulas")}) {
        auto* b = new QPushButton(t);
        b->setObjectName("example");
        connect(b, &QPushButton::clicked, this, [this, t] { ask(t); });
        ev->addWidget(b, 0, Qt::AlignLeft);
    }
    list_->addWidget(empty_);
    list_->addStretch();

    working_ = new QLabel;
    working_->setObjectName("muted");
    working_->setWordWrap(true);
    working_->hide();
    v->addWidget(working_);

    asking_ = new QFrame;
    asking_->setObjectName("asking");
    auto* av = new QVBoxLayout(asking_);
    av->setContentsMargins(12, 10, 12, 10);
    question_ = new QLabel;
    question_->setWordWrap(true);
    question_->setTextFormat(Qt::PlainText);
    av->addWidget(question_);
    auto* ar = new QHBoxLayout;
    auto* yes = new QPushButton(tr("Allow"));
    yes->setObjectName("allowChange");
    yes->setProperty("primary", true);
    auto* no = new QPushButton(tr("Don't allow"));
    no->setObjectName("refuseChange");
    ar->addWidget(yes);
    ar->addWidget(no);
    ar->addStretch();
    av->addLayout(ar);
    asking_->hide();
    v->addWidget(asking_);

    input_ = new QPlainTextEdit;
    input_->setObjectName("assistantInput");
    input_->setPlaceholderText(tr("Ask or tell the assistant something"));
    input_->setAccessibleName(tr("Message to the assistant"));
    input_->setTabChangesFocus(true);
    input_->setFixedHeight(input_->fontMetrics().lineSpacing() * 3 + 18);
    input_->installEventFilter(this);
    v->addWidget(input_);
    auto* row = new QHBoxLayout;
    askFirst_ = new QCheckBox(tr("Ask before changing"));
    askFirst_->setObjectName("askFirst");
    askFirst_->setToolTip(tr("Show each change and wait for your answer. Changes can be undone either way."));
    askFirst_->setChecked(QSettings().value("assistant/askFirst", false).toBool());
    send_ = new QPushButton(tr("Send"));
    send_->setObjectName("sendMessage");
    send_->setProperty("primary", true);
    row->addWidget(askFirst_);
    row->addStretch();
    row->addWidget(send_);
    v->addLayout(row);
    privacy_ = new QLabel;
    privacy_->setObjectName("muted");
    privacy_->setWordWrap(true);
    v->addWidget(privacy_);

    wait_ = new QTimer(this);
    wait_->setInterval(200);
    draw_ = new QTimer(this);
    draw_->setSingleShot(true);
    draw_->setInterval(60);
    tick_ = new QTimer(this);
    tick_->setInterval(1000);
    connect(tick_, &QTimer::timeout, this, &AiPanel::showState);
    connect(draw_, &QTimer::timeout, this, &AiPanel::render);
    connect(wait_, &QTimer::timeout, this, [this] { if (!typing()) { wait_->stop(); step(); } });
    connect(yes, &QPushButton::clicked, this, [this] { runStep(true); });
    connect(no, &QPushButton::clicked, this, [this] { runStep(false); });
    connect(askFirst_, &QCheckBox::toggled, this, [](bool on) { QSettings().setValue("assistant/askFirst", on); });
    connect(sb, &QPushButton::clicked, this, &AiPanel::settings);
    connect(gear, &QToolButton::clicked, this, &AiPanel::settings);
    connect(model_, &QToolButton::clicked, this, &AiPanel::settings);
    connect(fresh_, &QToolButton::clicked, this, &AiPanel::newChat);
    connect(close, &QToolButton::clicked, this, &AiPanel::closed);
    connect(send_, &QPushButton::clicked, this, [this] {
        if (client_.busy()) { client_.stop(); finish(tr("Stopped.")); return; }
        ask(input_->toPlainText());
    });
    connect(input_, &QPlainTextEdit::textChanged, this, &AiPanel::showState);
    connect(scroll_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int x) { atEnd_ = x >= scroll_->verticalScrollBar()->maximum() - 24; });
    connect(scroll_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this](int, int m) { if (atEnd_) { scroll_->verticalScrollBar()->setValue(m); atEnd_ = true; } });

    client_.setUp(AiTools::instructions(), AiTools::list());
    connect(&client_, &AiClient::said, this, &AiPanel::say);
    connect(&client_, &AiClient::called, this, [this](const std::vector<AiCall>& c) {
        render();
        now_ = nullptr;
        if (++rounds_ > kMaxRounds) { client_.stop(); finish(tr("Stopped after %1 steps. Ask it to go on if it wasn't done.").arg(kMaxRounds)); return; }
        calls_ = c;
        results_.clear();
        step();
    });
    connect(&client_, &AiClient::finished, this, [this] { finish({}); });
    connect(&client_, &AiClient::failed, this, [this](const QString& why) { finish(why); });
    showState();
}

void AiPanel::setWorkbook(Workbook* wb) {
    newChat();
    wb_ = wb;
    tools_.wb = wb;
    tools_.sheet = sheet;
    tools_.settle = settle;
    tools_.where = where;
    tools_.show = show;
    tools_.approve = approve;
    tools_.change = [this](const std::function<void()>& fn) {
        const uint64_t before = wb_->lastChange();
        const bool ok = change(fn);
        const uint64_t after = wb_->lastChange();
        if (after != before) {
            if (mine_ && mine_ == before) wb_->joinLast();  // one undo takes back the whole answer
            mine_ = after;
        }
        return ok;
    };
}
void AiPanel::opened() {
    if (!loaded_) reload();
    if (ready_) input_->setFocus();
}
void AiPanel::reload() {
    loaded_ = true;
    if (client_.busy()) { client_.stop(); finish(tr("Stopped, because the settings changed.")); }
    AiSettings s = AiSettings::load();
    ready_ = false;
    if (s.provider.id.isEmpty()) { client_.setSettings(s); showState(); return; }
    AiKeys::read(s.provider.id, this, [this, s](const QString& key) mutable {
        if (AiSettings::load().provider.id != s.provider.id) return;  // it changed again meanwhile
        s.key = key;
        // The tools take about 12,000 tokens, in few words 9,000, and those for cells alone 5,000
        const bool local = s.provider.format == AiProvider::Ollama, tiny = local && s.context && s.context < 16 * 1024, small = local && s.context < 32 * 1024;
        QString how = AiTools::instructions();
        if (tiny) how += "\n\nYou have no tools for forms, interfaces, reports, calculated fields and custom functions now, because your memory is set too small. If someone asks for those, say that Memory in the assistant's settings has to be 16,000 tokens or more.";
        client_.setUp(how, small ? AiTools::shortList(!tiny) : AiTools::list());
        client_.setSettings(s);
        ready_ = s.ready();
        tools_.room = s.provider.format != AiProvider::Ollama ? 24000 : std::clamp(((s.context ? s.context : 4096) - (tiny ? 5000 : 9000)) * 4 / 5, 3000, 24000);
        showState();
    });
}
void AiPanel::refresh() { showUndo(); }

// ---- the chat ----

void AiPanel::put(QWidget* w) { list_->insertWidget(list_->count() - 1, w); }
QLabel* AiPanel::add(const QString& name, const QString& text) {
    auto* l = new QLabel;
    l->setObjectName(name);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setTextFormat(name == "answer" ? Qt::RichText : Qt::PlainText);
    l->setText(text);
    l->setMinimumWidth(1);
    put(l);
    return l;
}
void AiPanel::toEnd() { atEnd_ = true; scroll_->verticalScrollBar()->setValue(scroll_->verticalScrollBar()->maximum()); }
void AiPanel::newChat() {
    client_.clear();
    wait_->stop();
    draw_->stop();
    asking_->hide();
    calls_.clear();
    results_.clear();
    now_ = nullptr;
    text_.clear();
    undoButton_ = retry_ = nullptr;
    mine_ = 0;
    for (int i = list_->count() - 1; i >= 0; --i)
        if (QWidget* w = list_->itemAt(i)->widget(); w && w != setup_ && w != empty_) { list_->removeWidget(w); w->hide(); w->deleteLater(); }
    showState();
}
void AiPanel::ask(const QString& raw) {
    const QString t = raw.trimmed();
    if (t.isEmpty() || client_.busy() || !wb_) return;
    if (!ready_) { settings(); return; }
    if (undoButton_) { undoButton_->hide(); undoButton_ = nullptr; }
    if (retry_) { retry_->hide(); retry_ = nullptr; }
    mine_ = 0;
    rounds_ = 0;
    now_ = nullptr;
    add("asked", t);
    input_->clear();
    since_.start();
    client_.ask(tools_.situation(selected()) + "\n\n" + t);
    showState();
    QTimer::singleShot(0, this, &AiPanel::toEnd);
}
void AiPanel::say(const QString& more) {
    if (!now_) {
        if (more.trimmed().isEmpty()) return;
        text_.clear();
        now_ = add("answer", {});
    }
    text_ += more;
    if (!draw_->isActive()) draw_->start();
}
void AiPanel::render() {
    draw_->stop();
    if (now_) now_->setText(toHtml(text_));
}
void AiPanel::step() {
    if (!client_.busy()) return;
    if (results_.size() == calls_.size()) { const auto r = results_; client_.answer(r); showState(); return; }
    const AiCall& c = calls_[results_.size()];
    if (!c.readable) { results_.push_back({c, "The input was not valid JSON. Try again.", true}); step(); return; }
    if (AiTools::changes(c.name)) {
        if (typing()) { wait_->start(); showState(); return; }
        if (askFirst_->isChecked()) {
            QString q = tools_.describe(c.name, c.input, false) + "?";
            int n = 0;
            for (const auto& r : c.input["rows"].toArray()) {
                if (++n > 6) { q += "\n..."; break; }
                QStringList l;
                for (const auto& v : r.toArray()) l << v.toVariant().toString().left(60);
                q += "\n" + l.join("  |  ").left(200);
            }
            if (const QString s = c.input["source"].toString(); !s.isEmpty()) q += "\n" + (s.size() > 1200 ? s.left(1200) + "\n..." : s);
            question_->setText(q);
            asking_->show();
            showState();
            return;
        }
    }
    runStep(true);
}
void AiPanel::runStep(bool allowed) {
    asking_->hide();
    if (!client_.busy() || results_.size() >= calls_.size()) return;
    if (typing() && (AiTools::changes(calls_[results_.size()].name) || calls_[results_.size()].name == "open")) { wait_->start(); showState(); return; }
    const AiCall c = calls_[results_.size()];
    AiResult r{c, {}, false};
    if (!allowed) { r.text = "The person did not allow this change. Don't try it again. Ask what they would like instead."; r.error = true; add("step", tr("Not allowed: %1").arg(tools_.describe(c.name, c.input, false))); }
    else {
        r.text = tools_.run(c.name, c.input, &r.error);
        // Mistakes are the model's to fix, and it usually does. A small one can need a push
        const QString same = c.name + QString::fromUtf8(QJsonDocument(c.input).toJson(QJsonDocument::Compact));
        if (r.error && same == failed_) r.text += " This is exactly what you sent before, so it failed again. Send something else.";
        failed_ = r.error ? same : QString();
        if (!r.error) add("step", tools_.describe(c.name, c.input, true));
    }
    results_.push_back(r);
    QTimer::singleShot(0, this, &AiPanel::step);  // lets the window draw between steps
}
void AiPanel::finish(const QString& problem) {
    render();
    now_ = nullptr;
    wait_->stop();
    asking_->hide();
    calls_.clear();
    results_.clear();
    if (!problem.isEmpty()) {
        add("problem", problem);
        if (client_.canRetry()) {
            retry_ = new QPushButton(tr("Try again"));
            retry_->setObjectName("retry");
            put(retry_);
            list_->setAlignment(retry_, Qt::AlignLeft);
            connect(retry_, &QPushButton::clicked, this, [this] {
                retry_->hide();
                retry_ = nullptr;
                if (undoButton_) { undoButton_->hide(); undoButton_ = nullptr; }
                since_.start();
                client_.retry();
                showState();
            });
        }
    }
    if (mine_) {
        undoButton_ = new QPushButton(tr("Undo these changes"));
        undoButton_->setObjectName("undoAnswer");
        put(undoButton_);
        list_->setAlignment(undoButton_, Qt::AlignLeft);
        connect(undoButton_, &QPushButton::clicked, this, [this] { if (wb_ && wb_->lastChange() == mine_) undo(); });
        showUndo();
    }
    showState();
}
// Only while these changes are the latest ones. After that, Undo goes back one step at a time.
void AiPanel::showUndo() { if (undoButton_) undoButton_->setEnabled(wb_ && wb_->lastChange() == mine_); }

void AiPanel::showState() {
    const AiSettings& s = client_.settings();
    const bool busy = client_.busy(), chatting = list_->count() > 3;
    setup_->setVisible(!ready_ && !chatting);
    empty_->setVisible(ready_ && !chatting);
    model_->setVisible(ready_);
    model_->setText(QString("%1, %2").arg(s.provider.name, s.model));
    fresh_->setEnabled(chatting);
    input_->setEnabled(ready_);
    send_->setText(busy ? tr("Stop") : tr("Send"));
    send_->setEnabled(busy || (ready_ && !input_->toPlainText().trimmed().isEmpty()));
    working_->setVisible(busy && !asking_->isVisibleTo(this));
    working_->setText(wait_->isActive() ? tr("Waiting for you to finish typing in the cell...") : busy && since_.elapsed() > 4000 ? tr("Working... %1 seconds").arg(since_.elapsed() / 1000) : tr("Working..."));
    if (busy && !tick_->isActive()) tick_->start(); else if (!busy) tick_->stop();
    privacy_->setVisible(ready_);
    privacy_->setText(s.local() ? tr("This AI runs on your computer. Nothing is sent anywhere else.")
                                : tr("Your messages and the cells it reads are sent to %1.").arg(s.cloud() ? tr("Ollama's servers") : s.provider.ownUrl ? QUrl(s.provider.url).host() : s.provider.name));
}
bool AiPanel::eventFilter(QObject* o, QEvent* e) {
    if (o == input_ && e->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(e);
        if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && !(k->modifiers() & Qt::ShiftModifier)) {
            if (!client_.busy()) ask(input_->toPlainText());
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}
void AiPanel::settings() {
    if (findChild<AiSetup*>()) return;
    auto* d = new AiSetup(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, &AiPanel::settingsChanged);
    d->open();
}

// ---- settings ----

AiSetup::AiSetup(QWidget* parent) : QDialog(parent) {
    setObjectName("assistantSetup");
    setWindowTitle(tr("Assistant settings"));
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 16);
    v->setSpacing(12);
    auto* f = new QFormLayout;
    f->setVerticalSpacing(10);
    f->setHorizontalSpacing(14);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    provider_ = new QComboBox;
    provider_->setObjectName("aiProvider");
    for (auto& p : aiProviders()) provider_->addItem(p.id == "ollama" || p.id == "lmstudio" ? tr("%1 (on your computer)").arg(p.name) : p.name, p.id);
    url_ = new QLineEdit;
    url_->setObjectName("aiAddress");
    key_ = new QLineEdit;
    key_->setObjectName("aiKey");
    key_->setEchoMode(QLineEdit::Password);
    keyHelp_ = new QLabel;
    keyHelp_->setObjectName("muted");
    keyHelp_->setOpenExternalLinks(true);
    model_ = new QComboBox;
    model_->setObjectName("aiModel");
    model_->setEditable(true);
    model_->setInsertPolicy(QComboBox::NoInsert);
    model_->setMaxVisibleItems(18);
    model_->setMinimumWidth(300);
    check_ = new QPushButton(tr("List models"));
    check_->setObjectName("aiCheck");
    check_->setAutoDefault(false);
    auto* mr = new QHBoxLayout;
    mr->addWidget(model_, 1);
    mr->addWidget(check_);
    context_ = new QComboBox;
    context_->setObjectName("aiContext");
    context_->addItem(tr("As set in Ollama"), 0);
    for (int k : {8, 16, 32, 64, 128, 256}) context_->addItem(tr("%1,000 tokens").arg(k), k * 1024);
    context_->setToolTip(tr("How much of the chat and your cells the model can keep in mind. More needs more memory."));
    f->addRow(tr("Provider"), provider_);
    f->addRow(urlLabel_ = new QLabel(tr("Address")), url_);
    f->addRow(keyLabel_ = new QLabel(tr("API key")), key_);
    f->addRow("", keyHelp_);
    f->addRow(tr("Model"), mr);
    f->addRow(contextLabel_ = new QLabel(tr("Memory")), context_);
    v->addLayout(f);
    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    status_->hide();
    v->addWidget(status_);
    note_ = new QLabel;
    note_->setObjectName("muted");
    note_->setWordWrap(true);
    v->addWidget(note_);
    v->addStretch();
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    save_ = box->addButton(tr("Save"), QDialogButtonBox::AcceptRole);
    save_->setObjectName("aiSave");
    save_->setProperty("primary", true);
    v->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, &AiSetup::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QString now = QSettings().value("assistant/provider").toString();
    provider_->setCurrentIndex(std::max(0, provider_->findData(now)));
    connect(provider_, &QComboBox::currentIndexChanged, this, &AiSetup::choose);
    connect(check_, &QPushButton::clicked, this, &AiSetup::look);
    connect(key_, &QLineEdit::editingFinished, this, [this] { if (key_->isModified() && !key_->text().trimmed().isEmpty()) { key_->setModified(false); look(); } });
    for (auto* e : {url_, key_}) connect(e, &QLineEdit::textChanged, this, [this] { save_->setEnabled(entered().ready()); });
    connect(model_, &QComboBox::editTextChanged, this, [this] { save_->setEnabled(entered().ready()); });
    choose();
    resize(560, sizeHint().height());
}
AiSettings AiSetup::entered() const {
    AiSettings s = AiSettings::load(provider_->currentData().toString());
    if (s.provider.ownUrl) {
        QString u = url_->text().trimmed();
        while (u.endsWith('/')) u.chop(1);
        for (const char* tail : {"/chat/completions", "/api/chat"}) if (u.endsWith(tail)) u.chop(int(qstrlen(tail)));
        if (!u.isEmpty() && !u.contains("://")) u = "http://" + u;
        const QUrl q(u);
        s.provider.url = q.isValid() && !q.host().isEmpty() && (q.scheme() == "http" || q.scheme() == "https") ? u : QString();
    }
    s.key = key_->text().trimmed();
    s.model = model_->currentText().trimmed();
    s.context = context_->currentData().toInt();
    return s;
}
void AiSetup::choose() {
    ++round_;
    const AiSettings s = AiSettings::load(provider_->currentData().toString());
    const bool ollama = s.provider.format == AiProvider::Ollama, wantsKey = !ollama && s.provider.id != "lmstudio";
    for (QWidget* w : {static_cast<QWidget*>(urlLabel_), static_cast<QWidget*>(url_)}) w->setVisible(s.provider.ownUrl);
    for (QWidget* w : {static_cast<QWidget*>(keyLabel_), static_cast<QWidget*>(key_)}) w->setVisible(wantsKey);
    keyHelp_->setVisible(!s.provider.keyPage.isEmpty());
    for (QWidget* w : {static_cast<QWidget*>(contextLabel_), static_cast<QWidget*>(context_)}) w->setVisible(ollama);
    keyHelp_->setText(QString("<a href=\"%1\" style=\"color: %3;\">%2</a>").arg(s.provider.keyPage, tr("Get a key from %1").arg(s.provider.name), Theme::current().acc.name()));
    url_->setText(s.provider.url);
    url_->setPlaceholderText("https://example.com/v1");
    key_->setPlaceholderText(s.provider.keyPage.isEmpty() ? tr("Only if it needs one") : QString());
    key_->clear();
    key_->setModified(false);
    model_->clear();
    model_->setEditText(s.model);
    context_->setCurrentIndex(std::max(0, context_->findData(s.context)));
    status_->hide();
    note_->setText(ollama || s.provider.id == "lmstudio" ? tr("With a model on your own computer, your cells stay there. Choose a model that supports tools; small ones make more mistakes.")
                                    : tr("Your messages and the cells the assistant reads are sent to the provider, which may charge you for use. The key is kept in your system's password store."));
    save_->setEnabled(false);
    AiKeys::read(s.provider.id, this, [this, r = round_](const QString& key) {
        if (r != round_) return;
        if (key_->text().isEmpty()) key_->setText(key);
        const AiSettings e = entered();
        save_->setEnabled(e.ready());
        if (!e.provider.url.isEmpty() && (e.provider.keyPage.isEmpty() || !key.isEmpty())) look();
    });
}
void AiSetup::look() {
    const AiSettings s = entered();
    auto show = [this](const QString& t, bool bad) { restyle(status_, bad ? "bad" : "good"); status_->setText(t); status_->show(); };
    if (s.provider.url.isEmpty()) { show(tr("Enter the address first, such as https://example.com/v1."), true); return; }
    if (!s.provider.keyPage.isEmpty() && s.key.isEmpty()) { show(tr("Enter the API key first."), true); return; }
    check_->setEnabled(false);
    check_->setText(tr("Looking..."));
    AiClient::listModels(s, this, [this, show, r = ++round_](const QStringList& l, const QString& problem) {
        check_->setEnabled(true);
        check_->setText(tr("List models"));
        if (r != round_) return;
        if (!problem.isEmpty()) { show(problem, true); return; }
        const QString was = model_->currentText().trimmed();
        model_->clear();
        model_->addItems(l);
        if (was.isEmpty() && l.size() > 1) { model_->setCurrentIndex(-1); model_->setEditText({}); show(tr("Connected. Now choose one of the %1 models.").arg(l.size()), false); }
        else { model_->setEditText(was.isEmpty() ? l.first() : was); show(was.isEmpty() || l.contains(was) ? tr("Connected.") : tr("Connected, but %1 isn't in the list of models.").arg(was), false); }
        save_->setEnabled(entered().ready());
    });
}
void AiSetup::accept() {
    const AiSettings s = entered();
    if (!s.ready()) return;
    save_->setEnabled(false);
    AiKeys::write(s.provider.id, s.key, this, [this, s](bool kept) {
        s.save();
        if (kept || s.key.isEmpty()) { QDialog::accept(); return; }
        // Say it once; the key works until Cells closes
        restyle(status_, "bad");
        status_->setText(tr("This computer has no password store that Cells can use, so the key is kept only until you close Cells."));
        status_->show();
        save_->setText(tr("OK"));
        save_->setEnabled(true);
        disconnect(save_, nullptr, nullptr, nullptr);
        connect(save_, &QPushButton::clicked, this, [this] { QDialog::accept(); });
    });
}

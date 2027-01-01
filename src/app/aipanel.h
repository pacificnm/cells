// The assistant: a chat about the open workbook, and the window that sets up its provider.
#pragma once
#include <QDialog>
#include <QElapsedTimer>
#include <QWidget>
#include <functional>

#include "aiclient.h"
#include "aitools.h"

class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QScrollArea;
class QTimer;
class QToolButton;
class QVBoxLayout;

class AiPanel : public QWidget {
    Q_OBJECT
public:
    explicit AiPanel(QWidget* parent = nullptr);
    // How the panel reaches its window.
    std::function<bool(const std::function<void()>&)> change;
    std::function<int()> sheet;
    std::function<cells::Range()> selected;
    std::function<bool()> typing;  // someone is typing in a cell, so changes have to wait
    std::function<void()> undo;
    std::function<void()> settle;     // see AiTools
    std::function<QString()> where;
    std::function<QString(const QString&, int, int)> show;
    std::function<void()> approve;

    void setWorkbook(cells::Workbook* wb);  // starts a new chat
    void reload();          // after the settings changed
    void refresh();         // after the workbook or the look changed
    void opened();          // the panel came into view
    void ask(const QString& text);
    void newChat();
    void settings();
    AiClient* client() { return &client_; }

signals:
    void closed();
    void settingsChanged();

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    QLabel* add(const QString& name, const QString& text);
    void put(QWidget* w);
    void say(const QString& more);
    void render();
    void step();            // the next tool the model asked for
    void runStep(bool allowed);
    void finish(const QString& problem);
    void showState();
    void showUndo();
    void toEnd();

    cells::Workbook* wb_ = nullptr;
    AiClient client_;
    AiTools tools_;
    bool loaded_ = false, ready_ = false;

    std::vector<AiCall> calls_;
    std::vector<AiResult> results_;
    int rounds_ = 0;
    QString failed_;        // the last call, if it was a mistake
    uint64_t mine_ = 0;     // the undo step this answer's changes are in
    QLabel* now_ = nullptr; // the text being written
    QString text_;

    QWidget *chat_, *empty_, *setup_;
    QVBoxLayout* list_;
    QScrollArea* scroll_;
    QToolButton* model_;
    QToolButton* fresh_;
    QFrame* asking_;
    QLabel *question_, *working_, *privacy_;
    QPushButton *undoButton_ = nullptr, *retry_ = nullptr;
    QPlainTextEdit* input_;
    QPushButton* send_;
    QCheckBox* askFirst_;
    QTimer *wait_, *draw_, *tick_;
    QElapsedTimer since_;   // the question was asked
    bool atEnd_ = true;
};

class AiSetup : public QDialog {
    Q_OBJECT
public:
    explicit AiSetup(QWidget* parent = nullptr);

private:
    void choose();
    void look();  // lists the models
    void accept() override;
    AiSettings entered() const;

    QComboBox *provider_, *model_, *context_;
    QLineEdit *url_, *key_;
    QLabel *urlLabel_, *keyLabel_, *contextLabel_, *keyHelp_, *status_, *note_;
    QPushButton *check_, *save_;
    int round_ = 0;
};

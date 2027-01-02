// Watches the Excel files that sheets are synced with, and reads them beside the window.
#pragma once
#include <QObject>
#include <QString>
#include <atomic>
#include <functional>
#include <map>
#include <memory>

#include "workbook.h"

class QThread;
class QTimer;

// One version of a file
struct SourceFile {
    QString path, stamp, problem;
    static SourceFile find(const cells::Sync& s);  // the file itself, or the newest that the pattern fits
    QString name() const;
};
QString syncPlace(const cells::Sync& s);  // the file or the folder with the pattern, as a person would write it

class SheetSync : public QObject {
    Q_OBJECT
public:
    // What was read for a sheet
    struct Found {
        int sheet = 0;
        cells::Sync from;      // the settings it was read with
        SourceFile file;
        bool same = false;     // the version that was brought in before
        cells::SourceTable table;
        std::string problem;
    };
    struct State { QString problem; bool reading = false; qint64 checked = 0; };

    explicit SheetSync(QObject* parent = nullptr);
    ~SheetSync() override;
    void setWorkbook(cells::Workbook* wb);
    void check(int sheet = 0);  // now; a sheet by its number also if its file is the same as before, or if it isn't automatic
    void done(int sheet, const QString& stamp) { seen_[sheet] = stamp; }  // it has this version now
    const State& state(int sheet) { return states_[sheet]; }
    bool busy() const { return thread_ || found_; }

    // Workbooks come from anywhere, so a file is read only after somebody at this computer chose it
    static bool allowed(const cells::Sync& s);
    static void allow(const cells::Sync& s);

    std::function<bool()> hold;              // not now: the person is in the middle of something
    std::function<bool()> off;               // not on this computer
    std::function<QString(const Found&)> bring;  // into the sheet. Says why if that isn't possible

    static inline int every = 10000;    // milliseconds between two looks at the files
    static inline int patience = 1000;  // how long a file has to stay the same before it is read

signals:
    void changed();  // a state

private:
    void start(std::vector<Found> jobs);
    void deliver();
    cells::Workbook* wb_ = nullptr;
    QTimer *timer_, *again_;
    QThread* thread_ = nullptr;
    std::shared_ptr<std::atomic<bool>> stop_;
    std::shared_ptr<std::vector<Found>> found_;
    std::map<int, QString> seen_;  // also after Undo, which would otherwise be undone at once
    std::map<int, std::pair<QString, qint64>> failed_;  // a version that couldn't be used, and when
    std::map<int, State> states_;
    std::vector<int> wanted_;
};

// Formatted text in cells: between the tags kept in the workbook and a Qt document.
#pragma once
#include <QTextDocument>
#include <QTextEdit>
#include <string>

// Reads only the tags in coltype.h. With `flat`, headings are bold text of the usual size.
void fromRich(QTextDocument* d, const std::string& rich, bool flat = false);
std::string toRich(const QTextDocument* d);         // empty if nothing in it is formatted
std::string plainOf(const QTextDocument* d);        // the same text, with nothing but line breaks

class RichEdit : public QTextEdit {
    Q_OBJECT
public:
    enum What { Bold, Italic, Underline, Strike, Heading, Bullets, Numbers };
    explicit RichEdit(QWidget* parent = nullptr);
    void toggle(What w);
    bool has(What w) const;
    void setLink(const QString& address);  // for the selection, or the link the cursor is in. Empty takes it away
    QString link() const;

signals:
    void done();         // Ctrl+Enter or Esc
    void linkWanted();   // Ctrl+K

protected:
    bool event(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void insertFromMimeData(const QMimeData* m) override;
    bool canInsertFromMimeData(const QMimeData* m) const override;
    QMimeData* createMimeDataFromSelection() const override;
};

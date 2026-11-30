#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QQuickTextDocument>
#include <QTextDocument>

// The one note. It lives in a file the window and the command line share, and
// a value the window shows is a property, so a binding updates when it changes.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString text READ text NOTIFY textChanged)
    Q_PROPERTY(QString title READ title NOTIFY statusChanged)
    Q_PROPERTY(int words READ words NOTIFY statusChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY statusChanged)
    Q_PROPERTY(QString detail READ detail NOTIFY statusChanged)
    Q_PROPERTY(QString path READ path CONSTANT)

public:
    // Tests pass a directory of their own. The app uses its data directory.
    explicit Backend(const QString &directory = {}, QObject *parent = nullptr);

    QString text() const { return m_text; }
    QString title() const;
    int words() const;
    // "read", "save", or "text" when the note could not be read, saved, or
    // decoded. Empty when the note on disk is the one last written.
    QString problem() const { return m_problem; }
    QString detail() const { return m_detail; }
    QString path() const { return m_path; }

    // What a document would be saved as: raw text, with only paragraph
    // separators turned back into newlines, so a non-breaking space survives.
    static QString fromDocument(const QTextDocument &document);

    // Writes the note, creating its folder. Fails rather than truncating a
    // file it cannot replace. Used by the command line, which is explicit.
    bool saveText(const QString &text);
    // False when the current text is not what is on disk, or the last save failed.
    Q_INVOKABLE bool kept(const QString &current) const;
    Q_INVOKABLE QString documentText(QQuickTextDocument *document) const;
    // The window calls this once it has shown the loaded note, so the empty
    // field it starts as cannot be written over the file.
    Q_INVOKABLE void editorReady();
    Q_INVOKABLE void saveDocument(QQuickTextDocument *document);

signals:
    void textChanged();
    void statusChanged();

private:
    void armWatch();
    void onDiskChanged();
    void reload();
    void setProblem(const QString &problem, const QString &detail);
    bool writeText(const QString &text, bool force);

    QString m_path;
    QString m_text;
    QString m_problem;
    QString m_detail;
    bool m_blocked = false;
    bool m_editorReady = false;
    bool m_writing = false;
    QFileSystemWatcher m_watcher;
};

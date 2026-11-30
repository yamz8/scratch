#include "backend.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringDecoder>

namespace {

QString noteFile(const QString &directory) {
    if (!directory.isEmpty())
        return QDir(directory).filePath("note.txt");
    // One file for the window and the command line, under the user's data
    // directory rather than beside a document they already have.
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return QDir(base).filePath("note.txt");
}

// A leading BOM is not part of the note. Invalid UTF-8 is refused rather than
// stored as replacement characters that a later save would write back.
bool decodeNote(QByteArray bytes, QString *text) {
    if (bytes.startsWith("\xEF\xBB\xBF"))
        bytes = bytes.mid(3);
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder(bytes);
    if (decoder.hasError())
        return false;
    *text = decoded;
    return true;
}

} // namespace

Backend::Backend(const QString &directory, QObject *parent) : QObject(parent), m_path(noteFile(directory)) {
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &Backend::onDiskChanged);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Backend::onDiskChanged);
    reload();
    armWatch();
}

QString Backend::title() const {
    for (const QString &line : m_text.split('\n')) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty())
            return trimmed.size() > 60 ? trimmed.left(59) + QStringLiteral("…") : trimmed;
    }
    return QStringLiteral("Scratch");
}

int Backend::words() const {
    return m_text.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).size();
}

QString Backend::fromDocument(const QTextDocument &document) {
    // toPlainText() turns a non-breaking space into a space, so a note saved
    // from it would change text the user never edited. Paragraph separators
    // are how the document stores line breaks, and those are newlines on disk.
    QString text = document.toRawText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    return text;
}

bool Backend::kept(const QString &current) const {
    return current == m_text && m_problem != QLatin1String("save");
}

QString Backend::documentText(QQuickTextDocument *document) const {
    if (!document || !document->textDocument())
        return {};
    return fromDocument(*document->textDocument());
}

void Backend::editorReady() { m_editorReady = true; }

void Backend::saveDocument(QQuickTextDocument *document) {
    // Before the window has applied the loaded note, the field is empty and a
    // change signal from building it must not wipe the file.
    if (!m_editorReady || !document)
        return;
    const QString text = documentText(document);
    if (text == m_text) {
        // Undoing back to the saved note is clean again.
        if (m_problem == QLatin1String("save"))
            setProblem({}, {});
        return;
    }
    // A note that could not be read is left untouched. Replacing it with
    // whatever the empty field holds would discard it.
    if (m_blocked)
        return;
    writeText(text, false);
}

bool Backend::saveText(const QString &text) { return writeText(text, true); }

void Backend::armWatch() {
    const QString folder = QFileInfo(m_path).absolutePath();
    if (QFileInfo::exists(folder) && !m_watcher.directories().contains(folder))
        m_watcher.addPath(folder);
    if (QFileInfo::exists(m_path) && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
}

void Backend::onDiskChanged() {
    // A replace drops the watch, because the path is a new file. Arm it again
    // before reading, or the next change from the command line is missed.
    armWatch();
    if (m_writing)
        return;
    reload();
}

void Backend::reload() {
    QFile file(m_path);
    if (!QFileInfo::exists(m_path)) {
        m_blocked = false;
        if (!m_text.isEmpty()) {
            m_text.clear();
            emit textChanged();
        }
        if (!m_problem.isEmpty())
            setProblem({}, {});
        emit statusChanged();
        return;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        m_blocked = true;
        setProblem(QStringLiteral("read"), file.errorString());
        return;
    }
    QString text;
    if (!decodeNote(file.readAll(), &text)) {
        m_blocked = true;
        m_text.clear();
        setProblem(QStringLiteral("text"), {});
        emit textChanged();
        return;
    }
    m_blocked = false;
    if (text != m_text) {
        m_text = text;
        emit textChanged();
    }
    if (!m_problem.isEmpty())
        setProblem({}, {});
    emit statusChanged();
}

void Backend::setProblem(const QString &problem, const QString &detail) {
    if (m_problem == problem && m_detail == detail)
        return;
    m_problem = problem;
    m_detail = detail;
    emit statusChanged();
}

bool Backend::writeText(const QString &text, bool force) {
    if (m_blocked && !force) {
        setProblem(QStringLiteral("save"), m_detail);
        return false;
    }
    const QString folder = QFileInfo(m_path).absolutePath();
    if (!QDir().mkpath(folder)) {
        setProblem(QStringLiteral("save"), folder);
        return false;
    }
    // A folder that cannot hold a temporary file fails the save. Falling back
    // to writing the note in place would truncate it first.
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    const QByteArray bytes = text.toUtf8();
    m_writing = true;
    const bool wrote = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
    m_writing = false;
    if (!wrote) {
        setProblem(QStringLiteral("save"), file.errorString());
        armWatch();
        return false;
    }
    m_blocked = false;
    if (text != m_text) {
        m_text = text;
        // The window already has this text; only an external change reloads it.
        if (force)
            emit textChanged();
    }
    setProblem({}, {});
    emit statusChanged();
    armWatch();
    return true;
}

#include "cli.h"

#include "backend.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringDecoder>

#include <cstdio>
#include <unistd.h>

namespace {

QString usage() {
    return QStringLiteral(
        "Usage: scratch [command]\n"
        "\n"
        "Scratch keeps one note and reopens it as you left it.\n"
        "\n"
        "  scratch                 Open the note\n"
        "  scratch open            Open the note\n"
        "  scratch show            Print the note\n"
        "  scratch path            Print the note's path\n"
        "  scratch set             Replace the note with stdin\n"
        "  scratch append          Add stdin to the end of the note\n"
        "  scratch clear --yes     Discard the note\n"
        "  scratch skill [install] Print the agent skill, or install it\n"
        "  scratch help            Show this message\n"
        "\n"
        "Commands take --json, exit 0 on success and 1 on failure, and write\n"
        "errors to stderr. show prints the note unchanged. set and append read\n"
        "stdin and refuse a terminal, so a bare set cannot wipe the note.\n");
}

void printOut(const QString &text) { fputs(qPrintable(text), stdout); }

int fail(const QString &message) {
    fprintf(stderr, "%s\n", qPrintable(message));
    return 1;
}

void printJson(const QJsonObject &object) {
    fprintf(stdout, "%s\n", QJsonDocument(object).toJson(QJsonDocument::Compact).constData());
}

QString problemText(const Backend &backend) {
    const QString code = backend.problem();
    QString message = code == QLatin1String("read") ? QStringLiteral("Could not read the note.")
                      : code == QLatin1String("text") ? QStringLiteral("The note is not valid text.")
                                                      : QStringLiteral("Could not save the note.");
    if (!backend.detail().isEmpty())
        message += QStringLiteral(" ") + backend.detail();
    return message;
}

struct Args {
    bool json = false;
    bool yes = false;
    QStringList rest;
    QString error;
};

Args parse(const QStringList &arguments) {
    Args parsed;
    for (int i = 2; i < arguments.size(); ++i) {
        const QString arg = arguments.at(i);
        if (arg == QLatin1String("--json"))
            parsed.json = true;
        else if (arg == QLatin1String("--yes"))
            parsed.yes = true;
        else if (arg.startsWith('-'))
            parsed.error = QStringLiteral("Unknown option: ") + arg;
        else
            parsed.rest << arg;
    }
    return parsed;
}

QJsonObject noteJson(const Backend &backend) {
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("path"), backend.path()},
            {QStringLiteral("words"), backend.words()},
            {QStringLiteral("text"), backend.text()}};
}

int show(const Backend &backend, bool json) {
    if (backend.problem() == QLatin1String("read") || backend.problem() == QLatin1String("text"))
        return fail(problemText(backend));
    if (json)
        printJson(noteJson(backend));
    else {
        const QByteArray bytes = backend.text().toUtf8();
        fwrite(bytes.constData(), 1, bytes.size(), stdout);
        fflush(stdout);
    }
    return 0;
}

// stdin is the whole note. A terminal is refused: set with no pipe would
// replace the note with nothing as soon as it returned.
bool readStdin(QString *text, QString *error) {
    if (isatty(fileno(stdin))) {
        *error = QStringLiteral("Pipe the note in, or it would be replaced with nothing.");
        return false;
    }
    QFile in;
    if (!in.open(stdin, QIODevice::ReadOnly)) {
        *error = QStringLiteral("Could not read stdin.");
        return false;
    }
    const QByteArray bytes = in.readAll();
    QStringDecoder decoder(QStringDecoder::Utf8);
    const QString decoded = decoder(bytes);
    if (decoder.hasError()) {
        *error = QStringLiteral("The note is not valid text.");
        return false;
    }
    *text = decoded;
    return true;
}

int setNote(Backend *backend, bool json) {
    QString text, error;
    if (!readStdin(&text, &error))
        return fail(error);
    if (!backend->saveText(text))
        return fail(problemText(*backend));
    if (json)
        printJson(noteJson(*backend));
    return 0;
}

int appendNote(Backend *backend, bool json) {
    if (backend->problem() == QLatin1String("read") || backend->problem() == QLatin1String("text"))
        return fail(problemText(*backend));
    QString extra, error;
    if (!readStdin(&extra, &error))
        return fail(error);
    if (extra.isEmpty()) {
        if (json)
            printJson(noteJson(*backend));
        return 0;
    }
    QString next = backend->text();
    if (!next.isEmpty() && !next.endsWith('\n'))
        next += QLatin1Char('\n');
    next += extra;
    if (!backend->saveText(next))
        return fail(problemText(*backend));
    if (json)
        printJson(noteJson(*backend));
    return 0;
}

int clearNote(Backend *backend, bool json, bool yes) {
    if (backend->problem() == QLatin1String("read") || backend->problem() == QLatin1String("text"))
        return fail(problemText(*backend));
    if (!backend->text().isEmpty() && !yes)
        return fail(QStringLiteral("This discards the note. Repeat with --yes."));
    if (!backend->saveText({}))
        return fail(problemText(*backend));
    if (json)
        printJson(noteJson(*backend));
    return 0;
}

int skill(const QString &action) {
    QFile bundled(QStringLiteral(":/skill.md"));
    if (!bundled.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Could not read the bundled skill."));
    const QByteArray text = bundled.readAll();
    if (action.isEmpty()) {
        fwrite(text.constData(), 1, text.size(), stdout);
        return 0;
    }
    if (action != QLatin1String("install"))
        return fail(QStringLiteral("Use scratch skill to print the skill, or scratch skill install."));
    const QDir home = QDir::home();
    const QString directory = home.filePath(QStringLiteral(".agents/skills/scratch"));
    QSaveFile file(directory + QStringLiteral("/SKILL.md"));
    file.setDirectWriteFallback(false);
    if (!QDir().mkpath(directory) || !file.open(QIODevice::WriteOnly) || file.write(text) < 0 || !file.commit())
        return fail(QStringLiteral("Could not write ") + file.fileName());
    printOut(QStringLiteral("Installed ") + file.fileName() + QLatin1Char('\n'));
    if (!home.exists(QStringLiteral(".claude")))
        return 0;
    const QString link = home.filePath(QStringLiteral(".claude/skills/scratch"));
    const QFileInfo existing(link);
    if (existing.isSymLink())
        QFile::remove(link);
    else if (existing.exists())
        return fail(link + QStringLiteral(" exists and is not a link; leaving it alone."));
    if (!home.mkpath(QStringLiteral(".claude/skills"))
        || !QFile::link(QStringLiteral("../../.agents/skills/scratch"), link))
        return fail(QStringLiteral("Could not link ") + link);
    printOut(QStringLiteral("Linked ") + link + QLatin1Char('\n'));
    return 0;
}

} // namespace

bool isWindowless(const QStringList &arguments) {
    const QString first = arguments.value(1);
    if (first.isEmpty() || first == QLatin1String("open"))
        return false;
    // A Qt option such as -platform belongs to the window. Help and version do not.
    if (first.startsWith('-') && first != QLatin1String("--help") && first != QLatin1String("-h")
        && first != QLatin1String("--version") && first != QLatin1String("-v"))
        return false;
    return true;
}

int runCli(const QStringList &arguments) {
    const QString command = arguments.value(1);
    if (command == QLatin1String("--help") || command == QLatin1String("-h") || command == QLatin1String("help")) {
        printOut(usage());
        return 0;
    }
    if (command == QLatin1String("--version") || command == QLatin1String("-v")) {
        printOut(QCoreApplication::applicationName() + QLatin1Char(' ') + QCoreApplication::applicationVersion()
                 + QLatin1Char('\n'));
        return 0;
    }
    const Args args = parse(arguments);
    if (!args.error.isEmpty())
        return fail(args.error);
    if (command == QLatin1String("skill"))
        return skill(args.rest.value(0));
    if (!args.rest.isEmpty())
        return fail(QStringLiteral("Unexpected argument: ") + args.rest.first());

    Backend backend;
    if (command == QLatin1String("show"))
        return show(backend, args.json);
    if (command == QLatin1String("path")) {
        if (args.json)
            printJson({{QStringLiteral("path"), backend.path()}});
        else
            printOut(backend.path() + QLatin1Char('\n'));
        return 0;
    }
    if (command == QLatin1String("set"))
        return setNote(&backend, args.json);
    if (command == QLatin1String("append"))
        return appendNote(&backend, args.json);
    if (command == QLatin1String("clear"))
        return clearNote(&backend, args.json, args.yes);
    return fail(QStringLiteral("Unknown command: ") + command + QStringLiteral("\n\n") + usage());
}

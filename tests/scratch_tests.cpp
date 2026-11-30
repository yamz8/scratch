#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QtTest>

#include <optional>

#include "backend.h"
#include "cli.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QByteArray readFile(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Puts a directory's permissions back, so a test that locks one still lets
// QTemporaryDir remove it.
struct RestorePermissions {
    QString path;
    QFile::Permissions permissions;
    explicit RestorePermissions(const QString &path) : path(path), permissions(QFileInfo(path).permissions()) {}
    ~RestorePermissions() { QFile::setPermissions(path, permissions); }
};

QString scratchBinary() { return QCoreApplication::applicationDirPath() + "/scratch"; }

struct Run {
    int code = -1;
    QByteArray out;
    QByteArray err;
    bool finished = false;
};

Run runScratch(const QStringList &args, const QString &home, const std::optional<QByteArray> &input = std::nullopt,
               bool dropDisplay = false) {
    QProcess proc;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("HOME", home);
    env.insert("XDG_DATA_HOME", home + "/data");
    env.insert("XDG_CONFIG_HOME", home + "/config");
    env.insert("XDG_STATE_HOME", home + "/state");
    env.insert("XDG_RUNTIME_DIR", home + "/run");
    if (dropDisplay) {
        env.remove("DISPLAY");
        env.remove("WAYLAND_DISPLAY");
        env.remove("QT_QPA_PLATFORM");
        env.remove("WAYLAND_SOCKET");
    }
    proc.setProcessEnvironment(env);
    proc.setWorkingDirectory(home);
    proc.start(scratchBinary(), args);
    Run run;
    if (!proc.waitForStarted(5000))
        return run;
    if (input)
        proc.write(*input);
    proc.closeWriteChannel();
    run.finished = proc.waitForFinished(15000);
    run.code = proc.exitStatus() == QProcess::NormalExit ? proc.exitCode() : -1;
    run.out = proc.readAllStandardOutput();
    run.err = proc.readAllStandardError();
    return run;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class ScratchTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void missingNoteIsEmpty() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        QCOMPARE(backend.text(), QString());
        QCOMPARE(backend.problem(), QString());
        QCOMPARE(backend.words(), 0);
        QCOMPARE(backend.title(), QString("Scratch"));
        QVERIFY(!QFile::exists(dir.filePath("note.txt")));
        QVERIFY(backend.kept(QString()));
    }

    void saveReadsBackAndKeepsPermissions() {
        QTemporaryDir dir;
        const QString path = dir.filePath("note.txt");
        QVERIFY(write(path, "old"));
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));

        Backend backend(dir.path());
        QCOMPARE(backend.text(), QString("old"));
        const QString note = QString("caf\u00e9\u00A0\nsecond");
        QVERIFY(backend.saveText(note));
        QCOMPARE(backend.text(), note);
        QCOMPARE(backend.words(), 2);
        // A trailing non-breaking space is not part of the title.
        QCOMPARE(backend.title(), QString("café"));
        QCOMPARE(QString::fromUtf8(readFile(path)), note);
        // QSaveFile keeps the replaced file's mode. Qt's flags are not Unix bits.
        const auto perms = QFile::permissions(path);
        QCOMPARE(perms & (QFile::ReadOwner | QFile::WriteOwner), QFile::ReadOwner | QFile::WriteOwner);
        QVERIFY(!(perms & (QFile::ExeOwner | QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup | QFile::ReadOther
                           | QFile::WriteOther | QFile::ExeOther)));
        QVERIFY(backend.kept(note));
        QVERIFY(!backend.kept(note + "x"));
    }

    void documentRoundTripKeepsANonBreakingSpace() {
        QTextDocument document;
        const QString original = QString("caf\u00e9\u00A0\nsecond\n");
        document.setPlainText(original);
        QCOMPARE(Backend::fromDocument(document), original);
    }

    void saveFailsRatherThanTruncating() {
        QTemporaryDir dir;
        const QString path = dir.filePath("note.txt");
        QVERIFY(write(path, "keep me"));
        Backend backend(dir.path());
        RestorePermissions restore(dir.path());
        QVERIFY(QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner));
        QVERIFY(!backend.saveText("gone"));
        QCOMPARE(backend.problem(), QString("save"));
        QVERIFY(!backend.detail().isEmpty());
        QVERIFY(!backend.kept("keep me"));
        QVERIFY(QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QCOMPARE(readFile(path), QByteArray("keep me"));
    }

    void unreadableNoteIsLeftAlone() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("note.txt"));
        Backend backend(dir.path());
        QCOMPARE(backend.problem(), QString("read"));
        QVERIFY(!backend.saveText("x"));
        QVERIFY(QFileInfo(dir.filePath("note.txt")).isDir());
    }

    void invalidTextIsNotDecoded() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("note.txt"), "bad\xff"));
        Backend backend(dir.path());
        QCOMPARE(backend.problem(), QString("text"));
        QCOMPARE(backend.text(), QString());
    }

    void externalWriteShowsUp() {
        QTemporaryDir dir;
        Backend backend(dir.path());
        QVERIFY(backend.saveText("one"));
        QVERIFY(write(dir.filePath("note.txt"), "two"));
        QTRY_COMPARE(backend.text(), QString("two"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
        QCOMPARE(theme.textSize(), 12);
    }

    void themeReadsTextSize() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/shell.toml", "[theme]\nbase-size = 9\n[font]\nbase-size = 18\n"));
        Theme theme(dir.path());
        QCOMPARE(theme.textSize(), 18);

        QVERIFY(write(dir.path() + "/shell.toml", "[font]\nbase-size = 20\n"));
        QTRY_COMPARE(theme.textSize(), 20);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void dialogAccessKeysDiffer() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QStringList labels{"&Stay", "&Quit anyway"};
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QJsonObject catalog = readCatalog(file.filePath());
            QStringList keys;
            for (const QString &label : labels) {
                const QString text = catalog.value(label).toString();
                const int mark = text.indexOf('&');
                if (mark < 0 || mark + 1 >= text.size())
                    problems << file.fileName() + ": " + label + " has no access key";
                else
                    keys << text.mid(mark + 1, 1).toLower();
            }
            if (keys.size() == 2 && keys[0] == keys[1])
                problems << file.fileName() + ": access keys collide";
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void openIsAWindowAndCommandsAreNot() {
        QVERIFY(!isWindowless({"scratch"}));
        QVERIFY(!isWindowless({"scratch", "open"}));
        QVERIFY(isWindowless({"scratch", "show"}));
        QVERIFY(isWindowless({"scratch", "--help"}));
        QVERIFY(isWindowless({"scratch", "-h"}));
        QVERIFY(isWindowless({"scratch", "--version"}));
        QVERIFY(isWindowless({"scratch", "nope"}));
        QVERIFY(!isWindowless({"scratch", "-platform"}));
    }

    void commandsRoundTripTheNoteWithoutADisplay() {
        QVERIFY2(QFileInfo(scratchBinary()).isExecutable(), qPrintable(scratchBinary()));
        QTemporaryDir home;
        QVERIFY(home.isValid());

        auto missing = runScratch({"show"}, home.path(), std::nullopt, true);
        QVERIFY2(missing.finished, qPrintable(missing.err));
        QCOMPARE(missing.code, 0);
        QCOMPARE(missing.out, QByteArray());

        const QByteArray note = "caf\xC3\xA9\xC2\xA0x";
        auto set = runScratch({"set", "--json"}, home.path(), note, true);
        QVERIFY2(set.finished && set.code == 0, qPrintable(set.err));
        QCOMPARE(QJsonDocument::fromJson(set.out).object().value("text").toString(), QString::fromUtf8(note));
        QCOMPARE(QJsonDocument::fromJson(set.out).object().value("words").toInt(), 1);

        auto show = runScratch({"show"}, home.path(), std::nullopt, true);
        QCOMPARE(show.code, 0);
        QCOMPARE(show.out, note);

        auto appended = runScratch({"append"}, home.path(), QByteArray("milk"), true);
        QCOMPARE(appended.code, 0);
        QCOMPARE(runScratch({"show"}, home.path()).out, note + "\nmilk");

        auto refused = runScratch({"clear"}, home.path());
        QCOMPARE(refused.code, 1);
        QVERIFY(refused.err.contains(" --yes"));
        QCOMPARE(runScratch({"show"}, home.path()).out, note + "\nmilk");

        QCOMPARE(runScratch({"clear", "--yes"}, home.path()).code, 0);
        QCOMPARE(runScratch({"show"}, home.path()).out, QByteArray());

        QCOMPARE(runScratch({"set"}, home.path(), QByteArray("safe")).code, 0);
        auto bad = runScratch({"set"}, home.path(), QByteArray("bad\xff"));
        QCOMPARE(bad.code, 1);
        QCOMPARE(runScratch({"show"}, home.path()).out, QByteArray("safe"));

        auto path = runScratch({"path", "--json"}, home.path());
        QCOMPARE(path.code, 0);
        const QString printed = QJsonDocument::fromJson(path.out).object().value("path").toString();
        QVERIFY2(printed.endsWith("/scratch/note.txt"), qPrintable(printed));
        QVERIFY2(printed.startsWith(home.path()), qPrintable(printed));

        auto help = runScratch({"--help"}, home.path());
        QCOMPARE(help.code, 0);
        QVERIFY(help.out.contains("scratch set"));
        QCOMPARE(runScratch({"--version"}, home.path()).out, QByteArray("scratch 0.1.0\n"));
        QCOMPARE(runScratch({"frob"}, home.path()).code, 1);

        auto skill = runScratch({"skill"}, home.path());
        QCOMPARE(skill.code, 0);
        QVERIFY(skill.out.contains("scratch show"));
        QVERIFY(QDir(home.path()).mkpath(".claude"));
        auto install = runScratch({"skill", "install"}, home.path());
        QVERIFY2(install.finished && install.code == 0, qPrintable(install.err));
        QVERIFY(QFile::exists(home.path() + "/.agents/skills/scratch/SKILL.md"));
        QVERIFY(QFileInfo(home.path() + "/.claude/skills/scratch").isSymLink());
        QVERIFY(QFile::exists(home.path() + "/.claude/skills/scratch/SKILL.md"));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language, theme, and note, so the test never depends on the desktop's.
        QTemporaryDir dir;
        const QString path = dir.filePath("note.txt");
        QVERIFY(write(path, "Hello"));
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *note = item(window->contentItem(), "note");
        QVERIFY(note);
        QCOMPARE(note->property("text").toString(), QString("Hello"));
        QCOMPARE(window->title(), QString("Hello"));
        QCOMPARE(item(window->contentItem(), "status")->property("text").toString(), QString("Saved"));
        QCOMPARE(item(window->contentItem(), "words")->property("text").toString(), QString("1 word"));

        // ? is text, not a shortcut, in a field you type into.
        QTest::keyClick(window, Qt::Key_Question);
        QTRY_COMPARE(QString::fromUtf8(readFile(path)), QString("Hello?"));
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QVERIFY(!help->property("opened").toBool());

        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // A non-breaking space survives the field, which would flatten it if the
        // note were saved from TextArea.text.
        note->setProperty("text", QString("a\u00A0b"));
        QTRY_COMPARE(QString::fromUtf8(readFile(path)), QString("a\u00A0b"));

        // The folder cannot hold the temporary file a save needs, so the note
        // already on disk stays, and quitting asks instead of discarding.
        {
            RestorePermissions restore(dir.path());
            QVERIFY(QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner));
            note->setProperty("text", QString("a\u00A0b!"));
            QTRY_COMPARE(backend.problem(), QString("save"));
            QTRY_COMPARE(item(window->contentItem(), "status")->property("text").toString(),
                         QString("Could not save the note."));
            QCOMPARE(readFile(path), QByteArray("a\u00A0b"));
            QTest::keyClick(window, Qt::Key_Q, Qt::ControlModifier);
            auto *quitDialog = window->findChild<QObject *>("quitDialog");
            QVERIFY(quitDialog);
            QTRY_VERIFY(quitDialog->property("opened").toBool());
            auto *stay = window->findChild<QQuickItem *>("stayButton");
            QVERIFY(stay);
            QCOMPARE(stay->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                     theme.accentForeground());
            QTest::keyClick(window, Qt::Key_Escape);
            QTRY_VERIFY(!quitDialog->property("visible").toBool());
            QVERIFY(window->isVisible());
        }

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }

    void windowSpeaksDanish() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "da\n"));
        QVERIFY(write(dir.filePath("note.txt"), "Hej"));
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Backend backend(dir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *note = item(window->contentItem(), "note");
        QVERIFY(note);
        auto *hint = item(window->contentItem(), "hint");
        QVERIFY(hint);
        QCOMPARE(hint->property("text").toString(), QString("Skriv noget ned"));
        QVERIFY(!hint->property("visible").toBool());
        QCOMPARE(item(window->contentItem(), "status")->property("text").toString(), QString("Gemt"));
        QCOMPARE(item(window->contentItem(), "words")->property("text").toString(), QString("1 ord"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(ScratchTests)
#include "scratch_tests.moc"

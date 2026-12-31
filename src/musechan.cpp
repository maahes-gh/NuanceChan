#include "musechan.h"
#include <QByteArrayMatcher>
#include <QDir>
#include <QFile>
#include <QSettings>
#include <array>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlwapi.h>

namespace {
// The original MuseScore has the same name and the same place. Only MuseChan knows
// the name of its own format, and has it somewhere among its texts.
bool knowsFormat(const QString &program) {
    static const QByteArray plain("msczchan"), wide(reinterpret_cast<const char *>(u"msczchan"), 16);
    const QByteArrayMatcher first(plain), second(wide);
    QFile file(program);
    if (!file.open(QFile::ReadOnly | QFile::Unbuffered))
        return false;
    QByteArray part;
    for (QByteArray next; !(next = file.read(1 << 20)).isEmpty();) {
        part = part.right(wide.size() - 1) + next; // the text may lie across two parts
        if (first.indexIn(part) >= 0 || second.indexIn(part) >= 0)
            return true;
    }
    return false;
}

// The program that Windows starts for a type of file.
QString registered(const wchar_t *type) {
    std::array<wchar_t, 1024> path{};
    auto size = static_cast<DWORD>(path.size());
    const auto flags = ASSOCF_INIT_IGNOREUNKNOWN | ASSOCF_NOTRUNCATE;
    if (FAILED(AssocQueryStringW(flags, ASSOCSTR_EXECUTABLE, type, L"open", path.data(), &size)))
        return {};
    return QDir::fromNativeSeparators(QString::fromWCharArray(path.data()));
}

QStringList installed(const QString &folder) {
    QStringList programs;
    const QDir all(folder);
    // The newest version first
    for (const auto &app : all.entryList({"MuseChan*", "MuseScore*"}, QDir::Dirs, QDir::Name | QDir::Reversed))
        for (const auto &place : {app + "/bin", app}) {
            const QDir programsOf(all.filePath(place));
            for (const auto &name : programsOf.entryList({"MuseChan*.exe", "MuseScore*.exe"}, QDir::Files, QDir::Name))
                programs << programsOf.filePath(name);
        }
    return programs;
}
} // namespace

MuseChan findMuseChan() {
    const QSettings stored;
    const auto chosen = stored.value("musechan").toString();
    QStringList programs{chosen};
    if (const auto only = stored.value("programs").toString(); !only.isEmpty()) { // for the tests
        programs << installed(only);
    } else {
        programs << registered(L".msczchan") << registered(L".mscz");
        for (const char *folder : {"ProgramW6432", "ProgramFiles", "LOCALAPPDATA"})
            if (const auto path = qEnvironmentVariable(folder); !path.isEmpty())
                programs << installed(qstrcmp(folder, "LOCALAPPDATA") ? path : path + "/Programs");
    }
    programs.removeAll({});
    programs.removeDuplicates();
    for (const auto &program : programs)
        if (knowsFormat(program))
            return {program, true};
    return {QFile::exists(chosen) ? chosen : QString(), false}; // whatever it is, the user wants it
}

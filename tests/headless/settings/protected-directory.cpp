#include "checks.h"
#include "settings/settingsstore.h"
#include <QFile>

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("read probe file");
    return file.readAll();
}

void runChecks(const QDir &output)
{
    SettingsStore store(output.absolutePath());
    const auto original = readFile(store.fileName());
    auto p = store.load();
    p.speed = 2.5;
    check(!store.save(p) && !store.error().isEmpty() && readFile(store.fileName()) == original,
        "write-protected directory reports failure and preserves the existing INI");
}

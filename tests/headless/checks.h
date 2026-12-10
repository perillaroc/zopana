#pragma once

#include <QDir>
#include <cstdio>
#include <stdexcept>

inline void check(bool passed, const QString &name)
{
    if (!passed) throw std::runtime_error(name.toStdString());
    std::printf("PASS %s\n", name.toUtf8().constData());
}

void runChecks(const QDir &directory);

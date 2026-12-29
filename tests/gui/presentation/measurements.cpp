#include "measurements.h"
#include "gpumemory.h"

#include <QJsonDocument>
#include <QScopeGuard>
#include <QTest>
#include <psapi.h>
#include <tlhelp32.h>

namespace {
qint64 micros(const FILETIME &time)
{
    return qint64((quint64(time.dwHighDateTime) << 32 | time.dwLowDateTime) / 10);
}

int threadCount()
{
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    const auto close = qScopeGuard([&] { CloseHandle(snapshot); });
    THREADENTRY32 thread{sizeof(thread)};
    int live = 0;
    for (bool ok = Thread32First(snapshot, &thread); ok; ok = Thread32Next(snapshot, &thread)) {
        if (thread.th32OwnerProcessID == GetCurrentProcessId()) ++live;
    }
    return GetLastError() == ERROR_NO_MORE_FILES ? live : 0;
}
}

Measurements::Measurements(const QString &path) : file_(path), gpu_(std::make_unique<GpuMemory>())
{
    if (!file_.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        throw std::runtime_error("cannot create measurements");
    clock_.start();
}

Measurements::~Measurements() = default;

bool Measurements::write(QJsonObject row)
{
    const auto bytes = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
    return file_.write(bytes) == bytes.size() && file_.flush();
}

bool Measurements::sample(int round)
{
    const auto process = GetCurrentProcess();
    DWORD handles = 0;
    PROCESS_MEMORY_COUNTERS_EX memory{};
    MEMORYSTATUSEX system{sizeof(system)};
    FILETIME created{}, exited{}, kernel{}, user{};
    const int live = threadCount();
    const auto tick = elapsedUs();
    if (!live || !GetProcessHandleCount(process, &handles) || !GlobalMemoryStatusEx(&system)
        || !GetProcessTimes(process, &created, &exited, &kernel, &user)
        || !GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory)))
        return false;

    const auto recorded = write({{"sample", round}, {"elapsedUs", tick}, {"private", qint64(memory.PrivateUsage)},
        {"working", qint64(memory.WorkingSetSize)}, {"peakCommit", qint64(memory.PeakPagefileUsage)},
        {"handles", int(handles)}, {"gdi", int(GetGuiResources(process, GR_GDIOBJECTS))},
        {"user", int(GetGuiResources(process, GR_USEROBJECTS))}, {"threads", live}, {"gpu", gpu_->sample()},
        {"cpuUs", micros(user) + micros(kernel)}, {"freeRam", qint64(system.ullAvailPhys)},
        {"freeCommit", qint64(system.ullAvailPageFile)}});
    constexpr auto gib = 1ull << 30;
    return recorded && memory.PrivateUsage < 3 * gib && system.ullAvailPhys > 3 * gib && system.ullAvailPageFile > 4 * gib;
}

bool Measurements::settle(int round)
{
    QTest::qWait(3010);
    return sample(round);
}

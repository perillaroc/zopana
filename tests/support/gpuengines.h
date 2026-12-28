#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <cmath>
#include <memory>
#include <stdexcept>

// Only used in a separate diagnostic pass. PDH formatting and the DXGI memory
// read can affect swap timing. Ignore the initial sample of each rate counter.
class GpuEngines
{
public:
    GpuEngines()
    {
        PDH_HQUERY query = nullptr;
        check(PdhOpenQueryW(nullptr, 0, &query));
        query_.reset(query);
        const auto path = QStringLiteral("\\GPU Engine(pid_%1_*)\\Utilization Percentage").arg(GetCurrentProcessId());
        check(PdhAddEnglishCounterW(query, path.toStdWString().c_str(), 0, &counter_));
    }

    QJsonObject sample(bool first) const
    {
        check(PdhCollectQueryData(query_.get()));
        if (first) return {};
        constexpr DWORD format = PDH_FMT_DOUBLE | PDH_FMT_NOCAP100;
        DWORD bytes = 0, count = 0;
        const auto status = PdhGetFormattedCounterArrayW(counter_, format, &bytes, &count, nullptr);
        if (status != PDH_MORE_DATA || !bytes) throw std::runtime_error("no GPU engine counters");
        const auto storage = std::make_unique<unsigned char[]>(bytes);
        auto *data = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(storage.get());
        check(PdhGetFormattedCounterArrayW(counter_, format, &bytes, &count, data));
        const auto prefix = QStringLiteral("pid_%1_luid_").arg(GetCurrentProcessId());
        QJsonObject engines;
        for (DWORD i = 0; i < count; ++i) {
            const QString name = QString::fromWCharArray(data[i].szName).toLower();
            if (!name.startsWith(prefix)) continue;
            const auto &value = data[i].FmtValue;
            if ((value.CStatus != PDH_CSTATUS_VALID_DATA && value.CStatus != PDH_CSTATUS_NEW_DATA)
                || !std::isfinite(value.doubleValue) || value.doubleValue < 0 || engines.contains(name))
                throw std::runtime_error("invalid GPU engine counter");
            engines.insert(name, value.doubleValue);
        }
        if (engines.isEmpty()) throw std::runtime_error("no engines for this process");
        return engines;
    }

private:
    static void check(PDH_STATUS status)
    {
        if (status != ERROR_SUCCESS) throw std::runtime_error(
            QStringLiteral("GPU counters failed (0x%1)").arg(UINT(status), 8, 16, QChar('0')).toStdString());
    }

    std::unique_ptr<void, decltype(&PdhCloseQuery)> query_{nullptr, &PdhCloseQuery};
    PDH_HCOUNTER counter_ = nullptr;
};

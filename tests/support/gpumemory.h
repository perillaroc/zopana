#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <windows.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <stdexcept>
#include <vector>

// Optional process-level diagnostic, kept out of normal timings. DXGI reports
// budgets and usage, not the owners of individual OpenGL or decoder allocations.
class GpuMemory
{
public:
    GpuMemory()
    {
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())));
        for (UINT i = 0; ; ++i) {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> base;
            const HRESULT status = factory->EnumAdapters1(i, base.GetAddressOf());
            if (status == DXGI_ERROR_NOT_FOUND) break;
            check(status);
            DXGI_ADAPTER_DESC1 desc{};
            check(base->GetDesc1(&desc));
            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            Adapter data;
            check(base.As(&data.adapter));
            data.name = QString::fromWCharArray(desc.Description);
            data.luid = QStringLiteral("0x%1_0x%2").arg(UINT(desc.AdapterLuid.HighPart), 8, 16, QChar('0'))
                                                    .arg(desc.AdapterLuid.LowPart, 8, 16, QChar('0'));
            adapters_.push_back(data);
        }
        if (adapters_.empty()) throw std::runtime_error("no hardware DXGI adapter");
    }

    QJsonObject sample() const
    {
        QJsonArray samples;
        for (const auto &item : adapters_) {
            DXGI_QUERY_VIDEO_MEMORY_INFO local{}, other{};
            check(item.adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local));
            check(item.adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &other));
            samples.append(QJsonObject{{"name", item.name}, {"luid", item.luid}, {"node", 0},
                                       {"localBytes", qint64(local.CurrentUsage)}, {"localBudget", qint64(local.Budget)},
                                       {"nonLocalBytes", qint64(other.CurrentUsage)}, {"nonLocalBudget", qint64(other.Budget)}});
        }
        return {{"pid", qint64(GetCurrentProcessId())}, {"adapters", samples}};
    }

private:
    static void check(HRESULT result)
    {
        if (FAILED(result)) throw std::runtime_error(
            QStringLiteral("DXGI memory query failed (0x%1)").arg(UINT(result), 8, 16, QChar('0')).toStdString());
    }

    struct Adapter {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
        QString name, luid;
    };
    std::vector<Adapter> adapters_;
};

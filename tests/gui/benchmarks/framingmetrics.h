#pragma once

#include "playback/player.h"
#include "video/videowidget.h"

#include <QJsonObject>
#include <QOpenGLFunctions>
#include <QScreen>
#include <stdexcept>
#include <windows.h>
#include <psapi.h>

namespace FramingMetrics {
inline void require(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

inline QString stringProperty(Player &player, const char *name)
{
    auto *raw = mpv_get_property_string(player.handle(), name);
    const auto value = QString::fromUtf8(raw);
    mpv_free(raw);
    return value;
}

inline QJsonObject environment(Player &player, VideoWidget &video)
{
    auto *screen = video.screen();
    const auto pixels = video.framing().viewportPixels;
    video.makeCurrent();
    const auto *renderer = video.context()->functions()->glGetString(GL_RENDERER);
    const QString gpu = QString::fromUtf8(reinterpret_cast<const char *>(renderer));
    video.doneCurrent();
    return {{"qt", qVersion()}, {"mpv", player.runtimeVersion()}, {"hwdec", stringProperty(player, "hwdec-current")},
            {"gpu", gpu}, {"screen", screen->name()}, {"refreshHz", screen->refreshRate()},
            {"windowDpi", int(GetDpiForWindow(reinterpret_cast<HWND>(video.window()->winId())))},
            {"devicePixelRatio", video.devicePixelRatioF()},
            {"viewportWidthPx", pixels.width()}, {"viewportHeightPx", pixels.height()}};
}

inline QJsonObject resources(Player &player, auto mark)
{
    QJsonObject values;
    for (const auto *property : {"frame-drop-count", "decoder-frame-drop-count"}) {
        int64_t count;
        if (mpv_get_property(player.handle(), property, MPV_FORMAT_INT64, &count) >= 0)
            values[property] = qint64(count);
    }
    mark("mpvCounts");
    DWORD handles = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handles)) values["handles"] = int(handles);
    mark("handleCount");
    values["gdi"] = int(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS));
    mark("gdiCount");
    values["user"] = int(GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS));
    mark("userCount");
    PROCESS_MEMORY_COUNTERS_EX memory{};
    memory.cb = sizeof(memory);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory)))
        values["privateBytes"] = qint64(memory.PrivateUsage);
    mark("memoryCount");
    return values;
}

inline QJsonObject resources(Player &player)
{
    return resources(player, [](const char *) {});
}
}

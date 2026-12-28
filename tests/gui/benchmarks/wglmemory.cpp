// Standalone control for threads and presentation. No Qt, libmpv or media files.
// cl /EHsc /std:c++20 /O2 wglmemory.cpp /link user32.lib gdi32.lib opengl32.lib psapi.lib
#include <windows.h>
#include <psapi.h>
#include <GL/gl.h>

#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {

void require(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}

int number(std::wstring_view text)
{
    require(!text.empty() && text.size() <= 3, "expected a number");
    int value = 0;
    for (auto c : text) {
        require(c >= L'0' && c <= L'9', "expected decimal digits");
        value = 10 * value + (c - L'0');
    }
    return value;
}

void dispatchFor(DWORD duration)
{
    const auto until = GetTickCount64() + duration;
    MSG msg{};
    for (;;) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            require(msg.message != WM_QUIT, "window closed");
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        const auto now = GetTickCount64();
        if (now >= until) return;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, DWORD(until - now), QS_ALLINPUT);
    }
}

struct Window {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND handle = nullptr;
    HDC dc = nullptr;
    HGLRC context = nullptr;
    int swaps = 0;

    void open(bool useGl)
    {
        WNDCLASSW wc{};
        wc.style = CS_OWNDC;
        wc.hInstance = instance;
        wc.lpfnWndProc = DefWindowProcW;
        wc.lpszClassName = L"ZopanaMemoryControl";
        require(RegisterClassW(&wc), "window class");
        handle = CreateWindowW(wc.lpszClassName, L"OpenGL memory control", WS_OVERLAPPEDWINDOW,
                               0, 0, 960, 540, nullptr, nullptr, instance, nullptr);
        require(handle != nullptr, "window creation");
        ShowWindow(handle, SW_SHOWNOACTIVATE);
        UpdateWindow(handle);
        if (!useGl) return;
        dc = GetDC(handle);
        require(dc != nullptr, "device context");
        PIXELFORMATDESCRIPTOR format{};
        format.nSize = sizeof(format);
        format.nVersion = 1;
        format.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        format.iPixelType = PFD_TYPE_RGBA;
        format.cColorBits = 32;
        const int index = ChoosePixelFormat(dc, &format);
        require(index > 0 && SetPixelFormat(dc, index, &format), "WGL pixel format");
        context = wglCreateContext(dc);
        require(context && wglMakeCurrent(dc, context), "WGL context");
    }

    void paint(bool present)
    {
        require(wglMakeCurrent(dc, context), "activate context");
        glClearColor(.1f, .2f, .3f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glFlush();
        require(glGetError() == GL_NO_ERROR, "GL clear");
        if (present) {
            require(SwapBuffers(dc), "WGL swap");
            ++swaps;
        }
        require(wglMakeCurrent(nullptr, nullptr), "release context");
    }

    void close()
    {
        if (context) {
            wglMakeCurrent(nullptr, nullptr);
            require(wglDeleteContext(context), "delete context");
        }
        if (dc) ReleaseDC(handle, dc);
        require(DestroyWindow(handle), "destroy window");
        require(UnregisterClassW(L"ZopanaMemoryControl", instance), "window class still in use");
    }
};

void sample(FILE *out, int round, int joined, int swaps, ULONGLONG start)
{
    const auto elapsed = GetTickCount64() - start;
    auto process = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS_EX usage{};
    usage.cb = sizeof(usage);
    DWORD handles = 0;
    require(GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&usage), sizeof(usage))
            && GetProcessHandleCount(process, &handles), "process accounting");
    SIZE_T largest = 0, committed = 0;
    MEMORY_BASIC_INFORMATION region{};
    for (ULONG_PTR address = 0; VirtualQuery(reinterpret_cast<void *>(address), &region, sizeof(region));
         address = ULONG_PTR(region.BaseAddress) + region.RegionSize) {
        if (region.Type != MEM_PRIVATE || region.State != MEM_COMMIT) continue;
        committed += region.RegionSize;
        if (region.RegionSize > largest) largest = region.RegionSize;
    }
    require(largest && usage.PrivateUsage && usage.WorkingSetSize, "missing memory counts");
    std::fprintf(out, "%d,%d,%d,%llu,%zu,%zu,%zu,%zu,%lu,%lu,%lu\n", round, joined, swaps,
                 elapsed, usage.PrivateUsage, usage.WorkingSetSize, committed, largest,
                 handles, GetGuiResources(process, GR_GDIOBJECTS), GetGuiResources(process, GR_USEROBJECTS));
    require(std::fflush(out) == 0, "save memory counts");
}
} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        require(argc == 5, "expected mode, worker count, rounds and new CSV path");
        const std::wstring_view mode = argv[1];
        const int workers = number(argv[2]), rounds = number(argv[3]);
        const bool halfway = mode == L"halfway" || mode == L"twice";
        const bool preheat = mode == L"idle" || mode == L"draw" || mode == L"present" || mode == L"twice";
        require(mode == L"plain" || mode == L"idle" || mode == L"draw" || mode == L"present" ||
                mode == L"never" || halfway, "unknown mode");
        require(workers <= 32 && rounds >= 32 && rounds <= 512 && rounds % 4 == 0, "invalid count");
        require(!halfway || rounds % 8 == 0, "midpoint must be a checkpoint");
        const std::unique_ptr<FILE, decltype(&fclose)> out(_wfopen(argv[4], L"wx"), &fclose);
        require(bool(out), "use a new output file");
        Window window;
        window.open(mode != L"plain");
        if (window.context) {
            const auto *renderer = glGetString(GL_RENDERER), *version = glGetString(GL_VERSION);
            require(renderer && version, "missing renderer");
            std::fprintf(out.get(), "GL\t%s\t%s\n", reinterpret_cast<const char *>(renderer),
                         reinterpret_cast<const char *>(version));
            window.paint(preheat);
        } else {
            std::fputs("GDI\n", out.get());
        }
        std::fputs("round,joined,swaps,ms,privateBytes,workingSet,privateRegions,largest,handles,gdi,user\n", out.get());
        dispatchFor(3300);
        std::vector<std::jthread> threads;
        threads.reserve(workers);
        int joined = 0;
        const auto begin = GetTickCount64();
        const auto record = [&](int i) { sample(out.get(), i, joined, window.swaps, begin); };
        record(0);
        for (int i = 1; i <= rounds; ++i) {
            const auto start = GetTickCount64();
            for (int j = 0; j < workers; ++j) threads.emplace_back([] { Sleep(2); });
            for (auto &worker : threads) {
                worker.join();
                ++joined;
            }
            threads.clear();
            // The midpoint swap follows the first half of worker exits.
            if (window.context && mode != L"idle")
                window.paint(mode == L"present" || (halfway && i == rounds / 2));
            const auto elapsed = GetTickCount64() - start;
            dispatchFor(elapsed < 50 ? DWORD(50 - elapsed) : 0);
            require(IsWindowVisible(window.handle), "window disappeared");
            if (i % 4 == 0) record(i);
        }
        dispatchFor(3000);
        record(-1);
        window.close();
        dispatchFor(3000);
        record(-2);
        require(joined == rounds * workers && !GetModuleHandleW(L"Qt6Core.dll")
                && !GetModuleHandleW(L"libmpv-2.dll"), "unexpected workers or runtime");
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "WGL probe: %s\n", error.what());
        return 1;
    }
}

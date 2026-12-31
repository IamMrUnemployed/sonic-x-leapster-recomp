#include "../pixel3.hpp"
// Phase 5: Native PC Application for Leapster Sonic X (Win32 + GDI + WinMM waveOut)
// Executes statically recompiled ARCompact BIOS & Cartridge code natively at 60 FPS
// with aspect-ratio preserving nearest-neighbor upscaling, 32 kHz low-latency audio,
// full keyboard controls (D-Pad, A, B, Pause, Hint, Home), and direct mouse stylus input.

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>

#include "runtime/arc_cpu.h"
#include "hw/leapster_hw.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

static constexpr int LCD_W = 160;
static constexpr int LCD_H = 160;
static constexpr int DEFAULT_SCALE = 6; // 960 x 960 default client area
static constexpr uint64_t CPU_HZ = 48000000ULL;
static constexpr uint64_t CYCLES_PER_FRAME = CPU_HZ / 60ULL; // 800,000 cycles per 60 Hz frame

// Audio streaming constants (32 kHz mono 16-bit PCM)
static constexpr int AUDIO_SAMPLE_RATE = 32000;
static constexpr int AUDIO_NUM_BUFFERS = 6;
static constexpr int AUDIO_BUFFER_SAMPLES = 534; // ~16.7 ms per buffer

struct AppState {
    HWND hwnd = nullptr;
    bool running = true;
    bool fullscreen = false;
    WINDOWPLACEMENT wp_prev = { sizeof(WINDOWPLACEMENT) };

    std::unique_ptr<LeapsterHW> hw;
    std::unique_ptr<ArcCpu> cpu;

    // 160x160 32-bit XRGB framebuffer
    uint32_t fb[LCD_W * LCD_H]{};
    BITMAPINFO bmi{};

    // Viewport rectangle inside client window for aspect-ratio preserving upscale
    int view_x = 0;
    int view_y = 0;
    int view_w = LCD_W * DEFAULT_SCALE;
    int view_h = LCD_H * DEFAULT_SCALE;

    // Input states
    bool key_up = false;
    bool key_down = false;
    bool key_left = false;
    bool key_right = false;
    bool key_a = false;
    bool key_b = false;
    bool key_pause = false;
    bool key_hint = false;
    bool key_home = false;

    int mouse_lcd_x = 80;
    int mouse_lcd_y = 80;
    bool mouse_touching = false;

    // WinMM waveOut ring buffer
    HWAVEOUT hWaveOut = nullptr;
    WAVEHDR waveHeaders[AUDIO_NUM_BUFFERS]{};
    std::vector<int16_t> waveBuffers[AUDIO_NUM_BUFFERS];
    std::vector<int16_t> pendingAudio;
    int nextWaveBuf = 0;
};

static AppState g_app;

static void update_buttons() {
    if (!g_app.hw) return;
    // Active-low mask: 1 = released, 0 = pressed
    // Right: 0x00000080, Down: 0x00000100, Left: 0x00000200, Up: 0x80000000
    // B:     0x00002000, A:    0x00004000, Pause:0x04000000, Hint: 0x10000000, Home: 0x20000000
    uint32_t mask = 0xb703e380u;
    if (g_app.key_right) mask &= ~0x00000080u;
    if (g_app.key_down)  mask &= ~0x00000100u;
    if (g_app.key_left)  mask &= ~0x00000200u;
    if (g_app.key_up)    mask &= ~0x80000000u;
    if (g_app.key_b)     mask &= ~0x00002000u;
    if (g_app.key_a)     mask &= ~0x00004000u;
    if (g_app.key_pause) mask &= ~0x04000000u;
    if (g_app.key_hint)  mask &= ~0x10000000u;
    if (g_app.key_home)  mask &= ~0x20000000u;
    g_app.hw->set_buttons(mask);
}

static void update_touch_from_client(int client_x, int client_y, bool touching) {
    if (!g_app.hw) return;
    int vw = std::max(1, g_app.view_w);
    int vh = std::max(1, g_app.view_h);
    if(client_x<g_app.view_x || client_x>=g_app.view_x+vw ||
       client_y<g_app.view_y || client_y>=g_app.view_y+vh)touching=false;
    int lx = ((client_x - g_app.view_x) * LCD_W) / vw;
    int ly = ((client_y - g_app.view_y) * LCD_H) / vh;
    lx = std::clamp(lx, 0, LCD_W - 1);
    ly = std::clamp(ly, 0, LCD_H - 1);
    g_app.mouse_lcd_x = lx;
    g_app.mouse_lcd_y = ly;
    g_app.mouse_touching = touching;
    g_app.hw->set_touch_screen(lx, ly, touching);
}

static void toggle_fullscreen(HWND hwnd) {
    DWORD style = GetWindowLong(hwnd, GWL_STYLE);
    if (!g_app.fullscreen) {
        MONITORINFO mi = { sizeof(mi) };
        if (GetWindowPlacement(hwnd, &g_app.wp_prev) &&
            GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLong(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd, HWND_TOP,
                         mi.rcMonitor.left, mi.rcMonitor.top,
                         mi.rcMonitor.right - mi.rcMonitor.left,
                         mi.rcMonitor.bottom - mi.rcMonitor.top,
                         SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_app.fullscreen = true;
        }
    } else {
        SetWindowLong(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd, &g_app.wp_prev);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_app.fullscreen = false;
    }
}

static bool init_audio() {
    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = AUDIO_SAMPLE_RATE;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = (wfx.nChannels * wfx.wBitsPerSample) / 8;
    wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;

    if (waveOutOpen(&g_app.hWaveOut, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        g_app.hWaveOut = nullptr;
        return false;
    }

    for (int i = 0; i < AUDIO_NUM_BUFFERS; ++i) {
        g_app.waveBuffers[i].assign(AUDIO_BUFFER_SAMPLES, 0);
        std::memset(&g_app.waveHeaders[i], 0, sizeof(WAVEHDR));
        g_app.waveHeaders[i].lpData = reinterpret_cast<LPSTR>(g_app.waveBuffers[i].data());
        g_app.waveHeaders[i].dwBufferLength = AUDIO_BUFFER_SAMPLES * sizeof(int16_t);
        waveOutPrepareHeader(g_app.hWaveOut, &g_app.waveHeaders[i], sizeof(WAVEHDR));
        g_app.waveHeaders[i].dwFlags |= WHDR_DONE;
    }
    return true;
}

static void shutdown_audio() {
    if (!g_app.hWaveOut) return;
    waveOutReset(g_app.hWaveOut);
    for (int i = 0; i < AUDIO_NUM_BUFFERS; ++i) {
        waveOutUnprepareHeader(g_app.hWaveOut, &g_app.waveHeaders[i], sizeof(WAVEHDR));
    }
    waveOutClose(g_app.hWaveOut);
    g_app.hWaveOut = nullptr;
}

static void pump_audio() {
    if (!g_app.hw) return;
    std::vector<int16_t> frame_samples;
    g_app.hw->sound().drain_audio_samples(frame_samples);
    if (!g_app.hWaveOut) return;

    g_app.pendingAudio.insert(g_app.pendingAudio.end(), frame_samples.begin(), frame_samples.end());
    // Cap latency if buffer grows too large
    if (g_app.pendingAudio.size() > AUDIO_BUFFER_SAMPLES * AUDIO_NUM_BUFFERS) {
        g_app.pendingAudio.erase(g_app.pendingAudio.begin(),
                                 g_app.pendingAudio.end() - AUDIO_BUFFER_SAMPLES * 2);
    }

    while (g_app.pendingAudio.size() >= AUDIO_BUFFER_SAMPLES) {
        WAVEHDR& hdr = g_app.waveHeaders[g_app.nextWaveBuf];
        if (!(hdr.dwFlags & WHDR_DONE)) {
            break; // All audio buffers currently in flight
        }
        std::memcpy(g_app.waveBuffers[g_app.nextWaveBuf].data(),
                    g_app.pendingAudio.data(),
                    AUDIO_BUFFER_SAMPLES * sizeof(int16_t));
        g_app.pendingAudio.erase(g_app.pendingAudio.begin(),
                                 g_app.pendingAudio.begin() + AUDIO_BUFFER_SAMPLES);

        hdr.dwFlags &= ~WHDR_DONE;
        hdr.dwBufferLength = AUDIO_BUFFER_SAMPLES * sizeof(int16_t);
        waveOutWrite(g_app.hWaveOut, &hdr, sizeof(WAVEHDR));
        g_app.nextWaveBuf = (g_app.nextWaveBuf + 1) % AUDIO_NUM_BUFFERS;
    }
}

static void handle_key(WPARAM vk, bool down) {
    if (down && vk == VK_F11) {
        toggle_fullscreen(g_app.hwnd);
        return;
    }
    if (down && vk == VK_ESCAPE && g_app.fullscreen) {
        toggle_fullscreen(g_app.hwnd);
        return;
    }
    switch (vk) {
    case VK_UP:
    case 'W': g_app.key_up = down; break;
    case VK_DOWN:
    case 'S': g_app.key_down = down; break;
    case VK_LEFT:
    case 'A': g_app.key_left = down; break;
    case VK_RIGHT:
    case 'D': g_app.key_right = down; break;

    // A Button (Jump / Action 1)
    case VK_SPACE:
    case 'Z':
    case 'J': g_app.key_a = down; break;

    // B Button (Action 2 / Back)
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case 'X':
    case 'K': g_app.key_b = down; break;

    // Pause Button
    case VK_RETURN:
    case 'P': g_app.key_pause = down; break;

    // Hint Button
    case 'H':
    case 'C': g_app.key_hint = down; break;

    // Home Button
    case VK_BACK:
    case VK_HOME: g_app.key_home = down; break;
    default: break;
    }
    update_buttons();
}

#include "../live.hpp"
static void recompute_viewport(HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int cw = std::max<int>(1, rc.right - rc.left);
    int ch = std::max<int>(1, rc.bottom - rc.top);
    int side = std::min(cw, ch);
    g_app.view_w = side;
    g_app.view_h = side;
    g_app.view_x = (cw - g_app.view_w) / 2;
    g_app.view_y = (ch - g_app.view_h) / 2;
}


void refreshTextures();
static constexpr auto titleText="Sonic X (LeapFrog Leapster) | Arrows/WASD: Move | Space/Z: Jump | Shift/X: Back | Mouse: Stylus";
// Diffuse the outer LCD columns into a noninteractive surround.
static void ambient(HDC dc,int left,int width,int height,bool right){
    if(width<=0 || height<=0)return;
    constexpr int W=40,H=80;
    uint32_t pixels[W*H]={};
    for(int c=0;c<=16;c+=8){
        int sum[LCD_H+1][49]={};
        for(int y=0;y<LCD_H;y++){
            int row=0;
            for(int x=0;x<48;x++){
                row+=(g_app.fb[y*LCD_W+(right?LCD_W-1-x:x)]>>c)&255;
                sum[y+1][x+1]=sum[y][x+1]+row;
            }
        }
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int radius=5+x, n=6+x;
            int a=std::max(0,2*y-radius), b=std::min(int(LCD_H),2*y+radius+2);
            int color=(sum[b][n]-sum[a][n])*(90-x)/(100*n*(b-a));
            pixels[y*W+(right?x:W-1-x)]|=uint32_t(color)<<c;
        }
    }
    BITMAPINFO info=g_app.bmi;
    info.bmiHeader.biWidth=W;
    info.bmiHeader.biHeight=-H;
    info.bmiHeader.biSizeImage=sizeof(pixels);
    SetStretchBltMode(dc,HALFTONE);
    SetBrushOrgEx(dc,0,0,nullptr);
    StretchDIBits(dc,left,0,width,height,0,0,W,H,pixels,&info,DIB_RGB_COLORS,SRCCOPY);
}
static void paint_window(HWND hwnd, HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    int cw = rc.right - rc.left;
    int ch = rc.bottom - rc.top;

    // Fill letterbox / pillarbox borders with black
    if(screenConfig.fill && cw>g_app.view_w){
        int right=g_app.view_x+g_app.view_w;
        ambient(hdc,0,g_app.view_x,ch,false);
        ambient(hdc,right,cw-right,ch,true);
    }else if (cw > g_app.view_w) {
        PatBlt(hdc, 0, 0, g_app.view_x, ch, BLACKNESS);
        PatBlt(hdc, g_app.view_x + g_app.view_w, 0, cw - (g_app.view_x + g_app.view_w), ch, BLACKNESS);
    }
    if (ch > g_app.view_h) {
        PatBlt(hdc, 0, 0, cw, g_app.view_y, BLACKNESS);
        PatBlt(hdc, 0, g_app.view_y + g_app.view_h, cw, ch - (g_app.view_y + g_app.view_h), BLACKNESS);
    }

    SetStretchBltMode(hdc, COLORONCOLOR);
    if(cw<=0 || ch<=0)return;
    static uint32_t previous[LCD_W*LCD_H];
    static int cachedScale=0,cachedSize=0;
    static std::vector<uint32_t> filtered,intermediate;
    const int scale=quality>0?quality:1;
    const int side=std::min(std::max(g_app.view_w,g_app.view_h),LCD_W*scale);
    // Compute just the visible samples of the last 2x pass for large factors.
    const bool sample=scale>=6 && side<LCD_W*scale;
    const int size=sample?side:LCD_W*scale;
    if(scale>1 && (cachedScale!=scale || cachedSize!=size ||
                    std::memcmp(previous,g_app.fb,sizeof(previous))!=0)){
        filtered.resize(size_t(size)*size);
        auto sharp=detail(g_app.fb,LCD_W,LCD_H,false);
        if(!sample)scalePixels(sharp,LCD_W,LCD_H,filtered.data(),scale);
        else{
            int n=LCD_W*scale/2;
            intermediate.resize(n*n);
            scalePixels(sharp,LCD_W,LCD_H,intermediate.data(),scale/2);
            static std::vector<int> coords;
            coords.resize(size);
            for(int i=0;i<size;i++)coords[i]=((2*i+1)*n)/size;
            for(int y=0;y<size;y++){
                int v=coords[y],row=v/2;
                const auto mid=intermediate.data()+row*n;
                const auto up=row?mid-n:mid,down=row+1<n?mid+n:mid;
                const auto vertical=(v&1)?down:up;
                for(int x=0;x<size;x++){
                    int u=coords[x],col=u/2;
                    auto e=mid[col],l=col?mid[col-1]:e,r=col+1<n?mid[col+1]:e;
                    auto edge=(u&1)?r:l;
                    filtered[y*size+x]=(l!=r && up[col]!=down[col] && edge==vertical[col])?edge:e;
                }
            }
        }
        cachedScale=scale;cachedSize=size;
        std::memcpy(previous,g_app.fb,sizeof(previous));
    }
    BITMAPINFO info=g_app.bmi;
    info.bmiHeader.biWidth=size;
    info.bmiHeader.biHeight=-size;
    info.bmiHeader.biSizeImage=size*size*4;
    StretchDIBits(hdc,g_app.view_x,g_app.view_y,g_app.view_w,g_app.view_h,
                  0,0,size,size,scale>1?filtered.data():g_app.fb,&info,DIB_RGB_COLORS,SRCCOPY);
}

static void flush_save();

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SIZE:
        recompute_viewport(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_window(hwnd, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SYSKEYDOWN:
    case WM_KEYDOWN:
            if(wParam==VK_F10){
                if(!(lParam & (1L<<30))){
                    screenConfig.toggle();
                    recompute_viewport(hwnd);
                    showMode(hwnd,titleText);
                }
                return 0;
            }
            if(wParam==VK_F12){
                if(!(lParam & (1L<<30))){
                    nextScale();
                    
                    showMode(hwnd,titleText,true);
                }
                return 0;
            }
        handle_key(wParam, true);
        return 0;

    case WM_KEYUP:
    case WM_SYSKEYUP:
        handle_key(wParam, false);
        return 0;

    case WM_LBUTTONDOWN:
        SetCapture(hwnd);
        update_touch_from_client(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), true);
        return 0;

    case WM_MOUSEMOVE:
        if (g_app.mouse_touching || (wParam & MK_LBUTTON)) {
            update_touch_from_client(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), true);
        } else {
            update_touch_from_client(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), false);
        }
        return 0;

    case WM_LBUTTONUP:
        ReleaseCapture();
        update_touch_from_client(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), false);
        return 0;

    case WM_KILLFOCUS:
        g_app.key_up = g_app.key_down = g_app.key_left = g_app.key_right = false;
        g_app.key_a = g_app.key_b = g_app.key_pause = g_app.key_hint = g_app.key_home = false;
        g_app.mouse_touching = false;
        update_buttons();
        if (g_app.hw) g_app.hw->set_touch_screen(g_app.mouse_lcd_x, g_app.mouse_lcd_y, false);
        return 0;

    case WM_ENDSESSION:
        if (wParam) flush_save();
        return 0;

    case WM_CLOSE:
        flush_save();
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        g_app.running = false;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static bool file_exists(const std::string& p) {
    DWORD attr = GetFileAttributesA(p.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
}

static std::string get_exe_dir() {
    char buf[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return ".";
    std::string s(buf, len);
    size_t pos = s.find_last_of("\\/");
    return (pos != std::string::npos) ? s.substr(0, pos) : ".";
}

static std::string find_asset(const std::vector<std::string>& rel_candidates) {
    std::string exe_dir = get_exe_dir();
    for (const auto& rel : rel_candidates) {
        if (file_exists(rel)) return rel;
        std::string from_exe = exe_dir + "\\" + rel;
        if (file_exists(from_exe)) return from_exe;
    }
    return rel_candidates.front();
}

// Save file: "<exe folder>\saves\SonicX.sav" (portable). If that folder is not
// writable (e.g. Program Files), fall back to "%APPDATA%\SonicX_PC_Port\SonicX.sav".
static std::string g_save_path;

static bool dir_writable(const std::string& dir) {
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string probe = dir + "\\.write_test";
    HANDLE h = CreateFileA(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static std::string resolve_save_path() {
    std::string dir = get_exe_dir() + "\\saves";
    if (dir_writable(dir)) return dir + "\\SonicX.sav";
    char appdata[MAX_PATH]{};
    DWORD n = GetEnvironmentVariableA("APPDATA", appdata, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        std::string d2 = std::string(appdata) + "\\SonicX_PC_Port";
        if (dir_writable(d2)) return d2 + "\\SonicX.sav";
    }
    return "SonicX.sav";
}

static void flush_save() {
    if (g_app.hw && !g_save_path.empty()) g_app.hw->save_save(g_save_path);
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int nCmdShow) {
    timeBeginPeriod(1);
    bool verify_mode = (lpCmdLine && std::strstr(lpCmdLine, "--verify-win32") != nullptr);

    // Resolve paths whether launched from project root, recomp/ folder, or Explorer
    std::string bios_path = find_asset({ "recomp/data/bios.bin", "data/bios.bin", "../recomp/data/bios.bin" });
    std::string cart_path = find_asset({ "Sonic X (USA).bin", "../Sonic X (USA).bin" });
    std::string nvram_path = find_asset({ "recomp/data/nvram.bin", "data/nvram.bin", "../recomp/data/nvram.bin" });

    g_app.hw = std::make_unique<LeapsterHW>();
    g_app.cpu = std::make_unique<ArcCpu>();

    if (!g_app.hw->load_bios(bios_path)) {
        MessageBoxA(nullptr, ("Failed to load Leapster BIOS: " + bios_path).c_str(), "Sonic X Native Port", MB_ICONERROR);
        return 1;
    }
    if (!g_app.hw->load_cart(cart_path)) {
        MessageBoxA(nullptr, ("Failed to load Sonic X ROM: " + cart_path).c_str(), "Sonic X Native Port", MB_ICONERROR);
        return 1;
    }
    g_app.hw->load_nvram(nvram_path);
    g_save_path = resolve_save_path();
    g_app.hw->load_save(g_save_path); // restores game progress (overrides nvram.bin defaults)
    g_app.hw->attach_cpu(g_app.cpu.get());
    g_app.cpu->reset(g_app.hw.get());

    // Configure top-down 32-bit DIB header for 160x160 framebuffer
    g_app.bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    g_app.bmi.bmiHeader.biWidth = LCD_W;
    g_app.bmi.bmiHeader.biHeight = -LCD_H; // top-down
    g_app.bmi.bmiHeader.biPlanes = 1;
    g_app.bmi.bmiHeader.biBitCount = 32;
    g_app.bmi.bmiHeader.biCompression = BI_RGB;

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(WNDCLASSEXA);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = LoadIconA(hInstance, MAKEINTRESOURCEA(1));
    wc.hIconSm = LoadIconA(hInstance, MAKEINTRESOURCEA(1));
    if (!wc.hIcon) wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hCursor = LoadCursor(nullptr, IDC_CROSS); // Crosshair stylus cursor
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = "SonicXLeapsterNativeWnd";
    RegisterClassExA(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT wr = { 0, 0, LCD_W * DEFAULT_SCALE, screenConfig.fill?540:LCD_H * DEFAULT_SCALE };
    AdjustWindowRect(&wr, style, FALSE);

    g_app.hwnd = CreateWindowExA(
        0, wc.lpszClassName,
        "Sonic X (Leapster Native PC Port - 60 FPS | Arrows/WASD: Move | Space/Z: Jump (A) | Shift/Ctrl/X: B | Mouse: Stylus | F11: Fullscreen)",
        style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInstance, nullptr);

    if (!g_app.hwnd) return 1;
    showMode(g_app.hwnd,titleText);

    recompute_viewport(g_app.hwnd);
    ShowWindow(g_app.hwnd, nCmdShow);
    UpdateWindow(g_app.hwnd);

    init_audio();

    LARGE_INTEGER freq{}, last_time{}, now_time{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&last_time);
    const double target_frame_sec = 1.0 / 60.0;

    HDC hdc = GetDC(g_app.hwnd);
    int frame_counter = 0;

    while (g_app.running) {
        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_app.running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!g_app.running) break;

        // Execute 1/60th second (800,000 cycles at 48 MHz) of recompiled ARCompact code
        g_app.cpu->run_cycles(CYCLES_PER_FRAME);

        // Render 160x160 VRAM framebuffer and blit upscaled to window
        g_app.hw->render_frame(g_app.fb);
        bool present=verify_mode || shouldPresent(frame_counter,60);
        if(present)paint_window(g_app.hwnd, hdc);
        recordFrame(g_app.hwnd,titleText,present && !IsIconic(g_app.hwnd));

        // Stream 32 kHz audio
        pump_audio();

        // Auto-save ~1 s (48M cycles) after the game finishes writing its EEPROM
        if (g_app.hw->save_dirty() &&
            g_app.cpu->total_cycles - g_app.hw->last_save_write_cycle() > 48000000ULL) {
            flush_save();
        }

        frame_counter++;
        if (verify_mode && frame_counter >= 180) {
            FILE* vf = std::fopen("recomp/win32_verify.txt", "w");
            if (vf) {
                std::fprintf(vf, "HWND=%p frames=%d pc=0x%08x fmt=0x%08x dmas=%u\n",
                             (void*)g_app.hwnd, frame_counter, g_app.cpu->pc,
                             g_app.hw->display_format(), g_app.hw->dma_count());
                std::fclose(vf);
            }
            break;
        }

        // Precision 60 FPS frame pacing
        QueryPerformanceCounter(&now_time);
        double elapsed = double(now_time.QuadPart - last_time.QuadPart) / double(freq.QuadPart);
        if (elapsed < target_frame_sec) {
            double rem_ms = (target_frame_sec - elapsed) * 1000.0;
            if (rem_ms > 2.0) {
                Sleep(static_cast<DWORD>(rem_ms - 1.0));
            }
            do {
                QueryPerformanceCounter(&now_time);
                elapsed = double(now_time.QuadPart - last_time.QuadPart) / double(freq.QuadPart);
            } while (elapsed < target_frame_sec);
        }
        last_time = now_time;
    }

    ReleaseDC(g_app.hwnd, hdc);
    shutdown_audio();
    g_app.hw->save_nvram(nvram_path);
    flush_save();
    timeEndPeriod(1);
    return 0;
}

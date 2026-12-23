#include "audio.h"
#include <commctrl.h>
#include <shlwapi.h>
#include <random>

namespace {
constexpr wchar_t regPath[] = L"Software\\AudioDetectionTool";
enum Id { Target = 101, Refresh, Key, Threshold, Save, Defaults, Note, Start, Stop, State, Meter, Level, Log };
HWND window, target;
DWORD pid;
HFONT font, title;
int dpi;
Settings settings;
Audio audio;
Cycle cycle;
enum class Mode { Idle, Connecting, Running };
Mode mode = Mode::Idle;
ULONGLONG started, lastDisplay;
double recent;
std::mt19937 rng;
struct WindowInfo { HWND handle; DWORD process; };
std::vector<WindowInfo> targets;

HWND item(int id) { return GetDlgItem(window, id); }
void text(int id, const std::wstring& value) { SetWindowTextW(item(id), value.c_str()); }
std::wstring field(int id) {
    wchar_t value[64]{};
    GetWindowTextW(item(id), value, 64);
    return value;
}
void logEvent(const std::wstring& message) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[32];
    swprintf(stamp, 32, L"%02u:%02u:%02u    ", t.wHour, t.wMinute, t.wSecond);
    auto list = item(Log);
    if (SendMessageW(list, LB_GETCOUNT, 0, 0) >= 120) SendMessageW(list, LB_DELETESTRING, 0, 0);
    auto idx = SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)(stamp + message).c_str());
    SendMessageW(list, LB_SETTOPINDEX, idx, 0);
}
void showSettings(const Settings& s) {
    text(Key, s.key);
    text(Threshold, s.threshold);
}
void load() {
    wchar_t data[80]{};
    DWORD bytes = sizeof(data);
    if (RegGetValueW(HKEY_CURRENT_USER, regPath, L"Settings", RRF_RT_REG_SZ, nullptr,
                     data, &bytes) == ERROR_SUCCESS) {
        std::wstring value(data);
        auto sep = value.find(L'|');
        if (sep != value.npos) parse(value.substr(0,sep), value.substr(sep+1), settings);
    }
    showSettings(settings);
    text(Note, L"快捷键支持单个字母、数字或空格 (Space)，阈值范围 0 到 1。");
}
bool read(Settings& result) {
    if (parse(field(Key), field(Threshold), result)) return true;
    text(Note, L"输入有误，请填写单个字母、数字或空格，阈值须在 0 到 1 之间。");
    return false;
}
void save() {
    Settings s;
    if (!read(s)) return;
    std::wstring value = s.key + L"|" + s.threshold;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, regPath, L"Settings", REG_SZ, value.c_str(),
                        DWORD((value.size()+1)*sizeof(wchar_t))) != ERROR_SUCCESS) {
        text(Note, L"保存失败，请检查当前账户的设置写入权限。");
        return;
    }
    settings = s;
    showSettings(s);
    text(Note, L"已保存快捷键 " + s.key + L" 和阈值 " + s.threshold + L"，下次启动自动加载。");
}

BOOL CALLBACK addWindow(HWND w, LPARAM) {
    DWORD id = 0;
    GetWindowThreadProcessId(w, &id);
    if (!id || id == GetCurrentProcessId() || !IsWindowVisible(w) ||
        (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
    wchar_t name[256];
    if (!GetWindowTextW(w, name, 256)) return TRUE;
    std::wstring label = std::wstring(name) + L"  [" + std::to_wstring(id) + L"]";
    LRESULT index = SendMessageW(item(Target), CB_ADDSTRING, 0, (LPARAM)label.c_str());
    if (index >= 0) {
        targets.push_back({w,id});
        if (StrStrIW(name,L"World of Warcraft") || wcsstr(name,L"魔兽世界") || !_wcsicmp(name,L"Wow"))
            SendMessageW(item(Target), CB_SETCURSEL, index, 0);
    }
    return TRUE;
}
void refresh() {
    SendMessageW(item(Target), CB_RESETCONTENT, 0, 0);
    targets.clear();
    EnumWindows(addWindow, 0);
    text(State, targets.empty() ? L"请打开目标应用，再点刷新" : L"请选择目标窗口，然后启动");
}
bool validTarget() {
    DWORD owner = 0;
    return IsWindow(target) && GetWindowThreadProcessId(target, &owner) && owner == pid;
}
bool pressKey() {
    if (!validTarget()) return false;
    DWORD scan = MapVirtualKeyW(settings.vk, MAPVK_VK_TO_VSC);
    LPARAM down = 1 | (scan << 16);
    return PostMessageW(target, WM_KEYDOWN, settings.vk, down) &&
           PostMessageW(target, WM_KEYUP, settings.vk, down | 0xc0000000u);
}
void controls(bool active) {
    for (int id : {Start,Refresh,Target}) EnableWindow(item(id), !active);
    EnableWindow(item(Stop), active);
}
void stop(const wchar_t* message) {
    mode = Mode::Idle;
    KillTimer(window, 1);
    audio.close();
    controls(false);
    text(State, message);
    logEvent(message);
    text(Level, L"0.0000");
    SendMessageW(item(Meter), PBM_SETPOS, 0, 0);
}
void start() {
    if (mode != Mode::Idle || !read(settings)) return;
    auto index = SendMessageW(item(Target), CB_GETCURSEL, 0, 0);
    if (index < 0 || size_t(index) >= targets.size()) {
        text(State, L"请先选择目标窗口");
        return;
    }
    target = targets[index].handle;
    pid = targets[index].process;
    if (!validTarget()) { stop(L"目标窗口已关闭，请刷新"); return; }
    controls(true);
    mode = Mode::Connecting;
    text(State, L"正在连接目标音频…");
    started = GetTickCount64();
    audio.begin(pid);
    if (!SetTimer(window, 1, 16, nullptr)) stop(L"无法启动定时器");
}
void tick() {
    if (mode == Mode::Idle) return;
    ULONGLONG now = GetTickCount64();
    if (!validTarget()) { stop(L"目标窗口已关闭，已停止"); return; }
    if (mode == Mode::Connecting) {
        if (audio.pending()) {
            if (now - started > 8000) stop(L"连接音频超时，请重试");
            return;
        }
        if (!audio.finish(pid)) { stop(L"无目标音频，请播放声音后重试"); return; }
        mode = Mode::Running;
        cycle.start(now);
        recent = 0;
        lastDisplay = 0;
        logEvent(audio.isPeak() ? L"已连接进程峰值模式，阈值可能需要调高" : L"已连接进程音频，使用 RMS 音量");
        text(State, L"已连接，2 秒后按键");
        return;
    }
    double level;
    if (!audio.read(level)) { stop(L"音频中断，请重新启动"); return; }
    recent = std::max(level, recent);
    if (now - lastDisplay >= 100) {
        wchar_t value[32];
        swprintf(value, 32, L"%.4f", recent);
        text(Level, value);
        SendMessageW(item(Meter), PBM_SETPOS, WPARAM(recent*1000), 0);
        recent = 0;
        lastDisplay = now;
    }
    auto before = cycle.phase;
    if (!cycle.step(now, level, settings.level, std::uniform_int_distribution<unsigned>(1000,3000)(rng))) return;
    if (!pressKey()) { stop(L"发送失败，请检查窗口与权限"); return; }
    const wchar_t* event = cycle.phase == Cycle::Cooldown ? L"声音超过阈值" :
                           before == Cycle::Listening ? L"监听超时" : L"开始监听";
    logEvent(std::wstring(event) + L"，已发送 " + settings.key);
    text(State, cycle.phase == Cycle::Cooldown ? L"已触发，等待下一轮" : L"正在监听目标音频");
}

int px(int x) { return MulDiv(x,dpi,96); }
void control(int id, const wchar_t* type, const wchar_t* label, int x,int y,int w,int h,DWORD style=0) {
    HWND child = CreateWindowExW(0,type,label,WS_CHILD|WS_VISIBLE|style,px(x),px(y),px(w),px(h),
                                  window,(HMENU)INT_PTR(id),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(child,WM_SETFONT,(WPARAM)(id==1 ? title : font),TRUE);
}
void setup() {
    font = CreateFontW(-px(15),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    title = CreateFontW(-px(22),0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    control(1,L"STATIC",L"音频检测",22,16,180,34);
    control(State,L"STATIC",L"",199,22,341,27,SS_RIGHT);
    control(2,L"STATIC",L"目标窗口",22,68,74,25);
    control(Target,L"COMBOBOX",L"",102,64,346,300,WS_TABSTOP|CBS_DROPDOWNLIST|WS_VSCROLL);
    control(Refresh,L"BUTTON",L"刷新",458,62,82,31,WS_TABSTOP);
    control(3,L"STATIC",L"快捷键",22,118,66,26);
    control(Key,L"EDIT",L"",102,114,78,28,WS_BORDER|WS_TABSTOP|ES_CENTER|ES_AUTOHSCROLL);
    control(4,L"STATIC",L"阈值",200,118,45,26);
    control(Threshold,L"EDIT",L"",244,114,90,28,WS_BORDER|WS_TABSTOP|ES_CENTER|ES_AUTOHSCROLL);
    control(Save,L"BUTTON",L"保存",349,112,80,31,WS_TABSTOP);
    control(Defaults,L"BUTTON",L"恢复默认",439,112,101,31,WS_TABSTOP);
    control(Note,L"STATIC",L"",22,154,518,44);
    control(5,L"STATIC",L"当前音量",22,205,78,24);
    control(Meter,PROGRESS_CLASSW,L"",102,208,356,16,PBS_SMOOTH);
    control(Level,L"STATIC",L"0.0000",463,203,77,26,SS_RIGHT);
    SendMessageW(item(Meter), PBM_SETRANGE32,0,1000);
    control(Start,L"BUTTON",L"启动",22,246,252,38,WS_TABSTOP);
    control(Stop,L"BUTTON",L"停止",288,246,252,38,WS_TABSTOP);
    control(Log,L"LISTBOX",L"",22,304,518,120,WS_BORDER|WS_VSCROLL|LBS_NOINTEGRALHEIGHT|LBS_NOSEL);
    for (int id : {Key,Threshold}) SendMessageW(item(id),EM_SETLIMITTEXT,32,0);
    controls(false);
    refresh();
    load();
    logEvent(L"按键仅发往所选窗口。目标应用可能不接受窗口消息。");
}
LRESULT CALLBACK handle(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: window = w; setup(); return 0;
    case WM_TIMER: tick(); return 0;
    case WM_COMMAND:
        if ((LOWORD(wp)==Key || LOWORD(wp)==Threshold) && HIWORD(wp)==EN_CHANGE)
            text(Note,L"点击保存可保留设置，启动时使用当前输入。");
        if (HIWORD(wp) != BN_CLICKED) break;
        switch (LOWORD(wp)) {
        case Refresh: refresh(); break;
        case Start: start(); break;
        case Stop: stop(L"已停止"); break;
        case Save: save(); break;
        case Defaults:
            showSettings(Settings{});
            text(Note, L"已恢复默认值，点击保存后下次打开仍使用默认值。");
            break;
        }
        return 0;
    case WM_DESTROY:
        KillTimer(w,1); audio.close();
        DeleteObject(font); DeleteObject(title);
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    SetProcessDPIAware();
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 1;
    INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&cc);
    rng.seed(GetTickCount());
    HDC screen = GetDC(nullptr);
    dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr,screen);
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    wc.lpfnWndProc=handle;
    wc.lpszClassName=L"AudioDetectionToolWindow";
    if (!RegisterClassW(&wc)) return 1;
    DWORD style=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX;
    RECT r{0,0,px(562),px(446)};
    AdjustWindowRect(&r,style,FALSE);
    HWND w=CreateWindowW(wc.lpszClassName,L"AudioDetectionTool  ·  音频检测",style,
                         CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,
                         nullptr,nullptr,instance,nullptr);
    if (!w) return 1;
    ShowWindow(w,show);
    MSG m{};
    while (GetMessageW(&m,nullptr,0,0)>0) {
        if (!IsDialogMessageW(w,&m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    CoUninitialize();
    return 0;
}

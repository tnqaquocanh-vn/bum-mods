// One-click installer for VehicleHud (and, built with /DCLEANVIEW, for ..\CleanView-src): finds every Vodka/Larp on this PC, adds the bundled
// VISE loader where it is missing and puts the plugin in the plugins folder.
// Double-click again to remove it.
//
// Switches: /quiet (no windows, result as exit code), /dir <folder> (no search), /remove,
// /mileage (with /remove: the saved numbers too), /vise (put the bundled VISE over an older one),
// /find (only list the folders found)
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='amd64' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fs = std::filesystem;

namespace {

// What differs between the two mods.
#ifdef CLEANVIEW
constexpr bool kCleanView = true;
constexpr wchar_t kTitle[] = L"Đồ họa trong GTA VI";
constexpr wchar_t kPlugin[] = L"CleanView.asi";
constexpr wchar_t kAlready[] = L"Mod đồ họa đã được cài rồi", kRemove[] = L"Gỡ mod đồ họa", kRemoved[] = L"Đã gỡ mod đồ họa";
constexpr wchar_t kRemoveCheck[] = L"Khi gỡ, xóa luôn mức màu đã chỉnh";
constexpr wchar_t kGone[] = L"Mức màu đã chỉnh cũng đã xóa. Viền tối và dải tối trở lại như trước khi cài.";
constexpr wchar_t kKept[] = L"Viền tối và dải tối trở lại như trước khi cài. Mức màu bạn chỉnh vẫn được giữ.";
constexpr wchar_t kDone[] = L"Mở game là hết viền tối, dải tối và bớt ám vàng. Lần mở đầu có thể lâu hơn một chút. "
                            L"Nếu game đang mở thì tắt đi mở lại.\n\nBấm F2 trong game để mở bảng chỉnh: độ vàng, độ sáng ngày và đêm, màu tươi.\n\nĐã cài vào:";
constexpr wchar_t kOldVise[] = L"VISE trong máy là bản cũ nên bảng chỉnh F2 chưa hiện được. Bấm nút dưới để cập nhật, bản cũ được giữ lại.\n";
constexpr const wchar_t* kData[] = {L"CleanView.ini"};
#else
constexpr bool kCleanView = false;
constexpr wchar_t kTitle[] = L"Đồng hồ xe GTA VI";
constexpr wchar_t kPlugin[] = L"VehicleHud.asi";
constexpr wchar_t kAlready[] = L"Đồng hồ xe đã được cài rồi", kRemove[] = L"Gỡ đồng hồ xe", kRemoved[] = L"Đã gỡ đồng hồ xe";
constexpr wchar_t kRemoveCheck[] = L"Khi gỡ, xóa luôn số ODO và cài đặt đã lưu";
constexpr wchar_t kGone[] = L"Số ODO và cài đặt cũng đã xóa.";
constexpr wchar_t kKept[] = L"Số ODO vẫn được giữ, cài lại là chạy tiếp.";
constexpr wchar_t kDone[] = L"Mở game và lên xe là đồng hồ tự hiện cạnh bản đồ nhỏ. Nếu game đang mở thì tắt đi mở lại.\n\n"
                            L"Bấm F3 trong game để mở bảng tùy chỉnh: km hoặc dặm, kích thước, vị trí, màu.\n\nĐã cài vào:";
constexpr wchar_t kOldVise[] = L"VISE trong máy là bản cũ nên đồng hồ chưa hiện được. Bấm nút dưới để cập nhật, bản cũ được giữ lại.\n";
constexpr const wchar_t* kData[] = {L"VehicleHud.ini", L"VehicleHud_odo.txt", L"VehicleHud_odo.txt.bak"};
#endif

std::wstring Lower(std::wstring s)
{
    for (auto& c : s)
        c = static_cast<wchar_t>(towlower(c));
    return s;
}

// ------------------------------------------------------------ search

struct Found {
    std::mutex lock;
    std::set<std::wstring> seen;
    std::vector<fs::path> ready;     // runner and VISE in one folder
    std::vector<fs::path> no_vise;   // runner alone
    std::atomic<bool> stop{false};

    void Add(std::vector<fs::path>& to, const fs::path& p)
    {
        std::lock_guard l(lock);
        if (seen.insert(Lower(p.wstring())).second)
            to.push_back(p);
    }
};

bool IsRunner(const std::wstring& n)
{
    return n == L"vodka.exe" || n == L"larp.exe" || n == L"larpcity.exe" ||
           (n.rfind(L"larp_", 0) == 0 && n.ends_with(L".exe"));
}

bool SkipFolder(const std::wstring& n)
{
    static const std::set<std::wstring> skip = {L"windows", L"winsxs", L"system volume information", L"node_modules",
                                                L"msocache", L"recovery", L"windowsapps", L"driverstore", L"steamapps",
                                                L"package cache", L"temp", L"cache", L"caches"};
    return n.empty() || n[0] == L'$' || n[0] == L'.' || skip.contains(n);
}

// Nearest folders first, at most `depth` levels down.
void Search(Found& out, const fs::path& root, int depth, ULONGLONG deadline)
{
    std::deque<std::pair<std::wstring, int>> todo{{root.wstring(), 0}};
    while (!todo.empty() && !out.stop && GetTickCount64() < deadline) {
        auto [dir, level] = std::move(todo.front());
        todo.pop_front();
        if (!dir.empty() && dir.back() != L'\\')
            dir += L'\\';
        WIN32_FIND_DATAW d;
        const HANDLE h = FindFirstFileExW((dir + L"*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr,
                                          FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        bool runner = false, core = false, proxy = false;
        do {
            const std::wstring n = Lower(d.cFileName);
            if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (level < depth && n != L"." && n != L".." && !SkipFolder(n) &&
                    !(d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    todo.emplace_back(dir + d.cFileName, level + 1);
            } else {
                runner |= IsRunner(n);
                core |= n == L"vise_core.dll";
                proxy |= n == L"xinput1_4.dll";
            }
        } while (FindNextFileW(h, &d));
        FindClose(h);
        if (runner)
            out.Add(core && proxy ? out.ready : out.no_vise, fs::path(dir.substr(0, dir.size() - 1)));
    }
}

fs::path OwnPath()
{
    std::wstring p(2048, L'\0');
    p.resize(GetModuleFileNameW(nullptr, p.data(), static_cast<DWORD>(p.size())));
    return p;
}

void SearchPc(Found& out)
{
    const ULONGLONG deadline = GetTickCount64() + 60000;
    // Beside this file first: people often unpack everything into the game folder.
    fs::path up = OwnPath().parent_path();
    for (int i = 0; i < 2 && up.has_relative_path(); ++i, up = up.parent_path())
        Search(out, up, 4, deadline);

    std::vector<std::thread> t;
    wchar_t drives[512];
    const DWORD n = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(drives)), drives);
    for (const wchar_t* d = drives; n && *d; d += wcslen(d) + 1) {
        const UINT kind = GetDriveTypeW(d);
        if (kind == DRIVE_FIXED || kind == DRIVE_REMOVABLE)
            t.emplace_back([&out, root = std::wstring(d), deadline] { Search(out, root, 7, deadline); });
    }
    for (auto& x : t)
        x.join();
}

// ------------------------------------------------------------ install

enum class Result { Done, Busy, Denied, Failed };

Result FromError(DWORD e)
{
    switch (e) {
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_USER_MAPPED_FILE: return Result::Busy;
    case ERROR_ACCESS_DENIED:
    case ERROR_ELEVATION_REQUIRED: return Result::Denied;
    default: return Result::Failed;
    }
}

std::string ReadAll(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

Result WriteAll(const fs::path& p, const void* data, size_t size)
{
    const fs::path tmp = p.wstring() + L".tmp";
    const HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return FromError(GetLastError());
    DWORD put = 0;
    const bool ok = WriteFile(f, data, static_cast<DWORD>(size), &put, nullptr) && put == size;
    const DWORD write_error = GetLastError();
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return FromError(write_error);
    }
    if (MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return Result::Done;
    const DWORD e = GetLastError();
    DeleteFileW(tmp.c_str());
    // Replacing a loaded DLL says "access denied", the same as a protected folder; the
    // temporary file could be written here, so the folder itself is fine.
    return e == ERROR_ACCESS_DENIED ? Result::Busy : FromError(e);
}

std::pair<const char*, size_t> Payload(int id = 100)
{
    const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r)
        return {nullptr, 0};
    return {static_cast<const char*>(LockResource(LoadResource(nullptr, r))), SizeofResource(nullptr, r)};
}

bool Same(const fs::path& file, int id)
{
    const auto [data, size] = Payload(id);
    const std::string now = ReadAll(file);
    return size && now.size() == size && std::equal(now.begin(), now.end(), data);
}

bool Exists(const fs::path& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// ------------------------------------------------------------ bundled VISE

// The official VISE 0.7.1 files the mods need (see get_vise.js). The loader that the game
// opens comes last, so an interrupted copy never leaves a loader without its core.
struct ViseFile { int id; const wchar_t* name; };
constexpr ViseFile kVise[] = {
    {101, L"profiles\\1.0.2.1.json"}, {102, L"profiles\\natives.1.0.2.1.json"}, {103, L"licenses\\VISE.txt"},
    {104, L"licenses\\vicehook.txt"}, {105, L"vise_core.dll"},                  {106, L"xinput1_4.dll"},
};
constexpr char kViseIni[] = "[vise]\r\ntick_hz = 60\r\ngame_tick = frame\r\nlog_level = info\r\nenable_overlay = true\r\n";
constexpr wchar_t kBackup[] = L".truoc-dong-ho";      // what was there before
constexpr wchar_t kMarker[] = L"VehicleHud_vise.txt"; // in plugins: VISE came from one of the two installers

bool HasVise(const fs::path& dir) { return Exists(dir / L"vise_core.dll") && Exists(dir / L"xinput1_4.dll"); }

Result InstallVise(const fs::path& dir)
{
    const bool fresh = !HasVise(dir);
    for (const ViseFile& f : kVise) {
        const fs::path to = dir / f.name;
        if (Same(to, f.id))
            continue;
        const auto [data, size] = Payload(f.id);
        if (!data)
            return Result::Failed;
        if (!CreateDirectoryW(to.parent_path().c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
            return FromError(GetLastError());
        if (Exists(to) && !CopyFileW(to.c_str(), (to.wstring() + kBackup).c_str(), TRUE) &&
            GetLastError() != ERROR_FILE_EXISTS)
            return FromError(GetLastError());
        if (const Result r = WriteAll(to, data, size); r != Result::Done)
            return r;
    }
    if (!Exists(dir / L"vise.ini"))
        if (const Result r = WriteAll(dir / L"vise.ini", kViseIni, sizeof kViseIni - 1); r != Result::Done)
            return r;
    if (fresh) {
        constexpr char note[] = "VISE 0.7.1 (MIT, github.com/letilav0/VISE) was added by the installer of Bum's mods.\r\n";
        return WriteAll(dir / L"plugins" / kMarker, note, sizeof note - 1);
    }
    return Result::Done;
}

// True when a plugin or script other than this mod is there, so VISE has to stay.
bool ViseUsed(const fs::path& dir)
{
    for (const wchar_t* pattern : {L"plugins\\*.asi", L"plugins\\*.dll", L"scripts\\*.luau"}) {
        WIN32_FIND_DATAW d;
        const HANDLE h = FindFirstFileW((dir / pattern).c_str(), &d);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        bool other = false;
        do
            other |= Lower(d.cFileName) != Lower(kPlugin);
        while (FindNextFileW(h, &d));
        FindClose(h);
        if (other)
            return true;
    }
    return false;
}

// Takes out the VISE this installer added, newest layer first, and puts back what was there.
Result RemoveVise(const fs::path& dir)
{
    const fs::path marker = dir / L"plugins" / kMarker;
    if (!Exists(marker) || ViseUsed(dir))
        return Result::Done;
    for (size_t i = std::size(kVise); i-- > 0;) {
        const fs::path at = dir / kVise[i].name;
        const std::wstring backup = at.wstring() + kBackup;
        if (!Same(at, kVise[i].id))
            continue;                                  // changed or updated since: not ours any more
        if (!DeleteFileW(at.c_str()))
            return GetLastError() == ERROR_ACCESS_DENIED ? Result::Busy : FromError(GetLastError());
        MoveFileW(backup.c_str(), at.c_str());
    }
    if (ReadAll(dir / L"vise.ini") == kViseIni)
        DeleteFileW((dir / L"vise.ini").c_str());
    DeleteFileW(marker.c_str());
    for (const wchar_t* d : {L"profiles", L"licenses"})
        RemoveDirectoryW((dir / d).c_str());           // only goes when empty
    return Result::Done;
}

// The mods draw through VISE's overlay. True when the setting had to be switched on.
bool OverlayOn(const fs::path& dir)
{
    const fs::path ini = dir / L"vise.ini";
    std::string s = ReadAll(ini);
    for (size_t at = 0; at < s.size();) {
        size_t end = s.find('\n', at);
        if (end == std::string::npos)
            end = s.size();
        std::string line;
        for (char c : s.substr(at, end - at))
            if (!isspace(static_cast<unsigned char>(c)))
                line += static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (line == "enable_overlay=false" || line == "enable_overlay=0") {
            CopyFileW(ini.c_str(), (ini.wstring() + L".bak").c_str(), TRUE);
            s.replace(at, end - at, end > at && s[end - 1] == '\r' ? "enable_overlay = true\r" : "enable_overlay = true");
            return WriteAll(ini, s.data(), s.size()) == Result::Done;
        }
        at = end + 1;
    }
    return false;
}

bool ViseTooOld(const fs::path& dir)
{
    return ReadAll(dir / L"vise_core.dll").find("vise_core_get_ui_bridge") == std::string::npos;
}

// ------------------------------------------------------------ dark corners and bands (CleanView)

// Vodka can leave these out of the game's shaders. They are options in its settings.ini, read at
// the start; set here they work from the first start on (the plugin alone would need a second one).
constexpr const char* kEffects[] = {"vignette", "aim_vignette", "dark_edges"};
constexpr wchar_t kSettingsBackup[] = L".truoc-do-hoa";

// The text of the runner programs in a folder says what they can do.
bool RunnerHas(const fs::path& dir, const char* word)
{
    WIN32_FIND_DATAW d;
    const HANDLE h = FindFirstFileW((dir / L"*.exe").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    bool has = false;
    do
        has = has || (IsRunner(Lower(d.cFileName)) && ReadAll(dir / d.cFileName).find(word) != std::string::npos);
    while (FindNextFileW(h, &d));
    FindClose(h);
    return has;
}

std::vector<fs::path> SettingsFiles(const fs::path& dir)
{
    std::vector<fs::path> roots{dir / L"data", dir.parent_path() / L"data"}, out;
    wchar_t roaming[MAX_PATH];
    if (GetEnvironmentVariableW(L"APPDATA", roaming, MAX_PATH))
        roots.push_back(fs::path(roaming) / L"app.skuza.vodka" / L"data");   // Vodka's own launcher
    for (const fs::path& r : roots) {
        WIN32_FIND_DATAW d;
        const HANDLE h = FindFirstFileW((r / L"*").c_str(), &d);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do
            if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && d.cFileName[0] != L'.' &&
                Exists(r / d.cFileName / L"settings.ini"))
                out.push_back(r / d.cFileName / L"settings.ini");
        while (FindNextFileW(h, &d));
        FindClose(h);
        if (!out.empty())
            break;                             // the nearest one is the one this copy uses
    }
    return out;
}

// Place of the value of "key = value": offset and length. Offset npos = there is no such line.
std::pair<size_t, size_t> FindValue(const std::string& s, const std::string& key)
{
    for (size_t at = 0; at < s.size();) {
        const size_t end = std::min(s.find('\n', at), s.size());
        size_t i = s.find_first_not_of(" \t", at);
        if (i < end && s.compare(i, key.size(), key) == 0) {
            i = s.find_first_not_of(" \t", i + key.size());
            if (i < end && s[i] == '=') {
                const size_t from = std::min(s.find_first_not_of(" \t", i + 1), end);
                size_t to = end;
                while (to > from && isspace(static_cast<unsigned char>(s[to - 1])))
                    --to;
                return {from, to - from};
            }
        }
        at = end + 1;
    }
    return {std::string::npos, 0};
}

void SetValue(std::string& s, const std::string& key, const std::string& value)
{
    if (const auto [at, len] = FindValue(s, key); at != std::string::npos) {
        s.replace(at, len, value);
        return;
    }
    // New line: after the last option of [picture].
    const std::string nl = s.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    const size_t head = s.find("[picture]");
    if (head == std::string::npos)
        return;
    size_t put = std::min(s.find('\n', head), s.size() - 1) + 1;
    for (size_t at = put; at < s.size();) {
        const size_t end = std::min(s.find('\n', at), s.size() - 1) + 1;
        if (s[at] == '[')
            break;
        if (s[at] != ';' && s[at] != '#' && s.substr(at, end - at).find('=') != std::string::npos)
            put = end;
        at = end;
    }
    s.insert(put, (put && s[put - 1] != '\n' ? nl : "") + key + " = " + value + nl);
}

Result EffectsOff(const fs::path& dir)
{
    if (!RunnerHas(dir, "aim_vignette"))
        return Result::Done;
    for (const fs::path& f : SettingsFiles(dir)) {
        const std::string before = ReadAll(f);
        std::string s = before;
        for (const char* k : kEffects)
            SetValue(s, k, "off");
        if (s == before)
            continue;
        if (!CopyFileW(f.c_str(), (f.wstring() + kSettingsBackup).c_str(), TRUE) && GetLastError() != ERROR_FILE_EXISTS)
            return FromError(GetLastError());
        if (const Result r = WriteAll(f, s.data(), s.size()); r != Result::Done)
            return r;
    }
    return Result::Done;
}

// Only these three go back; whatever else the player changed since then stays.
Result EffectsBack(const fs::path& dir)
{
    for (const fs::path& f : SettingsFiles(dir)) {
        const fs::path backup = f.wstring() + kSettingsBackup;
        const std::string old = ReadAll(backup), before = ReadAll(f);
        std::string s = before;
        for (const char* k : kEffects) {
            const auto [at, len] = FindValue(s, k);
            if (at == std::string::npos || s.compare(at, len, "off") != 0)
                continue;
            const auto [was, n] = FindValue(old, k);
            s.replace(at, len, was == std::string::npos ? "default" : old.substr(was, n));
        }
        if (s != before)
            if (const Result r = WriteAll(f, s.data(), s.size()); r != Result::Done)
                return r;
        DeleteFileW(backup.c_str());
    }
    return Result::Done;
}

Result Install(const fs::path& dir, bool renew_vise)
{
    const fs::path plugins = dir / L"plugins";
    if (!CreateDirectoryW(plugins.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
        return FromError(GetLastError());
    const auto [data, size] = Payload();
    if (!data || !size)
        return Result::Failed;
    if (renew_vise || !HasVise(dir))
        if (const Result r = InstallVise(dir); r != Result::Done)
            return r;
    const Result r = Same(plugins / kPlugin, 100) ? Result::Done : WriteAll(plugins / kPlugin, data, size);
    if (r == Result::Done)
        OverlayOn(dir);
    if (kCleanView && r == Result::Done)
        return EffectsOff(dir);
    return r;
}

Result Remove(const fs::path& dir, bool mileage)
{
    const fs::path plugins = dir / L"plugins";
    const bool was_there = Exists(plugins / kPlugin);
    if (!DeleteFileW((plugins / kPlugin).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND)
        return GetLastError() == ERROR_ACCESS_DENIED ? Result::Busy : FromError(GetLastError());
    if (mileage)
        for (const wchar_t* n : kData)
            DeleteFileW((plugins / n).c_str());
    if (kCleanView && was_there)
        if (const Result e = EffectsBack(dir); e != Result::Done)
            return e;
    const Result r = RemoveVise(dir);
    RemoveDirectoryW(plugins.c_str());                 // only goes when empty
    return r;
}

bool Installed(const fs::path& dir)
{
    return HasVise(dir) && Same(dir / L"plugins" / kPlugin, 100);
}

// ------------------------------------------------------------ windows

struct Page {
    std::wstring head, text, note;
    std::vector<std::pair<int, std::wstring>> buttons;   // big buttons
    PCWSTR icon = TD_INFORMATION_ICON;
    std::wstring check;
    int close = TDCBF_CLOSE_BUTTON;
};

int Show(const Page& p, bool* checked = nullptr)
{
    std::vector<TASKDIALOG_BUTTON> b;
    for (const auto& [id, t] : p.buttons)
        b.push_back({id, t.c_str()});
    TASKDIALOGCONFIG c{};
    c.cbSize = sizeof c;
    c.hInstance = GetModuleHandleW(nullptr);
    c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | (b.empty() ? 0 : TDF_USE_COMMAND_LINKS);
    c.dwCommonButtons = p.close;
    c.pszWindowTitle = kTitle;
    c.pszMainIcon = p.icon;
    c.pszMainInstruction = p.head.c_str();
    c.pszContent = p.text.c_str();
    c.pszFooter = p.note.empty() ? nullptr : p.note.c_str();
    c.pszFooterIcon = p.note.empty() ? nullptr : TD_INFORMATION_ICON;
    c.pszVerificationText = p.check.empty() ? nullptr : p.check.c_str();
    c.cButtons = static_cast<UINT>(b.size());
    c.pButtons = b.data();
    c.cxWidth = 260;
    int id = 0;
    BOOL v = FALSE;
    TaskDialogIndirect(&c, &id, nullptr, &v);
    if (checked)
        *checked = v;
    return id;
}

struct Busy { std::atomic<bool> done{false}; };

HRESULT CALLBACK BusyProc(HWND w, UINT msg, WPARAM, LPARAM, LONG_PTR data)
{
    if (msg == TDN_CREATED)
        SendMessageW(w, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 30);
    if (msg == TDN_TIMER && reinterpret_cast<Busy*>(data)->done)
        SendMessageW(w, TDM_CLICK_BUTTON, IDOK, 0);
    return S_OK;
}

// Looks for the game behind a moving bar. False = the person closed the window.
bool SearchWithWindow(Found& out)
{
    Busy busy;
    std::thread t([&] { SearchPc(out); busy.done = true; });
    const TASKDIALOG_BUTTON ok{IDOK, L"Dừng"};
    TASKDIALOGCONFIG c{};
    c.cbSize = sizeof c;
    c.hInstance = GetModuleHandleW(nullptr);
    c.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_CALLBACK_TIMER | TDF_ALLOW_DIALOG_CANCELLATION;
    c.pszWindowTitle = kTitle;
    c.pszMainIcon = MAKEINTRESOURCEW(1);
    c.pszMainInstruction = L"Đang tìm game trên máy…";
    c.pszContent = L"Bạn không cần làm gì cả, việc này thường mất chưa tới một phút.";
    c.cButtons = 1;
    c.pButtons = &ok;
    c.cxWidth = 260;
    c.pfCallback = BusyProc;
    c.lpCallbackData = reinterpret_cast<LONG_PTR>(&busy);
    int id = 0;
    TaskDialogIndirect(&c, &id, nullptr, nullptr);
    const bool finished = busy.done;
    out.stop = true;
    t.join();
    return finished;
}

fs::path PickFolder()
{
    fs::path out;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d))))
        return out;
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(L"Chọn thư mục có Vodka hoặc Larp");
    IShellItem* i = nullptr;
    if (d->Show(nullptr) == S_OK && SUCCEEDED(d->GetResult(&i))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(i->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            out = p;
            CoTaskMemFree(p);
        }
        i->Release();
    }
    d->Release();
    return out;
}

bool Elevated()
{
    HANDLE t = nullptr;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t))
        return false;
    GetTokenInformation(t, TokenElevation, &e, sizeof e, &n);
    CloseHandle(t);
    return e.TokenIsElevated != 0;
}

// Runs this program once more with administrator rights for folders that need it.
bool RunAsAdmin(const std::vector<fs::path>& dirs, const wchar_t* extra)
{
    std::wstring args = L"/quiet ";
    args += extra;
    for (const auto& d : dirs)
        args += L" /dir \"" + d.wstring() + L"\"";
    const std::wstring me = OwnPath().wstring();
    SHELLEXECUTEINFOW s{};
    s.cbSize = sizeof s;
    s.fMask = SEE_MASK_NOCLOSEPROCESS;
    s.lpVerb = L"runas";
    s.lpFile = me.c_str();
    s.lpParameters = args.c_str();
    s.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&s) || !s.hProcess)
        return false;
    WaitForSingleObject(s.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(s.hProcess, &code);
    CloseHandle(s.hProcess);
    return code == 0;
}

std::wstring List(const std::vector<fs::path>& v)
{
    std::wstring s;
    for (const auto& p : v)
        s += L"\n•  " + p.wstring();
    return s;
}

template <class Work> Result ForAll(const std::vector<fs::path>& dirs, bool quiet, const wchar_t* admin, Work work)
{
    for (;;) {
        std::vector<fs::path> denied;
        Result worst = Result::Done;
        for (const auto& d : dirs) {
            const Result r = work(d);
            if (r == Result::Denied)
                denied.push_back(d);
            else if (r != Result::Done)
                worst = r;
        }
        if (worst == Result::Done && !denied.empty())
            worst = !quiet && !Elevated() && RunAsAdmin(denied, admin) ? Result::Done : Result::Denied;
        if (worst != Result::Busy || quiet)
            return worst;
        Page p;
        p.icon = TD_WARNING_ICON;
        p.head = L"Game đang mở";
        p.text = L"Tắt game (và Vodka / Larp) trước, rồi bấm Làm tiếp.";
        p.buttons = {{100, L"Làm tiếp"}};
        p.close = TDCBF_CANCEL_BUTTON;
        if (Show(p) != 100)
            return Result::Busy;
    }
}

int Fail(Result r)
{
    Page p;
    p.icon = TD_ERROR_ICON;
    p.head = L"Chưa cài được";
    p.text = r == Result::Denied ? L"Windows không cho ghi vào thư mục game. Chạy lại bộ cài và chọn Có (Yes) khi Windows hỏi quyền."
             : r == Result::Busy ? L"Game vẫn đang mở. Tắt game rồi mở lại bộ cài này."
                                 : L"Không ghi được file vào thư mục game. Kiểm tra ổ đĩa còn chỗ trống và phần mềm diệt virus, rồi thử lại.";
    Show(p);
    return 1;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    bool quiet = false, remove = false, mileage = false, find_only = false, renew = false;
    std::vector<fs::path> dirs;
    int argc = 0;
    PWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"/quiet") quiet = true;
        else if (a == L"/remove") remove = true;
        else if (a == L"/mileage") mileage = true;
        else if (a == L"/vise") renew = true;
        else if (a == L"/find") find_only = quiet = true;
        else if (a == L"/dir" && i + 1 < argc) dirs.emplace_back(argv[++i]);
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    std::vector<fs::path> no_vise;
    if (dirs.empty()) {
        Found f;
        if (quiet)
            SearchPc(f);
        else if (!SearchWithWindow(f) && f.ready.empty())
            return 1;
        dirs = f.ready;
        no_vise = f.no_vise;
        if (find_only) {                       // for tests: what would be used, as text beside this file
            std::ofstream o(OwnPath().replace_extension(L".txt"), std::ios::binary);
            for (const auto& d : dirs) o << "ready " << reinterpret_cast<const char*>(d.u8string().c_str()) << "\n";
            for (const auto& d : no_vise) o << "no-vise " << reinterpret_cast<const char*>(d.u8string().c_str()) << "\n";
            return 0;
        }
        while (dirs.empty() && no_vise.empty() && !quiet) {
            Page p;
            p.icon = TD_WARNING_ICON;
            p.head = L"Không tìm thấy game";
            p.text = L"Máy này cần có sẵn GTA VI chạy bằng Vodka hoặc Larp.\n\nNếu đã có, bấm nút dưới và chọn thư mục chứa nó.";
            p.buttons = {{100, L"Chọn thư mục khác…"}};
            if (Show(p) != 100)
                return 1;
            const fs::path at = PickFolder();
            if (at.empty())
                continue;
            Found g;
            Search(g, at, 5, GetTickCount64() + 20000);
            if (g.ready.empty() && g.no_vise.empty() && at.has_relative_path())
                Search(g, at.parent_path(), 2, GetTickCount64() + 10000);
            dirs = g.ready;
            no_vise = g.no_vise;
        }
        if (dirs.empty())                      // nowhere has VISE yet: the bundled one goes in everywhere
            dirs.swap(no_vise);
    }
    if (dirs.empty())
        return 2;

    if (!quiet && !remove && std::all_of(dirs.begin(), dirs.end(), Installed)) {
        Page p;
        p.head = kAlready;
        p.text = L"Đang nằm trong:\n" + List(dirs);
        p.buttons = {{100, L"Cài lại"}, {101, kRemove}};
        p.note = L"Mod phát triển bởi Bum.";
        p.check = kRemoveCheck;
        const int id = Show(p, &mileage);
        if (id != 100 && id != 101)
            return 0;
        remove = id == 101;
    }
    if (remove) {
        const Result r = ForAll(dirs, quiet, mileage ? L"/remove /mileage" : L"/remove",
                                [&](const fs::path& d) { return Remove(d, mileage); });
        if (quiet)
            return r == Result::Done ? 0 : 1;
        if (r != Result::Done)
            return Fail(r);
        Page p;
        p.head = kRemoved;
        p.text = mileage ? kGone : kKept;
        Show(p);
        return 0;
    }

    for (;;) {
        std::vector<fs::path> added;
        for (const auto& d : dirs)
            if (!HasVise(d))
                added.push_back(d);
        const Result r = ForAll(dirs, quiet, renew ? L"/vise" : L"",
                                [&](const fs::path& d) { return Install(d, renew); });
        if (quiet)
            return r == Result::Done ? 0 : 1;
        if (r != Result::Done)
            return Fail(r);
        const bool old = std::any_of(dirs.begin(), dirs.end(), ViseTooOld);
        Page p;
        p.head = L"Cài xong rồi!";
        p.text = kDone + List(dirs);
        // Vodka as it comes has the dark-corner options but no colour grade for mods.
        if (std::vector<fs::path> plain, old_runner, unused; kCleanView) {
            for (const auto& d : dirs) {
                if (!RunnerHas(d, "larp_mod_host"))
                    plain.push_back(d);
                if (!RunnerHas(d, "aim_vignette"))
                    old_runner.push_back(d);
                else if (SettingsFiles(d).empty())
                    unused.push_back(d);
            }
            if (!old_runner.empty())
                p.text += L"\n\nLưu ý: bản dưới đây quá cũ, chưa bỏ được viền tối và dải tối. Hãy cập nhật Vodka rồi cài lại:" + List(old_runner);
            if (!unused.empty())
                p.text += L"\n\nBản dưới đây chưa mở game lần nào: mở game một lần, tắt đi, rồi mở lại file này và bấm Cài lại:" + List(unused);
            if (!plain.empty())
                p.text += L"\n\nLưu ý: bản Vodka / Larp dưới đây không cho mod chỉnh màu, nên ở đó lớp ám vàng vẫn còn:" + List(plain);
        }
        if (!added.empty())
            p.text += L"\n\nĐã cài kèm VISE 0.7.1 (phần giúp game nhận mod).";
        p.note = std::wstring(L"Muốn gỡ: mở lại file này và chọn ") + kRemove + L".\nMod phát triển bởi Bum.";
        if (old) {
            p.icon = TD_WARNING_ICON;
            p.head = L"Còn một bước nữa";
            p.text = kOldVise + List(dirs);
            p.buttons = {{101, L"Cập nhật VISE lên 0.7.1"}};
        } else if (!no_vise.empty()) {
            p.text += L"\n\nMáy còn bản Vodka / Larp khác chưa có VISE:" + List(no_vise);
            p.buttons = {{102, L"Cài luôn cho các bản này"}};
        }
        const int id = Show(p);
        if (id == 101) {
            renew = true;
        } else if (id == 102) {
            renew = false;
            dirs.swap(no_vise);
            no_vise.clear();
        } else {
            return 0;
        }
    }
}

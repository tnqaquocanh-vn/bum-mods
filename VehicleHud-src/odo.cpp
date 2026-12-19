#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "odo.h"

namespace {

enum class ReadResult { Ok, Missing, Failed };

ReadResult ReadAll(const std::wstring& path, std::string& out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? ReadResult::Missing : ReadResult::Failed;
    }
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < 64 * 1024 * 1024;
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        ok = out.empty() || (ReadFile(f, out.data(), static_cast<DWORD>(out.size()), &got, nullptr) && got == out.size());
    }
    CloseHandle(f);
    return ok ? ReadResult::Ok : ReadResult::Failed;
}

bool WriteAll(const std::wstring& path, const std::string& text)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return false;
    DWORD put = 0;
    const bool ok = WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &put, nullptr) &&
                    put == text.size() && FlushFileBuffers(f);
    CloseHandle(f);
    return ok;
}

constexpr char kHeader[] =
    "# VehicleHud: so km cua tung xe. Moi dong la mot xe, cach nhau bang dau phay:\n"
    "# bien so, model, loai (own = xe ca nhan hoac xe da dang ky, npc = xe cuop/xe do), so met ban dau, so met da chay, lan cuoi di xe\n";

int64_t Now() { return static_cast<int64_t>(std::time(nullptr)); }

} // namespace

std::string OdoStore::Key(const std::string& plate, uint64_t model)
{
    char m[24];
    snprintf(m, sizeof m, ",%016llx", static_cast<unsigned long long>(model));
    return (plate.empty() ? std::string("NOPLATE") : plate) + m;
}

bool OdoStore::Load(const std::wstring& path)
{
    std::string text;
    const ReadResult r = ReadAll(path, text);
    if (r == ReadResult::Failed)
        readable_ = false;
    if (r != ReadResult::Ok)
        return false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty() || line[0] == '#')
            continue;
        char plate[32], model[24], kind[8];
        double start = 0, driven = 0;
        long long used = Now();   // lines of version 1.0 have no time: count from today
        if (sscanf_s(line.c_str(), "%31[^,],%23[^,],%7[^,],%lf,%lf,%lld", plate, 32u, model, 24u, kind, 8u, &start,
                     &driven, &used) < 5 ||
            !std::isfinite(start) || !std::isfinite(driven) || start < 0 || driven < 0)
            continue;
        cars_[std::string(plate) + "," + model] = Car{std::string(kind) == "own", start, driven, 0, used};
    }
    return !cars_.empty() || text.rfind("# VehicleHud", 0) == 0;   // all cars forgotten is fine too
}

void OdoStore::Open(const std::wstring& path)
{
    std::lock_guard g(lock_);
    path_ = path;
    cars_.clear();
    readable_ = true;
    dirty_ = false;
    if (Load(path))
        CopyFileW(path.c_str(), (path + L".bak").c_str(), FALSE);   // last good copy, once per start
    else if (readable_ && Load(path + L".bak"))
        dirty_ = true;
}

void OdoStore::SetRange(double min_km, double max_km)
{
    std::lock_guard g(lock_);
    min_km_ = std::clamp(min_km, 0.0, 900000.0);
    max_km_ = std::clamp(max_km, min_km_, 900000.0);
}

double OdoStore::RandomStart(const std::string& key) const
{
    // The "random" number comes from the car itself, so it is different for every
    // car but always the same for one car, even if the file is ever lost.
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : key)
        h = (h ^ c) * 1099511628211ull;
    auto next = [&h] {
        h += 0x9E3779B97F4A7C15ull;
        uint64_t z = h;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return static_cast<double>((z ^ (z >> 31)) >> 11) / 9007199254740992.0;
    };
    // Squared a little: more lightly used cars than worn out ones.
    return (min_km_ + (max_km_ - min_km_) * std::pow(next(), 1.5)) * 1000.0 + next() * 1000.0;
}

bool OdoStore::Touch(const std::string& key)
{
    std::lock_guard g(lock_);
    const auto it = cars_.find(key);
    if (it == cars_.end())
        return false;
    it->second.used = Now();
    dirty_ = true;
    return true;
}

size_t OdoStore::Forget(int hours, const std::string& keep)
{
    if (hours <= 0)
        return 0;
    const int64_t limit = Now() - hours * int64_t{3600};
    std::lock_guard g(lock_);
    const size_t n = std::erase_if(cars_, [&](const auto& c) {
        return !c.second.personal && c.second.used < limit && c.first != keep;
    });
    if (n)
        dirty_ = true;
    return n;
}

bool OdoStore::Get(const std::string& key, Car& out)
{
    std::lock_guard g(lock_);
    const auto it = cars_.find(key);
    if (it == cars_.end())
        return false;
    out = it->second;
    return true;
}

void OdoStore::Create(const std::string& key, bool personal)
{
    std::lock_guard g(lock_);
    if (cars_.emplace(key, Car{personal, personal ? 0 : RandomStart(key), 0, 0, Now()}).second)
        dirty_ = true;
}

void OdoStore::Copy(const std::string& from, const std::string& to)
{
    std::lock_guard g(lock_);
    const auto it = cars_.find(from);
    if (it == cars_.end())
        return;
    Car c = it->second;
    c.used = Now();
    if (cars_.emplace(to, c).second)
        dirty_ = true;
}

void OdoStore::Add(const std::string& key, double metres)
{
    std::lock_guard g(lock_);
    const auto it = cars_.find(key);
    if (it == cars_.end() || !(metres > 0))
        return;
    it->second.driven_m += metres;
    it->second.used = Now();
    dirty_ = true;
}

void OdoStore::SetKind(const std::string& key, Kind kind)
{
    std::lock_guard g(lock_);
    const auto it = cars_.find(key);
    if (it == cars_.end() || KindOf(it->second) == kind)
        return;
    Car& c = it->second;
    if (kind == Kind::Own) {
        c.kept_m = c.start_m;
        c.start_m = 0;
    } else if (c.start_m <= 0) {
        c.start_m = c.kept_m > 0 ? c.kept_m : RandomStart(key);
    }
    c.personal = kind != Kind::Npc;
    dirty_ = true;
}

bool OdoStore::Save()
{
    // Only the copy is made under the lock: the game thread never waits for the file.
    std::vector<std::pair<std::string, Car>> cars;
    {
        std::lock_guard g(lock_);
        if (!dirty_)
            return true;
        if (!readable_)
            return false;
        cars.assign(cars_.begin(), cars_.end());
        dirty_ = false;
    }
    std::string text = kHeader;
    text.reserve(cars.size() * 64 + 256);
    char line[160];
    for (const auto& [key, c] : cars) {
        snprintf(line, sizeof line, "%s,%s,%.1f,%.1f,%lld\n", key.c_str(), c.personal ? "own" : "npc", c.start_m,
                 c.driven_m, static_cast<long long>(c.used));
        text += line;
    }
    // Written beside the real file and swapped in, so a crash never leaves half a file.
    const std::wstring tmp = path_ + L".tmp";
    if (WriteAll(tmp, text) &&
        MoveFileExW(tmp.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    std::lock_guard g(lock_);
    dirty_ = true;
    return false;
}

size_t OdoStore::Count()
{
    std::lock_guard g(lock_);
    return cars_.size();
}

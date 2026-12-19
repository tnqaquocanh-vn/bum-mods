// VehicleHud: a gauge beside the minimap with a per-car odometer. VISE plugin (.asi).
//
// Three threads, each with one job:
//   game tick   reads the car (natives live only here) and adds the distance
//   worker      draws the pictures, reads and writes the files
//   overlay     copies a finished picture to the screen
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include "../BumHub-src/bum_menu.h"
#include "input.h"
#include "odo.h"
#include "render.h"
#include "units.h"
#include "vise_abi.h"

namespace {

// ---------------------------------------------------------------- settings

struct Settings {
    bool show = true;
    bool miles = false;
    float size = 190;         // dial diameter on a 1080p screen
    float x = 18.4f;          // left edge, % of the width
    float y = 96.5f;          // bottom edge, % of the height
    float opacity = 100;      // %
    int rgb[3] = {255, 255, 255};   // arcs, icons and gear disc
    float npc_min_km = 800, npc_max_km = 190000;
    int forget_hours = 168;   // npc cars not used for this long are dropped, 0 = never
    int menu_key = VK_F3;      // Vodka and the trainers use F4 to F11
    bool operator==(const Settings&) const = default;
};

std::string KeyName(int vk)
{
    if (vk >= VK_F1 && vk <= VK_F24)
        return "F" + std::to_string(vk - VK_F1 + 1);
    char b[8];
    snprintf(b, sizeof b, "0x%02X", vk);
    return b;
}

int ParseKey(const std::string& v, int fallback)
{
    int n = 0;
    if ((v[0] == 'F' || v[0] == 'f') && sscanf_s(v.c_str() + 1, "%d", &n) == 1 && n >= 1 && n <= 24)
        return VK_F1 + n - 1;
    if (sscanf_s(v.c_str(), "0x%x", &n) == 1 && n > 0 && n < 256)
        return n;
    return fallback;
}

std::string ToIni(const Settings& s)
{
    char b[4096];
    snprintf(b, sizeof b,
             "; VehicleHud - đồng hồ xe, mod phát triển bởi Bum. Lưu file này lúc đang chơi là áp dụng ngay, không cần tắt game.\n"
             "; Trong game bấm %s để mở bảng tùy chỉnh (các mục dưới đây đều đổi được ở đó).\n"
             "[VehicleHud]\n"
             "; 1 = hiện đồng hồ khi ngồi trên xe, 0 = tắt hẳn\n"
             "show=%d\n"
             "; km = km/h và KM, mi = mph và MI\n"
             "unit=%s\n"
             "; đường kính mặt đồng hồ tính theo màn hình 1080p (100 đến 400), tự phóng theo độ phân giải\n"
             "size=%.0f\n"
             "; mép trái, %% chiều rộng màn hình. Mặc định 18.4: sát bên phải minimap\n"
             "x=%.1f\n"
             "; mép dưới, %% chiều cao màn hình\n"
             "y=%.1f\n"
             "; độ đậm, %%\n"
             "opacity=%.0f\n"
             "; màu đồng hồ: đỏ, xanh lá, xanh dương, mỗi số từ 0 đến 255. Trắng: 255,255,255\n"
             "color=%d,%d,%d\n"
             "; xe cướp của NPC / xe đỗ ngoài đường: số km có sẵn nằm trong khoảng này\n"
             "npc_min_km=%.0f\n"
             "npc_max_km=%.0f\n"
             "; xe NPC không đi lại sau bấy nhiêu giờ thì tự xóa khỏi danh sách ODO (168 = 7 ngày, 0 = không xóa).\n"
             "; Xe cá nhân không bao giờ bị xóa.\n"
             "npc_forget_hours=%d\n"
             "; phím mở bảng tùy chỉnh: F1 đến F24 hoặc mã phím như 0x7A (Vodka và trainer đã dùng F4 đến F11)\n"
             "menu_key=%s\n",
             KeyName(s.menu_key).c_str(), s.show ? 1 : 0, s.miles ? "mi" : "km", s.size, s.x, s.y, s.opacity,
             s.rgb[0], s.rgb[1], s.rgb[2], s.npc_min_km, s.npc_max_km, s.forget_hours, KeyName(s.menu_key).c_str());
    return b;
}

Settings FromIni(std::istream& in)
{
    Settings s;
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == ';' || line[0] == '#')
            continue;
        auto trim = [](std::string t) {
            const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
            return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
        };
        const std::string k = trim(line.substr(0, eq)), v = trim(line.substr(eq + 1));
        if (v.empty())
            continue;
        auto num = [&v](float lo, float hi, float old) {
            char* end = nullptr;
            const float f = std::strtof(v.c_str(), &end);
            return end != v.c_str() && std::isfinite(f) ? std::clamp(f, lo, hi) : old;
        };
        if (k == "show") s.show = v != "0" && v != "false";
        else if (k == "unit") s.miles = v[0] == 'm' && v != "metric" && v != "m";
        else if (k == "size") s.size = num(100, 400, s.size);
        else if (k == "x") s.x = num(0, 95, s.x);
        else if (k == "y") s.y = num(10, 100, s.y);
        else if (k == "opacity") s.opacity = num(20, 100, s.opacity);
        else if (k == "color") {
            int c[3];
            if (sscanf_s(v.c_str(), "%d , %d , %d", &c[0], &c[1], &c[2]) == 3)
                for (int i = 0; i < 3; ++i)
                    s.rgb[i] = std::clamp(c[i], 0, 255);
        }
        else if (k == "npc_min_km") s.npc_min_km = num(0, 900000, s.npc_min_km);
        else if (k == "npc_max_km") s.npc_max_km = num(0, 900000, s.npc_max_km);
        else if (k == "npc_forget_hours") s.forget_hours = static_cast<int>(num(0, 87600, static_cast<float>(s.forget_hours)));
        else if (k == "menu_key") s.menu_key = ParseKey(v, s.menu_key);
    }
    return s;
}

// ---------------------------------------------------------------- shared state

struct Live {                 // written by the tick, read by the worker
    uint64_t stamp = 0;       // ms, 0 = not in a vehicle
    uint32_t ride = 0;        // counts vehicles entered
    float speed = 0;          // m/s
    float rpm = 0, limiter = 0;
    int gear = 0;             // -1 R, 0 N
    float fuel = -1, health = -1;
    std::string key, plate;   // empty key = car not identified yet
};

struct Shared {
    const vise::Host* host = nullptr;
    vise::Handle tick{}, hud{}, key{};
    uintptr_t base = 0;       // game image, 0 = not the build the addresses were made for
    std::wstring dir;

    OdoStore odo;
    std::mutex lock;          // live, settings, panel, pictures
    Live live;
    Settings settings;
    bool settings_dirty = false;
    bool panel_open = false;
    int panel_row = 0;
    Picture gauge_pic, panel_pic, card_pic, pointer_pic;
    uint32_t gauge_gen = 0, panel_gen = 0, card_gen = 0, pointer_gen = 0;
    float panel_scale = 1;
    bool gauge_visible = false;

    std::atomic<bool> save_now{false};
    std::atomic<bool> kind_chosen{false};   // the player set the kind of the current car by hand
    std::atomic<float> view_w{0}, view_h{0};
    HANDLE stop = nullptr;
    bum::Link link;           // the common F3 panel; when it is there, this mod shows none of its own
    std::atomic<bool> hub_page{false};
    std::thread* worker = nullptr;   // never destroyed, so closing the game without a shutdown call is fine
} g;

void Log(int level, const std::string& s)
{
    const std::string t = "[VehicleHud] " + s;
    g.host->log(g.host->ctx, level, {t.data(), t.size()});
}

uint64_t NowMs() { return GetTickCount64(); }

double Seconds()
{
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / static_cast<double>(q.QuadPart); }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * f;
}

// ---------------------------------------------------------------- game side

struct Entity {
    uint64_t a = 0, b = 0;
    bool operator==(const Entity&) const = default;
    explicit operator bool() const { return a != 0; }
};

enum Native : uint64_t {
    PLAYER_PED_ID = 0x6471F11FF69D8A77,
    IS_PED_SITTING_IN_ANY_VEHICLE = 0x124601077D955A79,
    GET_VEHICLE_PED_IS_USING = 0xE5D157829F6B52FE,
    DOES_ENTITY_EXIST = 0xD1F0E9882BD42914,
    GET_ENTITY_COORDS = 0x6C660BB25792A0F9,
    GET_ENTITY_SPEED = 0x5ACC207E04945AEF,
    GET_ENTITY_MODEL = 0x6DEF2C9A2589560C,
    GET_ENTITY_POPULATION_TYPE = 0x492847A4521D779D,
    IS_VEHICLE_STOLEN = 0x14E9193CDDCCA2CF,
    GET_VEHICLE_ENGINE_HEALTH = 0xBC4DDF7E6F240053,
    GET_VEHICLE_PETROL = 0x9D3825FF88C2ACF0,       // capacity and level, through pointers
    GET_VEHICLE_ENGINE_RPM = 0xC69FD0AC27EBDCDC,   // listed as GET_VEHICLE_ENVEFF_SCALE; returns revs
    GET_IS_LOADING_SCREEN_ACTIVE = 0x6F9A64F38E2B40A7,
    IS_SCREEN_FADED_OUT = 0x20D007B80AB8D37F,
    IS_CUTSCENE_PLAYING = 0x5729033625EDA6F2,
    GET_PAUSE_STATE_FLAGS = 0x720E1FEEB8C2F549,
};

struct Call {
    vise::NativeCtx c{};
    bool ok = false;
    Call(Native hash, std::initializer_list<uint64_t> args)
    {
        c.size = sizeof c;
        for (uint64_t v : args)
            c.args[c.arg_count++] = v;
        ok = g.host->invoke_native(g.host->ctx, hash, &c) == 0;
    }
    float f(int i = 0, int half = 0) const
    {
        const uint32_t v = static_cast<uint32_t>(c.returns[i] >> (32 * half));
        float r;
        std::memcpy(&r, &v, 4);
        return ok && std::isfinite(r) ? r : 0.0f;
    }
    bool b() const { return ok && (c.returns[0] & 0xFF) != 0; }
    Entity e() const { return ok ? Entity{c.returns[0], c.returns[1]} : Entity{}; }
};

// Direct reads, only on build 1.0.2.1. Every one is guarded: a bad pointer gives "unknown".
namespace rva {
constexpr uintptr_t kVehicle = 0x00D35050;    // handle -> vehicle object
constexpr uintptr_t kEngines = 0x050572A0;    // ecs id -> engine list
constexpr uintptr_t kGearbox = 0x05056860;    // ecs id -> gearbox part
constexpr uintptr_t kPlateOwner = 0x04EC8C40; // ecs id -> part that knows the drawn model
constexpr uintptr_t kPlate = 0x0037D880;      // drawn model -> plate
constexpr uintptr_t kOwnership = 0x04FC0920;  // ecs id -> ownership part

struct Mark { uintptr_t at; uint8_t bytes[16]; };
constexpr Mark kMarks[] = {
    {kVehicle, {0x56, 0x48, 0x83, 0xec, 0x20, 0xe8, 0x76, 0x22, 0x70, 0xff, 0x48, 0x85, 0xc0, 0x74, 0x1e, 0x48}},
    {kEngines, {0x89, 0xc8, 0x25, 0x00, 0x00, 0x3e, 0x00, 0x3d, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3a, 0x81, 0xe1}},
    {kGearbox, {0x89, 0xc8, 0x25, 0x00, 0x00, 0x3e, 0x00, 0x3d, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3a, 0x81, 0xe1}},
    {kPlateOwner, {0x89, 0xc8, 0x25, 0x00, 0x00, 0x3e, 0x00, 0x3d, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3a, 0x81, 0xe1}},
    {kPlate, {0x48, 0x83, 0xe1, 0xf0, 0x48, 0x8b, 0x41, 0x28, 0x48, 0x85, 0xc0, 0x74, 0x12, 0x8b, 0x88, 0x54}},
};
} // namespace rva

struct Powertrain {
    float limiter = 0;        // rpm
    bool has_gear = false;
    int gear = 0;
};

template <class T> T At(uintptr_t p, uintptr_t off) { return *reinterpret_cast<const T*>(p + off); }

bool MarksMatch(uintptr_t base)
{
    __try {
        for (const auto& m : rva::kMarks)
            if (std::memcmp(reinterpret_cast<const void*>(base + m.at), m.bytes, sizeof m.bytes) != 0)
                return false;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t EcsId(const Entity& veh)   // call inside __try
{
    const uintptr_t v = reinterpret_cast<uintptr_t(__fastcall*)(const Entity*)>(g.base + rva::kVehicle)(&veh);
    return v ? At<uint32_t>(v, 0x9C) : 0;
}

uintptr_t Part(uintptr_t fn, uint32_t ecs)
{
    return ecs ? reinterpret_cast<uintptr_t(__fastcall*)(uint32_t)>(g.base + fn)(ecs) : 0;
}

void ReadPowertrain(const Entity& veh, Powertrain& out)
{
    if (!g.base)
        return;
    __try {
        const uint32_t ecs = EcsId(veh);
        if (const uintptr_t c = Part(rva::kEngines, ecs)) {
            const uint32_t n = At<uint32_t>(c, 0xEC);
            const uintptr_t e = At<uintptr_t>(c, 0xF0);
            if (n >= 1 && n <= 16 && e) {
                const float rads = At<float>(e, 0x74);
                if (rads > 50 && rads < 3500)
                    out.limiter = rads * 9.549297f;
            }
        }
        if (const uintptr_t c = Part(rva::kGearbox, ecs)) {
            const uintptr_t b = c + 0x10;
            const int now = At<int>(b, 0xC4), count = At<int>(b, 0xD4);
            const int reverse = At<int>(b, 0xE4), first = At<int>(b, 0xE8);
            if (count > 0 && count <= 24 && now >= 0 && now < count && first >= 0 && first < count) {
                out.has_gear = true;
                out.gear = now == reverse ? -1 : std::max(0, now - first + 1);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
    }
}

// False: could not be read (yet). True with an empty text: the car has a blank plate.
bool ReadPlate(const Entity& veh, char (&out)[9])
{
    out[0] = 0;
    if (!g.base)
        return false;
    __try {
        const uintptr_t part = Part(rva::kPlateOwner, EcsId(veh));
        const uintptr_t owner = part ? At<uintptr_t>(part, 8) : 0;
        if (!owner)
            return false;
        const uintptr_t pd = reinterpret_cast<uintptr_t(__fastcall*)(uintptr_t)>(g.base + rva::kPlate)(owner);
        const uintptr_t font = pd ? At<uintptr_t>(pd, 0x88) : 0;
        const uintptr_t meta = font ? At<uintptr_t>(font, 0x10) : 0;
        if (!meta)
            return false;
        const uint8_t digits = At<uint8_t>(meta, 0x54), letters = At<uint8_t>(meta, 0x55), space = At<uint8_t>(meta, 0x57);
        int n = 0;
        for (int i = 0; i < 8; ++i) {
            const uint8_t c = At<uint8_t>(pd, 0x80 + i);
            if (c == 0)
                break;
            if (c >= space)
                out[n++] = ' ';
            else if (c >= letters && c - letters < 26)
                out[n++] = static_cast<char>('A' + (c - letters));
            else if (c >= digits && c - digits < 10)
                out[n++] = static_cast<char>('0' + (c - digits));
        }
        while (n > 0 && out[n - 1] == ' ')
            --n;
        out[n] = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
        return false;
    }
}

int ReadOwnedFlag(const Entity& veh)   // for the log only: -1 unknown
{
    if (!g.base)
        return -1;
    __try {
        const uintptr_t c = Part(rva::kOwnership, EcsId(veh));
        return c ? (At<uint8_t>(c, 0xE0) >> 1) & 1 : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Everything the tick remembers about the vehicle the player sits in.
struct Ride {
    Entity veh;
    uint64_t since = 0, next_id = 0, next_slow = 0;
    bool has_pos = false;
    float px = 0, py = 0, pz = 0, speed = 0;
    double at = 0;
    double waiting_m = 0;      // driven before the car was identified
    double pending_m = 0;      // short distance batch, flushed off the hot path
    uint64_t next_distance_flush = 0;
    std::string key, seen_key, plate;
    bool fresh = false;        // first time this car is seen
    bool fresh_car = false;    // the same, but for the whole ride
    double fresh_m = 0;
    float fuel = -1, health = -1;
    bool hidden = false;
    int marks = -1;            // what the game says about the owner, see WatchOwner
    uint64_t mine_since = 0;   // the game has called this npc car the player's since then
    bool was_stolen = false;   // seen with the stolen mark during this ride
    bool registered = false;   // turned into a registered car during this ride
};

Ride ride;                      // tick thread only
uint32_t ride_count = 0;
uint32_t pause_bits = 7;        // pause flags believed so far, see OnTick
bool natives_ready = false;

// The car driven last, for a garage that changes the plate or puts a new copy of the car outside.
struct LastCar { Entity veh; std::string key; uint64_t at = 0; } last_car;

void FlushDistance()
{
    if (ride.key.empty() || !(ride.pending_m > 0))
        return;
    g.odo.Add(ride.key, ride.pending_m);
    ride.pending_m = 0;
}

void Leave()
{
    if (!ride.veh)
        return;
    FlushDistance();
    if (!ride.key.empty())
        last_car = {ride.veh, ride.key, NowMs()};
    ride = {};
    std::lock_guard l(g.lock);
    g.live = {};
    g.save_now = true;
}

bool CarIsStolen(const Entity& v) { return Call(IS_VEHICLE_STOLEN, {v.a, v.b}).b(); }

// Own car or not, decided once, when a plate is seen for the first time.
// The game marks a car taken from the street as stolen. Story and garage cars are
// placed by the script (population type 6 to 8); traffic and parked cars are not.
bool LooksPersonal(const Entity& v, int& pop, bool& stolen)
{
    const Call p(GET_ENTITY_POPULATION_TYPE, {v.a, v.b});
    pop = p.ok ? static_cast<int>(p.c.returns[0] & 0xFF) : 0;
    stolen = CarIsStolen(v);
    return !stolen && pop >= 6 && pop <= 8;
}

// The earlier name of a car that is not on file, empty = really a new one.
std::string SameCarBefore(const std::string& key, uint64_t now)
{
    if (last_car.key.empty() || last_car.key.rfind("NOPLATE", 0) == 0 ||
        last_car.key.substr(last_car.key.find(',')) != key.substr(key.find(',')))
        return {};
    if (last_car.veh == ride.veh)
        return last_car.key;
    Car c;
    int pop = 0;
    bool stolen = false;
    // Another copy: only a car that was taken, is gone from the street, and now counts as the player's.
    const bool same = now - last_car.at < 30 * 60 * 1000 && g.odo.Get(last_car.key, c) && !c.personal &&
                      !Call(DOES_ENTITY_EXIST, {last_car.veh.a, last_car.veh.b}).b() &&
                      LooksPersonal(ride.veh, pop, stolen);
    return same ? last_car.key : std::string();
}

void Identify(uint64_t now)
{
    char plate[9];
    const bool read = ReadPlate(ride.veh, plate);
    const uint64_t sat = now - ride.since;
    if (!read && (g.base == 0 ? sat < 1200 : sat < 3000))
        return;                 // still streaming in
    if (plate[0] == 0 && (!ride.key.empty() || sat < 1500))
        return;                 // a known car keeps its number while the plate is unreadable
    const Call m(GET_ENTITY_MODEL, {ride.veh.a, ride.veh.b});
    if (!m.ok)
        return;
    const std::string key = OdoStore::Key(plate, m.c.returns[0]);
    const bool twice = key == ride.seen_key;
    ride.seen_key = key;
    if (key == ride.key || !twice)
        return;

    if (!g.odo.Touch(key)) {
        const std::string same = ride.key.empty() ? SameCarBefore(key, now) : std::string();
        if (!same.empty()) {
            g.odo.Copy(same, key);       // plate changed while the player was outside, as in a garage
            Log(vise::LogInfo, "plate changed: " + same + " -> " + key);
        } else if (!ride.key.empty() && ride.key.rfind("NOPLATE", 0) != 0) {
            g.odo.Copy(ride.key, key);   // new plate fitted: the car keeps its mileage
            Log(vise::LogInfo, "plate changed: " + ride.key + " -> " + key);
        } else {
            if (sat < 1200)
                return;         // the stolen mark comes a moment after getting in
            int pop = 0;
            bool stolen = false;
            const bool own = LooksPersonal(ride.veh, pop, stolen);
            g.odo.Create(key, own);
            ride.fresh = ride.fresh_car = true;
            ride.fresh_m = 0;
            Log(vise::LogInfo, "new car " + key + (own ? " = personal" : " = npc") + " (stolen=" +
                                   std::to_string(stolen) + " population=" + std::to_string(pop) +
                                   " owned_flag=" + std::to_string(ReadOwnedFlag(ride.veh)) + ")");
        }
        g.save_now = true;
    }
    FlushDistance();
    g.odo.Add(key, ride.waiting_m);
    ride.waiting_m = 0;
    ride.next_distance_flush = now + 250;
    ride.key = key;
    ride.plate = plate;
    g.kind_chosen = false;
}

// A stolen car that the player registers loses the stolen mark. It then counts as the player's own
// (never dropped) and the mileage simply goes on.
void WatchOwner(uint64_t now)
{
    Car c;
    if (ride.key.empty() || !g.odo.Get(ride.key, c))
        return;
    int pop = 0;
    bool stolen = false;
    const bool mine = LooksPersonal(ride.veh, pop, stolen);
    const int marks = pop << 2 | (ReadOwnedFlag(ride.veh) == 1 ? 2 : 0) | (stolen ? 1 : 0);
    if (marks != ride.marks) {   // kept in the log: shows what the game changes when a car is registered
        ride.marks = marks;
        Log(vise::LogInfo, ride.key + ": stolen=" + std::to_string(stolen) + " population=" + std::to_string(pop) +
                               " owned_flag=" + std::to_string(marks >> 1 & 1));
    }
    ride.was_stolen |= stolen;
    if (g.kind_chosen)
        return;
    if (stolen && ride.registered) {         // a late stolen mark: it was not registered after all
        ride.registered = false;
        g.odo.SetKind(ride.key, Kind::Npc);
    }
    // In the first ride a missing mark may only be late, so there it has to have been seen first.
    if (!mine || c.personal || (ride.fresh_car && !ride.was_stolen)) {
        ride.mine_since = 0;
        return;
    }
    if (!ride.mine_since)
        ride.mine_since = now;
    if (now - ride.mine_since >= 4000) {
        ride.registered = true;
        g.odo.SetKind(ride.key, Kind::Registered);
        g.save_now = true;
        Log(vise::LogInfo, ride.key + " is the player's now: mileage goes on, never dropped");
    }
}

void Tick()
{
    const uint64_t now = NowMs();
    if (!natives_ready) {
        int32_t have = 0;
        g.host->query_capability(g.host->ctx, {"natives", 7}, &have);
        if (!have)
            return;
        natives_ready = true;
    }
    const Entity ped = Call(PLAYER_PED_ID, {}).e();
    if (!ped || !Call(IS_PED_SITTING_IN_ANY_VEHICLE, {ped.a, ped.b}).b())
        return Leave();
    const Entity veh = Call(GET_VEHICLE_PED_IS_USING, {ped.a, ped.b, 0}).e();
    if (!veh || !Call(DOES_ENTITY_EXIST, {veh.a, veh.b}).b())
        return Leave();
    if (!(veh == ride.veh)) {
        Leave();
        ride.veh = veh;
        ride.since = now;
        ++ride_count;
    }

    // Distance, from where the car really went. Jumps (teleport, reload) do not count.
    const Call pos(GET_ENTITY_COORDS, {veh.a, veh.b, 1});
    const float speed = std::fabs(Call(GET_ENTITY_SPEED, {veh.a, veh.b}).f());
    const double at = Seconds();
    bool moved = false;
    if (pos.ok) {
        const float x = pos.f(0, 0), y = pos.f(0, 1), z = pos.f(1, 0);
        if (ride.has_pos) {
            const double d = std::sqrt(double(x - ride.px) * (x - ride.px) + double(y - ride.py) * (y - ride.py) +
                                       double(z - ride.pz) * (z - ride.pz));
            const double dt = std::clamp(at - ride.at, 0.0, 1.0);
            const double top = std::max(speed, ride.speed);
            moved = top > 1.0 && d > 0.02;
            if (top > 0.3 && d <= top * dt * 2.0 + 2.0) {
                if (ride.key.empty())
                    ride.waiting_m += d;
                else {
                    ride.pending_m += d;
                    if (now >= ride.next_distance_flush) {
                        FlushDistance();
                        ride.next_distance_flush = now + 250;
                    }
                }
                ride.fresh_m += d;
            }
        }
        ride.has_pos = true;
        ride.px = x;
        ride.py = y;
        ride.pz = z;
        ride.at = at;
        ride.speed = speed;
    }

    if (now >= ride.next_id) {
        Identify(now);
        ride.next_id = now + (ride.key.empty() || ride.key != ride.seen_key ? 120 : 1000);
        // Some cars get the stolen mark late. Correct the guess while it is still early.
        Car c;
        if (ride.fresh && !ride.key.empty()) {
            if (ride.fresh_m > 1500 || g.kind_chosen)
                ride.fresh = false;
            else if (g.odo.Get(ride.key, c) && c.personal && CarIsStolen(veh)) {
                g.odo.SetKind(ride.key, Kind::Npc);
                ride.fresh = false;
                Log(vise::LogInfo, ride.key + " got the stolen mark: now npc");
            }
        }
        WatchOwner(now);
    }

    const uint32_t flags = [] {
        const Call p(GET_PAUSE_STATE_FLAGS, {});
        return p.ok ? static_cast<uint32_t>(p.c.returns[0]) & 7u : 0u;
    }();
    if (moved)
        pause_bits &= ~flags;   // a bit that is set while the car drives does not mean "paused"

    if (now >= ride.next_slow) {
        ride.next_slow = now + 200;
        const Call h(GET_VEHICLE_ENGINE_HEALTH, {veh.a, veh.b});
        ride.health = h.ok ? std::clamp(h.f(), 0.0f, 1.0f) : -1;
        float cap = 0, level = 0;
        const Call p(GET_VEHICLE_PETROL, {veh.a, veh.b, reinterpret_cast<uint64_t>(&cap), reinterpret_cast<uint64_t>(&level)});
        ride.fuel = p.ok && cap > 0.01f && std::isfinite(level) ? std::clamp(level / cap, 0.0f, 1.0f) : -1;
        ride.hidden = Call(GET_IS_LOADING_SCREEN_ACTIVE, {}).b() || Call(IS_SCREEN_FADED_OUT, {}).b() ||
                      Call(IS_CUTSCENE_PLAYING, {}).b();
    }

    Powertrain pt;
    ReadPowertrain(veh, pt);
    const float rpm = std::clamp(Call(GET_VEHICLE_ENGINE_RPM, {veh.a, veh.b}).f(), 0.0f, 30000.0f);

    std::lock_guard l(g.lock);
    Live& o = g.live;
    o.stamp = ride.hidden || (flags & pause_bits) ? 0 : now;
    o.ride = ride_count;
    o.speed = speed;
    o.rpm = rpm;
    o.limiter = pt.limiter;
    o.gear = pt.gear;
    o.fuel = ride.fuel;
    o.health = ride.health;
    if (o.key != ride.key) {
        o.key = ride.key;
        o.plate = ride.plate;
    }
}

void __cdecl OnTick(void*, double)
{
    try {
        Tick();
    } catch (...) {
    }
}

// ---------------------------------------------------------------- settings panel

enum Row { RowShow, RowUnit, RowSize, RowX, RowY, RowOpacity, RowColor, RowKind, RowForget, RowDone, RowCount };

// The steps of the "forget" row; the last one is "never".
constexpr int kForget[] = {1, 6, 12, 24, 72, 168, 336, 720, 0};

int NextForget(int hours, int d)
{
    const int last = static_cast<int>(std::size(kForget)) - 1;
    int i = last;
    if (hours > 0)
        for (i = 0; i < last - 1 && kForget[i] < hours; ++i) {}
    return kForget[std::clamp(i + d, 0, last)];
}

uint32_t Rgb(const Settings& s) { return static_cast<uint32_t>(s.rgb[0] << 16 | s.rgb[1] << 8 | s.rgb[2]); }

void SetRgb(Settings& s, uint32_t c)
{
    for (int i = 0; i < 3; ++i)
        s.rgb[i] = static_cast<int>(c >> (16 - 8 * i) & 255);
}

// d: -1, +1, or 0 = Enter, which switches what has fixed choices and makes the colour white again.
void Change(int row, int d)
{
    std::string car;
    {
        std::lock_guard l(g.lock);
        Settings& s = g.settings;
        const bool choice = row == RowShow || row == RowUnit || row == RowKind || row == RowColor;
        if (!d && !choice)
            return;
        switch (row) {
        case RowShow: s.show = !s.show; break;
        case RowUnit: s.miles = !s.miles; break;
        case RowSize: s.size = std::clamp(s.size + 5 * d, 100.0f, 400.0f); break;
        case RowX: s.x = std::clamp(s.x + 0.2f * d, 0.0f, 95.0f); break;
        case RowY: s.y = std::clamp(s.y + 0.2f * d, 10.0f, 100.0f); break;
        case RowOpacity: s.opacity = std::clamp(s.opacity + 5 * d, 20.0f, 100.0f); break;
        case RowColor: SetRgb(s, !d ? 0xFFFFFF : Wheel::Turn(Rgb(s), 5.0f * d)); break;
        case RowKind: car = g.live.key; break;
        case RowForget: s.forget_hours = NextForget(s.forget_hours, d); break;
        default: return;
        }
        g.settings_dirty = true;
    }
    Car c;
    if (!car.empty() && g.odo.Get(car, c)) {
        g.kind_chosen = true;
        g.odo.SetKind(car, static_cast<Kind>((static_cast<int>(KindOf(c)) + (d < 0 ? 2 : 1)) % 3));
        g.save_now = true;
    }
}

void __cdecl OnKey(void*, uint32_t vk, int32_t down, uint32_t mods)
{
    if (!down || g.link.connected())
        return;
    int row, d;
    {
        std::lock_guard l(g.lock);
        const bool first = !(mods & 8);   // 8 = key held down
        if (static_cast<int>(vk) == g.settings.menu_key) {
            if (first) {
                g.panel_open = !g.panel_open;
                input::Hold(g.panel_open);
            }
            return;
        }
        if (!g.panel_open)
            return;
        if (vk == VK_UP)
            g.panel_row = (g.panel_row + RowCount - 1) % RowCount;
        else if (vk == VK_DOWN)
            g.panel_row = (g.panel_row + 1) % RowCount;
        row = g.panel_row;
        d = vk == VK_LEFT ? -1 : vk == VK_RIGHT ? 1 : 0;
        if (!d && !(vk == VK_RETURN && first))
            return;
        if (!d && row == RowDone) {
            g.panel_open = false;
            input::Hold(false);
            return;
        }
    }
    Change(row, d);
}

std::wstring Wide(const std::string& s) { return {s.begin(), s.end()}; }   // plain ASCII only

std::wstring Grouped(long long v)
{
    std::wstring t = std::to_wstring(v);
    for (int i = static_cast<int>(t.size()) - 3; i > 0; i -= 3)
        t.insert(static_cast<size_t>(i), L" ");
    return t;
}

PanelState MakePanel(const Settings& s, const Live& live, const Car* car, int row)
{
    wchar_t b[64];
    auto num = [&b](const wchar_t* f, double v) { swprintf_s(b, f, v); return std::wstring(b); };
    PanelState p;
    p.title = L"ĐỒNG HỒ XE";
    p.author = L"Mod phát triển bởi Bum";
    p.selected = row;
    p.rows = {
        {L"Hiển thị đồng hồ", s.show ? L"Bật" : L"Tắt"},
        {L"Đơn vị", s.miles ? L"Dặm (mph)" : L"Kilomet (km/h)"},
        {L"Kích thước", num(L"%.0f", s.size)},
        {L"Vị trí ngang", num(L"%.1f%%", s.x)},
        {L"Vị trí dọc", num(L"%.1f%%", s.y)},
        {L"Độ đậm", num(L"%.0f%%", s.opacity)},
        {L"Màu", Rgb(s) == 0xFFFFFF ? L"Trắng" : L"Enter: về trắng"},
        {L"Loại xe đang ngồi", !car ? L"Chưa ngồi xe" : KindOf(*car) == Kind::Own ? L"Xe của tôi (từ 0)"
                                : KindOf(*car) == Kind::Registered ? L"Đã đăng ký (giữ số)" : L"Xe NPC (có sẵn số)"},
        {L"Tự xóa xe NPC không đi lại", s.forget_hours <= 0       ? std::wstring(L"Không xóa")
                                        : s.forget_hours % 24 ? L"Sau " + std::to_wstring(s.forget_hours) + L" giờ"
                                                              : L"Sau " + std::to_wstring(s.forget_hours / 24) + L" ngày"},
        {L"Xong", L"Enter", false},
    };
    if (car) {
        const long long odo = ShownTenths(car->total(), s.miles);
        p.info = L"Biển số " + (live.plate.empty() ? std::wstring(L"không có") : Wide(live.plate)) + L"   ·   ODO " +
                 Grouped(odo / 10) + L"." + std::to_wstring(odo % 10) + (s.miles ? L" mi" : L" km");
    } else {
            p.info = L"Lên xe để xem biển số và ODO";
    }
    p.help = L"↑ ↓  chọn     ← →  chỉnh     Enter  bật / tắt     Chuột  kéo màu     " + Wide(KeyName(s.menu_key)) + L"  đóng";
    return p;
}

// ---------------------------------------------------------------- the common panel

PanelState Current()
{
    Settings s;
    Live live;
    {
        std::lock_guard l(g.lock);
        s = g.settings;
        live = g.live;
    }
    Car car;
    const bool known = !live.key.empty() && g.odo.Get(live.key, car);
    return MakePanel(s, live, known ? &car : nullptr, 0);
}

struct HubRow { Row row; bum::RowKind kind; const wchar_t *section, *label, *hint; };
constexpr wchar_t kShowing[] = L"HIỂN THỊ", kPlace[] = L"VỊ TRÍ VÀ KÍCH THƯỚC", kLook[] = L"MÀU SẮC", kMileage[] = L"ODO VÀ XE";
constexpr HubRow kHub[] = {
    {RowShow, bum::Switch, kShowing, L"Hiện đồng hồ", L"Đồng hồ chỉ hiện khi bạn ngồi trên xe"},
    {RowUnit, bum::Choice, kShowing, L"Đơn vị", L"Đổi tốc độ và ODO giữa kilomet và dặm, số đã đi không mất"},
    {RowOpacity, bum::Number, kShowing, L"Độ đậm", L"Thấp thì đồng hồ trong suốt hơn"},
    {RowSize, bum::Number, kPlace, L"Kích thước", L"Độ lớn của mặt đồng hồ"},
    {RowX, bum::Number, kPlace, L"Vị trí ngang", L"Dời đồng hồ sang trái hoặc phải"},
    {RowY, bum::Number, kPlace, L"Vị trí dọc", L"Dời đồng hồ lên hoặc xuống"},
    {RowColor, bum::Colour, kLook, L"Màu đồng hồ", L"Kéo chuột trên vòng màu, Enter để về trắng"},
    {RowKind, bum::Choice, kMileage, L"Xe đang ngồi", L"Xe của tôi tính từ 0, xe đã đăng ký giữ số cũ và không bao giờ bị xóa"},
    {RowForget, bum::Number, kMileage, L"Tự xóa xe NPC", L"Xe NPC không đi lại sau thời gian này sẽ bị xóa số ODO"},
};

void ConnectHub()
{
    bum::Mod m{sizeof m, 1};
    wcscpy_s(m.id, L"VehicleHud");
    wcscpy_s(m.title, L"Đồng hồ xe");
    m.rows = [](void*) { return static_cast<int>(std::size(kHub)); };
    m.row = [](void*, int i, bum::Row* r) {
        const HubRow& h = kHub[i];
        wcscpy_s(r->section, h.section);
        wcscpy_s(r->label, h.label);
        wcscpy_s(r->hint, h.hint);
        r->kind = h.kind;
        if (h.kind != bum::Switch)
            wcsncpy_s(r->value, Current().rows[static_cast<size_t>(h.row)].value.c_str(), _TRUNCATE);
        std::lock_guard l(g.lock);
        const Settings& s = g.settings;
        r->on = s.show;
        r->colour = Rgb(s);
        if (h.row == RowColor && r->colour != 0xFFFFFF)
            swprintf_s(r->value, L"%d, %d, %d", s.rgb[0], s.rgb[1], s.rgb[2]);
        constexpr int last = static_cast<int>(std::size(kForget)) - 1;
        int step = last;
        if (s.forget_hours > 0)
            for (step = 0; step < last - 1 && kForget[step] < s.forget_hours; ++step) {}
        r->fill = h.row == RowOpacity ? (s.opacity - 20) / 80 : h.row == RowSize ? (s.size - 100) / 300
                  : h.row == RowX ? s.x / 95 : h.row == RowY ? (s.y - 10) / 90 : static_cast<float>(step) / last;
    };
    m.change = [](void*, int i, int d) { Change(kHub[i].row, d); };
    m.slide = [](void*, int i, float f) {
        std::lock_guard l(g.lock);
        Settings& s = g.settings;
        switch (kHub[i].row) {
        case RowOpacity: s.opacity = std::round((20 + 80 * f) / 5) * 5; break;
        case RowSize: s.size = std::round((100 + 300 * f) / 5) * 5; break;
        case RowX: s.x = std::round(95 * f * 5) / 5; break;
        case RowY: s.y = std::round((10 + 90 * f) * 5) / 5; break;
        case RowForget: s.forget_hours = kForget[std::lround(f * (std::size(kForget) - 1))]; break;
        default: return;
        }
        g.settings_dirty = true;
    };
    m.set_colour = [](void*, int, uint32_t c) {
        std::lock_guard l(g.lock);
        if (c != Rgb(g.settings)) {
            SetRgb(g.settings, c);
            g.settings_dirty = true;
        }
    };
    m.info = [](void*, wchar_t* out, int cap) { wcsncpy_s(out, static_cast<size_t>(cap), Current().info.c_str(), _TRUNCATE); };
    m.opened = [](void*, int on) { g.hub_page = on != 0; };
    g.link.Poll(m);
    if (g.link.connected()) {
        Log(vise::LogInfo, "settings are in the common F3 panel");
        std::lock_guard l(g.lock);
        if (g.panel_open)
            input::Hold(g.panel_open = false);
    }
}

// ---------------------------------------------------------------- worker

FILETIME FileTime(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a);
    return a.ftLastWriteTime;
}

void Worker()
{
    Renderer draw;
    const std::wstring ini = g.dir + L"VehicleHud.ini";
    FILETIME ini_time = FileTime(ini);
    uint64_t next_ini = 0, next_save = 0, ini_write = 0;
    bool save_warned = false;

    GaugeState shown;
    float shown_dial = 0;
    uint32_t shown_ride = 0;
    bool was_visible = false;
    PanelState panel_shown;
    float panel_scale = 0;
    float speed = 0, rpm = 0;
    double last = Seconds();
    Picture pic, pointer;
    uint32_t card_color = ~0u;

    auto write_ini = [&](const Settings& s) {
        std::ofstream(ini, std::ios::binary | std::ios::trunc) << ToIni(s);
        ini_time = FileTime(ini);
    };
    auto save = [&] {
        if (!g.odo.Save() && !save_warned) {
            save_warned = true;
            Log(vise::LogWarn, "cannot write VehicleHud_odo.txt; will keep trying");
        }
    };

    DWORD wait = 0;
    while (WaitForSingleObject(g.stop, wait) == WAIT_TIMEOUT) {
        const uint64_t now = NowMs();
        const double t = Seconds();
        const float dt = static_cast<float>(std::clamp(t - last, 0.0, 0.25));
        last = t;

        // Files
        const bool save_due = g.save_now.exchange(false) || now >= next_save;
        if (save_due)
            next_save = now + 5000;
        Settings s;
        Live live;
        bool panel, dirty;
        int row;
        {
            std::lock_guard l(g.lock);
            s = g.settings;
            live = g.live;
            panel = g.panel_open;
            row = g.panel_row;
            dirty = g.settings_dirty;
            g.settings_dirty = false;
        }
        if (save_due) {
            // Not with the panel open: the player may be passing "1 hour" on the way to another choice.
            if (const size_t n = panel || g.hub_page ? 0 : g.odo.Forget(s.forget_hours, live.key); n)
                Log(vise::LogInfo, "dropped " + std::to_string(n) + " npc cars not used for " +
                                       std::to_string(s.forget_hours) + " h");
            save();
        }
        if (dirty)
            ini_write = now + 700;   // once, after the last key press
        if (ini_write && now >= ini_write) {
            ini_write = 0;
            write_ini(s);
        } else if (!ini_write && now >= next_ini) {
            next_ini = now + 1000;
            if (!g.link.connected())
                ConnectHub();
            const FILETIME ft = FileTime(ini);
            if (CompareFileTime(&ft, &ini_time) != 0 && (ft.dwHighDateTime || ft.dwLowDateTime)) {
                ini_time = ft;
                if (std::ifstream in(ini); in) {
                    s = FromIni(in);
                    g.odo.SetRange(s.npc_min_km, s.npc_max_km);
                    std::lock_guard l(g.lock);
                    g.settings = s;
                }
            }
        }

        const float view_h = g.view_h;
        Car car;
        const bool known = !live.key.empty() && g.odo.Get(live.key, car);
        const bool visible = s.show && view_h > 0 && live.stamp && now - live.stamp < 700;

        if (visible) {
            // The game reports about 20 times a second; glide between the reports.
            if (!was_visible || live.ride != shown_ride) {
                speed = live.speed;
                rpm = live.rpm;
                shown_ride = live.ride;
            } else {
                speed += (live.speed - speed) * (1 - std::exp(-dt / 0.07f));
                rpm += (live.rpm - rpm) * (1 - std::exp(-dt / 0.055f));
            }
            GaugeState v;
            v.miles = s.miles;
            v.color = Rgb(s);
            v.speed = ShownSpeed(speed, s.miles);
            v.rpm = std::round(rpm / 10) * 10;
            v.limiter = std::round(live.limiter / 50) * 50;
            v.gear = live.gear < 0 ? "R" : live.gear == 0 ? "N" : std::to_string(live.gear);
            v.fuel = live.fuel < 0 ? -1 : std::round(live.fuel * 200) / 200;
            v.health = live.health < 0 ? -1 : std::round(live.health * 200) / 200;
            v.odo = known ? ShownTenths(car.total(), s.miles) : -1;
            const float dial = std::round(s.size * view_h / 1080.0f);
            if (!was_visible || dial != shown_dial || !(v == shown)) {
                draw.Gauge(v, dial, pic);
                shown = v;
                shown_dial = dial;
                std::lock_guard l(g.lock);
                std::swap(g.gauge_pic, pic);
                ++g.gauge_gen;
                g.gauge_visible = true;
            }
        } else if (was_visible) {
            std::lock_guard l(g.lock);
            g.gauge_visible = false;
        }
        was_visible = visible;

        if (panel && view_h > 0) {
            const PanelState p = MakePanel(s, live, known ? &car : nullptr, row);
            const float scale = view_h / 1080.0f;
            if (!(p == panel_shown) || scale != panel_scale) {
                draw.Panel(p, scale, pic);
                const float real = Renderer::PanelScale(p, scale);
                if (scale != panel_scale) {
                    draw.Pointer(real, pointer);
                    card_color = ~0u;
                }
                panel_shown = p;
                panel_scale = scale;
                std::lock_guard l(g.lock);
                std::swap(g.panel_pic, pic);
                ++g.panel_gen;
                if (pointer.w) {
                    std::swap(g.pointer_pic, pointer);
                    pointer.w = 0;
                    ++g.pointer_gen;
                }
                g.panel_scale = real;
            }
            if (Rgb(s) != card_color) {
                card_color = Rgb(s);
                draw.ColorCard(card_color, Renderer::PanelScale(p, scale), pic);
                std::lock_guard l(g.lock);
                std::swap(g.card_pic, pic);
                ++g.card_gen;
            }
        }
        wait = visible || panel ? 12 : 60;
    }
    save();
    if (ini_write) {
        std::unique_lock l(g.lock);
        const Settings s = g.settings;
        l.unlock();
        write_ini(s);
    }
}

// ---------------------------------------------------------------- overlay

struct Screen {                 // overlay thread only: one picture kept on the graphics card
    uint32_t id = 0, gen = 0;
    int w = 0, h = 0;
    uint64_t retry = 0;
    float alpha = 0;

    void Draw(const vise::UiBridge& ui, const Picture& pic, uint32_t pic_gen, float x, float y, float a)
    {
        if (pic.w <= 0 || NowMs() < retry)
            return;
        if (id && (w != pic.w || h != pic.h)) {
            ui.destroy_canvas(ui.ctx, id);
            id = 0;
        }
        if (!id) {
            id = ui.create_canvas(ui.ctx, pic.w, pic.h);
            w = pic.w;
            h = pic.h;
            gen = pic_gen - 1;
        }
        if (id && gen != pic_gen &&
            ui.update_canvas(ui.ctx, id, pic.rgba.data(), pic.rgba.size(), static_cast<uint32_t>(w) * 4))
            gen = pic_gen;
        if (!id) {
            retry = NowMs() + 1000;
            return;
        }
        ui.draw_canvas(ui.ctx, id, x, y, static_cast<float>(w), static_cast<float>(h), 1, 1, 1, a);
    }
};

Screen gauge_screen, panel_screen, card_screen, pointer_screen;

const vise::UiBridge* Bridge()
{
    static vise::UiBridge ui{};
    static bool ok = [] {
        const HMODULE core = GetModuleHandleW(L"vise_core.dll");
        const auto get = core ? reinterpret_cast<vise::GetUiBridge>(
                                    reinterpret_cast<void*>(GetProcAddress(core, "vise_core_get_ui_bridge")))
                              : nullptr;
        const bool good = get && get(&ui, sizeof ui) && ui.size >= sizeof ui && ui.create_canvas &&
                          ui.update_canvas && ui.draw_canvas && ui.destroy_canvas;
        if (!good)
            Log(vise::LogError, "this VISE has no picture drawing (needs 0.7.1 or newer); the gauge cannot show");
        return good;
    }();
    return ok ? &ui : nullptr;
}

void __cdecl OnHud(void*, const vise::DrawApi* d)
{
    if (!d || d->viewport_w < 100 || d->viewport_h < 100)
        return;
    g.view_w = d->viewport_w;
    g.view_h = d->viewport_h;
    const vise::UiBridge* ui = Bridge();
    if (!ui)
        return;
    static double last = Seconds();
    const double now = Seconds();
    const float step = static_cast<float>(std::clamp(now - last, 0.0, 0.1)) / 0.18f;   // 0.18 s fade
    last = now;

    std::lock_guard l(g.lock);
    auto fade = [step](float& a, bool on) { a = std::clamp(a + (on ? step : -step), 0.0f, 1.0f); };
    fade(gauge_screen.alpha, g.gauge_visible);
    fade(panel_screen.alpha, g.panel_open);
    if (gauge_screen.alpha > 0) {
        const Settings& s = g.settings;
        const float w = static_cast<float>(g.gauge_pic.w), h = static_cast<float>(g.gauge_pic.h);
        const float x = std::clamp(d->viewport_w * s.x / 100, 0.0f, std::max(0.0f, d->viewport_w - w));
        const float y = std::clamp(d->viewport_h * s.y / 100 - h, 0.0f, std::max(0.0f, d->viewport_h - h));
        gauge_screen.Draw(*ui, g.gauge_pic, g.gauge_gen, std::round(x), std::round(y),
                          gauge_screen.alpha * s.opacity / 100);
    }
    static bool dragging = false, was_down = false;
    if (panel_screen.alpha <= 0 || g.panel_pic.w <= 0) {
        dragging = false;
        was_down = true;       // a button that is already down when the panel opens is not a click
        return;
    }
    const float px = std::round(d->viewport_w * 0.03f), py = std::round(d->viewport_h * 0.2f), k = g.panel_scale;
    const float cx = px + g.panel_pic.w + std::round(10 * k);
    const input::Mouse m = g.panel_open ? input::Read() : input::Mouse{};
    const float mx = m.x * d->viewport_w, my = m.y * d->viewport_h;
    if (m.ok) {
        const float wx = (mx - cx) / k, wy = (my - py) / k;
        if (m.down && !was_down)
            dragging = Wheel::Inside(wx, wy);
        if (!m.down)
            dragging = false;
        was_down = m.down;
        if (dragging) {
            const uint32_t c = Wheel::At(wx, wy);
            if (c != Rgb(g.settings)) {
                SetRgb(g.settings, c);
                g.settings_dirty = true;
            }
            g.panel_row = RowColor;
        }
    } else {
        dragging = false;
    }
    const float a = panel_screen.alpha;
    panel_screen.Draw(*ui, g.panel_pic, g.panel_gen, px, py, a);
    card_screen.alpha = a;
    card_screen.Draw(*ui, g.card_pic, g.card_gen, cx, py, a);
    if (m.ok && !m.shown)
        pointer_screen.Draw(*ui, g.pointer_pic, g.pointer_gen, std::round(mx), std::round(my), a);
}

std::wstring OwnFolder()
{
    HMODULE me = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&OwnFolder), &me);
    std::wstring p(1024, L'\0');
    p.resize(GetModuleFileNameW(me, p.data(), static_cast<DWORD>(p.size())));
    return p.substr(0, p.find_last_of(L"\\/") + 1);
}

} // namespace

extern "C" __declspec(dllexport) vise::Status __cdecl vise_plugin_init(const vise::Host* host, vise::PluginInfo* info)
{
    constexpr vise::Str kName{"VehicleHud", 10}, kVersion{"1.3.0", 5}, kAuthor{"Bum", 3};
    if (!host || !info)
        return 1;
    if (host->abi_major != 1 || host->size < sizeof(vise::Host))
        return 2;
    *info = {sizeof *info, 1, 4, kName, kVersion, kAuthor};
    g.host = host;

    try {
        g.dir = OwnFolder();
        const std::wstring ini = g.dir + L"VehicleHud.ini";
        if (std::ifstream in(ini); in)
            g.settings = FromIni(in);
        else
            std::ofstream(ini, std::ios::binary) << ToIni(g.settings);
        g.odo.SetRange(g.settings.npc_min_km, g.settings.npc_max_km);
        g.odo.Open(g.dir + L"VehicleHud_odo.txt");
        if (!g.odo.readable())
            Log(vise::LogError, "VehicleHud_odo.txt cannot be read: mileage is not saved this time, the file stays as it is");

        vise::TargetImage img{};
        img.size = sizeof img;
        if (host->target_image(host->ctx, &img) == 0 && img.coff_timestamp == 0x6AF783D4 &&
            MarksMatch(static_cast<uintptr_t>(img.base)))
            g.base = static_cast<uintptr_t>(img.base);
        else
            Log(vise::LogWarn, "not game build 1.0.2.1: no plate or gear, one odometer per car model");

        if (host->register_tick(host->ctx, &OnTick, nullptr, &g.tick) != 0 ||
            host->register_hud(host->ctx, &OnHud, nullptr, &g.hud) != 0) {
            Log(vise::LogError, "cannot register (is enable_overlay = true in vise.ini?)");
            return 7;
        }
        if (host->register_key(host->ctx, &OnKey, nullptr, &g.key) != 0)
            Log(vise::LogWarn, "no keyboard: change the settings in VehicleHud.ini instead");
        g.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g.worker = new std::thread(Worker);
        Log(vise::LogInfo, "ready, " + std::to_string(g.odo.Count()) + " cars on file, settings panel: " +
                               KeyName(g.settings.menu_key));
    } catch (...) {
        return 8;
    }
    return 0;
}

extern "C" __declspec(dllexport) void __cdecl vise_plugin_shutdown(const vise::Host* host)
{
    g.link.Close();
    if (g.hud.id)
        host->unregister_hud(host->ctx, g.hud);
    if (g.key.id)
        host->unregister_key(host->ctx, g.key);
    if (g.tick.id)
        host->unregister_tick(host->ctx, g.tick);
    input::Remove();
    if (g.stop)
        SetEvent(g.stop);
    if (g.worker && g.worker->joinable())
        g.worker->join();
}

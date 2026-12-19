// Distance driven by each car, kept in a text file. A car is its plate + model.
#pragma once
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

struct Car {
    bool personal = false;   // the player's own, never dropped. A stolen car that was registered keeps its mileage
    double start_m = 0;      // what the odometer already showed when first seen
    double driven_m = 0;     // driven since then
    double kept_m = 0;       // start_m before the player chose "from 0", to find the way back (not in the file)
    int64_t used = 0;        // last time the player sat in it or drove it, seconds since 1970
    double total() const { return start_m + driven_m; }
};

enum class Kind { Npc, Registered, Own };   // Registered: the player's now, with the mileage it came with
inline Kind KindOf(const Car& c) { return !c.personal ? Kind::Npc : c.start_m > 0 ? Kind::Registered : Kind::Own; }

class OdoStore {
public:
    void Open(const std::wstring& path);
    void SetRange(double min_km, double max_km);

    bool Touch(const std::string& key);      // false = car not known. Otherwise marks it as used now
    // Drops cars that are not the player's own and were not used for that long. Returns how many.
    size_t Forget(int hours, const std::string& keep);
    bool Get(const std::string& key, Car& out);
    void Create(const std::string& key, bool personal);
    void Copy(const std::string& from, const std::string& to);   // new plate on the same car
    void Add(const std::string& key, double metres);
    void SetKind(const std::string& key, Kind kind);             // keeps the driven distance

    bool Save();             // writes only when something changed; false = could not write
    size_t Count();
    bool readable() const { return readable_; }

    static std::string Key(const std::string& plate, uint64_t model);

private:
    double RandomStart(const std::string& key) const;
    bool Load(const std::wstring& path);

    std::mutex lock_;
    std::wstring path_;
    std::map<std::string, Car> cars_;
    double min_km_ = 800, max_km_ = 190000;
    bool dirty_ = false;
    bool readable_ = true;   // false: the file is there but could not be read, so never overwrite it
};

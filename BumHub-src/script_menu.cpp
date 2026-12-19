#include "script_menu.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace {

std::string Trim(const std::string& t)
{
    const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
}

std::wstring Wide(const std::string& s)
{
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

std::vector<std::string> Split(const std::string& s, char by)
{
    std::vector<std::string> out;
    std::stringstream in(s);
    for (std::string p; std::getline(in, p, by);)
        out.push_back(Trim(p));
    return out;
}

std::string ReadFile(const std::wstring& p)
{
    std::ifstream f(p, std::ios::binary);
    std::string s{std::istreambuf_iterator<char>(f), {}};
    if (s.rfind("\xEF\xBB\xBF", 0) == 0)
        s.erase(0, 3);
    return s;
}

// Value of "key = value": offset and length in the text, or npos.
std::pair<size_t, size_t> Find(const std::string& s, const std::string& key)
{
    for (size_t at = 0; at < s.size();) {
        const size_t end = std::min(s.find('\n', at), s.size()), eq = s.find('=', at);
        if (eq < end && Trim(s.substr(at, eq - at)) == key) {
            size_t a = eq + 1, b = end;
            while (a < b && isspace(static_cast<unsigned char>(s[a]))) ++a;
            while (b > a && isspace(static_cast<unsigned char>(s[b - 1]))) --b;
            return {a, b - a};
        }
        at = end + 1;
    }
    return {std::string::npos, 0};
}

void Put(wchar_t* to, size_t cap, const std::wstring& s)
{
    const size_t n = std::min(s.size(), cap - 1);
    std::copy_n(s.data(), n, to);
    to[n] = 0;
}

} // namespace

std::unique_ptr<ScriptMenu> ScriptMenu::Load(const std::wstring& file, const std::wstring& root)
{
    auto m = std::make_unique<ScriptMenu>();
    const size_t slash = file.find_last_of(L"\\/");
    m->id = file.substr(slash + 1, file.rfind(L'.') - slash - 1);
    std::stringstream in(ReadFile(file));
    std::wstring section;
    for (std::string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == ';')
            continue;
        const std::string k = Trim(line.substr(0, eq)), v = Trim(line.substr(eq + 1));
        if (k == "title") {
            m->title = Wide(v);
        } else if (k == "ini") {
            // Only inside the game folder: no drive, no way up.
            if (v.find("..") != std::string::npos || v.find(':') != std::string::npos || v.empty() || v[0] == '\\' || v[0] == '/')
                return nullptr;
            m->ini = root + Wide(v);
        } else if (k == "section") {          // group title for the rows after it
            section = Wide(v);
        } else if (k == "hint") {             // what the row before it does
            if (!m->items.empty())
                m->items.back().hint = Wide(v);
        } else if (k == "row") {
            // row = key | label | bool          row = key | label | num | lo | hi | step | unit
            // row = key | label | choice | value:text | value:text ...
            const auto p = Split(v, '|');
            if (p.size() < 3 || m->items.size() >= 40)
                continue;
            Item i;
            i.key = p[0];
            i.section = section;
            i.label = Wide(p[1]);
            if (p[2] == "num" && p.size() >= 6) {
                i.kind = Item::Num;
                i.lo = atof(p[3].c_str());
                i.hi = atof(p[4].c_str());
                i.step = atof(p[5].c_str());
                const size_t dot = p[5].find('.');
                i.decimals = dot == std::string::npos ? 0 : static_cast<int>(p[5].size() - dot - 1);
                if (p.size() > 6)
                    i.unit = Wide(p[6]);
                if (!(i.hi > i.lo) || !(i.step > 0))
                    continue;
            } else if (p[2] == "choice" && p.size() >= 4) {
                i.kind = Item::Choice;
                for (size_t c = 3; c < p.size(); ++c) {
                    const size_t colon = p[c].find(':');
                    i.choices.emplace_back(Trim(p[c].substr(0, colon)),
                                           Wide(colon == std::string::npos ? p[c] : Trim(p[c].substr(colon + 1))));
                }
            } else if (p[2] != "bool") {
                continue;
            }
            m->items.push_back(std::move(i));
        }
    }
    if (m->title.empty() || m->ini.empty() || m->items.empty())
        return nullptr;
    m->ReadValues();
    return m;
}

void ScriptMenu::ReadValues()
{
    const std::string s = ReadFile(ini);
    for (Item& i : items) {
        const auto [at, n] = Find(s, i.key);
        i.value = at == std::string::npos ? std::string() : s.substr(at, n);
    }
}

bool ScriptMenu::WriteValues()
{
    std::string s = ReadFile(ini);
    const std::string before = s;
    for (const Item& i : items) {
        if (i.value.empty())
            continue;
        const auto [at, n] = Find(s, i.key);
        if (at != std::string::npos)
            s.replace(at, n, i.value);
        else
            s += (s.empty() || s.back() == '\n' ? "" : "\n") + i.key + " = " + i.value + "\n";
    }
    dirty = false;
    if (s == before)
        return true;
    std::ofstream f(ini, std::ios::binary | std::ios::trunc);
    f << s;
    return static_cast<bool>(f);
}

void ScriptMenu::Change(int n, int dir)
{
    Item& i = items[static_cast<size_t>(n)];
    if (i.kind == Item::Bool) {
        const bool words = i.value == "true" || i.value == "false";
        const bool on = i.value == "1" || i.value == "true" || i.value == "on";
        i.value = on ? (words ? "false" : i.value == "on" ? "off" : "0") : (words ? "true" : i.value == "off" ? "on" : "1");
    } else if (i.kind == Item::Num) {
        const double v = std::clamp(atof(i.value.c_str()) + i.step * dir, i.lo, i.hi);
        char b[64];
        snprintf(b, sizeof b, "%.*f", i.decimals, v);
        i.value = b;
    } else {
        int at = -1;
        const int count = static_cast<int>(i.choices.size());
        for (int c = 0; c < count; ++c)
            if (i.choices[static_cast<size_t>(c)].first == i.value)
                at = c;
        i.value = i.choices[static_cast<size_t>(at < 0 ? 0 : (at + (dir < 0 ? count - 1 : 1)) % count)].first;
    }
    dirty = true;
    dirty_at = GetTickCount64();
}

void ScriptMenu::Slide(int n, float fill)
{
    Item& i = items[static_cast<size_t>(n)];
    if (i.kind != Item::Num)
        return;
    char b[64];
    snprintf(b, sizeof b, "%.*f", i.decimals, std::clamp(i.lo + std::round((i.hi - i.lo) * fill / i.step) * i.step, i.lo, i.hi));
    i.value = b;
    dirty = true;
    dirty_at = GetTickCount64();
}

std::wstring ScriptMenu::Shown(const Item& i) const
{
    if (i.kind == Item::Bool)
        return {};
    for (const auto& [v, text] : i.choices)
        if (v == i.value)
            return text;
    return i.value.empty() ? L"Mặc định" : Wide(i.value) + i.unit;
}

bum::Mod ScriptMenu::Describe()
{
    bum::Mod m{sizeof m, 1, this};
    Put(m.id, std::size(m.id), id);
    Put(m.title, std::size(m.title), title);
    m.rows = [](void* c) { return static_cast<int>(static_cast<ScriptMenu*>(c)->items.size()); };
    m.row = [](void* c, int n, bum::Row* r) {
        const auto* me = static_cast<ScriptMenu*>(c);
        const Item& i = me->items[static_cast<size_t>(n)];
        r->kind = i.kind == Item::Num ? bum::Number : i.kind == Item::Bool ? bum::Switch : bum::Choice;
        r->on = i.value == "1" || i.value == "true" || i.value == "on";
        r->fill = static_cast<float>((atof(i.value.c_str()) - i.lo) / (i.hi - i.lo));
        Put(r->section, std::size(r->section), i.section);
        Put(r->hint, std::size(r->hint), i.hint);
        Put(r->label, std::size(r->label), i.label);
        Put(r->value, std::size(r->value), me->Shown(i));
    };
    m.change = [](void* c, int n, int d) { static_cast<ScriptMenu*>(c)->Change(n, d); };
    m.slide = [](void* c, int n, float f) { static_cast<ScriptMenu*>(c)->Slide(n, f); };
    m.opened = [](void* c, int on) { if (on && !static_cast<ScriptMenu*>(c)->dirty) static_cast<ScriptMenu*>(c)->ReadValues(); };
    return m;
}

// Panel pages for mods that are not plugins (scripts): a text file plugins\BumMenu\<id>.menu says
// which values of which ini file can be changed. See huong-dan-them-mod.md.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "bum_menu.h"

struct ScriptMenu {
    struct Item {
        std::string key;                          // in the ini
        std::wstring section, label, hint;
        enum { Bool, Num, Choice } kind = Bool;
        double lo = 0, hi = 100, step = 1;
        int decimals = 0;
        std::wstring unit;
        std::vector<std::pair<std::string, std::wstring>> choices;   // value, shown text
        std::string value;
    };
    std::wstring id, title, ini;                  // ini: full path
    std::vector<Item> items;
    bool dirty = false;
    uint64_t dirty_at = 0;

    static std::unique_ptr<ScriptMenu> Load(const std::wstring& file, const std::wstring& root);   // null = bad file
    void ReadValues();
    bool WriteValues();                           // only the changed keys; everything else in the ini stays
    void Change(int i, int dir);
    void Slide(int i, float fill);
    std::wstring Shown(const Item& i) const;
    bum::Mod Describe();
};

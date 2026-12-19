// The look of the F3 panel: mods on the left, the settings of the chosen one on the right in titled
// groups. Two pictures side by side, because VISE takes pictures up to 1024 x 1024 only.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../VehicleHud-src/render.h"

struct HubItem {
    std::wstring section, label, value, hint;
    float fill = -1;         // 0..1: slider
    int on = -1;             // 0/1: switch
    int64_t swatch = -1;     // colour row
    bool operator==(const HubItem&) const = default;
};

struct HubView {
    std::vector<std::wstring> mods;
    int mod = 0, row = 0;
    bool side = true;        // the keys are in the list of mods
    std::wstring title, info;
    std::vector<HubItem> items;
    bool operator==(const HubView&) const = default;
};

struct HubHit { enum What { None, Mod, Row, Slider, Less, More } what = None; int index = 0; float at = 0; };

namespace hub_view {
constexpr float kSideW = 220, kMainW = 500, kH = 500;
float Scale(float screen_h);
HubHit Hit(const HubView& v, float x, float y);         // panel units, from the panel's left top
float SliderAt(float x);                                // 0..1 under x
void DrawSide(const HubView& v, float scale, Picture& out);
void DrawMain(const HubView& v, float scale, Picture& out);
} // namespace hub_view

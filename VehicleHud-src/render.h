// Draws the gauge and the settings panel into RGBA pictures (GDI+, no game code).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;   // straight alpha, top row first
};

struct GaugeState {
    int speed = 0;               // already in the shown unit
    float rpm = 0;
    float limiter = 0;           // 0 = unknown
    std::string gear = "N";      // "R", "N", "1" ...
    float fuel = -1;             // 0..1, below 0 = unknown
    float health = -1;           // 0..1, below 0 = unknown
    long long odo = -1;          // tenths of a km or mile, below 0 = not known yet
    bool miles = false;
    uint32_t color = 0xFFFFFF;   // 0xRRGGBB: arcs, icons and gear disc
    bool operator==(const GaugeState&) const = default;
};

struct PanelRow {
    std::wstring label, value;
    bool arrows = true;          // left and right change it
    bool operator==(const PanelRow&) const = default;
};
struct PanelState {
    std::wstring title, author, info, help;
    std::vector<PanelRow> rows;
    int selected = 0;
    bool operator==(const PanelState&) const = default;
};

// The colour card beside the panel, in the panel's units (1080p pixels).
struct Wheel {
    static constexpr float w = 236, h = 316, cx = 118, cy = 160, r = 92;
    // Colour under a point; outside the circle the nearest one on its edge.
    static uint32_t At(float x, float y);
    static bool Inside(float x, float y);
    static uint32_t Turn(uint32_t color, float degrees);   // next hue, for the keyboard
};

int DialTop(float limiter);      // the last number on the rev counter

class Renderer {
public:
    Renderer();
    ~Renderer();
    // dial_px: diameter of the round dial. The picture is a little wider (side arcs, icons).
    void Gauge(const GaugeState& s, float dial_px, Picture& out);
    void Panel(const PanelState& s, float scale, Picture& out);
    void ColorCard(uint32_t color, float scale, Picture& out);
    void Pointer(float scale, Picture& out);
    static float PanelScale(const PanelState& s, float scale);   // what Panel() really uses
    static constexpr float kPanelW = 500;

    // Size of the gauge picture relative to the dial diameter.
    static constexpr float kWide = 662.0f / 540.0f;
    static constexpr float kTall = 552.0f / 540.0f;

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

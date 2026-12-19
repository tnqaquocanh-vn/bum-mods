// The one place where metres become the shown unit. Mileage is stored in metres,
// so switching between km and miles never changes the stored number.
#pragma once

constexpr double kMetresPerKm = 1000.0;
constexpr double kMetresPerMile = 1609.344;   // international mile, exact

constexpr double UnitMetres(bool miles) { return miles ? kMetresPerMile : kMetresPerKm; }
// In tenths, as the odometer shows them: 1234 = 123.4
constexpr long long ShownTenths(double metres, bool miles) { return static_cast<long long>(metres * 10 / UnitMetres(miles) + 1e-6); }
constexpr int ShownSpeed(double metres_per_second, bool miles)
{
    return static_cast<int>(metres_per_second * 3600.0 / UnitMetres(miles) + 0.5);
}

static_assert(ShownSpeed(100 / 3.6, false) == 100 && ShownSpeed(100 / 3.6, true) == 62);
static_assert(ShownTenths(160934.4, false) == 1609 && ShownTenths(160934.4, true) == 1000);

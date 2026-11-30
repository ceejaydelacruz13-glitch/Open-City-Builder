// SC4_SIMPROFILE=1: where the simulation's time goes. Any pass can time itself under a name (SimProfileScope); the table
// keeps calls, total and worst milliseconds per name, on the machine's clock. The kit verb `simprofile` prints it ranked,
// with the milliseconds per simulated day since the last reset. Off (one cached getenv) when the variable is not set.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace platform {

struct SimProfileEntry {
    std::uint64_t calls = 0;
    double total = 0.0, worst = 0.0;
};

struct SimProfileTable {
    bool on = std::getenv("SC4_SIMPROFILE") != nullptr;
    std::mutex mutex;
    std::map<std::string, SimProfileEntry> entries;
    std::uint32_t resetDay = 0;
    std::chrono::steady_clock::time_point resetAt = std::chrono::steady_clock::now();
};

inline SimProfileTable& SimProfile() {
    static SimProfileTable table;
    return table;
}

inline bool SimProfileOn() { return SimProfile().on; }

inline void SimProfileAdd(const std::string& name, double ms) {
    SimProfileTable& table = SimProfile();
    std::lock_guard<std::mutex> lock(table.mutex);
    SimProfileEntry& entry = table.entries[name];
    ++entry.calls;
    entry.total += ms;
    entry.worst = std::max(entry.worst, ms);
}

inline void SimProfileReset(std::uint32_t day) {
    SimProfileTable& table = SimProfile();
    std::lock_guard<std::mutex> lock(table.mutex);
    table.entries.clear();
    table.resetDay = day;
    table.resetAt = std::chrono::steady_clock::now();
}

// Ranked by total time. `day` is the simulator's day number now.
inline void SimProfilePrint(std::FILE* out, std::uint32_t day) {
    SimProfileTable& table = SimProfile();
    std::lock_guard<std::mutex> lock(table.mutex);
    const std::uint32_t days = day - table.resetDay;
    const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - table.resetAt).count();
    std::vector<std::pair<std::string, SimProfileEntry>> rows(table.entries.begin(), table.entries.end());
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.second.total > b.second.total; });
    std::fprintf(out, "simprofile: %u days in %.0f ms (%.2f days per second), %zu names\n", days, wall, wall > 0 ? 1000.0 * days / wall : 0.0, rows.size());
    for (const auto& row : rows)
        std::fprintf(out, "simprofile: %-58s calls %9llu total %10.1f ms  per day %9.3f ms  worst %9.2f ms  share %5.1f%%\n", row.first.c_str(),
                     static_cast<unsigned long long>(row.second.calls), row.second.total, days ? row.second.total / days : 0.0, row.second.worst,
                     wall > 0 ? 100.0 * row.second.total / wall : 0.0);
}

// Times its scope under `name` when the profile is on. The name is built only then.
class SimProfileScope {
public:
    explicit SimProfileScope(const char* name) : on_(SimProfileOn()), name_(name) {
        if (on_) start_ = std::chrono::steady_clock::now();
    }
    ~SimProfileScope() {
        if (!on_) return;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count();
        SimProfileAdd(suffix_.empty() ? std::string(name_) : std::string(name_) + suffix_, ms);
    }
    // Appends to the name (a state number, an agent's name): call only when On().
    bool On() const { return on_; }
    void Suffix(const std::string& text) { suffix_ = text; }

private:
    bool on_;
    const char* name_;
    std::string suffix_;
    std::chrono::steady_clock::time_point start_;
};

}  // namespace platform

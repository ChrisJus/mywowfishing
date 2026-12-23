#pragma once
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <string>

struct Settings {
    std::wstring key = L"0";
    std::wstring threshold = L"0.089";
    double level = 0.089;
    unsigned vk = '0';
};

inline std::wstring trim(const std::wstring& s) {
    auto first = s.find_first_not_of(L" \t");
    return first == s.npos ? L"" : s.substr(first, s.find_last_not_of(L" \t") - first + 1);
}

inline bool parse(std::wstring key, std::wstring threshold, Settings& result) {
    key = key == L" " ? L"SPACE" : trim(key);
    for (auto& ch : key) if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    if (key == L"空格") key = L"SPACE";
    if (key != L"SPACE" && (key.size() != 1 ||
        !((key[0] >= 'A' && key[0] <= 'Z') || (key[0] >= '0' && key[0] <= '9'))))
        return false;
    threshold = trim(threshold);
    if (threshold.empty() || threshold.find_first_not_of(L"0123456789.") != threshold.npos)
        return false;
    wchar_t* end = nullptr;
    double value = std::wcstod(threshold.c_str(), &end);
    if (*end || !std::isfinite(value) || value < 0 || value > 1) return false;
    result = {key, threshold, value, key == L"SPACE" ? 32u : unsigned(key[0])};
    return true;
}

inline double rms(const int16_t* pcm, unsigned count) {
    if (!count) return 0;
    double sum = 0;
    for (unsigned i = 0; i < count; ++i) {
        double value = pcm[i] / 32768.0;
        sum += value * value;
    }
    return std::sqrt(sum / count);
}

struct Cycle {
    enum Phase { Delay, Listening, Cooldown } phase = Delay;
    uint64_t deadline = 0;
    void start(uint64_t now) { phase = Delay; deadline = now + 2000; }

    // Return true only on transitions that require a single key press.
    bool step(uint64_t now, double level, double threshold, unsigned waitMs) {
        if (phase == Listening && level > threshold) {
            phase = Cooldown;
            deadline = now + waitMs;
        } else if (now >= deadline) {
            phase = Listening;
            deadline = now + 120000;
        } else return false;
        return true;
    }
};

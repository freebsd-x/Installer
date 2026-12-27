#pragma once
// The installer's pages, and what may be typed on them. Nothing here draws or talks to the
// desktop. The root helper checks everything again (xserver's install_plan.h): this is only
// to say it at once, beside the field.
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace installer {

enum class Page { Start, Disk, You, Zone, Check, Installing, Done };
inline constexpr std::array kPages = {Page::Start, Page::Disk, Page::You, Page::Zone, Page::Check, Page::Installing, Page::Done};
inline constexpr int kSteps = 5;                      // those with questions

inline Page next(Page p) noexcept { return p == Page::Done ? p : kPages[static_cast<size_t>(p) + 1]; }
// From the installing on there's no way back: the disk has been erased.
inline bool canGoBack(Page p) noexcept { return p > Page::Start && p < Page::Installing; }
inline Page back(Page p) noexcept { return canGoBack(p) ? kPages[static_cast<size_t>(p) - 1] : p; }
inline int stepOf(Page p) noexcept { return p < Page::Installing ? static_cast<int>(p) + 1 : 0; }

// The first start of a computer that nobody uses: the questions about the person alone.
inline constexpr std::array kFirstPages = {Page::Start, Page::You, Page::Zone, Page::Done};
inline Page firstNext(Page p) noexcept { return p == Page::Start ? Page::You : p == Page::You ? Page::Zone : Page::Done; }
inline Page firstBack(Page p) noexcept { return p == Page::Zone ? Page::You : p == Page::You ? Page::Start : p; }
inline int firstStepOf(Page p) noexcept { return p == Page::Start ? 1 : p == Page::You ? 2 : p == Page::Zone ? 3 : 0; }
inline constexpr int kFirstSteps = 3;
inline const char* firstTitleOf(Page p) noexcept { return p == Page::Start ? "Welcome to FreeBSD-X" : p == Page::You ? "Who will use it?" : p == Page::Zone ? "Where are you?" : "It's ready"; }

inline const char* titleOf(Page p) noexcept {
    switch (p) {
    case Page::Start:      return "Install FreeBSD-X";
    case Page::Disk:       return "Where should it go?";
    case Page::You:        return "Who will use it?";
    case Page::Zone:       return "Where are you?";
    case Page::Check:      return "Ready to install";
    case Page::Installing: return "Installing";
    case Page::Done:       return "FreeBSD-X is installed";
    }
    return "";
}

// As on the box: 256 GB, 1 TB (powers of ten); a little one with a decimal.
inline std::string sizeShown(uint64_t bytes) {
    const char* unit = "GB";
    uint64_t tenths = (bytes + 50'000'000) / 100'000'000;
    if (tenths >= 9'995) { unit = "TB"; tenths = (bytes + 50'000'000'000) / 100'000'000'000; }
    if (tenths >= 100 || tenths % 10 == 0) return std::to_string((tenths + 5) / 10) + " " + unit;
    return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + " " + unit;
}

inline bool isLetter(char c) noexcept { return c >= 'a' && c <= 'z'; }
inline bool isDigit(char c) noexcept { return c >= '0' && c <= '9'; }

// A sign-in name from a full one: "Sam Lee" → "sam"; "" from one with no Latin letters.
inline std::string loginFrom(std::string_view full) {
    std::string out;
    for (char c : full) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (isLetter(c) || (isDigit(c) && !out.empty())) out += c;
        else if (!out.empty() && c == ' ') break;
    }
    return out.substr(0, 32);
}

// What's wrong with each, in words; "" when nothing is.
inline const char* loginWrong(std::string_view s) noexcept {
    if (s.empty()) return "Choose a name to sign in with";
    if (!isLetter(s[0])) return "Start with a small letter";
    if (s.size() > 32) return "At most 32 letters";
    if (!std::ranges::all_of(s, [](char c) { return isLetter(c) || isDigit(c) || c == '_' || c == '-'; }))
        return "Small letters, digits, - and _ only";
    for (const char* taken : {"root", "toor", "daemon", "operator", "bin", "tty", "kmem", "games", "news", "man", "sshd", "nobody",
                              "wheel", "video", "www", "tests", "proxy", "bind", "hast", "ntpd", "xgreeter", "messagebus", "avahi", "cups"})
        if (s == taken) return "The system has that name already";
    return "";
}
inline const char* fullNameWrong(std::string_view s) noexcept {
    if (s.size() > 63) return "That name is too long";
    return std::ranges::any_of(s, [](unsigned char c) { return c < 0x20 || c == 0x7f || c == ':' || c == ',' || c == '&'; })
               ? "A name can't have : , or & in it" : "";
}
inline const char* passwordWrong(std::string_view a, std::string_view b) noexcept {
    if (a.empty()) return "Choose a password";
    if (a.size() < 8) return "At least 8 letters";
    if (a.size() > 128) return "At most 128 letters";
    if (std::ranges::any_of(a, [](unsigned char c) { return c < 0x20 || c == 0x7f; })) return "That can't be typed to sign in";
    return a == b ? "" : "The two passwords aren't the same";
}
// The disk's: typed when the computer starts, before there is any keyboard layout but the US one.
inline const char* diskPasswordWrong(std::string_view a, std::string_view b) noexcept {
    if (a.empty()) return "Choose a password for the disk";
    if (a.size() < 8) return "At least 8 letters";
    if (a.size() > 128) return "At most 128 letters";
    if (std::ranges::any_of(a, [](unsigned char c) { return c < 0x20 || c > 0x7e; })) return "Only English letters, digits and signs can be typed when the computer starts";
    return a == b ? "" : "The two passwords aren't the same";
}
// Are a layout's letters and digits where the US one has them?
inline bool likeUs(std::string_view code, std::string_view variant) noexcept { return (code == "us" && variant.empty()) || code == "kr"; }

// The time zone to begin with, from the language chosen ("ko_KR.UTF-8"): its country's,
// where the country has one zone. "" where it has several, or isn't known: UTC until chosen.
inline const char* zoneFor(std::string_view locale) noexcept {
    struct Country { std::string_view code; const char* zone; };
    static constexpr Country kOneZone[] = {
        {"KR", "Asia/Seoul"}, {"JP", "Asia/Tokyo"}, {"CN", "Asia/Shanghai"}, {"TW", "Asia/Taipei"}, {"VN", "Asia/Ho_Chi_Minh"},
        {"TH", "Asia/Bangkok"}, {"IN", "Asia/Kolkata"}, {"DE", "Europe/Berlin"}, {"FR", "Europe/Paris"}, {"IT", "Europe/Rome"},
        {"NL", "Europe/Amsterdam"}, {"PL", "Europe/Warsaw"}, {"SE", "Europe/Stockholm"}, {"GB", "Europe/London"}, {"TR", "Europe/Istanbul"}};
    const size_t under = locale.find('_');
    if (under == std::string_view::npos || locale.size() < under + 3) return "";
    const std::string_view country = locale.substr(under + 1, 2);
    for (const auto& c : kOneZone) if (c.code == country) return c.zone;
    return "";
}
inline const char* hostnameWrong(std::string_view s) noexcept {
    if (s.empty()) return "Give this computer a name";
    if (s.size() > 63) return "At most 63 letters";
    const bool ok = std::ranges::all_of(s, [](char c) { return isLetter(c) || (c >= 'A' && c <= 'Z') || isDigit(c) || c == '-'; });
    return ok && s.front() != '-' && s.back() != '-' ? "" : "Letters, digits and - only";
}

}  // namespace installer

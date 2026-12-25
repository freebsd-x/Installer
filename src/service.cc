// The installer's Service through the desktop: com.freebsdx.Install for the installing, and
// what Settings uses for the language, the keyboard and restarting.
#include "service.h"
#include "shared/protocol.h"
#include "xkit/xbus_client.h"
#include <cstring>

namespace installer {
namespace {

using namespace fbx::shared;
using fbx::xkit::XBusClient;

template <size_t N> void put(char (&to)[N], const std::string& s) { std::memset(to, 0, N); std::memcpy(to, s.data(), std::min(s.size(), N - 1)); }
template <size_t N> std::string str(const char (&s)[N]) { return std::string(s, ::strnlen(s, N)); }
template <typename T> T as(const XBusMessage& m) { T t{}; std::memcpy(&t, m.payload_, std::min(sizeof(t), sizeof(m.payload_))); return t; }

class Desktop final : public Service {
public:
    explicit Desktop(XBusClient& bus) : bus_(bus) {}

    void disks(std::function<void(bool, std::vector<Disk>)> then) override {
        if (listing_) return;                            // (one list at a time)
        listing_ = true;
        found_.clear();
        page(0, std::move(then));
    }
    void start(const Choices& c, std::function<void(std::string)> then) override {
        const std::pair<const char*, std::string> all[] = {
            {"disk", c.disk}, {"disk_bytes", std::to_string(c.disk_bytes)}, {"login", c.login}, {"full_name", c.full_name},
            {"password_hash", c.password_hash}, {"root_password", c.root_password ? "1" : "0"}, {"hostname", c.hostname},
            {"keyboard", c.keyboard}, {"locale", c.locale}, {"timezone", c.timezone}};
        for (const auto& [name, value] : all) {
            InstallAnswer a{};
            put(a.name_, name);
            put(a.value_, value);
            call("Install", InstallOpcode::Answer, a);
        }
        call("Install", InstallOpcode::Start, 0u, [then = std::move(then)](const XBusMessage& m) {
            const auto r = as<InstallResult>(m);
            then(r.ok_ ? "" : str(r.why_));
        });
    }
    void progress(std::function<void(Progress)> then) override {
        call("Install", InstallOpcode::GetProgress, 0u, [then = std::move(then)](const XBusMessage& m) {
            const auto r = as<InstallProgress>(m);
            Progress p;
            if (r.state_ <= static_cast<uint32_t>(InstallState::Cancelled)) p.state = static_cast<Progress::State>(r.state_);
            p.percent = static_cast<int>(std::min(r.percent_, 100u));
            p.say = str(r.say_);
            p.error = str(r.error_);
            then(p);
        });
    }
    void cancel() override { call("Install", InstallOpcode::Cancel, 0u); }
    void restart() override { call("Power", PowerOpcode::Reboot, 0u); }
    void language(const std::string& locale) override {
        LocaleSetRequest r{};
        put(r.locale_, locale);
        call("Locale", LocaleOpcode::SetLocale, r);
    }
    void keyboard(const std::string& code, const std::string& variant) override {
        KeymapRequest r{};
        put(r.layout_, code);
        put(r.variant_, variant);
        call("Keymap", KeymapOpcode::SetLayout, r);
    }

private:
    template <typename T>
    void call(const char* service, auto op, const T& payload, XBusClient::ResponseCallback then = nullptr) {
        bus_.Call(std::string("com.freebsdx.") + service, static_cast<uint32_t>(op),
                  {reinterpret_cast<const uint8_t*>(&payload), sizeof(payload)}, std::move(then));
    }
    void page(uint32_t index, std::function<void(bool, std::vector<Disk>)> then) {
        call("Install", InstallOpcode::ListDisks, index, [this, index, then = std::move(then)](const XBusMessage& m) {
            const auto p = as<InstallDiskPage>(m);
            if (index < p.count_) found_.push_back({str(p.name_), str(p.model_), str(p.why_not_), p.bytes_});
            if (index + 1 < p.count_ && index < 64) { page(index + 1, then); return; }
            listing_ = false;
            then(p.can_install_ != 0, found_);
        });
    }

    XBusClient& bus_;
    bool listing_ = false;
    std::vector<Disk> found_;
};

}  // namespace

std::unique_ptr<Service> makeService(XBusClient& bus) { return std::make_unique<Desktop>(bus); }

}  // namespace installer

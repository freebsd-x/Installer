#pragma once
// What the installer asks of the system. service.cc asks the desktop (com.freebsdx.Install,
// which has the root helper, xinstalld, do it); tests and previews have one made up.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fbx::xkit { class XBusClient; }

namespace installer {

struct Disk {
    std::string name, model, why_not;     // why it can't be chosen ("" if it can)
    uint64_t bytes = 0;
    std::string serial;                   // "" if it has none
    // A USB drive, by its name: the system on it is for taking along, and the computer it's plugged
    // into goes on starting its own.
    bool usb() const { return name.starts_with("da"); }
    bool operator==(const Disk&) const = default;
    // The same one still, not another in its place?
    bool is(const Disk& o) const { return name == o.name && bytes == o.bytes && model == o.model && serial == o.serial; }
};

struct Progress {
    enum class State : uint8_t { Idle, Running, Done, Failed, Cancelled };
    State state = State::Idle;
    int percent = 0;
    std::string say, error;
};

struct Choices {
    Disk disk;
    std::string login, full_name, password_hash, hostname, keyboard, locale, timezone;
    std::string disk_password;            // "": the disk isn't encrypted
    bool root_password = false, clock_local = false;
};

class Service {
public:
    virtual ~Service() = default;
    // Only the live stick installs, and so far only where UEFI starts the computer.
    enum class Can : uint8_t { Yes, NotTheStick, Bios };
    virtual void disks(std::function<void(Can, std::vector<Disk>)> then) = 0;
    // "" once it has started, or why it didn't.
    virtual void start(const Choices& c, std::function<void(std::string)> then) = 0;
    // The first start of a computer nobody uses: the person of `c`; then on to the sign-in screen.
    virtual void asSignInScreen() = 0;
    virtual void firstPerson(const Choices& c, std::function<void(std::string)> then) = 0;
    virtual void toSignIn() = 0;
    virtual void progress(std::function<void(Progress)> then) = 0;
    // The last lines of what was done, `most` of them.
    virtual void log(int most, std::function<void(std::vector<std::string>)> then) = 0;
    virtual void cancel() = 0;
    virtual void restart() = 0;
    virtual void language(const std::string& locale) = 0;          // of this desktop, at once
    virtual void keyboard(const std::string& code, const std::string& variant) = 0;
};

std::unique_ptr<Service> makeService(fbx::xkit::XBusClient& bus);

}  // namespace installer

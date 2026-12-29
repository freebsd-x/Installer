// Install FreeBSD-X: from the live stick onto this computer's disk. Five pages of questions,
// one that shows them all before anything is touched, then how it's going. This app asks and
// shows; the root helper (xserver's xinstalld), reached through service.h, does it. Closed
// halfway, the installing goes on, and the app opens again where it is.
#include "flow.h"
#include "service.h"
#include "../../Settings.xapp/src/zones.h"
#include "../../Welcome.xapp/src/flow.h"          // (the keyboards)
#include "shared/icons.h"
#include "shared/protocol.h"
#include "xkit/application.h"
#include "xkit/list_view.h"
#include "xkit/translator.h"
#include "xkit/widget.h"
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iterator>
#include <unistd.h>

using namespace fbx::xkit;
using namespace fbx::shared;
using installer::Page;
using W = std::shared_ptr<Widget>;
using Widgets = std::vector<W>;

namespace {

struct Language { const char* locale; const char* name; };
constexpr Language kLanguages[] = {{"en_US.UTF-8", "English"}, {"ko_KR.UTF-8", "한국어"}};

std::shared_ptr<TextWidget> text(const std::string& s, TextRole size, bool faint = false, uint16_t weight = 400) {
    auto t = std::make_shared<TextWidget>(s, textSize(size));
    if (faint) t->setColor(ThemeRole::TextSecondary);
    if (weight != 400) t->setFontWeight(weight);
    return t;
}
std::shared_ptr<FlexRow> row(Widgets w, float gap = 10) {
    auto r = std::make_shared<FlexRow>(std::move(w));
    r->setGap(gap);
    r->setCrossAxisAlignment(CrossAxisAlignment::Center);
    return r;
}
std::shared_ptr<FlexColumn> column(Widgets w, float gap = 8) {
    auto c = std::make_shared<FlexColumn>(std::move(w));
    c->setGap(gap);
    c->setCrossAxisAlignment(CrossAxisAlignment::Stretch);
    return c;
}
W push() { return std::make_shared<Spacer>(1, 1, true); }
std::shared_ptr<ButtonWidget> button(const std::string& label, std::function<void()> on, bool main = false) {
    auto b = std::make_shared<ButtonWidget>(tr(label), std::move(on));
    b->setPadding(10);
    if (main) {
        b->setBackgroundColor(ThemeRole::AccentFill);
        b->setColor(ThemeRole::OnAccent);
        b->setBorderRadius(radius::control);
    }
    b->setAccessibilityLabel(tr(label));
    return b;
}
W card(W inside) {
    auto r = row({std::move(inside)}, 16);
    r->setPadding(14);
    r->setBackgroundColor(ThemeRole::Surface);
    r->setBorderRadius(radius::card);
    return r;
}
// A row in a card: what it is, a line saying more, and its control at the right.
W setting(const std::string& title, W more, W control) {
    auto words = column({text(tr(title), TextRole::Subtitle)}, 2);
    if (more) words->addChild(std::move(more));
    words->setFlexGrow(1.0f);
    auto r = row({words, std::move(control)}, 16);
    r->setFlexGrow(1.0f);
    return card(r);
}

// A field looks like one: the window's colour, on the card's.
void boxed(TextInputWidget& f) {
    f.setPadding(8);
    f.setBorderRadius(radius::control);
    f.setBackgroundColor(ThemeRole::Background);
}

class App {
public:
    // first: nobody uses this computer yet, and this is in the sign-in screen's place.
    explicit App(bool first) : first_(first) {
        std::ifstream f("/usr/share/zoneinfo/zone1970.tab");       // (before the sandbox)
        std::ifstream countries("/usr/share/misc/iso3166");
        zones_ = settings::zonesFrom(std::string(std::istreambuf_iterator<char>(f), {}), std::string(std::istreambuf_iterator<char>(countries), {}));
        const char* own = std::getenv("FBX_LOCALE_DIR");
        for (size_t i = 0; i < std::size(kLanguages); ++i) {
            const std::string lang = std::string(kLanguages[i].locale).substr(0, 2);
            std::ifstream words(std::string(own && *own ? own : "/usr/local/share/freebsdx/locale") + "/" + lang + ".lang");
            words_[i] = std::string(std::istreambuf_iterator<char>(words), {});   // (English has none)
            if (const char* now = std::getenv("FBX_LOCALE"); now && std::string_view(now).starts_with(lang)) language_ = static_cast<int>(i);
        }
        if (const char* z = installer::zoneFor(kLanguages[language_].locale); *z) zone_ = z;   // (as the language page does)
    }
    ~App() { forgetPasswords(); }
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    W build() {
        step_ = text("", TextRole::Body, true);
        title_ = std::make_shared<TextWidget>("", textSize(TextRole::Display));
        title_->setFontWeight(600);
        body_ = column({}, 12);
        auto scroll = std::make_shared<ScrollViewWidget>(body_);
        scroll->setFlexGrow(1.0f);
        back_ = button("Back", [this] { go(first_ ? installer::firstBack(page_) : installer::back(page_)); });
        next_ = button("Next", [this] { forward(); }, true);
        foot_ = row({back_, push(), next_});
        inside_ = column({step_, title_, scroll, foot_}, 16);
        inside_->setPadding(32);
        inside_->setFlexGrow(1.0f);
        root_ = column({inside_}, 0);
        show();
        return root_;
    }

    void start(XBusClient& bus) {
        service_ = installer::makeService(bus);
        if (first_) service_->asSignInScreen();
        XApplication::setTitle(tr(titleNow(Page::Start)));
        XApplication::setOnResize([this](int w, int) { fit(w); });
        int w = 0, h = 0;
        XApplication::windowSize(w, h);
        if (w > 0) fit(w);
        if (!first_) lookForDisks();
        if (!first_) service_->progress([this](const installer::Progress& p) {    // (closed while it was going)
            if (p.state == installer::Progress::State::Running) { progress_ = p; go(Page::Installing); }
        });
        XApplication::setOnEscape([this] {                     // Back; or, asked whether to stop, no
            if (asking_) { asking_ = false; show(); return true; }
            if (!back_->isVisible() || !back_->onPressed()) return false;
            const auto back = back_->onPressed();              // (its own: the page made anew gives it another)
            back();
            return true;
        });
        XApplication::setOnFrame([this] { tick(); });
    }

private:
    using Clock = std::chrono::steady_clock;

    const char* titleNow(Page p) const { return first_ ? installer::firstTitleOf(p) : installer::titleOf(p); }
    void fit(int window_w) {
        const float side = std::max(0.0f, (static_cast<float>(window_w) - 760.0f) / 2.0f);
        inside_->setMargin(0, side, 0, side);
        XApplication::requestFrame();
    }

    // ── From page to page ────────────────────────────────────────────────────
    void go(Page p) {
        page_ = p;
        show();
        XApplication::announce(tr(titleNow(p)));
        if (p == Page::Disk) lookForDisks();
        if (p == Page::Installing) follow();
    }

    void show() {
        const int step = first_ ? installer::firstStepOf(page_) : installer::stepOf(page_);
        step_->setText(step ? trf("Step {0} of {1}", {std::to_string(step), std::to_string(first_ ? installer::kFirstSteps : installer::kSteps)}) : "");
        title_->setText(tr(titleNow(page_)));
        body_->clearChildren();
        full_ = login_ = pass_ = again_ = host_ = find_ = nullptr;
        wrong_ = say_ = nullptr;
        bar_ = nullptr;
        zone_list_ = nullptr;
        focus_ = nullptr;
        next_->setOnPressed([this] { forward(); });
        next_->setVisibility(true);
        name(next_, page_ == Page::Check ? "Erase and install" : "Next");
        next_->setBackgroundColor(page_ == Page::Check ? ThemeRole::DangerFill : ThemeRole::AccentFill);
        next_->setColor(page_ == Page::Check ? ThemeRole::OnDanger : ThemeRole::OnAccent);
        back_->setVisibility(first_ ? installer::firstBack(page_) != page_ && !starting_ : installer::canGoBack(page_));
        switch (page_) {
        case Page::Start:      startPage(); break;
        case Page::Disk:       diskPage(); break;
        case Page::You:        youPage(); break;
        case Page::Zone:       zonePage(); break;
        case Page::Check:      checkPage(); break;
        case Page::Installing: installingPage(); break;
        case Page::Done:       donePage(); break;
        }
        enable();
        XApplication::requestFrame();
    }

    static void name(const std::shared_ptr<ButtonWidget>& b, const char* label) {
        b->setText(tr(label));
        b->setAccessibilityLabel(tr(label));
    }

    void speak() {
        Translator::global().loadFromText(words_[language_]);
        XApplication::setTitle(tr(titleNow(Page::Start)));
        name(back_, "Back");
        show();
    }

    // Next only when the page is answered; what's missing is said on the page.
    void enable() {
        bool ok = true;
        if (page_ == Page::Start) ok = first_ || can_install_;
        if (first_ && page_ == Page::Zone) ok = !starting_;
        if (page_ == Page::Disk) ok = chosen() != nullptr && diskWrong().empty();
        if (page_ == Page::You) ok = youWrong().empty();
        if (page_ == Page::Check) ok = sure_ && !starting_;
        next_->setDisabled(!ok);
        XApplication::requestFrame();
    }

    void forward() {
        if (next_->isDisabled()) return;
        if (page_ == Page::Check) { install(); return; }
        if (first_ && page_ == Page::Zone) { setUp(); return; }
        go(first_ ? installer::firstNext(page_) : installer::next(page_));
    }

    void add(W w) { body_->addChild(std::move(w)); }
    void say(const std::string& s, bool faint = true) {
        for (const auto& line : wrapped(tr(s))) add(text(line, TextRole::Subtitle, faint));
    }
    // In lines that fit the column (text doesn't wrap by itself); a Hangul letter is two wide.
    static std::vector<std::string> wrapped(const std::string& s) {
        const auto cols = [](std::string_view t) {
            size_t n = 0;
            for (const unsigned char c : t) n += (c & 0xC0) == 0x80 ? 0 : c >= 0xE0 ? 2 : 1;
            return n;
        };
        std::vector<std::string> out(1);
        for (size_t at = 0; at < s.size();) {
            const size_t sp = std::min(s.find(' ', at), s.size());
            const std::string word = s.substr(at, sp - at);
            if (!out.back().empty() && cols(out.back()) + 1 + cols(word) > 88) out.emplace_back();
            out.back() += (out.back().empty() ? "" : " ") + word;
            at = sp + 1;
        }
        return out;
    }

    // ── 1: The language and the keys ─────────────────────────────────────────
    void startPage() {
        if (first_) say("This computer has no accounts yet. A few questions, and it's ready.");
        else if (looked_ && !can_install_ && !bios_) {
            say("This is an installed system, not the live USB stick, so there's nothing to install from here.", false);
            say("Start the computer from the FreeBSD-X USB stick, and open this again.");
            return;
        }
        if (bios_) {
            say("This computer can't be installed on yet: it starts with a BIOS, and FreeBSD-X installs only where UEFI starts the computer.", false);
            say("You can go on trying FreeBSD-X from the stick. If the computer's setup has a choice between UEFI and Legacy (or CSM), "
                "choose UEFI, and start from the stick again.");
        } else if (!first_) {
            say("This puts FreeBSD-X on this computer. It needs no internet, "
                "and changes nothing until you've seen everything on one page and said yes.");
        }
        std::vector<std::string> names;
        for (const auto& l : kLanguages) names.emplace_back(l.name);
        auto languages = std::make_shared<DropdownWidget>(names, language_, [this](int i) {
            if (i < 0 || i >= static_cast<int>(std::size(kLanguages))) return;
            language_ = i;
            service_->language(kLanguages[i].locale);
            // The time zone that goes with it, until the person chooses one themself.
            if (!zone_chosen_) { const char* z = installer::zoneFor(kLanguages[i].locale); zone_ = *z ? z : "UTC"; }
            XApplication::post([this] {                             // (this page, in it)
                speak();
            });
        });
        languages->setAccessibilityLabel(tr("Language"));
        add(setting("Language", nullptr, languages));
        if (bios_) return;
        std::vector<std::string> keys;
        for (const auto& l : welcome::kLayouts) keys.emplace_back(tr(l.name));
        auto layouts = std::make_shared<DropdownWidget>(keys, layout_, [this](int i) {
            if (i < 0 || i >= static_cast<int>(std::size(welcome::kLayouts))) return;
            layout_ = i;                                            // (at once: the password is typed on it)
            service_->keyboard(welcome::kLayouts[i].code, welcome::kLayouts[i].variant);
        });
        layouts->setAccessibilityLabel(tr("Keyboard layout"));
        add(setting("Keyboard layout", nullptr, layouts));
    }

    // ── 2: The disk ──────────────────────────────────────────────────────────
    const installer::Disk* chosen() const {
        for (const auto& d : disks_) if (d.is(disk_) && d.why_not.empty()) return &d;
        return nullptr;
    }
    static std::string called(const installer::Disk& d) { return d.model.empty() ? d.name : d.model; }

    void lookForDisks() {
        service_->disks([this](installer::Service::Can how, std::vector<installer::Disk> found) {
            const bool can = how == installer::Service::Can::Yes, bios = how == installer::Service::Can::Bios;
            const bool same = looked_ && can == can_install_ && bios == bios_ && found == disks_;
            looked_ = true;
            if (same) return;
            can_install_ = can;
            bios_ = bios;
            disks_ = std::move(found);
            if (!chosen()) { disk_ = {}; sure_ = false; }
            // (The last page too: a disk that has gone can't be the one that's erased.)
            if (page_ == Page::Start || page_ == Page::Disk) show();
            else if (page_ == Page::Check && disk_.name.empty()) go(Page::Disk);
        });
    }

    void diskPage() {
        say("FreeBSD-X takes the whole disk. Everything on the one you choose will be erased.");
        if (disks_.empty()) add(text(tr("No disks were found."), TextRole::Subtitle));
        for (const auto& d : disks_) {
            const bool picked = d.is(disk_), can = d.why_not.empty();
            auto icon = std::make_shared<TextWidget>(ICON_DRIVE, textSize(TextRole::LargeTitle));
            icon->setColor(can ? ThemeRole::AccentText : ThemeRole::TextSecondary);
            auto words = column({text(called(d), TextRole::Subtitle, !can, picked ? 600 : 400),
                                 text(installer::sizeShown(d.bytes) + "  ·  " + d.name + (can ? "" : "  ·  " + tr(d.why_not)), TextRole::Body, true)}, 2);
            // (Two of the same model and size are told apart by it: it's on their labels too.)
            const std::string serial = d.serial.empty() ? "" : trf("Serial number {0}", {d.serial});
            if (!serial.empty()) words->addChild(text(serial, TextRole::Body, true));
            words->setFlexGrow(1.0f);
            auto mark = text(picked ? ICON_CHECK : "", TextRole::Subtitle);
            auto b = std::make_shared<ButtonWidget>(row({icon, words, mark}, 16), [this, d] {
                if (!d.is(disk_)) sure_ = false;
                disk_ = d;
                show();
            });
            b->setPadding(14);
            b->setBorderRadius(radius::card);
            b->setBackgroundColor(picked ? ThemeRole::AccentSubtle : ThemeRole::Surface);
            b->setDisabled(!can);
            b->setKey("disk:" + d.name);                             // (chosen, it's called something else: the keyboard stays on it)
            b->setAccessibilityLabel(called(d) + ", " + installer::sizeShown(d.bytes) + (serial.empty() ? "" : ", " + serial) + (can ? picked ? ", " + tr("chosen") : "" : ", " + tr(d.why_not)));
            add(b);
        }
        auto lock = std::make_shared<SwitchWidget>(encrypt_, [this](bool on) {
            encrypt_ = on;
            if (!on) { wipe(disk_pass_); wipe(disk_again_); }
            XApplication::post([this] { show(); });                 // (this switch is on the page)
        });
        lock->setAccessibilityLabel(tr("Encrypt the disk"));
        auto why = column({}, 2);
        for (const auto& l : wrapped(tr("Whoever finds or steals this computer can't read your files. It asks for the disk's password each time it starts.")))
            why->addChild(text(l, TextRole::Body, true));
        add(setting("Encrypt the disk", why, lock));
        if (!encrypt_) return;
        auto first = field("Password for the disk", disk_pass_, disk_pass_, true), again = field("Password again", disk_again_, disk_again_, true);
        add(setting("Password for the disk", text(tr("At least 8 letters"), TextRole::Body, true), first));
        add(setting("Password again", nullptr, again));
        say("Keep this password somewhere safe. Without it nobody can ever open this disk again, and nobody can help with that.", false);
        const auto& k = welcome::kLayouts[layout_];
        if (!installer::likeUs(k.code, k.variant))
            say("When the computer starts, the keys are those of a US keyboard, not of the one you chose. Choose a password you can type on that.", false);
        wrong_ = text(tr(diskWrong()), TextRole::Body, true);
        add(wrong_);
        if (disk_pass_.empty() && chosen()) focus_ = first;
    }
    std::string diskWrong() const { return encrypt_ ? installer::diskPasswordWrong(disk_pass_, disk_again_) : ""; }

    // ── 3: Who ───────────────────────────────────────────────────────────────
    std::shared_ptr<TextInputWidget> field(const char* label, const std::string& value, std::string& keep, bool secret = false) {
        auto f = std::make_shared<TextInputWidget>(value);
        f->setAccessibilityLabel(tr(label));
        f->setPasswordMode(secret);
        f->setFixedSize(300, 36);
        boxed(*f);
        f->setOnChanged([this, &keep](const std::string& s) { keep = s; changed(); });
        // (Enter: on to the next page, or with something missing to the next field.)
        f->setOnSubmit([this](const std::string&) { XApplication::post([this] { if (next_->isDisabled()) XApplication::moveFocus(true); else forward(); }); });
        return f;
    }
    std::string youWrong() const {
        for (const char* w : {installer::fullNameWrong(full_name_), installer::loginWrong(login_name_),
                              installer::passwordWrong(password_, password_again_), installer::hostnameWrong(hostname_)})
            if (*w) return w;
        return "";
    }
    void changed() {
        // The sign-in name follows the full one until it's changed by hand.
        if (login_ && login_->text() != login_name_) login_->setText(login_name_);
        if (full_ && login_ && !own_login_) {
            login_name_ = installer::loginFrom(full_name_);
            login_->setText(login_name_);
        }
        if (wrong_) wrong_->setText(tr(page_ == Page::Disk ? diskWrong() : youWrong()));
        enable();
    }
    void youPage() {
        full_ = field("Your name", full_name_, full_name_);
        // (With the sign-in name emptied, it follows again: emptying it alone brings nothing back.)
        full_->setOnChanged([this](const std::string& s) { if (login_name_.empty()) own_login_ = false; full_name_ = s; changed(); });
        login_ = field("Sign-in name", login_name_, login_name_);
        login_->setOnChanged([this](const std::string& s) { own_login_ = true; login_name_ = s; changed(); });
        pass_ = field("Password", password_, password_, true);
        again_ = field("Password again", password_again_, password_again_, true);
        host_ = field("This computer's name", hostname_, hostname_);
        add(setting("Your name", text(tr("Shown when you sign in"), TextRole::Body, true), full_));
        add(setting("Sign-in name", text(tr("Your folder has this name too"), TextRole::Body, true), login_));
        add(setting("Password", text(tr("At least 8 letters"), TextRole::Body, true), pass_));
        add(setting("Password again", nullptr, again_));
        add(setting("This computer's name", text(tr("How others on the network see it"), TextRole::Body, true), host_));
        auto root = std::make_shared<SwitchWidget>(root_password_, [this](bool on) { root_password_ = on; });
        root->setAccessibilityLabel(tr("The same password for root"));
        if (!first_) add(setting("The same password for root", text(tr("Off: root can't sign in. You can still do everything with your own password."), TextRole::Body, true), root));
        wrong_ = text(tr(youWrong()), TextRole::Body, true);
        add(wrong_);
        focus_ = full_;
    }

    // ── 4: Where ─────────────────────────────────────────────────────────────
    std::string city() const {
        for (const auto& z : zones_) if (z.id == zone_) return z.city;
        return zone_;
    }
    void zonePage() {
        say_ = text("", TextRole::Subtitle);
        add(say_);
        find_ = std::make_shared<TextInputWidget>();
        find_->setPlaceholder(tr("Find a city"));
        find_->setAccessibilityLabel(tr("Find a city"));
        find_->setFixedSize(380, 36);
        boxed(*find_);
        find_->setBackgroundColor(ThemeRole::Surface);         // (this one is on the window itself)
        // The likeliest is chosen as it's typed, and said above: Next goes on with it.
        find_->setOnChanged([this](const std::string& typed) {
            found_ = settings::zonesLike(zones_, typed);
            if (typed.find_first_not_of(' ') != typed.npos && !found_.empty()) { zone_ = zones_[found_[0]].id; zone_chosen_ = true; }
            showZones();
        });
        find_->setOnSubmit([this](const std::string&) {
            // (With nothing typed the first one is only the first of all there are: the zone stays.)
            if (find_->text().empty()) XApplication::post([this] { forward(); });
            else if (!found_.empty()) { zone_ = zones_[found_[0]].id; zone_chosen_ = true; showZones(); }
        });
        add(row({find_, push()}));
        zone_list_ = std::make_shared<ListViewWidget>();
        zone_list_->setPlain(true);
        zone_list_->setAccessibilityLabel(tr("Time zone"));
        zone_list_->setOnOpen([this](size_t i) { if (i < found_.size()) { zone_ = zones_[found_[i]].id; zone_chosen_ = true; sayZone(); } });
        auto list = std::make_shared<ScrollViewWidget>(zone_list_);
        list->setFixedSize(380, 300);
        add(row({list, push()}));
        // The computer's own clock, as it was read at the start (taken as world time): whoever
        // sees their own time in it has a clock that keeps local time, as Windows sets one.
        char now[8] = "";
        const std::time_t t = std::time(nullptr);
        std::tm tm{};
        std::strftime(now, sizeof(now), "%H:%M", ::gmtime_r(&t, &tm));
        auto local = std::make_shared<CheckboxWidget>(clock_local_, [this](bool on) { clock_local_ = on; });
        local->setAccessibilityLabel(tr("The computer's own clock keeps local time"));
        auto why = column({}, 2);                               // (text doesn't wrap by itself)
        for (const auto& l : wrapped(trf("Its clock says {0} now. Tick this only if that is the time where you are. Where Windows is installed, it's found by itself.", {now})))
            why->addChild(text(l, TextRole::Body, true));
        add(setting("The computer's own clock keeps local time", why, local));
        if (first_) {
            wrong_ = text(tr(start_error_), TextRole::Body);
            wrong_->setColor(ThemeRole::Danger);
            add(wrong_);
        }
        showZones();
        focus_ = find_;
    }
    void sayZone() {
        std::string say = trf("The clock will show the time in {0}.", {city()});
        if (found_.empty()) say = trf("Nothing found for “{0}”.", {find_->text()}) + " " + say;
        say_->setText(say);
        XApplication::requestFrame();
    }
    void showZones() {
        found_ = settings::zonesLike(zones_, find_->text());
        std::vector<ListRow> rows;
        size_t now = ListViewWidget::kNone;
        for (const size_t z : found_) {
            if (zones_[z].id == zone_) now = rows.size();
            rows.push_back({.text = zones_[z].city, .detail = zones_[z].where()});
        }
        zone_list_->setRows(std::move(rows));
        if (now != ListViewWidget::kNone) zone_list_->show(now);
        sayZone();
    }

    // ── 5: All of it, before anything is touched ─────────────────────────────
    void checkPage() {
        const auto* d = chosen();
        if (!d) { XApplication::post([this] { go(Page::Disk); }); return; }
        const auto line = [](const char* what, const std::string& value) {
            auto w = text(tr(what), TextRole::Subtitle, true);
            w->setFixedSize(220, 18);
            return row({w, text(value, TextRole::Subtitle)}, 14);
        };
        auto all = column({line("Disk", called(*d) + "  ·  " + installer::sizeShown(d->bytes) + "  ·  " + d->name),
                           line("Encryption", tr(encrypt_ ? "On: the disk's password is asked for at each start" : "Off")),
                           line("Your name", full_name_.empty() ? login_name_ : full_name_ + " (" + login_name_ + ")"),
                           line("This computer's name", hostname_),
                           line("Language", kLanguages[language_].name),
                           line("Keyboard layout", tr(welcome::kLayouts[layout_].name)),
                           line("Time zone", city())}, 10);
        add(card(all));
        auto sure = std::make_shared<CheckboxWidget>(sure_, [this](bool on) { sure_ = on; enable(); });
        const std::string says = trf("Erase everything on {0}", {!d->serial.empty() ? trf("{0} (serial number {1})", {called(*d), d->serial}) : d->model.empty() ? d->name : called(*d) + " (" + d->name + ")"});
        sure->setAccessibilityLabel(says);
        auto words = column({text(says, TextRole::Subtitle, false, 600),
                             text(tr("Files, programs and any other system on that disk will be gone. This can't be undone."), TextRole::Body, true)}, 2);
        words->setFlexGrow(1.0f);
        auto r = row({sure, words}, 14);
        r->setFlexGrow(1.0f);
        add(card(r));
        wrong_ = text(tr(start_error_), TextRole::Body);
        wrong_->setColor(ThemeRole::Danger);
        add(wrong_);
    }

    // The password leaves this app only as a hash (crypt's SHA-512), the way it will be kept.
    static std::string hashed(const std::string& password) {
        static constexpr char kSet[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        std::string salt = "$6$";
        for (int i = 0; i < 16; ++i) salt += kSet[::arc4random_uniform(64)];
        const char* h = ::crypt(password.c_str(), salt.c_str());
        return h && std::string_view(h).starts_with("$6$") ? h : "";
    }
    static void wipe(std::string& s) { ::explicit_bzero(s.data(), s.size()); s.clear(); }
    void forgetPasswords() { wipe(password_); wipe(password_again_); wipe(disk_pass_); wipe(disk_again_); }

    installer::Choices person() const {
        installer::Choices c;
        c.login = login_name_;
        c.full_name = full_name_;
        c.password_hash = hashed(password_);
        c.hostname = hostname_;
        const auto& k = welcome::kLayouts[layout_];
        c.keyboard = std::string(k.code) + (*k.variant ? ":" : "") + k.variant;
        c.locale = kLanguages[language_].locale;
        c.timezone = zone_;
        c.clock_local = clock_local_;
        return c;
    }
    void setUp() {
        starting_ = true;                                   // (once, however often it's pressed)
        start_error_.clear();
        enable();
        service_->firstPerson(person(), [this](const std::string& why) {
            starting_ = false;
            start_error_ = why;
            if (!why.empty()) { show(); return; }
            forgetPasswords();
            go(Page::Done);
        });
    }
    void install() {
        installer::Choices c = person();
        c.disk = disk_;
        c.root_password = root_password_;
        if (encrypt_) c.disk_password = disk_pass_;
        starting_ = true;                                   // (once, however often it's pressed)
        enable();
        service_->start(c, [this](const std::string& why) {
            starting_ = false;
            start_error_ = why;
            if (!why.empty()) { sure_ = false; show(); return; }
            progress_ = {.state = installer::Progress::State::Running, .percent = 0, .say = "", .error = ""};
            go(Page::Installing);
        });
        wipe(c.disk_password);
    }

    // ── How it's going ───────────────────────────────────────────────────────
    using State = installer::Progress::State;

    void installingPage() {
        const bool stopped = progress_.state == State::Failed || progress_.state == State::Cancelled;
        if (stopped) {
            title_->setText(tr(progress_.state == State::Failed ? "It couldn't be installed" : "Stopped"));
            if (progress_.state == State::Failed) {
                say("This went wrong:");
                for (const auto& l : wrapped(tr(progress_.error))) add(text(l, TextRole::Subtitle));
            }
            say("What was on the disk is gone, and it can't start a computer now. You can try again.");
            details(200);
            name(next_, "Try again");
            next_->setOnPressed([this] { sure_ = false; start_error_.clear(); go(password_.empty() ? Page::You : Page::Disk); });
            return;
        }
        next_->setVisibility(false);
        say("Leave the stick in and the computer on. You can go on using the desktop meanwhile.");
        say_ = text("", TextRole::Subtitle);
        bar_ = std::make_shared<ProgressBarWidget>(0.0f);
        bar_->setFixedSize(668, 8);
        auto stop = button("Stop", [this] { asking_ = true; show(); });
        if (asking_) {
            auto words = text(tr("Stop now? The disk stays erased, with nothing on it."), TextRole::Subtitle);
            words->setFlexGrow(1.0f);
            auto r = row({words, button("Go on", [this] { asking_ = false; show(); }), button("Stop", [this] { asking_ = false; service_->cancel(); show(); })});
            r->setFlexGrow(1.0f);
            add(card(column({say_, bar_}, 12)));
            add(card(r));
        } else {
            add(card(column({say_, bar_}, 12)));
            add(row({stop, push()}));
        }
        details(8);
        sayProgress();
    }
    // What was done, line by line: `most` of the last ones, behind a button.
    void details(int most) {
        add(row({button(details_ ? "Hide details" : "Show details", [this] { details_ = !details_; show(); }), push()}));
        if (!details_) { log_box_ = nullptr; return; }
        log_box_ = column({}, 2);
        log_box_->setFlexGrow(1.0f);
        add(card(log_box_));
        if (progress_.state != State::Running) say("All of it is in /var/log/freebsdx-install.log.");
        log_lines_ = most;
        readLog();
    }
    void readLog() {
        if (!log_box_ || !details_) return;
        service_->log(log_lines_, [this](const std::vector<std::string>& lines) {
            if (!log_box_ || page_ != Page::Installing) return;
            log_box_->clearChildren();
            for (const auto& l : lines)
                for (size_t at = 0; at == 0 || at < l.size();) {      // (a long one goes on below)
                    size_t n = std::min<size_t>(l.size() - at, 100);
                    while (at + n < l.size() && n > 1 && (static_cast<unsigned char>(l[at + n]) & 0xC0) == 0x80) --n;
                    log_box_->addChild(text(l.substr(at, n), TextRole::Caption, true));
                    at += std::max<size_t>(n, 1);
                }
            XApplication::requestFrame();
        });
    }

    void sayProgress() {
        if (!say_ || !bar_) return;
        say_->setText((progress_.say.empty() ? tr("Starting…") : tr(progress_.say)) + "  ·  " + std::to_string(progress_.percent) + "%");
        bar_->setValue(static_cast<float>(progress_.percent) / 100.0f);
        bar_->setAccessibilityLabel(std::to_string(progress_.percent) + "%");
        XApplication::requestFrame();
    }

    void follow() {
        if (page_ != Page::Installing || progress_.state != State::Running) return;
        waiting_ = true;
        asked_ = Clock::now();
        service_->progress([this](const installer::Progress& p) {
            waiting_ = false;
            if (page_ != Page::Installing) return;
            progress_ = p;
            if (p.state == State::Done) { forgetPasswords(); go(Page::Done); }
            else if (p.state == State::Running) { sayProgress(); readLog(); }
            else show();
        });
    }
    // Once a second: how it's going, or on the disks' pages one put in or taken out.
    void tick() {
        // The desktop said its language, which empties the words (their file can't be opened
        // from the sandbox): those read at the start again, in the one chosen here.
        if (const auto& now = Translator::global().language(); now != heard_language_) {
            heard_language_ = now;
            speak();
        }
        // (A field can have the keys once it's on screen: the frame after it's added.)
        if (focus_) { if (XApplication::focusWidget(focus_)) focus_ = nullptr; XApplication::requestFrame(); }
        const auto now = Clock::now();
        if (now - asked_ < std::chrono::seconds(1)) return;
        asked_ = now;
        if (page_ == Page::Installing && !waiting_) follow();
        if (page_ == Page::Disk || page_ == Page::Check) lookForDisks();
        if (page_ == Page::Installing || page_ == Page::Disk || page_ == Page::Check) XApplication::wakeIn(1000);
    }

    void donePage() {
        if (first_) {
            say("Sign in with the password you chose.", false);
            name(next_, "Sign in");
            next_->setOnPressed([this] { if (!gone_) { gone_ = true; service_->toSignIn(); } });
            return;
        }
        if (disk_.usb()) {
            say("FreeBSD-X is on the USB drive now. Restart, take the stick out but leave the drive in, and open the "
                "computer's start menu with its key (often Esc, F2, F9 or F12). Choose the drive there.", false);
            say("Without the drive, or if you choose nothing, the computer starts what it did before.", false);
        } else say("Take the USB stick out, and restart. The computer then starts FreeBSD-X from its own disk, "
            "and you sign in with the password you chose.", false);
        if (encrypt_) say("First it asks for the disk's password: \"GELI Passphrase\". Type it and press Enter.", false);
        name(next_, "Restart now");
        next_->setOnPressed([this] { service_->restart(); });
    }

    const bool first_;
    bool gone_ = false;
    std::unique_ptr<installer::Service> service_;
    Page page_ = Page::Start;
    bool looked_ = false, can_install_ = false, bios_ = false, sure_ = false, starting_ = false, asking_ = false, waiting_ = false, details_ = false;
    bool own_login_ = false, root_password_ = false, clock_local_ = false, encrypt_ = false;
    int language_ = 0, layout_ = 0;
    bool zone_chosen_ = false;
    std::vector<installer::Disk> disks_;
    installer::Disk disk_;                              // the chosen one, as it was shown
    std::string full_name_, login_name_, password_, password_again_, disk_pass_, disk_again_, hostname_ = "freebsd-x", zone_ = "UTC", start_error_, heard_language_;
    std::string words_[std::size(kLanguages)];          // each language's, read before the sandbox
    std::vector<settings::Zone> zones_;
    std::vector<size_t> found_;
    installer::Progress progress_;
    Clock::time_point asked_{};

    int log_lines_ = 8;
    std::shared_ptr<FlexColumn> root_, inside_, body_, log_box_;
    std::shared_ptr<FlexRow> foot_;
    std::shared_ptr<TextWidget> step_, title_, wrong_, say_;
    std::shared_ptr<ButtonWidget> back_, next_;
    std::shared_ptr<TextInputWidget> full_, login_, pass_, again_, host_, find_, focus_;
    std::shared_ptr<ListViewWidget> zone_list_;
    std::shared_ptr<ProgressBarWidget> bar_;
};

}  // namespace

int main(int argc, char** argv) {
    const bool first = argc > 1 && std::string_view(argv[1]) == "--new-computer";
    static App app(first);
    const auto root = app.build();
    if (first) {                                                // (all of the screen; in the sandbox all the same)
        XApplication::sandboxShell();
        return XApplication::Run(root, "/tmp/freebsdx.sock", false, true, [](XBusClient& bus) { app.start(bus); });
    }
    return XApplication::Run(root, "/tmp/freebsdx.sock", true, false, [](XBusClient& bus) { app.start(bus); });
}

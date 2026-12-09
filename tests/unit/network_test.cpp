#include <algorithm>

#include "core/json.h"
#include "hal/storage.h"
#include "platform/host/host.h"
#include "svc/network.h"
#include "svc/settings.h"
#include "sys/runtime.h"
#include "test.h"

namespace {

namespace network = svc::network;
using network::Failure;
using network::State;

// Moves virtual time forward, firing timers at the instants they are due.
void run(uint32_t ms) {
    sys::runPending();
    while (ms > 0) {
        uint32_t step = std::max<uint32_t>(1, std::min(ms, sys::nextTimerDelayMs()));
        host::advance(step);
        ms -= step;
        sys::runPending();
    }
}

void setKnown(std::initializer_list<std::pair<const char*, const char*>> networks) {
    core::Json list = core::Json::array();
    for (const auto& [ssid, password] : networks) {
        list.push(core::Json::object().set("ssid", ssid).set("password", password));
    }
    hal::kv::setString("wifi", "known", list.dump());
}

core::Json storedKnown() {
    std::string text;
    CHECK(hal::kv::getString("wifi", "known", text));
    return core::Json::parse(text);
}

void boot() {
    svc::settings::begin();
    network::begin();
}

bool hasKey(const char* ns, const char* key) {
    std::string text;
    int64_t number = 0;
    return hal::kv::getString(ns, key, text) || hal::kv::getInt(ns, key, number);
}

}  // namespace

TEST(network_imports_legacy_credentials) {
    host::reset();
    hal::kv::setString("wifi", "ssid", "Home");
    hal::kv::setString("wifi", "pass", "home-secret");
    hal::kv::setString("wifi", "ssid_b", "Office");
    hal::kv::setString("wifi", "pass_b", "office-secret");
    hal::kv::setInt("wifi", "wifi_pri_v1", 1);
    hal::kv::setString("wifi", "api_key", "qweather");
    hal::kv::setInt("wifi", "page_mask_v6", 255);
    hal::kv::setString("sensor", "hourmeta", "blob");
    host::setNetworks({{"Home", "home-secret", -50}});
    boot();

    core::Json known = storedKnown();
    CHECK_EQ(known.size(), size_t{2});
    // The slot the old firmware preferred comes first.
    CHECK_EQ(known[0]["ssid"].asString(), std::string("Office"));
    CHECK_EQ(known[0]["password"].asString(), std::string("office-secret"));
    CHECK_EQ(known[1]["ssid"].asString(), std::string("Home"));
    CHECK_EQ(known[1]["password"].asString(), std::string("home-secret"));
    for (const char* key : {"ssid", "pass", "ssid_b", "pass_b", "wifi_pri_v1", "api_key", "page_mask_v6"}) {
        CHECK(!hasKey("wifi", key));
    }
    CHECK(!hasKey("sensor", "hourmeta"));

    // The imported password works: the device comes back online by itself.
    run(2000);
    CHECK(network::connected());
    CHECK_EQ(network::snapshot().ssid, std::string("Home"));
}

TEST(network_import_runs_once) {
    host::reset();
    boot();
    CHECK_EQ(storedKnown().size(), size_t{0});
    CHECK(network::snapshot().state == State::Disconnected);

    // Credentials written under the old keys later are nobody's: not imported.
    hal::kv::setString("wifi", "ssid", "Home");
    hal::kv::setString("wifi", "pass", "home-secret");
    network::begin();
    CHECK_EQ(storedKnown().size(), size_t{0});
    CHECK(hasKey("wifi", "ssid"));
}

TEST(network_legacy_slot_needs_both_keys) {
    host::reset();
    hal::kv::setString("wifi", "ssid", "Cafe");
    hal::kv::setString("wifi", "pass", "");  // an open network
    hal::kv::setString("wifi", "ssid_b", "Broken");
    boot();
    core::Json known = storedKnown();
    CHECK_EQ(known.size(), size_t{1});
    CHECK_EQ(known[0]["ssid"].asString(), std::string("Cafe"));
}

TEST(network_joins_strongest_known) {
    host::reset();
    setKnown({{"Weak", "w"}, {"Strong", "s"}});
    host::setNetworks({{"Weak", "w", -80}, {"Stranger", "x", -30}, {"Strong", "s", -55}});
    int connects = 0;
    boot();
    network::onConnected([&] { ++connects; });
    CHECK(network::snapshot().state == State::Connecting);
    run(2000);

    network::Snapshot snap = network::snapshot();
    CHECK(snap.state == State::Connected);
    CHECK_EQ(snap.ssid, std::string("Strong"));
    CHECK_EQ(snap.ip, std::string("192.168.1.100"));
    CHECK_EQ(snap.bars, 3);
    CHECK_EQ(connects, 1);
    // Joining moves a network to the front of the known list.
    CHECK_EQ(storedKnown()[0]["ssid"].asString(), std::string("Strong"));
}

TEST(network_retries_with_backoff) {
    host::reset();
    setKnown({{"Home", "pw"}});
    boot();  // attempts at 0 s, then after 5, 15, 60 and every 300 s: 5, 20, 80, 380, 680
    run(21'000);
    host::setNetworks({{"Home", "pw", -60}});
    run(58'000);  // 79 s
    CHECK(!network::connected());
    run(3'000);   // 82 s: the attempt at 80 s found it
    CHECK(network::connected());

    host::reset();
    setKnown({{"Home", "pw"}});
    boot();
    run(81'000);
    host::setNetworks({{"Home", "pw", -60}});
    run(298'000);  // 379 s
    CHECK(!network::connected());
    run(3'000);
    CHECK(network::connected());

    host::reset();
    setKnown({{"Home", "pw"}});
    boot();
    run(381'000);
    host::setNetworks({{"Home", "pw", -60}});
    run(298'000);  // 679 s
    CHECK(!network::connected());
    run(3'000);
    CHECK(network::connected());
}

TEST(network_low_power_lengthens_retries) {
    host::reset();
    svc::settings::begin();
    svc::settings::setBool(svc::settings::key::kLowPower, true);
    setKnown({{"Home", "pw"}});
    network::begin();
    run(1'000);
    host::setNetworks({{"Home", "pw", -60}});
    run(18'000);  // 19 s: the normal 5 s retry would have joined by now
    CHECK(!network::connected());
    run(3'000);   // first retry after 20 s
    CHECK(network::connected());
}

TEST(network_backoff_restarts_after_a_connection) {
    host::reset();
    setKnown({{"Home", "pw"}, {"Office", "pw2"}});
    host::setNetworks({{"Home", "pw", -60}});
    int connects = 0;
    boot();
    network::onConnected([&] { ++connects; });
    run(2000);
    CHECK_EQ(connects, 1);

    // Home goes away for good; another known network is in range.
    host::setNetworks({{"Office", "pw2", -70}});
    run(3000);
    CHECK(!network::connected());
    run(8000);
    CHECK(network::connected());
    CHECK_EQ(network::snapshot().ssid, std::string("Office"));
    CHECK_EQ(connects, 2);
}

TEST(network_reports_wrong_password) {
    host::reset();
    host::setNetworks({{"Home", "right", -60}});
    boot();
    network::join("Home", "wrong");
    CHECK(network::snapshot().state == State::Connecting);
    CHECK_EQ(network::snapshot().ssid, std::string("Home"));
    run(2000);

    network::Snapshot snap = network::snapshot();
    CHECK(snap.state == State::Disconnected);
    CHECK(snap.lastFailure == Failure::WrongPassword);
    CHECK_EQ(std::string(network::failureText(snap.lastFailure)), std::string("密码不正确"));
    // A network that never connected is not remembered.
    CHECK_EQ(storedKnown().size(), size_t{0});

    network::join("Home", "right");
    CHECK(network::snapshot().lastFailure == Failure::None);
    run(2000);
    CHECK(network::connected());
    CHECK_EQ(storedKnown()[0]["password"].asString(), std::string("right"));

    network::join("Nowhere", "x");
    run(2000);
    CHECK(network::snapshot().lastFailure == Failure::NotFound);
    // Back on the known network by itself.
    run(6000);
    CHECK_EQ(network::snapshot().ssid, std::string("Home"));
    CHECK(network::connected());
}

TEST(network_forget_disconnects_and_moves_on) {
    host::reset();
    setKnown({{"Home", "pw"}, {"Office", "pw2"}});
    host::setNetworks({{"Home", "pw", -50}, {"Office", "pw2", -70}});
    boot();
    run(2000);
    CHECK_EQ(network::snapshot().ssid, std::string("Home"));

    CHECK(network::snapshot().known == (std::vector<std::string>{"Home", "Office"}));
    network::forget("Home");
    CHECK(!network::connected());
    CHECK(network::snapshot().known == (std::vector<std::string>{"Office"}));
    CHECK_EQ(storedKnown().size(), size_t{1});
    run(7000);
    CHECK_EQ(network::snapshot().ssid, std::string("Office"));
    for (const network::Row& row : network::snapshot().results) {
        CHECK_EQ(row.known, row.ssid == "Office");
    }

    // Forgetting a network that is not the current one leaves the connection alone.
    network::join("Home", "pw");
    run(2000);
    network::forget("Office");
    CHECK(network::connected());
    network::joinKnown("Office");  // no longer known: ignored
    run(2000);
    CHECK_EQ(network::snapshot().ssid, std::string("Home"));
}

TEST(network_scan_merges_and_orders) {
    host::reset();
    setKnown({{"Home", "pw"}});
    host::setNetworks({{"Cafe", "", -80}, {"Home", "pw", -75}, {"Cafe", "", -50}, {"", "hidden", -30}, {"Far", "x", -90}});
    boot();
    run(2000);
    network::scan();
    CHECK(!network::snapshot().scanning);

    std::vector<network::Row> rows = network::snapshot().results;
    CHECK_EQ(rows.size(), size_t{3});
    CHECK_EQ(rows[0].ssid, std::string("Home"));  // current first although weaker
    CHECK(rows[0].known);
    CHECK(rows[0].secured);
    CHECK_EQ(rows[0].bars, 1);
    CHECK_EQ(rows[1].ssid, std::string("Cafe"));  // once, at its strongest
    CHECK_EQ(rows[1].bars, 3);
    CHECK(!rows[1].secured);
    CHECK(!rows[1].known);
    CHECK_EQ(rows[2].ssid, std::string("Far"));
    CHECK_EQ(rows[2].bars, 1);
}

TEST(network_enable_switch) {
    host::reset();
    setKnown({{"Home", "pw"}});
    host::setNetworks({{"Home", "pw", -60}});
    boot();
    run(2000);
    uint32_t before = network::version();

    network::setEnabled(false);
    network::Snapshot snap = network::snapshot();
    CHECK(!snap.enabled);
    CHECK(snap.state == State::Off);
    CHECK(snap.ssid.empty());
    CHECK(snap.results.empty());
    CHECK(network::version() != before);
    CHECK(!svc::settings::getBool(svc::settings::key::kWifiEnabled));
    run(600'000);
    CHECK(!network::connected());

    // Off survives a restart; on joins at once.
    network::begin();
    run(10'000);
    CHECK(network::snapshot().state == State::Off);
    network::setEnabled(true);
    run(2000);
    CHECK(network::connected());
}

TEST(network_remembers_eight_most_recent) {
    host::reset();
    std::vector<host::FakeNetwork> networks;
    for (int i = 0; i < 9; ++i) networks.push_back({"net" + std::to_string(i), "pw", -60});
    host::setNetworks(networks, 100);
    boot();
    for (const auto& n : networks) {
        network::join(n.ssid, n.password);
        run(1000);
        CHECK_EQ(network::snapshot().ssid, n.ssid);
    }
    core::Json known = storedKnown();
    CHECK_EQ(known.size(), size_t{8});
    CHECK_EQ(known[0]["ssid"].asString(), std::string("net8"));
    CHECK_EQ(known[7]["ssid"].asString(), std::string("net1"));
}

TEST(network_signal_bars) {
    CHECK_EQ(network::signalBars(-45), 3);
    CHECK_EQ(network::signalBars(-60), 3);
    CHECK_EQ(network::signalBars(-61), 2);
    CHECK_EQ(network::signalBars(-73), 1);
    CHECK_EQ(network::signalBars(-86), 0);
}

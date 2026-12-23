// SPDX-License-Identifier: AGPL-3.0-or-later
#include "teleling/event_sink.h"
#include "teleling_core/lib.h"

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

namespace {

struct Events {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::string> list;

    bool waitFor(const std::string &needle)
    {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, std::chrono::seconds(20), [&] {
            for (const auto &e : list) {
                if (e.find(needle) != std::string::npos) {
                    return true;
                }
            }
            return false;
        });
    }
};

class TestSink : public teleling::ffi::EventSink
{
public:
    explicit TestSink(Events *events)
        : m_events(events)
    {
    }
    void deliver(rust::Str json) const override
    {
        std::lock_guard lock(m_events->mutex);
        m_events->list.emplace_back(json.data(), json.size());
        m_events->cv.notify_all();
    }

private:
    Events *m_events;
};

int fail(const std::string &what)
{
    std::cerr << "FAIL: " << what << std::endl;
    return 1;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 2) {
        return fail("usage: teleling_core_ffi_test <data-dir>");
    }
    const std::string dir = argv[1];
    std::filesystem::remove_all(dir);

    Events events;
    try {
        auto core = teleling::ffi::teleling_core_start_demo(dir, "{}", std::make_unique<TestSink>(&events));
        const std::string account(core->query(R"({"q":"account"})"));
        if (account.find("\"registered\"") == std::string::npos) {
            return fail("account query: " + account);
        }
        const std::string threads(core->query(R"({"q":"threads"})"));
        if (threads.find("\"title\":\"Mia") == std::string::npos) {
            return fail("threads query: " + threads);
        }
        const auto id = core->command(R"({"cmd":"no_such_command"})");
        if (!events.waitFor("\"id\":" + std::to_string(id)) || !events.waitFor("unknown_command")) {
            return fail("no result event");
        }
        // One core per data directory: a second start fails while the first one runs.
        try {
            auto second = teleling::ffi::teleling_core_start_demo(dir, "{}", std::make_unique<TestSink>(&events));
            return fail("second core for the same directory started");
        } catch (const rust::Error &e) {
            if (std::string(e.what()).rfind("core_running:", 0) != 0) {
                return fail(std::string("second start: ") + e.what());
            }
        }
        if (!core->shutdown()) {
            return fail("core thread did not end");
        }
    } catch (const rust::Error &e) {
        return fail(std::string("start failed: ") + e.what());
    }

    std::filesystem::remove_all(dir);
    std::cout << "ok" << std::endl;
    return 0;
}

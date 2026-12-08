// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file media_worker_test.cpp
 * @brief Regression tests for media worker behavior.
 */

#include <asio.hpp>
#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include "rtc_client/media/worker.h"
#include "test.h"
using rtc_client::MicrophoneGate;
using rtc_client::media::Audio;
using rtc_client::media::AudioOptions;
using rtc_client::media::AudioWorker;
using rtc_client::media::DeviceRunning;
using rtc_client::media::Json;
using rtc_client::media::Result;
using rtc_client::media::ValidPlayoutChannels;
using rtc_client::media::ValidPlayoutGain;

using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;
namespace {
class Fake final : public Audio {
 public:
  explicit Fake(std::shared_ptr<MicrophoneGate> gate)
      : gate_(std::move(gate)) {}
  ~Fake() override { gate_->Close(); }
  Result Offer() override { return {0, {{"offer", true}}}; }
  Result Accept(const std::string&) override { return {}; }
  Result Answer(const std::string&) override { return {488, Json::object()}; }
  Result Mute(bool muted) override {
    if (muted) {
      gate_->Close();
    }
    return {};
  }
  Result SetGain(double gain) override {
    return {ValidPlayoutGain(gain) ? 0 : 400, Json::object()};
  }
  Result Devices() override { return {0, {{"devices", true}}}; }
  Result Stats() override { return {0, {{"stats", true}}}; }

 private:
  std::shared_ptr<MicrophoneGate> gate_;
};
void Run() {
  CHECK(ValidPlayoutChannels(1));
  CHECK(ValidPlayoutChannels(2));
  CHECK(!ValidPlayoutChannels(0));
  CHECK(!ValidPlayoutChannels(3));
  CHECK(ValidPlayoutGain(0.0));
  CHECK(ValidPlayoutGain(1.0));
  CHECK(ValidPlayoutGain(0.03));
  CHECK(!ValidPlayoutGain(-0.1));
  CHECK(!ValidPlayoutGain(1.1));
  CHECK(!ValidPlayoutGain(std::numeric_limits<double>::quiet_NaN()));
  CHECK(!ValidPlayoutGain(std::numeric_limits<double>::infinity()));
  for (int mask = 0; mask < 16; ++mask) {
    const bool capture = mask & 1, playout = mask & 2, recording = mask & 4,
               playing = mask & 8;
    CHECK(DeviceRunning(capture, playout, recording, playing) ==
          ((!capture || recording) && (!playout || playing)));
  }
  asio::io_context io;
  auto guard = asio::make_work_guard(io);
  std::thread control([&] { io.run(); });
  auto gate = std::make_shared<MicrophoneGate>();
  std::atomic<int> calls{0}, cancelled{0};
  auto factory = [](const AudioOptions&, const Json&, auto gate, Audio::Event) {
    return std::make_unique<Fake>(std::move(gate));
  };
  /** Joins the control runner before referenced test state is destroyed. */
  class Cleanup final {
   public:
    Cleanup(asio::io_context& io, std::thread& thread)
        : io_(io), thread_(thread) {}
    ~Cleanup() {
      io_.stop();
      thread_.join();
    }
    Cleanup(const Cleanup&) = delete;
    Cleanup& operator=(const Cleanup&) = delete;
    Cleanup(Cleanup&&) = delete;
    Cleanup& operator=(Cleanup&&) = delete;

   private:
    asio::io_context& io_;
    std::thread& thread_;
  } cleanup(io, control);
  {
    auto owner = AudioWorker::Create(io.get_executor(), gate, {}, factory, 2);
    CHECK(owner);
    AudioWorker& worker = *owner;
    std::promise<Result> initialized;
    CHECK(worker.Initialize({}, Json::array(), [&](Result r) {
      initialized.set_value(std::move(r));
    }));
    auto future = initialized.get_future();
    CHECK(future.wait_for(3s) == std::future_status::ready);
    CHECK((future.get().code == 0));
    const auto ticket = gate->BeginOpenRequest();
    CHECK(gate->OpenIfCurrent(ticket));
    std::promise<void> entered, release;
    auto barrier = release.get_future().share();
    CHECK(worker.Submit(
        [&](Audio&) {
          entered.set_value();
          barrier.wait();
          return Result{};
        },
        [&](Result r) {
          CHECK((r.code == 0));
          ++calls;
        }));
    CHECK(entered.get_future().wait_for(3s) == std::future_status::ready);
    CHECK(worker.Submit([](Audio& m) { return m.Offer(); },
                        [&](Result r) {
                          if (r.code == 487) {
                            ++cancelled;
                          }
                          ++calls;
                        }));
    CHECK(!worker.Submit([](Audio& m) { return m.Stats(); }, {}));
    worker.Stop();
    CHECK(!gate->is_open());
    CHECK(!gate->OpenIfCurrent(ticket));
    CHECK(!worker.Submit([](Audio& m) { return m.Stats(); }, {}));
    release.set_value();
  }
  std::promise<void> drained;
  asio::post(io, [&] { drained.set_value(); });
  CHECK(drained.get_future().wait_for(3s) == std::future_status::ready);
  CHECK(calls == 2);
  CHECK(cancelled == 1);
  {
    auto owner = AudioWorker::Create(io.get_executor(), gate, {}, factory);
    CHECK(owner);
    AudioWorker& worker = *owner;
    std::promise<Result> result;
    CHECK(worker.Submit([](Audio& m) { return m.Stats(); },
                        [&](Result r) { result.set_value(std::move(r)); }));
    CHECK(result.get_future().get().code == 409);
    std::promise<Result> initialized;
    CHECK(worker.Initialize({}, Json::array(), [&](Result r) {
      initialized.set_value(std::move(r));
    }));
    CHECK((initialized.get_future().get().code == 0));
    std::promise<Result> rejected;
    CHECK(worker.Submit([](Audio& m) { return m.Answer("video"); },
                        [&](Result r) { rejected.set_value(std::move(r)); }));
    CHECK(rejected.get_future().get().code == 488);
    CHECK(!gate->is_open());
  }
}
}  // namespace
int main() {
  return TestMain(Run);
}

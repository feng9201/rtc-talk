// Copyright (c) 2026 rtc-rk-win contributors.
/** @file render_worker_test.cpp
 *  @brief Routing, bounded leases and actual owner-thread destruction barrier.
 */
#include "rtc_client/video/render_worker.h"
#include <array>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include "test.h"
namespace {
using rtc_client::PresentStatus;
struct State {
  std::mutex mutex;
  std::condition_variable condition;
  std::thread::id owner;
  bool open = false, destroying = false, destroy = false;
  unsigned submitted = 0;
  std::array<unsigned, 4> per_view{};
  std::array<unsigned, 4> hidden{};
  bool single_import = false, pause_pump = false, pumping = false;
  std::uint32_t timestamp = 0;
  PresentStatus close_result = PresentStatus::kOk;
};
class Port final : public rtc_client::RenderPort {
 public:
  explicit Port(std::shared_ptr<State> state) : state_(std::move(state)) {}
  ~Port() override {
    CheckOwner();
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->destroying = true;
    state_->condition.notify_all();
    CHECK(state_->condition.wait_for(lock, std::chrono::seconds(2),
                                     [this] { return state_->destroy; }));
  }
  PresentStatus SetView(const rtc_client::RenderView&, std::uint64_t) override {
    CheckOwner();
    return PresentStatus::kOk;
  }
  PresentStatus Hide(std::uint32_t id) override {
    CheckOwner();
    std::lock_guard<std::mutex> lock(state_->mutex);
    ++state_->hidden[id - 1];
    committed_ = false;
    return PresentStatus::kOk;
  }
  PresentStatus Submit(
      std::uint32_t id,
      std::shared_ptr<const rtc_client::DecodedFrame> frame) override {
    CheckOwner();
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->single_import && busy_)
      return PresentStatus::kCapacity;
    busy_ = true;
    CHECK(id > 0 && id <= state_->per_view.size());
    ++state_->per_view[id - 1];
    ++state_->submitted;
    state_->timestamp = frame->description().rtp_timestamp;
    committed_ = true;
    state_->condition.notify_all();
    return PresentStatus::kPending;
  }
  PresentStatus Pump() override {
    CheckOwner();
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->pumping = true;
    state_->condition.notify_all();
    CHECK(state_->condition.wait_for(lock, std::chrono::seconds(2),
                                     [this] { return !state_->pause_pump; }));
    busy_ = false;
    return PresentStatus::kOk;
  }
  PresentStatus Close() override {
    CheckOwner();
    return state_->close_result;
  }
  rtc_client::PresenterSnapshot snapshot() const override {
    CheckOwner();
    return {};
  }
  bool committed(std::uint32_t) const override {
    CheckOwner();
    return committed_;
  }

 private:
  void CheckOwner() const {
    CHECK(state_->owner == std::this_thread::get_id());
  }
  std::shared_ptr<State> state_;
  bool committed_ = false, busy_ = false;
};
std::shared_ptr<const rtc_client::DecodedFrame> Frame(std::uint32_t timestamp) {
  rtc_client::FrameDescription description;
  description.fd = 10;  // Layout-only test; fake port never touches a device.
  description.width = description.height = 16;
  description.y_stride = description.uv_stride = 16;
  description.allocated_y_rows = 16;
  description.uv_offset = 256;
  description.allocation_bytes = 384;
  description.rtp_timestamp = timestamp;
  return rtc_client::DecodedFrame::Create(description,
                                          std::make_shared<int>(0));
}
template <typename Predicate>
void Wait(Predicate predicate) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!predicate()) {
    CHECK(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
}
void CheckWorker(PresentStatus close_result) {
  auto state = std::make_shared<State>();
  state->close_result = close_result;
  auto worker = rtc_client::RenderWorker::Create(
      7,
      [state](PresentStatus* error) -> std::unique_ptr<rtc_client::RenderPort> {
        std::unique_lock<std::mutex> lock(state->mutex);
        state->owner = std::this_thread::get_id();
        CHECK(state->condition.wait_for(lock, std::chrono::seconds(2),
                                        [&] { return state->open; }));
        *error = PresentStatus::kOk;
        return std::make_unique<Port>(state);
      });
  CHECK(worker);
  const rtc_client::RenderView view{
      1, "3", "producer", "member", {0, 0, 16, 16}};
  CHECK(!worker->SetScene({6, 1, {view}}));
  CHECK(!worker->SetScene({7, 0, {view}}));
  CHECK(!worker->SetScene({7, 1, {view, view}}));
  CHECK(worker->SetScene({7, 1, {view}}));
  auto first = Frame(1);
  CHECK(first);
  std::weak_ptr<const rtc_client::DecodedFrame> old = first;
  CHECK(worker->Submit(1, view, first));
  first.reset();
  CHECK(worker->Submit(1, view, Frame(2)));
  CHECK(old.expired() && worker->snapshot().replaced == 1);
  auto wrong = view;
  wrong.producer_id = "other-producer";
  CHECK(!worker->Submit(1, wrong, Frame(3)));
  CHECK(!worker->Submit(2, view, Frame(3)));
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->open = true;
    state->condition.notify_all();
  }
  Wait([&] { return worker->snapshot().views[0].committed; });
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    CHECK(state->submitted == 1 && state->timestamp == 2);
  }
  // MID and tile reuse do not admit callbacks attached to the previous scene.
  CHECK(worker->SetScene({7, 2, {wrong}}));
  CHECK(!worker->snapshot().views[0].committed);
  CHECK(!worker->Submit(1, view, Frame(4)));
  CHECK(!worker->Submit(2, view, Frame(4)));
  CHECK(worker->Submit(2, wrong, Frame(5)));
  CHECK(!worker->SetScene({7, 2, {view}}));
  worker->Close();
  CHECK(!worker->Submit(2, wrong, Frame(6)));
  {
    std::unique_lock<std::mutex> lock(state->mutex);
    CHECK(state->condition.wait_for(lock, std::chrono::seconds(2),
                                    [&] { return state->destroying; }));
    CHECK(!worker->snapshot().closed);
    state->destroy = true;
    state->condition.notify_all();
  }
  Wait([&] { return worker->snapshot().closed; });
  CHECK(worker->snapshot().presenter.status == close_result);
}
void CheckFairImport() {
  auto state = std::make_shared<State>();
  state->single_import = true;
  state->pause_pump = true;
  state->destroy = true;
  auto worker = rtc_client::RenderWorker::Create(
      7,
      [state](PresentStatus* error) -> std::unique_ptr<rtc_client::RenderPort> {
        std::unique_lock<std::mutex> lock(state->mutex);
        state->owner = std::this_thread::get_id();
        CHECK(state->condition.wait_for(lock, std::chrono::seconds(2),
                                        [&] { return state->open; }));
        *error = PresentStatus::kOk;
        return std::make_unique<Port>(state);
      });
  const rtc_client::RenderView first{1, "1", "p1", "u1", {0, 0, 16, 16}};
  const rtc_client::RenderView second{2, "2", "p2", "u2", {20, 0, 16, 16}};
  CHECK(worker->SetScene({7, 1, {first, second}}));
  CHECK(worker->Submit(1, first, Frame(1)));
  CHECK(worker->Submit(1, second, Frame(2)));
  {
    std::unique_lock<std::mutex> lock(state->mutex);
    state->open = true;
    state->condition.notify_all();
    CHECK(state->condition.wait_for(lock, std::chrono::seconds(2),
                                    [&] { return state->pumping; }));
    CHECK(state->per_view[0] == 1 && state->per_view[1] == 0);
  }
  CHECK(worker->Submit(1, first, Frame(3)));
  CHECK(worker->Submit(1, second, Frame(4)));
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    state->pause_pump = false;
    state->condition.notify_all();
  }
  Wait([&] {
    std::lock_guard<std::mutex> lock(state->mutex);
    return state->per_view[1] == 1;
  });
  worker->Close();
  Wait([&] { return worker->snapshot().closed; });
}
void CheckResizeWithoutNewFrame() {
  auto state = std::make_shared<State>();
  state->destroy = true;
  auto worker =
      rtc_client::RenderWorker::Create(7, [state](PresentStatus* error) {
        state->owner = std::this_thread::get_id();
        *error = PresentStatus::kOk;
        return std::make_unique<Port>(state);
      });
  const rtc_client::RenderView original{1, "1", "p1", "host", {0, 0, 16, 16}};
  CHECK(worker->SetScene({7, 1, {original}}));
  CHECK(worker->Submit(1, original, Frame(1)));
  Wait([&] { return worker->snapshot().views[0].committed; });
  auto resized = original;
  resized.rect = {10, 10, 32, 24};
  CHECK(worker->SetScene({7, 2, {resized}}));
  CHECK(!worker->Submit(1, original, Frame(2)));
  Wait([&] {
    const auto status = worker->snapshot();
    return status.applied_revision == 2 && status.views[0].committed;
  });
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    CHECK(state->hidden[0] == 0 && state->submitted == 1);
  }
  // The same slot with a different producer still requires Hide and a frame.
  auto replacement = resized;
  replacement.producer_id = "p2";
  CHECK(worker->SetScene({7, 3, {replacement}}));
  Wait([&] { return worker->snapshot().applied_revision == 3; });
  CHECK(!worker->snapshot().views[0].committed);
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    CHECK(state->hidden[0] == 1);
  }
  worker->Close();
  Wait([&] { return worker->snapshot().closed; });
}
void CheckIndependentRemoval() {
  auto state = std::make_shared<State>();
  state->destroy = true;
  auto worker =
      rtc_client::RenderWorker::Create(7, [state](PresentStatus* error) {
        state->owner = std::this_thread::get_id();
        *error = PresentStatus::kOk;
        return std::make_unique<Port>(state);
      });
  const rtc_client::RenderView shared{1, "1", "p1", "host", {0, 0, 16, 16}};
  const rtc_client::RenderView camera{2, "2", "p2", "peer", {20, 0, 16, 16}};
  CHECK(worker->SetScene({7, 1, {shared, camera}}));
  Wait([&] { return worker->snapshot().applied_revision == 1; });
  CHECK(worker->SetScene({7, 2, {shared}}));
  Wait([&] { return worker->snapshot().applied_revision == 2; });
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    CHECK(state->hidden[0] == 0 && state->hidden[1] == 1);
  }
  CHECK(worker->SetScene({7, 3, {shared, camera}}));
  Wait([&] { return worker->snapshot().applied_revision == 3; });
  {
    std::lock_guard<std::mutex> lock(state->mutex);
    CHECK(state->hidden[0] == 0 && state->hidden[1] == 1);
  }
  worker->Close();
  Wait([&] { return worker->snapshot().closed; });
}
}  // namespace
int main() {
  return TestMain([] {
    CHECK(!rtc_client::RenderWorker::Create(0, {}));
    CheckWorker(PresentStatus::kOk);
    CheckWorker(PresentStatus::kTimeout);
    CheckFairImport();
    CheckIndependentRemoval();
    CheckResizeWithoutNewFrame();
  });
}

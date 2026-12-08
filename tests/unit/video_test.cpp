// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file video_test.cpp
 * @brief Regression tests for video behavior.
 */

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

#include "rtc_client/video/budget.h"
#include "rtc_client/video/frame.h"
#include "rtc_client/video/latest_frame.h"
#include "test.h"

using rtc_client::DecodedFrame;
using rtc_client::FrameDescription;
using rtc_client::FrameOffer;
using rtc_client::InFlightFrames;
using rtc_client::LatestFrameMailbox;
using rtc_client::PixelFormat;
using rtc_client::ValidFrameDescription;
using rtc_client::VideoBudget;
using rtc_client::VideoDemand;
using rtc_client::VideoLimits;

struct Tracked {
  explicit Tracked(std::function<void()> fn) : on_destroy(std::move(fn)) {}
  ~Tracked() {
    if (on_destroy) {
      on_destroy();
    }
  }
  std::function<void()> on_destroy;
};

static FrameDescription Nv12() {
  FrameDescription d;
  d.fd = 0;  // fd zero is valid; never reject it as false.
  d.width = 1920;
  d.height = 1080;
  d.y_stride = d.uv_stride = 1920;
  d.allocated_y_rows = 1088;
  d.uv_offset = 1920 * 1088;
  d.allocation_bytes = 1920 * 1088 * 3 / 2;
  return d;
}

int main() {
  return TestMain([] {
    auto d = Nv12();
    CHECK(ValidFrameDescription(d));
    CHECK(!DecodedFrame::Create(d, {}));
    auto owner = std::make_shared<int>(1);
    std::weak_ptr<void> weak_owner = owner;
    auto frame = DecodedFrame::Create(d, owner);
    CHECK(frame);
    owner.reset();
    CHECK(!weak_owner.expired());
    frame.reset();
    CHECK(weak_owner.expired());
    d.width = 0;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.width = 1919;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.fd = -1;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.y_stride = 1919;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.uv_stride = 1919;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.allocated_y_rows = 1078;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.allocated_y_rows = 1089;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.allocation_bytes--;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.uv_offset--;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.y_offset = std::numeric_limits<std::uint64_t>::max();
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.uv_offset = std::numeric_limits<std::uint64_t>::max();
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.rotation = 45;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.rotation = 90;
    CHECK(ValidFrameDescription(d));
    d = Nv12();
    d.modifier = 1;
    CHECK(!ValidFrameDescription(d));
    d = Nv12();
    d.format = PixelFormat::kUnsupported;
    CHECK(!ValidFrameDescription(d));

    LatestFrameMailbox<Tracked> mailbox(1);
    int reclaimed = 0;
    auto tracked = [&] {
      return std::make_shared<Tracked>([&] {
        ++reclaimed;
        (void)mailbox.Take();
      });
    };
    // Each custom destructor re-enters the queue: this hangs if released under
    // lock.
    CHECK(mailbox.Offer(1, tracked()) == FrameOffer::kAccepted);
    CHECK(mailbox.Offer(0, tracked()) == FrameOffer::kStale);
    // Stale frame's destructor took the previously pending frame out.
    CHECK(reclaimed == 2);
    CHECK(!mailbox.Take());
    CHECK(mailbox.Offer(1, std::make_shared<Tracked>([&] { ++reclaimed; })) ==
          FrameOffer::kAccepted);
    CHECK(mailbox.Offer(1, std::make_shared<Tracked>([&] { ++reclaimed; })) ==
          FrameOffer::kReplaced);
    CHECK(reclaimed == 3);
    auto kept = mailbox.Take();
    CHECK(kept);
    CHECK(!mailbox.Take());
    kept.reset();
    CHECK(reclaimed == 4);
    CHECK(mailbox.Offer(1, tracked()) == FrameOffer::kAccepted);
    CHECK(!mailbox.Advance(1));
    CHECK(mailbox.Advance(2));
    CHECK(reclaimed == 5);
    CHECK(mailbox.Offer(1, tracked()) == FrameOffer::kStale);
    CHECK(mailbox.Offer(2, {}) == FrameOffer::kInvalid);
    CHECK(mailbox.Offer(2, tracked()) == FrameOffer::kAccepted);
    mailbox.Close();
    CHECK(reclaimed == 7);
    CHECK(mailbox.Offer(2, tracked()) == FrameOffer::kClosed);
    CHECK(!mailbox.Advance(3));

    InFlightFrames<Tracked> in_flight(2);
    int releases = 0;
    auto lease = [&] {
      return std::make_shared<Tracked>([&] {
        ++releases;
        (void)in_flight.size();
      });
    };
    CHECK(in_flight.Commit(1, lease()));
    CHECK(!in_flight.Commit(1, lease()));
    CHECK(releases == 1);  // Only the rejected duplicate is reclaimed.
    CHECK(in_flight.size() == 1);
    CHECK(in_flight.Commit(2, lease()));
    CHECK(!in_flight.Commit(3, lease()));
    CHECK(releases == 2);
    CHECK(in_flight.size() == 2);  // Overflow never evicts a committed buffer.
    CHECK(in_flight.Release(1));
    CHECK(!in_flight.Release(1));
    CHECK(releases == 3);
    in_flight.DisconnectConfirmed();
    CHECK(releases == 4);
    CHECK(in_flight.size() == 0);
    CHECK(!in_flight.Commit(4, lease()));
    CHECK(!in_flight.Release(2));
    InFlightFrames<int> zero(0);
    CHECK(!zero.Commit(1, std::make_shared<int>(1)));

    VideoBudget budget;
    VideoDemand demand{1920, 1080, 30, 32 * 1024 * 1024};
    auto reservation = budget.Admit("gen1/camera/pool1", demand);
    CHECK(reservation);
    CHECK(budget.usage().streams == 1);
    CHECK(!budget.Admit("gen1/screen/pool1", demand));
    CHECK(!budget.Admit("gen1/camera/pool1", demand));
    reservation.reset();
    CHECK(budget.usage().streams == 0);
    CHECK(budget.usage().bytes == 0);
    CHECK(budget.usage().pixels_per_second == 0);
    CHECK(budget.Admit("new", demand));
    CHECK(!budget.Admit("", demand));
    auto bad = demand;
    bad.width = 0;
    CHECK(!budget.Admit("a", bad));
    bad = demand;
    bad.fps = 0;
    CHECK(!budget.Admit("a", bad));
    bad = demand;
    bad.fps = 31;
    CHECK(!budget.Admit("a", bad));
    bad = demand;
    bad.pool_bytes = 0;
    CHECK(!budget.Admit("a", bad));
    bad = demand;
    bad.pool_bytes = std::numeric_limits<std::uint64_t>::max();
    CHECK(!budget.Admit("a", bad));

    VideoLimits limits;
    limits.streams = 3;
    limits.pixels_per_second = 1920ULL * 1080 * 30 - 1;
    VideoBudget not_enough_pixels(limits);
    CHECK(!not_enough_pixels.Admit("a", demand));
    limits.pixels_per_second = 1920ULL * 1080 * 60;
    limits.bytes = demand.pool_bytes;
    VideoBudget not_enough_memory(limits);
    auto first = not_enough_memory.Admit("a", demand);
    CHECK(first);
    CHECK(!not_enough_memory.Admit("b", demand));
    CHECK(not_enough_memory.usage().streams == 1);
    first.reset();
    CHECK(not_enough_memory.usage().streams == 0);

    // Pool leases survive destruction of their admission controller.
    std::shared_ptr<const VideoBudget::Reservation> surviving;
    {
      VideoBudget temporary;
      surviving = temporary.Admit("pool", demand);
      CHECK(surviving);
    }
    surviving.reset();
  });
}

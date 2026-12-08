// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file operations_test.cpp
 * @brief Regression tests for operations behavior.
 */

#include "rtc_client/domain/operations.h"

#include <chrono>
#include <cstdint>
#include <set>
#include <string>

#include "test.h"

using rtc_client::OperationCode;
using rtc_client::Operations;
using rtc_client::RecoveryWindow;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

int main() {
  return TestMain([] {
    const Operations::Time now{};
    Operations ops(2);
    CHECK(!ops.Begin("", now, now + 10s));
    CHECK(!ops.Begin(std::string(129, 'x'), now, now + 10s));
    CHECK(!ops.Begin("room.join", now, now));
    CHECK(!ops.Begin("room.join", now, now - 1ms));
    auto join = ops.Begin("room.join", now, now + 10s);
    auto hello = ops.Begin("session.hello", now, now + 15s);
    CHECK(join && hello && join != hello);
    CHECK(ops.size() == 2);
    CHECK(!ops.Begin("session.ping", now, now + 10s));
    CHECK(!ops.Finish(*join, 0, now, OperationCode::kOk));
    auto done = ops.Finish(*join, 1, now, OperationCode::kOk);
    CHECK(done && done->method == "room.join" &&
          done->code == OperationCode::kOk);
    CHECK(!ops.Finish(*join, 1, now, OperationCode::kOk));
    CHECK(ops.Expire(now + 14s).empty());
    auto expired = ops.Expire(now + 15s);
    CHECK(expired.size() == 1 && expired[0].id == *hello);
    CHECK(expired[0].code == OperationCode::kTimeout);
    CHECK(!ops.Finish(*hello, 1, now, OperationCode::kOk));
    CHECK(ops.size() == 0);

    auto old = ops.Begin("sfu.publish", now, now + 15s);
    CHECK(old);
    CHECK(ops.Advance(1, OperationCode::kTransportFailed).empty());
    CHECK(ops.size() == 1);
    auto cancelled = ops.Advance(2, OperationCode::kTransportFailed);
    CHECK(cancelled.size() == 1 && cancelled[0].id == *old);
    CHECK(cancelled[0].generation == 1 &&
          cancelled[0].code == OperationCode::kTransportFailed);
    CHECK(ops.generation() == 2);
    CHECK(!ops.Finish(*old, 1, now, OperationCode::kOk));
    auto fresh = ops.Begin("room.join", now, now + 10s);
    CHECK(fresh && fresh > old);
    CHECK(!ops.Finish(*fresh, 1, now, OperationCode::kOk));
    CHECK(ops.Shutdown().size() == 1);
    CHECK(!ops.Begin("session.ping", now, now + 10s));
    CHECK(ops.Shutdown().empty());
    Operations zero(0);
    CHECK(!zero.Begin("session.ping", now, now + 1s));

    // Exactly one terminal outcome per accepted operation across 100 cycles.
    Operations many(10);
    std::set<std::uint64_t> ids, completed;
    for (unsigned gen = 1; gen <= 100; ++gen) {
      auto drained = many.Advance(gen, OperationCode::kCancelled);
      for (const auto& result : drained) {
        CHECK(completed.insert(result.id).second);
      }
      for (int n = 0; n < 10; ++n) {
        auto id = many.Begin("command", now, now + 1s);
        CHECK(id && ids.insert(*id).second);
        if (n % 2 == 0) {
          auto result = many.Finish(*id, gen, now, OperationCode::kOk);
          CHECK(result && completed.insert(result->id).second);
        }
      }
    }
    for (const auto& result : many.Shutdown()) {
      CHECK(completed.insert(result.id).second);
    }
    CHECK(ids.size() == 1000 && ids == completed);

    // Response dispatch before timer dispatch is still timeout at the deadline.
    Operations deadlines(1);
    auto deadline_id = deadlines.Begin("request", now, now + 1s);
    CHECK(deadline_id);
    auto late_response =
        deadlines.Finish(*deadline_id, 1, now + 1s, OperationCode::kOk);
    CHECK(late_response && late_response->code == OperationCode::kTimeout);
    CHECK(deadlines.Expire(now + 2s).empty());

    RecoveryWindow recovery(now + 60s);
    CHECK(recovery.NextDelay(now, 0) == 1000ms);
    CHECK(recovery.NextDelay(now, 250) == 2250ms);
    CHECK(recovery.NextDelay(now, 0) == 4000ms);
    CHECK(recovery.NextDelay(now, 0) == 8000ms);
    CHECK(recovery.NextDelay(now, 250) == 15000ms);
    CHECK(recovery.NextDelay(now, 0) == 15000ms);
    CHECK(!recovery.NextDelay(now + 59s, 0));
    CHECK(!recovery.NextDelay(now + 60s, 0));
    CHECK(!recovery.NextDelay(now + 61s, 0));
    recovery.Cancel();
    CHECK(!recovery.NextDelay(now, 0));
    RecoveryWindow short_ttl(now + 500ms);
    CHECK(!short_ttl.NextDelay(now, 0));
  });
}

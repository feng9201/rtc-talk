// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file worker.cpp
 * @brief Audio job admission, cancellation and owner-thread destruction.
 */

#include "rtc_client/media/worker.h"

#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include <asio/any_io_executor.hpp>
#include <asio/post.hpp>

#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/media/audio.h"

namespace rtc_client::media {
struct AudioWorker::State {
  asio::any_io_executor control;
  std::shared_ptr<MicrophoneGate> gate;
  Audio::Event event;
  AudioFactory factory;
  std::size_t capacity;
  std::atomic<std::size_t> pending{0};
  std::atomic<bool> stopped{false};
  std::unique_ptr<Audio> audio;
};

std::unique_ptr<AudioWorker> AudioWorker::Create(
    asio::any_io_executor control, std::shared_ptr<MicrophoneGate> gate,
    Audio::Event event, AudioFactory factory, std::size_t capacity) {
  if (!gate || !factory || capacity == 0) {
    return nullptr;
  }
  try {
    return std::unique_ptr<AudioWorker>(
        new AudioWorker(std::move(control), std::move(gate), std::move(event),
                        std::move(factory), capacity));
  } catch (...) {
    // Asio may throw while allocating/starting its thread pool.
    return nullptr;
  }
}

AudioWorker::AudioWorker(asio::any_io_executor control,
                         std::shared_ptr<MicrophoneGate> gate,
                         Audio::Event event, AudioFactory factory,
                         std::size_t capacity)
    : state_(new State{std::move(control),
                       std::move(gate),
                       std::move(event),
                       std::move(factory),
                       capacity,
                       {},
                       {},
                       {}}) {}

AudioWorker::~AudioWorker() {
  Stop();
  pool_.join();
}

bool AudioWorker::Enqueue(std::function<Result(State&)> work, Done done) {
  const std::shared_ptr<State> state = state_;
  if (state->stopped || state->pending.load() >= state->capacity) {
    return false;
  }
  ++state->pending;
  try {
    asio::post(pool_, [state, work = std::move(work),
                       done = std::move(done)]() mutable {
      Result result{487, Json::object()};
      try {
        if (!state->stopped) {
          result = work(*state);
        }
      } catch (...) {
        // Only a final dependency/callback boundary. Expected errors are
        // values.
        result = {500, Json::object()};
      }
      if (result.code != 0) {
        state->gate->Close();
      }
      --state->pending;
      asio::post(state->control, [done = std::move(done),
                                  result = std::move(result)]() mutable {
        if (done) {
          done(std::move(result));
        }
      });
    });
  } catch (...) {
    --state->pending;
    state->gate->Close();
    return false;  // Queue admission failed; no completion is promised.
  }
  return true;
}

bool AudioWorker::Initialize(AudioOptions options, Json ice, Done done) {
  const std::weak_ptr<State> weak = state_;
  return Enqueue(
      [weak, options = std::move(options), ice = std::move(ice)](State& state) {
        if (state.audio) {
          return Result{409, Json::object()};
        }
        if (!ValidPlayoutGain(options.playout_gain) ||
            !ValidPlayoutChannels(options.playout_channels)) {
          return Result{400, Json::object()};
        }
        state.audio = state.factory(
            options, ice, state.gate, [weak](std::string name, Json data) {
              const std::shared_ptr<State> owner = weak.lock();
              if (!owner || owner->stopped) {
                return;
              }
              asio::post(owner->control, [weak, name = std::move(name),
                                          data = std::move(data)] {
                const std::shared_ptr<State> current = weak.lock();
                if (current && !current->stopped && current->event) {
                  current->event(name, data);
                }
              });
            });
        return state.audio ? state.audio->Devices()
                           : Result{503, Json::object()};
      },
      std::move(done));
}

bool AudioWorker::Submit(Job work, Done done) {
  if (!work) {
    return false;
  }
  return Enqueue(
      [work = std::move(work)](State& state) {
        return state.audio ? work(*state.audio) : Result{409, Json::object()};
      },
      std::move(done));
}

void AudioWorker::Stop() noexcept {
  state_->gate->Close();
  if (state_->stopped.exchange(true)) {
    return;
  }
  try {
    asio::post(pool_, [state = state_] { state->audio.reset(); });
  } catch (...) {
    std::terminate();  // Cannot destroy a live SDK on the control thread.
  }
}
}  // namespace rtc_client::media

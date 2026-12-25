#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <thread>
#include <vector>

template <typename T> class SpscRingBuffer {
public:
  explicit SpscRingBuffer(std::size_t capacity)
      : storage_(capacity + 1), ringSize_(capacity + 1) {}

  bool tryPush(const T &value) {
    const std::size_t head = head_.load(std::memory_order_relaxed);
    const std::size_t next = increment(head);
    if (next == tail_.load(std::memory_order_acquire))
      return false;
    storage_[head] = value;
    head_.store(next, std::memory_order_release);
    return true;
  }

  bool tryPop(T &value) {
    const std::size_t tail = tail_.load(std::memory_order_relaxed);
    if (tail == head_.load(std::memory_order_acquire))
      return false;
    value = storage_[tail];
    tail_.store(increment(tail), std::memory_order_release);
    return true;
  }

  bool pushFor(const T &value, std::chrono::microseconds budget) {
    const auto deadline = std::chrono::steady_clock::now() + budget;
    do {
      if (tryPush(value))
        return true;
      std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
  }

  std::size_t capacity() const { return ringSize_ - 1; }
  std::size_t approximateSize() const {
    const auto head = head_.load(std::memory_order_acquire);
    const auto tail = tail_.load(std::memory_order_acquire);
    return head >= tail ? head - tail : ringSize_ - tail + head;
  }
  bool empty() const { return approximateSize() == 0; }

private:
  std::size_t increment(std::size_t value) const {
    return (value + 1) % ringSize_;
  }
  std::vector<T> storage_;
  const std::size_t ringSize_;
  alignas(64) std::atomic<std::size_t> head_{0};
  alignas(64) std::atomic<std::size_t> tail_{0};
};

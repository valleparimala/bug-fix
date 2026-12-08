#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "BoundedQueue.h"

using sentinel::core::BoundedQueue;
using namespace std::chrono_literals;

TEST(BoundedQueue, DropsTheOldestItemWhenFull) {
  BoundedQueue<int> q(3);
  EXPECT_FALSE(q.push(1));
  EXPECT_FALSE(q.push(2));
  EXPECT_FALSE(q.push(3));
  EXPECT_TRUE(q.push(4)) << "pushing into a full queue reports a drop";
  EXPECT_TRUE(q.push(5));
  EXPECT_EQ(q.dropped(), 2U);
  EXPECT_EQ(q.size(), 3U);
  EXPECT_EQ(*q.pop(0ms), 3);
  EXPECT_EQ(*q.pop(0ms), 4);
  EXPECT_EQ(*q.pop(0ms), 5);
  EXPECT_FALSE(q.pop(0ms).has_value());
}

TEST(BoundedQueue, PopTimesOutWhenEmpty) {
  BoundedQueue<int> q(2);
  const auto begin = std::chrono::steady_clock::now();
  EXPECT_FALSE(q.pop(60ms).has_value());
  EXPECT_GE(std::chrono::steady_clock::now() - begin, 55ms);
}

TEST(BoundedQueue, CloseWakesBlockedConsumersAndStillDrainsItems) {
  BoundedQueue<int> q(4);
  std::atomic<bool> got_nothing{false};
  std::thread consumer([&] { got_nothing = !q.pop(10s).has_value(); });
  std::this_thread::sleep_for(50ms);
  const auto closed_at = std::chrono::steady_clock::now();
  q.close();
  consumer.join();
  EXPECT_LT(std::chrono::steady_clock::now() - closed_at, 2s)
      << "close must wake the consumer at once";
  EXPECT_TRUE(got_nothing) << "a closed, empty queue releases waiting consumers immediately";

  BoundedQueue<int> q2(4);
  q2.push(7);
  q2.close();
  EXPECT_FALSE(q2.push(8)) << "pushes after close are discarded";
  EXPECT_EQ(*q2.pop(0ms), 7) << "items queued before close can still be popped";
  EXPECT_FALSE(q2.pop(0ms).has_value());
}

TEST(BoundedQueue, ZeroCapacityIsTreatedAsOne) {
  BoundedQueue<int> q(0);
  q.push(1);
  q.push(2);
  EXPECT_EQ(q.capacity(), 1U);
  EXPECT_EQ(*q.pop(0ms), 2);
}

TEST(BoundedQueue, ManyProducersOneConsumerLosesNothingSilently) {
  // 4 producers x 20000 items into a small queue: every item is either consumed or counted as
  // dropped, and each producer's items arrive in order (drop-oldest never reorders).
  constexpr int kProducers = 4;
  constexpr int kPerProducer = 20000;
  BoundedQueue<std::pair<int, int>> q(64);
  std::atomic<int> finished{0};

  std::vector<std::thread> producers;
  for (int p = 0; p < kProducers; ++p) {
    producers.emplace_back([&, p] {
      for (int i = 0; i < kPerProducer; ++i) q.push({p, i});
      ++finished;
    });
  }

  std::vector<int> last(kProducers, -1);
  std::uint64_t consumed = 0;
  bool ordered = true;
  while (finished.load() < kProducers || q.size() > 0) {
    if (auto item = q.pop(5ms)) {
      ++consumed;
      if (item->second <= last[static_cast<std::size_t>(item->first)]) ordered = false;
      last[static_cast<std::size_t>(item->first)] = item->second;
    }
  }
  for (auto& t : producers) t.join();

  EXPECT_TRUE(ordered);
  EXPECT_EQ(consumed + q.dropped(), static_cast<std::uint64_t>(kProducers) * kPerProducer);
}

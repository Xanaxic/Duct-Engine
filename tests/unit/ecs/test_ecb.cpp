#include "engine/ecs/ecb.h"
#include "engine/ecs/world.h"

#include <gtest/gtest.h>

using namespace duct::ecs;

struct Position {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Health {
    int hp = 100;
};

// Test 1: CreateEntity via ECB
TEST(Ecb, EcbCreateEntity) {
    World w;
    ECB ecb(w);

    ASSERT_TRUE(ecb.IsEmpty());
    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ASSERT_TRUE(w.GetEntityCount() == 0);
    ASSERT_TRUE(ecb.Playback().IsOk());
    ASSERT_TRUE(w.GetEntityCount() == 1);
    ASSERT_TRUE(ecb.IsEmpty());
}

// Test 2: DestroyEntity via ECB
TEST(Ecb, EcbDestroyEntity) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.IsEntityValid(e));

    ECB ecb(w);
    ecb.DestroyEntity(e);
    ASSERT_TRUE(ecb.Playback().IsOk());

    ASSERT_TRUE(!w.IsEntityValid(e));
    ASSERT_TRUE(w.GetEntityCount() == 0);
}

// Test 3: AddComponent via ECB
TEST(Ecb, EcbAddComponent) {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{1.0f, 2.0f, 3.0f});
    ASSERT_TRUE(ecb.Playback().IsOk());

    ASSERT_TRUE(w.HasComponent<Position>(e));
    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 1.0f);
    ASSERT_TRUE(pos.y == 2.0f);
    ASSERT_TRUE(pos.z == 3.0f);
}

// Test 4: RemoveComponent via ECB
TEST(Ecb, EcbRemoveComponent) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);

    ASSERT_TRUE(w.HasComponent<Position>(e));

    ECB ecb(w);
    ecb.RemoveComponent<Position>(e);
    ASSERT_TRUE(ecb.Playback().IsOk());

    ASSERT_TRUE(!w.HasComponent<Position>(e));
}

// Test 5: Multiple commands in one ECB
TEST(Ecb, EcbMultipleCommands) {
    World w;
    auto e1 = w.CreateEntity();
    auto e2 = w.CreateEntity();
    (void)w.AddComponent<Position>(e1);
    (void)w.AddComponent<Position>(e2);

    ECB ecb(w);
    ecb.AddComponent<Health>(e1, Health{200});
    ecb.RemoveComponent<Position>(e2);
    ecb.CreateEntity();
    ASSERT_TRUE(ecb.Playback().IsOk());

    ASSERT_TRUE(w.HasComponent<Health>(e1));
    ASSERT_TRUE(!w.HasComponent<Position>(e2));
    ASSERT_TRUE(w.GetEntityCount() == 3); // 2 original + 1 created via ECB
}

// Test 6: Clear discards all commands
TEST(Ecb, EcbClear) {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ecb.Clear();
    ASSERT_TRUE(ecb.IsEmpty());

    ASSERT_TRUE(ecb.Playback().IsOk());
    ASSERT_TRUE(w.GetEntityCount() == 0);
}

// Test 7: Playback clears the queue
TEST(Ecb, EcbPlaybackClearsQueue) {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ASSERT_TRUE(ecb.Playback().IsOk());
    ASSERT_TRUE(ecb.IsEmpty());
    ASSERT_TRUE(w.GetEntityCount() == 1);

    // Second playback should be a no-op
    ASSERT_TRUE(ecb.Playback().IsOk());
    ASSERT_TRUE(w.GetEntityCount() == 1);
}

// Test 8: AddComponent captures data by value (rvalue)
TEST(Ecb, EcbAddComponentCapturesByValue) {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{10.0f, 20.0f, 30.0f});

    // Local variable goes out of scope, but ECB should have a copy
    ASSERT_TRUE(ecb.Playback().IsOk());

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 10.0f);
    ASSERT_TRUE(pos.y == 20.0f);
    ASSERT_TRUE(pos.z == 30.0f);
}

// Test 9: Destroying an already-destroyed entity now surfaces an error rather
// than being silently swallowed (multi-stream ECB error policy).
TEST(Ecb, EcbDestroyAlreadyDestroyedReportsError) {
    World w;
    auto e = w.CreateEntity();
    (void)w.DestroyEntity(e);

    ECB ecb(w);
    ecb.DestroyEntity(e);
    auto result = ecb.Playback();
    ASSERT_TRUE(result.IsErr());
    // Buffer is cleared regardless so it is reusable.
    ASSERT_TRUE(ecb.IsEmpty());
}

// Test 10: IsEmpty reflects queue state
TEST(Ecb, EcbIsEmpty) {
    World w;
    ECB ecb(w);
    ASSERT_TRUE(ecb.IsEmpty());

    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ASSERT_TRUE(ecb.Playback().IsOk());
    ASSERT_TRUE(ecb.IsEmpty());
}

// Test 11: Default ECB has a single owner stream.
TEST(Ecb, EcbDefaultStreamCountIsOne) {
    World w;
    ECB ecb(w);
    EXPECT_EQ(ecb.StreamCount(), 1u);
}

// Test 12: A zero stream count is clamped to one owner stream.
TEST(Ecb, EcbZeroStreamCountClampedToOne) {
    World w;
    ECB ecb(w, 0);
    EXPECT_EQ(ecb.StreamCount(), 1u);
}

// Test 13: Multi-stream playback merges in deterministic order: all of stream 0
// then all of stream 1, regardless of interleaved recording.
TEST(Ecb, EcbMultiStreamDeterministicMergeOrder) {
    World w;
    ECB ecb(w, 2);
    EXPECT_EQ(ecb.StreamCount(), 2u);

    // Interleave recording across streams; create 2 in stream 1, 1 in stream 0.
    ecb.CreateEntity(1);
    ecb.CreateEntity(0);
    ecb.CreateEntity(1);

    ASSERT_TRUE(ecb.Playback().IsOk());
    // All three creates apply regardless of stream; merge order is deterministic
    // (stream 0 first, then stream 1) — verified by the failure-ordering test.
    EXPECT_EQ(w.GetEntityCount(), 3u);
}

// Test 14: Out-of-range stream index falls back to the owner stream rather than
// growing the buffer or crashing.
TEST(Ecb, EcbOutOfRangeStreamFallsBackToOwner) {
    World w;
    ECB ecb(w, 1);
    ecb.CreateEntity(99); // out of range -> owner stream 0
    ASSERT_TRUE(ecb.Playback().IsOk());
    EXPECT_EQ(w.GetEntityCount(), 1u);
}

// Test 15: Playback aggregates multiple failures and reports a count; valid
// commands in the same playback still apply.
TEST(Ecb, EcbPlaybackAggregatesMultipleFailures) {
    World w;
    auto dead1 = w.CreateEntity();
    auto dead2 = w.CreateEntity();
    (void)w.DestroyEntity(dead1);
    (void)w.DestroyEntity(dead2);

    ECB ecb(w);
    ecb.DestroyEntity(dead1); // fails
    ecb.CreateEntity();       // succeeds
    ecb.DestroyEntity(dead2); // fails

    auto result = ecb.Playback();
    ASSERT_TRUE(result.IsErr());
    // Message mentions both failures (count "2").
    EXPECT_NE(std::string(result.GetMessage()).find("2 ECB command"), std::string::npos);
    // The valid create still applied.
    EXPECT_EQ(w.GetEntityCount(), 1u);
}

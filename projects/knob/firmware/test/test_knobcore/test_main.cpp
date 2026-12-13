#include <unity.h>
#include "bidi_knob.h"

using namespace knob;
void setUp() {}
void tearDown() {}

static int pulse(BidiKnob& k, bool lineA, int lowSamples) {
  int sum = 0;
  for (int i = 0; i < lowSamples; i++) sum += k.sample(lineA ? false : true, lineA ? true : false);
  sum += k.sample(true, true);
  return sum;
}

void test_clockwise_and_counter() {
  BidiKnob k;
  TEST_ASSERT_EQUAL(1, pulse(k, true, 4));
  TEST_ASSERT_EQUAL(-1, pulse(k, false, 4));
}

void test_glitch_ignored() {
  BidiKnob k;
  TEST_ASSERT_EQUAL(0, pulse(k, true, 1));  // 3 ms blip
}

void test_accel_slow_is_base_fast_is_bigger() {
  Accel a(0.02f);
  TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.02f, a.step(1, 1000));
  TEST_ASSERT_FLOAT_WITHIN(1e-6, 0.02f, a.step(1, 1300));   // slow
  TEST_ASSERT_FLOAT_WITHIN(1e-6, -0.02f, a.step(-1, 1600));
  float fast = a.step(1, 1610);                              // 10 ms: max speed
  TEST_ASSERT_FLOAT_WITHIN(1e-4, 0.5f, fast);
  float mid = a.step(1, 1700);                               // 90 ms
  TEST_ASSERT_TRUE(mid > 0.02f && mid < 0.5f);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_clockwise_and_counter);
  RUN_TEST(test_glitch_ignored);
  RUN_TEST(test_accel_slow_is_base_fast_is_bigger);
  return UNITY_END();
}

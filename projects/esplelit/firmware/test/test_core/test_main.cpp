#include <unity.h>
#include "autotune.h"
#include "machine.h"
#include "pid.h"
#include "pulse_skip.h"
#include "safety.h"
#include "ssr_window.h"
#include "takeover.h"
#include "offset_learner.h"

using namespace core;

void setUp() {}
void tearDown() {}

// ---- Simple boiler model: first-order with a transport delay -------------
struct Boiler {
  float temp = 20, ambient = 20;
  float delayBuf[30] = {0};  // 3 s dead time at 100 ms steps
  int idx = 0;
  void step(float duty, float dt, float waterLossW = 0) {
    float delayed = delayBuf[idx];
    delayBuf[idx] = duty;
    idx = (idx + 1) % 30;
    const float heatW = 1000.0f * delayed;
    const float lossW = (temp - ambient) * 0.7f + waterLossW;
    temp += (heatW - lossW) * dt / 1500.0f;  // ~1.5 kJ/K: boiler water + brass
  }
};

void test_pid_reaches_setpoint_without_big_overshoot() {
  Settings s;
  Pid pid(s.kp, s.ki, s.kd);
  pid.setIntegralZone(s.integralZone);
  Boiler b;
  float maxT = 0;
  for (int i = 0; i < 6000; i++) {  // 600 s
    float duty = pid.update(93, b.temp, 0.1f);
    b.step(duty, 0.1f);
    if (b.temp > maxT) maxT = b.temp;
  }
  TEST_ASSERT_FLOAT_WITHIN(0.5f, 93.0f, b.temp);
  TEST_ASSERT_LESS_THAN_FLOAT(94.0f, maxT);
}

void test_pid_output_clamped_and_no_windup() {
  Pid pid(1, 1, 0);
  for (int i = 0; i < 1000; i++) TEST_ASSERT_LESS_OR_EQUAL_FLOAT(1.0f, pid.update(100, 0, 1));
  TEST_ASSERT_LESS_OR_EQUAL_FLOAT(1.0f, pid.integral());
  // Once above setpoint the output must drop quickly (no huge integral to unwind).
  float out = 1;
  for (int i = 0; i < 3; i++) out = pid.update(100, 101, 1);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, out);
}

void test_ssr_window_duty() {
  SsrWindow w(1000);
  w.setDuty(0.25f);
  int on = 0;
  for (uint32_t t = 0; t < 10000; t += 10) {
    w.tick(t);
    if (w.output(t)) on++;
  }
  TEST_ASSERT_INT_WITHIN(5, 250, on);
}

void test_pulse_skip_distribution() {
  PulseSkip p;
  p.setPower(0.5f);
  int fired = 0;
  bool prev = false, alternating = true;
  for (int i = 0; i < 100; i++) {
    bool f = p.fire();
    if (i > 0 && f == prev) alternating = false;
    prev = f;
    fired += f;
  }
  TEST_ASSERT_EQUAL(50, fired);
  TEST_ASSERT_TRUE(alternating);
  p.setPower(1.0f);
  for (int i = 0; i < 10; i++) TEST_ASSERT_TRUE(p.fire());
  p.setPower(0.0f);
  for (int i = 0; i < 10; i++) TEST_ASSERT_FALSE(p.fire());
}

void test_safety_overtemp_and_latch() {
  Settings s;
  Safety safe(s);
  TEST_ASSERT_EQUAL(Fault::None, safe.check(0, 100, true, 0.5f));
  TEST_ASSERT_EQUAL(Fault::OverTemp, safe.check(100, 161, true, 0.5f));
  TEST_ASSERT_EQUAL(Fault::OverTemp, safe.check(200, 90, true, 0.0f));  // latched
  safe.clear();
  TEST_ASSERT_EQUAL(Fault::None, safe.check(300, 90, true, 0.0f));
  TEST_ASSERT_EQUAL(Fault::SensorFault, safe.check(400, 90, false, 0.0f));
}

void test_safety_runaway() {
  Settings s;
  Safety safe(s);
  // Full heat, temperature stuck (thermocouple fell off the boiler).
  for (uint32_t t = 0; t < 59000; t += 1000) TEST_ASSERT_EQUAL(Fault::None, safe.check(t, 25, true, 1.0f));
  TEST_ASSERT_EQUAL(Fault::HeatingRunaway, safe.check(61000, 25.5f, true, 1.0f));

  Safety ok(s);  // rising normally: no fault
  float temp = 20;
  for (uint32_t t = 0; t < 200000; t += 1000, temp += 0.5f)
    TEST_ASSERT_EQUAL(Fault::None, ok.check(t, temp, true, 1.0f));

  Safety brewing(s);  // full heat during a shot, temp flat: not monitored
  for (uint32_t t = 0; t < 120000; t += 1000)
    TEST_ASSERT_EQUAL(Fault::None, brewing.check(t, 92, true, 1.0f, false));
}

void test_machine_states_and_shot_timer() {
  Settings s;
  Machine m(s);
  Inputs in;
  in.temp = 20;
  TEST_ASSERT_EQUAL(State::Standby, m.update(in).state);
  TEST_ASSERT_FALSE(m.update(in).heaterEnabled);

  m.powerOn(0);
  in.nowMs = 1000;
  Outputs o = m.update(in);
  TEST_ASSERT_EQUAL(State::Heating, o.state);
  TEST_ASSERT_EQUAL_FLOAT(93.0f, o.setpoint);

  in.temp = 93.4f;
  TEST_ASSERT_EQUAL(State::Ready, m.update(in).state);

  in.brewSwitch = true; in.nowMs = 2000;
  o = m.update(in);
  TEST_ASSERT_EQUAL(State::Brewing, o.state);
  TEST_ASSERT_TRUE(o.shotJustStarted);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.0f, o.feedForward);

  in.brewSwitch = false; in.nowMs = 30000;
  o = m.update(in);
  TEST_ASSERT_TRUE(o.shotJustEnded);
  TEST_ASSERT_EQUAL_UINT32(28000, o.shotMs);

  in.steamSwitch = true;
  o = m.update(in);
  TEST_ASSERT_EQUAL(State::Steam, o.state);
  TEST_ASSERT_EQUAL_FLOAT(130.0f, o.setpoint);

  in.steamSwitch = false; in.faulted = true;
  o = m.update(in);
  TEST_ASSERT_EQUAL(State::Fault, o.state);
  TEST_ASSERT_FALSE(o.heaterEnabled);
}

void test_machine_idle_timeout_and_brew_wakes() {
  Settings s;
  s.idleTimeoutMs = 60000;
  Machine m(s);
  Inputs in;
  in.temp = 93;
  m.powerOn(0);
  in.nowMs = 59000;
  TEST_ASSERT_EQUAL(State::Ready, m.update(in).state);
  in.nowMs = 61000;
  TEST_ASSERT_EQUAL(State::Standby, m.update(in).state);
  in.brewSwitch = true; in.nowMs = 62000;
  TEST_ASSERT_EQUAL(State::Brewing, m.update(in).state);

  // Steam switch also wakes it from auto-standby.
  in.brewSwitch = false; in.nowMs = 200000;
  TEST_ASSERT_EQUAL(State::Standby, m.update(in).state);
  in.steamSwitch = true; in.nowMs = 201000;
  TEST_ASSERT_EQUAL(State::Steam, m.update(in).state);
}

void test_autotune_produces_stable_gains() {
  Boiler b;
  b.temp = 80;
  Autotune at;
  at.start(93);
  int steps = 0;
  while (at.running() && steps < 200000) {
    b.step(at.update(steps * 100, b.temp), 0.1f);
    steps++;
  }
  TEST_ASSERT_TRUE(at.done());
  TEST_ASSERT_GREATER_THAN_FLOAT(0.0f, at.kp());
  TEST_ASSERT_GREATER_THAN_FLOAT(0.0f, at.ki());

  // The tuned gains must hold the model at setpoint.
  Pid pid(at.kp(), at.ki(), at.kd());
  Boiler b2;
  float maxT = 0;
  for (int i = 0; i < 9000; i++) {
    b2.step(pid.update(93, b2.temp, 0.1f), 0.1f);
    if (i > 3000 && b2.temp > maxT) maxT = b2.temp;
  }
  TEST_ASSERT_FLOAT_WITHIN(1.0f, 93.0f, b2.temp);
  TEST_ASSERT_LESS_THAN_FLOAT(95.0f, maxT);
}

void test_takeover_sequencing() {
  Takeover t(200);
  TEST_ASSERT_FALSE(t.relayOn());
  t.update(0, true);
  TEST_ASSERT_FALSE(t.relayOn());      // SSR-off settle first
  TEST_ASSERT_FALSE(t.ssrAllowed());
  t.update(200, true);
  TEST_ASSERT_TRUE(t.relayOn());       // relay moved with SSR off
  TEST_ASSERT_FALSE(t.ssrAllowed());
  t.update(399, true);
  TEST_ASSERT_FALSE(t.ssrAllowed());
  t.update(400, true);
  TEST_ASSERT_TRUE(t.ssrAllowed());    // settled: PID may heat
  t.update(500, false);                // fault: give heater back to stock
  TEST_ASSERT_FALSE(t.ssrAllowed());   // SSR off immediately
  TEST_ASSERT_TRUE(t.relayOn());
  t.update(700, false);
  TEST_ASSERT_FALSE(t.relayOn());
}

void test_offset_learner() {
  OffsetLearner L(8000, 6000);
  // Shot 1: 28 s, boiler 96, brew water 92 after settling -> offset 4.
  for (uint32_t t = 0; t <= 28000; t += 100) L.update(t, true, 96.0f, t < 5000 ? 80.0f : 92.0f, true);
  L.update(28100, false, 96, 92, true);
  TEST_ASSERT_TRUE(L.hasEstimate());
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 4.0f, L.estimate());
  // Too-short shot (flush) is ignored.
  for (uint32_t t = 30000; t <= 40000; t += 100) L.update(t, true, 96.0f, 90.0f, true);
  L.update(40100, false, 96, 90, true);
  TEST_ASSERT_EQUAL_UINT32(1, L.shots());
  // Shot 2 with offset 2 averages in.
  for (uint32_t t = 50000; t <= 80000; t += 100) L.update(t, true, 95.0f, 93.0f, true);
  L.update(80100, false, 95, 93, true);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 3.0f, L.estimate());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_pid_reaches_setpoint_without_big_overshoot);
  RUN_TEST(test_pid_output_clamped_and_no_windup);
  RUN_TEST(test_ssr_window_duty);
  RUN_TEST(test_pulse_skip_distribution);
  RUN_TEST(test_safety_overtemp_and_latch);
  RUN_TEST(test_safety_runaway);
  RUN_TEST(test_machine_states_and_shot_timer);
  RUN_TEST(test_machine_idle_timeout_and_brew_wakes);
  RUN_TEST(test_autotune_produces_stable_gains);
  RUN_TEST(test_takeover_sequencing);
  RUN_TEST(test_offset_learner);
  return UNITY_END();
}

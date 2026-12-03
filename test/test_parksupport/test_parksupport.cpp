#include <string.h>
#include <unity.h>
#include "EventLog.h"
#include "LineBuffer.h"
#include "ServoMotion.h"
#include "ParkProtocol.h"

void setUp(void) {}
void tearDown(void) {}

// ---- EventLog ---------------------------------------------------------------

void test_event_log_keeps_lines_in_order(void) {
  EventLog log(3);
  log.add("a");
  log.add("b");
  TEST_ASSERT_EQUAL_UINT32(2, log.lines().size());
  TEST_ASSERT_EQUAL_STRING("a", log.lines()[0].c_str());
  TEST_ASSERT_EQUAL_STRING("b", log.lines()[1].c_str());
}

void test_event_log_drops_the_oldest_line_when_full(void) {
  EventLog log(2);
  log.add("a");
  log.add("b");
  log.add("c");
  TEST_ASSERT_EQUAL_UINT32(2, log.lines().size());
  TEST_ASSERT_EQUAL_STRING("b", log.lines()[0].c_str());
  TEST_ASSERT_EQUAL_STRING("c", log.lines()[1].c_str());
}

void test_event_log_clear_empties_it(void) {
  EventLog log(2);
  log.add("a");
  log.clear();
  TEST_ASSERT_EQUAL_UINT32(0, log.lines().size());
}

void test_event_log_anonymize_replaces_only_the_given_plate(void) {
  EventLog log(5);
  log.add("EXIT id=ZH123456 result=OPEN");
  log.add("EXIT id=AG987654 result=OPEN");
  log.anonymize("ZH123456");
  TEST_ASSERT_EQUAL_STRING(("EXIT id=" + pseudonymize("ZH123456") + " result=OPEN").c_str(), log.lines()[0].c_str());
  TEST_ASSERT_EQUAL_STRING("EXIT id=AG987654 result=OPEN", log.lines()[1].c_str());
}

// ---- LineBuffer -------------------------------------------------------------

static bool pushAll(LineBuffer &buffer, const char *text) {
  bool complete = false;
  for (size_t i = 0; text[i] != '\0'; i++) {
    complete = buffer.push(text[i]);
  }
  return complete;
}

void test_line_buffer_completes_a_line_on_newline(void) {
  LineBuffer buffer(63);
  TEST_ASSERT_FALSE(pushAll(buffer, "status"));
  TEST_ASSERT_TRUE(buffer.push('\n'));
  TEST_ASSERT_EQUAL_STRING("status", buffer.take());
}

void test_line_buffer_accepts_carriage_return_and_ignores_empty_lines(void) {
  LineBuffer buffer(63);
  TEST_ASSERT_FALSE(buffer.push('\n'));
  TEST_ASSERT_FALSE(pushAll(buffer, "scale 60"));
  TEST_ASSERT_TRUE(buffer.push('\r'));
  TEST_ASSERT_EQUAL_STRING("scale 60", buffer.take());
  TEST_ASSERT_FALSE(buffer.push('\n'));  // zweites Zeilenende von \r\n
}

void test_line_buffer_cuts_overlong_lines(void) {
  LineBuffer buffer(5);
  pushAll(buffer, "abcdefgh");
  TEST_ASSERT_TRUE(buffer.push('\n'));
  TEST_ASSERT_EQUAL_STRING("abcde", buffer.take());
}

void test_line_buffer_starts_empty_after_take_and_allows_editing(void) {
  LineBuffer buffer(63);
  pushAll(buffer, "pay zh1 karte");
  buffer.push('\n');
  char *line = buffer.take();
  char *cmd = strtok(line, " ");  // die Firmware zerlegt die Zeile mit strtok
  TEST_ASSERT_EQUAL_STRING("pay", cmd);
  pushAll(buffer, "list");
  TEST_ASSERT_TRUE(buffer.push('\n'));
  TEST_ASSERT_EQUAL_STRING("list", buffer.take());
}

// ---- ServoMotion ------------------------------------------------------------

void test_servo_steps_toward_the_target_by_at_most_max_step(void) {
  TEST_ASSERT_EQUAL_INT(3, servoStepToward(0, 90, 3));
  TEST_ASSERT_EQUAL_INT(87, servoStepToward(90, 0, 3));
}

void test_servo_does_not_overshoot_the_target(void) {
  TEST_ASSERT_EQUAL_INT(90, servoStepToward(88, 90, 3));
  TEST_ASSERT_EQUAL_INT(0, servoStepToward(1, 0, 3));
  TEST_ASSERT_EQUAL_INT(90, servoStepToward(87, 90, 3));  // genau ein voller Schritt
  TEST_ASSERT_EQUAL_INT(0, servoStepToward(3, 0, 3));
}

void test_servo_stays_when_target_is_reached(void) {
  TEST_ASSERT_EQUAL_INT(45, servoStepToward(45, 45, 3));
}

void test_servo_needs_30_steps_for_90_degrees(void) {
  int angle = 0;
  int steps = 0;
  while (angle != 90) {
    angle = servoStepToward(angle, 90, 3);
    steps++;
  }
  TEST_ASSERT_EQUAL_INT(30, steps);
}

int main(int argc, char **argv) {
  UNITY_BEGIN();
  RUN_TEST(test_event_log_keeps_lines_in_order);
  RUN_TEST(test_event_log_drops_the_oldest_line_when_full);
  RUN_TEST(test_event_log_clear_empties_it);
  RUN_TEST(test_event_log_anonymize_replaces_only_the_given_plate);
  RUN_TEST(test_line_buffer_completes_a_line_on_newline);
  RUN_TEST(test_line_buffer_accepts_carriage_return_and_ignores_empty_lines);
  RUN_TEST(test_line_buffer_cuts_overlong_lines);
  RUN_TEST(test_line_buffer_starts_empty_after_take_and_allows_editing);
  RUN_TEST(test_servo_steps_toward_the_target_by_at_most_max_step);
  RUN_TEST(test_servo_does_not_overshoot_the_target);
  RUN_TEST(test_servo_stays_when_target_is_reached);
  RUN_TEST(test_servo_needs_30_steps_for_90_degrees);
  return UNITY_END();
}

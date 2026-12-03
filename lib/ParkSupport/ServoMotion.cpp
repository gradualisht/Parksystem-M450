#include "ServoMotion.h"

int servoStepToward(int current, int target, int maxStep) {
  int difference = target - current;
  if (difference > maxStep) {
    return current + maxStep;
  }
  if (difference < -maxStep) {
    return current - maxStep;
  }
  return target;
}

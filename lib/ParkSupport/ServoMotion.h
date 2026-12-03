#ifndef SERVO_MOTION_H
#define SERVO_MOTION_H

// Sanfte Servo-Fahrt: Der SG90 haengt direkt an VBUS, ein Sprung von 0 auf 90 Grad kann den Pico
// per Spannungseinbruch zuruecksetzen. Deshalb faehrt die Schranke in kleinen Winkelschritten.

// Naechster Winkel auf dem Weg von current nach target, hoechstens maxStep Grad weiter.
// Erreicht den Zielwinkel genau, ohne ihn zu ueberfahren.
int servoStepToward(int current, int target, int maxStep);

#endif

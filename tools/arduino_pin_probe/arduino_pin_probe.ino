// Reports once a second what the pin on A0 is doing. Used with tools/pin_probe.py.
volatile unsigned long edges;
volatile unsigned long shortest = 0xFFFFFFFFUL;
volatile unsigned long lastTime;

ISR(PCINT1_vect) {
  unsigned long now = micros();
  unsigned long gap = now - lastTime;
  lastTime = now;
  edges++;
  if (gap < shortest) shortest = gap;
}

void setup() {
  Serial.begin(115200);
  pinMode(A0, INPUT);
  PCMSK1 = 1;
  PCICR |= 1 << PCIE1;
}

void loop() {
  delay(1000);
  noInterrupts();
  unsigned long count = edges;
  unsigned long gap = shortest;
  edges = 0;
  shortest = 0xFFFFFFFFUL;
  interrupts();
  Serial.print(analogRead(A0) * 5.0 / 1023.0);
  Serial.print("V edges=");
  Serial.print(count);
  Serial.print(" us=");
  Serial.println(count ? gap : 0);
}

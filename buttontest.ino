// --- THE BLIND MATRIX SCANNER (V2) ---

// Yer updated 8 matrix wires
int matrixPins[] = {13, 14, 27, 5, 4, 18, 19, 21};
int numPins = 8;

void setup() {
  Serial.begin(115200);
  Serial.println("Matrix Scanner Ready.");
  Serial.println("Press a button on yer 4x4 pad...");
  
  // Set all to pull-up so they read HIGH by default
  for(int i = 0; i < numPins; i++) {
    pinMode(matrixPins[i], INPUT_PULLUP);
  }
}

void loop() {
  // Pick one pin to pull LOW (act as the sender)
  for(int i = 0; i < numPins; i++) {
    pinMode(matrixPins[i], OUTPUT);
    digitalWrite(matrixPins[i], LOW);
    
    // Check all OTHER pins to see if they got pulled LOW by the button press
    for(int j = i + 1; j < numPins; j++) {
      if(digitalRead(matrixPins[j]) == LOW) {
        Serial.print("MATCH FOUND! Button connects PIN ");
        Serial.print(matrixPins[i]);
        Serial.print(" and PIN ");
        Serial.println(matrixPins[j]);
        
        delay(400); // Anti-spam delay so tha can read the screen
      }
    }
    
    // Reset the sender pin back to normal
    pinMode(matrixPins[i], INPUT_PULLUP);
  }
}

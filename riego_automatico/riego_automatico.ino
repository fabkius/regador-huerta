/*
 * ============================================================
 *  SISTEMA DE RIEGO AUTOMATICO - Arduino Mega 2560
 * ============================================================
 *  Hardware:
 *    - Arduino Mega 2560
 *    - Modulo MH-Real-Time Clock Module-2 (chip DS1302)
 *        CLK → A1  (pin analogico, usado como GPIO)
 *        DAT → A2  (pin analogico, usado como GPIO)
 *        RST → A3  (pin analogico, usado como GPIO)
 *        VCC → 5V
 *        GND → GND
 *    - LCD 16x2 I2C (PCF8574, direccion 0x27)
 *        SDA → pin 20
 *        SCL → pin 21
 *        VCC → 5V
 *        GND → GND
 *    - 16 bombas de agua 12V (via transistores NPN), pines 2-17
 *    - Botonera matriz 4x4
 *        Filas   (OUTPUT):       R1=28, R2=30, R3=32, R4=34
 *        Columnas (INPUT_PULLUP): C1=40, C2=42, C3=26, C4=38
 *
 * ============================================================
 *  CONFIGURACION DE CADA BOMBA
 * ============================================================
 *  Edita la tabla "configBomba" mas abajo.
 *  Cada fila corresponde a una bomba:
 *    { hora_activacion, minuto_activacion, minutos_de_riego }
 *
 *  Secuencia automatica:
 *    Cada bomba tiene su hora exacta de disparo.
 *    Duracion: 5 min por bomba. Pausa entre bombas: 3 min.
 *    Intervalo entre inicios: 8 min.
 *
 *    Bomba  1: 16:30   Bomba  2: 16:38   Bomba  3: 16:46
 *    Bomba  4: 16:54   Bomba  5: 17:02   Bomba  6: 17:10
 *    Bomba  7: 17:18   Bomba  8: 17:26   Bomba  9: 17:34
 *    Bomba 10: 17:42 (10 min)
 *    Bomba 11: 17:55   Bomba 12: 18:03   Bomba 13: 18:11
 *    Bomba 14: 18:19   Bomba 15: 18:27   Bomba 16: 18:35
 *    → fin secuencia a las 18:40
 *
 * ============================================================
 *  LOGICA
 * ============================================================
 *  - La Bomba 1 arranca a las 17:00 (disparo automatico).
 *  - Al apagarse cada bomba, la siguiente se enciende sola
 *    (secuencia_siguiente >= 0 lleva el puntero).
 *  - MANUAL: presionar boton enciende esa bomba por su tiempo.
 *    Presionar de nuevo la apaga. Cancela la secuencia.
 *
 * ============================================================
 *  COMANDOS Monitor Serial (9600 baudios):
 *    SET    → configurar fecha y hora del RTC
 *    HORA   → ver hora actual
 *    ESTADO → ver configuracion y estado de bombas
 * ============================================================
 */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// LCD 16x2 I2C — direccion 0x27 (la mas comun para PCF8574)
// Si no enciende, probar 0x3F
LiquidCrystal_I2C lcd(0x3F, 16, 2);

// ============================================================
//  PINES DS1302  —  MH-Real-Time Clock Module-2
//  Pines GPIO puros (sin perifericos compartidos)
//  CLK → A1 (pin 55) | DAT → A2 (pin 56) | RST → A3 (pin 57)
// ============================================================
#define DS1302_CLK  A1
#define DS1302_DAT  A2
#define DS1302_RST  A3

// ============================================================
//  PINES BOMBAS Y BOTONERA
//  Bombas: pines 2 al 17 (16 bombas)
//  Botonera: matriz 4x4 — orden conector fisico izq→der: C4,C3,C2,C1,R1,R2,R3,R4
//    Columnas (INPUT_PULLUP): C1=36, C2=42, C3=40, C4=38
//    Filas    (OUTPUT):       R1=28, R2=30, R3=34, R4=32
// ============================================================
const uint8_t PIN_BOMBA[16] = { 2,  3,  4,  5,  6,  7,  8,  9,
                                10, 11, 12, 13, 14, 15, 16, 17};

const uint8_t MATRIZ_FILAS[4]    = {28, 30, 34, 32};       // R1=28, R2=30, R3=34, R4=32
const uint8_t MATRIZ_COLUMNAS[4] = {36, 42, 40, 38};       // C1=36, C2=42, C3=40, C4=38

// Mapeo matriz → bomba (fila*4 + columna, 0-indexed)
// Tecla [R1,C1]=bomba 0 ... [R4,C4]=bomba 15
//   R1: bombas  1- 4  →  indices 0- 3
//   R2: bombas  5- 8  →  indices 4- 7
//   R3: bombas  9-12  →  indices 8-11
//   R4: bombas 13-16  →  indices 12-15

// ============================================================
//  CONFIGURACION POR BOMBA
//  Formato: { hora (0-23), minuto (0-59), duracion en minutos }
//
//  *** EDITA ESTOS VALORES SEGUN TU INSTALACION ***
// ============================================================
struct ConfigBomba {
  uint8_t  horaActivacion;
  uint8_t  minutoActivacion;
  uint16_t duracionMinutos;
};

// Cada bomba tiene su hora exacta de disparo.
// Duracion: 5 min (excepto bomba 10: 10 min). Pausa entre bombas: 3 min.
ConfigBomba configBomba[16] = {
  {16, 30,  5},   // Bomba  1 → 16:30, termina 16:35
  {16, 38,  5},   // Bomba  2 → 16:38, termina 16:43
  {16, 46,  5},   // Bomba  3 → 16:46, termina 16:51
  {16, 54,  5},   // Bomba  4 → 16:54, termina 16:59
  {17,  2,  5},   // Bomba  5 → 17:02, termina 17:07
  {17, 10,  5},   // Bomba  6 → 17:10, termina 17:15
  {17, 18,  5},   // Bomba  7 → 17:18, termina 17:23
  {17, 26,  5},   // Bomba  8 → 17:26, termina 17:31
  {17, 34,  5},   // Bomba  9 → 17:34, termina 17:39
  {17, 42, 10},   // Bomba 10 → 17:42, termina 17:52  ← 10 min
  {17, 55,  5},   // Bomba 11 → 17:55, termina 18:00
  {18,  3,  5},   // Bomba 12 → 18:03, termina 18:08
  {18, 11,  5},   // Bomba 13 → 18:11, termina 18:16
  {18, 19,  5},   // Bomba 14 → 18:19, termina 18:24
  {18, 27,  5},   // Bomba 15 → 18:27, termina 18:32
  {18, 35,  5},   // Bomba 16 → 18:35, termina 18:40
};

// ============================================================
//  ESTRUCTURA RTC
// ============================================================
struct TiempoRTC {
  uint16_t anio;
  uint8_t  mes, dia, hora, minuto, segundo;
};

// ============================================================
//  DRIVER DS1302 BIT-A-BIT (sin librerias externas)
// ============================================================
uint8_t decToBcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }
uint8_t bcdToDec(uint8_t v) { return ((v >> 4) * 10) + (v & 0x0F); }

void ds1302_writeByte(uint8_t dato) {
  pinMode(DS1302_DAT, OUTPUT);
  for (uint8_t i = 0; i < 8; i++) {
    digitalWrite(DS1302_DAT, dato & 0x01);
    dato >>= 1;
    digitalWrite(DS1302_CLK, HIGH); delayMicroseconds(2);
    digitalWrite(DS1302_CLK, LOW);  delayMicroseconds(2);
  }
}

uint8_t ds1302_readByte() {
  uint8_t dato = 0;
  pinMode(DS1302_DAT, INPUT);
  for (uint8_t i = 0; i < 8; i++) {
    // El DS1302 presenta el bit cuando CLK esta en LOW
    digitalWrite(DS1302_CLK, LOW);  delayMicroseconds(2);
    if (digitalRead(DS1302_DAT)) dato |= (1 << i);
    digitalWrite(DS1302_CLK, HIGH); delayMicroseconds(2);
  }
  digitalWrite(DS1302_CLK, LOW); delayMicroseconds(2);
  return dato;
}

void ds1302_writeReg(uint8_t reg, uint8_t valor) {
  digitalWrite(DS1302_CLK, LOW);
  digitalWrite(DS1302_RST, LOW);  delayMicroseconds(4);
  digitalWrite(DS1302_RST, HIGH); delayMicroseconds(4);
  ds1302_writeByte(reg);
  ds1302_writeByte(valor);
  digitalWrite(DS1302_CLK, HIGH); delayMicroseconds(2);
  digitalWrite(DS1302_RST, LOW);  delayMicroseconds(4);
}

uint8_t ds1302_readReg(uint8_t reg) {
  uint8_t valor;
  digitalWrite(DS1302_CLK, LOW);
  digitalWrite(DS1302_RST, LOW);  delayMicroseconds(4);
  digitalWrite(DS1302_RST, HIGH); delayMicroseconds(4);
  ds1302_writeByte(reg | 0x01);
  valor = ds1302_readByte();
  digitalWrite(DS1302_CLK, HIGH); delayMicroseconds(2);
  digitalWrite(DS1302_RST, LOW);  delayMicroseconds(4);
  return valor;
}

void ds1302_init() {
  pinMode(DS1302_CLK, OUTPUT);
  pinMode(DS1302_RST, OUTPUT);
  pinMode(DS1302_DAT, OUTPUT);
  digitalWrite(DS1302_CLK, LOW);
  digitalWrite(DS1302_RST, LOW);
  digitalWrite(DS1302_DAT, LOW);
  delay(10);
  ds1302_writeReg(0x8E, 0x00);          // desproteger escritura
  uint8_t seg = ds1302_readReg(0x80);
  ds1302_writeReg(0x80, seg & 0x7F);    // limpiar bit CH (clock halt)
}

void ds1302_setDateTime(TiempoRTC &t) {
  ds1302_writeReg(0x8E, 0x00);
  ds1302_writeReg(0x80, decToBcd(t.segundo) & 0x7F);
  ds1302_writeReg(0x82, decToBcd(t.minuto));
  ds1302_writeReg(0x84, decToBcd(t.hora) & 0x3F);
  ds1302_writeReg(0x86, decToBcd(t.dia));
  ds1302_writeReg(0x88, decToBcd(t.mes));
  ds1302_writeReg(0x8C, decToBcd(t.anio % 100));
  ds1302_writeReg(0x8E, 0x80);
}

TiempoRTC ds1302_getDateTime() {
  TiempoRTC t;
  t.segundo = bcdToDec(ds1302_readReg(0x80) & 0x7F);
  t.minuto  = bcdToDec(ds1302_readReg(0x82) & 0x7F);
  t.hora    = bcdToDec(ds1302_readReg(0x84) & 0x3F);
  t.dia     = bcdToDec(ds1302_readReg(0x86) & 0x3F);
  t.mes     = bcdToDec(ds1302_readReg(0x88) & 0x1F);
  t.anio    = 2000 + bcdToDec(ds1302_readReg(0x8C));
  return t;
}

bool ds1302_esValido(TiempoRTC &t) {
  return (t.hora <= 23 && t.minuto <= 59 && t.segundo <= 59 &&
          t.mes  >= 1  && t.mes   <= 12  &&
          t.dia  >= 1  && t.dia   <= 31  &&
          t.anio >= 2020);
}

// ============================================================
//  ESTADO GLOBAL
// ============================================================

// Bomba actualmente encendida (-1 = ninguna)
int8_t  bombaEncendida  = -1;
bool    esManual        = false;
unsigned long inicioEncendido = 0;

// ------------------------------------------------------------
//  SECUENCIA DE RECUPERACION (boton 16)
//  Recorre bombas 0-14 (bombas 1-15) con sus tiempos configurados.
//  secRecIdx: indice de la proxima bomba a encender (-1 = inactiva)
// ------------------------------------------------------------
int8_t  secRecIdx = -1;   // -1 = secuencia de recuperacion inactiva

// Para no relanzar el automatico en el mismo minuto
bool    disparadoEsteMinuto[16] = {};
uint8_t ultimoMinuto            = 255;

// Anti-rebote
unsigned long ultimoRebote[16] = {};
const uint16_t DEBOUNCE_MS     = 200;

// ============================================================
//  CONTROL DE BOMBAS
// ============================================================

void apagarActual() {
  if (bombaEncendida >= 0) {
    digitalWrite(PIN_BOMBA[bombaEncendida], HIGH);  // HIGH = apagado (logica inversa)
    Serial.print(F(">> Bomba ")); Serial.print(bombaEncendida + 1);
    Serial.println(F(" APAGADA"));
    bombaEncendida = -1;
    esManual       = false;
  }
}

void encender(uint8_t idx, bool manual) {
  apagarActual();
  // Apagado de seguridad: garantiza que ninguna otra bomba este encendida
  for (uint8_t j = 0; j < 16; j++) digitalWrite(PIN_BOMBA[j], HIGH); // HIGH = apagado
  digitalWrite(PIN_BOMBA[idx], LOW);                                  // LOW  = encendido
  bombaEncendida  = idx;
  esManual        = manual;
  inicioEncendido = millis();
  Serial.print(F(">> Bomba ")); Serial.print(idx + 1);
  Serial.print(manual ? F(" [MANUAL]") : F(" [AUTO]  "));
  Serial.print(F(" ENCENDIDA — "));
  Serial.print(configBomba[idx].duracionMinutos);
  Serial.println(F(" min"));
}

// ============================================================
//  SECUENCIA DE RECUPERACION
//  Iniciada por el boton 16 (indice 15).
//  Recorre bombas 0-14 en orden, respetando duracionMinutos de
//  cada una. El automatico por hora sigue funcionando en paralelo
//  (si llega la hora de una bomba mientras la recuperacion esta
//  activa, se ignora para no interferir).
// ============================================================

void cancelarRecuperacion() {
  if (secRecIdx >= 0) {
    secRecIdx = -1;
    apagarActual();
    Serial.println(F(">> Recuperacion CANCELADA"));
    lcd.setCursor(0, 1);
    lcd.print(F("Recup. cancelada"));
  }
}

void iniciarRecuperacion() {
  apagarActual();
  secRecIdx = 0;
  encender(secRecIdx, false);
  secRecIdx++;     // apunta a la siguiente para cuando la actual termine
  Serial.println(F(">> Recuperacion INICIADA (bombas 1-15)"));
}

// Avanza al siguiente paso. Llamada desde el bloque B del loop
// cuando la bomba activa termina y secRecIdx >= 0.
void avanzarRecuperacion() {
  if (secRecIdx < 15) {
    encender(secRecIdx, false);
    secRecIdx++;
  } else {
    // Termino bomba 15 (ultimo paso de la recuperacion)
    secRecIdx = -1;
    Serial.println(F(">> Recuperacion COMPLETADA (bombas 1-15)"));
    lcd.setCursor(0, 1);
    lcd.print(F("Recup. completa "));
  }
}

// ============================================================
//  CONFIGURACION INTERACTIVA DEL RELOJ
// ============================================================
enum EstadoConfig {
  NORMAL,
  ESPERANDO_ANIO, ESPERANDO_MES,    ESPERANDO_DIA,
  ESPERANDO_HORA, ESPERANDO_MINUTO, ESPERANDO_SEGUNDO
};
EstadoConfig estadoConfig = NORMAL;
int cfg_anio, cfg_mes, cfg_dia, cfg_hora, cfg_minuto, cfg_segundo;

// Buffer serial de tama\u00f1o fijo — evita fragmentacion del heap
// causada por concatenaciones dinamicas con String
#define SERIAL_BUF_MAX 16
char    bufferSerial[SERIAL_BUF_MAX];
uint8_t bufferSerialLen = 0;

void imprimirTiempo(TiempoRTC &t) {
  Serial.print(t.anio);                                    Serial.print(F("/"));
  if (t.mes    < 10) Serial.print(F("0")); Serial.print(t.mes);    Serial.print(F("/"));
  if (t.dia    < 10) Serial.print(F("0")); Serial.print(t.dia);    Serial.print(F("  "));
  if (t.hora   < 10) Serial.print(F("0")); Serial.print(t.hora);   Serial.print(F(":"));
  if (t.minuto < 10) Serial.print(F("0")); Serial.print(t.minuto); Serial.print(F(":"));
  if (t.segundo< 10) Serial.print(F("0")); Serial.println(t.segundo);
}

void imprimirHoraActual() {
  TiempoRTC t = ds1302_getDateTime();
  Serial.print(F("Hora RTC: "));
  imprimirTiempo(t);
}

void imprimirEstado() {
  imprimirHoraActual();
  Serial.println(F("------------------------------------------"));
  Serial.println(F("Bomba | Hora   | Duracion | Estado"));
  Serial.println(F("------------------------------------------"));
  for (uint8_t i = 0; i < 16; i++) {
    Serial.print(F("  "));
    Serial.print(i + 1); Serial.print(F("   | "));
    if (i == 0) {
      // Solo bomba 1 tiene hora de disparo configurada
      if (configBomba[i].horaActivacion   < 10) Serial.print(F("0"));
      Serial.print(configBomba[i].horaActivacion);
      Serial.print(F(":"));
      if (configBomba[i].minutoActivacion < 10) Serial.print(F("0"));
      Serial.print(configBomba[i].minutoActivacion);
    } else {
      Serial.print(F("secuencia"));
    }
    Serial.print(F("  | "));
    Serial.print(configBomba[i].duracionMinutos);
    Serial.print(F(" min    | "));
    if (bombaEncendida == i)
      Serial.print(esManual ? F("ACTIVA-MANUAL") : F("ACTIVA-AUTO "));
    else
      Serial.print(F("apagada      "));
    Serial.println();
  }
  Serial.println(F("------------------------------------------"));
}

void repreguntarConfig() {
  switch (estadoConfig) {
    case ESPERANDO_ANIO:    Serial.print(F("Anio (ej: 2026): ")); break;
    case ESPERANDO_MES:     Serial.print(F("Mes (1-12): "));      break;
    case ESPERANDO_DIA:     Serial.print(F("Dia (1-31): "));      break;
    case ESPERANDO_HORA:    Serial.print(F("Hora (0-23): "));     break;
    case ESPERANDO_MINUTO:  Serial.print(F("Minuto (0-59): "));   break;
    case ESPERANDO_SEGUNDO: Serial.print(F("Segundo (0-59): "));  break;
    default: break;
  }
}

void iniciarConfiguracionRTC() {
  estadoConfig = ESPERANDO_ANIO;
  Serial.println();
  Serial.println(F("============================================"));
  Serial.println(F("   CONFIGURACION DEL RELOJ (RTC DS1302)    "));
  Serial.println(F("============================================"));
  Serial.println(F("Ingresa cada valor y presiona Enter."));
  Serial.println();
  Serial.print(F("Anio (ej: 2026): "));
}

void procesarLineaConfig(char* linea) {
  // Eliminar espacios y CR/LF al final
  uint8_t len = strlen(linea);
  while (len > 0 && (linea[len-1] == ' ' || linea[len-1] == '\r' || linea[len-1] == '\n')) {
    linea[--len] = '\0';
  }
  if (len == 0) return;

  for (uint8_t k = 0; k < len; k++) {
    if (!isDigit(linea[k])) {
      Serial.println(F("[!] Solo numeros."));
      repreguntarConfig(); return;
    }
  }
  int v = atoi(linea);

  switch (estadoConfig) {
    case ESPERANDO_ANIO:
      if (v >= 2020 && v <= 2099) {
        cfg_anio = v; estadoConfig = ESPERANDO_MES;
        Serial.print(F("  -> Anio: ")); Serial.println(cfg_anio);
        Serial.print(F("Mes (1-12): "));
      } else { Serial.println(F("[!] Anio invalido (2020-2099).")); repreguntarConfig(); }
      break;
    case ESPERANDO_MES:
      if (v >= 1 && v <= 12) {
        cfg_mes = v; estadoConfig = ESPERANDO_DIA;
        Serial.print(F("  -> Mes: ")); Serial.println(cfg_mes);
        Serial.print(F("Dia (1-31): "));
      } else { Serial.println(F("[!] Mes invalido (1-12).")); repreguntarConfig(); }
      break;
    case ESPERANDO_DIA:
      if (v >= 1 && v <= 31) {
        cfg_dia = v; estadoConfig = ESPERANDO_HORA;
        Serial.print(F("  -> Dia: ")); Serial.println(cfg_dia);
        Serial.print(F("Hora (0-23): "));
      } else { Serial.println(F("[!] Dia invalido (1-31).")); repreguntarConfig(); }
      break;
    case ESPERANDO_HORA:
      if (v >= 0 && v <= 23) {
        cfg_hora = v; estadoConfig = ESPERANDO_MINUTO;
        Serial.print(F("  -> Hora: ")); Serial.println(cfg_hora);
        Serial.print(F("Minuto (0-59): "));
      } else { Serial.println(F("[!] Hora invalida (0-23).")); repreguntarConfig(); }
      break;
    case ESPERANDO_MINUTO:
      if (v >= 0 && v <= 59) {
        cfg_minuto = v; estadoConfig = ESPERANDO_SEGUNDO;
        Serial.print(F("  -> Minuto: ")); Serial.println(cfg_minuto);
        Serial.print(F("Segundo (0-59): "));
      } else { Serial.println(F("[!] Minuto invalido (0-59).")); repreguntarConfig(); }
      break;
    case ESPERANDO_SEGUNDO:
      if (v >= 0 && v <= 59) {
        cfg_segundo = v;
        Serial.print(F("  -> Segundo: ")); Serial.println(cfg_segundo);
        TiempoRTC nuevo = { (uint16_t)cfg_anio, (uint8_t)cfg_mes,    (uint8_t)cfg_dia,
                            (uint8_t)cfg_hora,  (uint8_t)cfg_minuto, (uint8_t)cfg_segundo };
        ds1302_writeReg(0x8E, 0x00);
        ds1302_setDateTime(nuevo);
        delay(50);
        TiempoRTC v2 = ds1302_getDateTime();
        Serial.println();
        if (ds1302_esValido(v2)) {
          Serial.println(F("OK - Reloj configurado:"));
          Serial.print(F("  ")); imprimirTiempo(v2);
        } else {
          Serial.println(F("[!] ERROR: DS1302 no responde."));
          Serial.println(F("    Verifica: CLK=A1  DAT=A2  RST=A3"));
        }
        Serial.println(F("============================================"));
        Serial.println();
        estadoConfig  = NORMAL;
        ultimoMinuto  = 255;  // reset para no bloquear primer disparo
        for (uint8_t i = 0; i < 16; i++) disparadoEsteMinuto[i] = false;
      } else { Serial.println(F("[!] Segundo invalido (0-59).")); repreguntarConfig(); }
      break;
    default: break;
  }
}

// ============================================================
//  LECTURA SERIAL NO BLOQUEANTE
// ============================================================
void leerSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      if (bufferSerialLen > 0) {
        bufferSerial[bufferSerialLen] = '\0';   // terminar cadena

        if (estadoConfig != NORMAL) {
          procesarLineaConfig(bufferSerial);
        } else {
          // Convertir a mayusculas in-place
          for (uint8_t k = 0; k < bufferSerialLen; k++)
            bufferSerial[k] = toupper(bufferSerial[k]);

          if      (strcmp(bufferSerial, "SET")    == 0) iniciarConfiguracionRTC();
          else if (strcmp(bufferSerial, "HORA")   == 0) imprimirHoraActual();
          else if (strcmp(bufferSerial, "ESTADO") == 0) imprimirEstado();
          else    Serial.println(F("Comandos: SET | HORA | ESTADO"));
        }
        bufferSerialLen = 0;
        bufferSerial[0] = '\0';
      }
    } else {
      // Agregar caracter solo si hay espacio (reservar 1 para '\0')
      if (bufferSerialLen < SERIAL_BUF_MAX - 1) {
        bufferSerial[bufferSerialLen++] = c;
      }
      // Si se llena, descartar silenciosamente (comando invalido de todos modos)
    }
  }
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(9600);

  // LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print(F("Riego Automatico"));
  lcd.setCursor(0, 1);
  lcd.print(F("Iniciando...    "));

  for (uint8_t i = 0; i < 16; i++) {
    pinMode(PIN_BOMBA[i], OUTPUT);
    digitalWrite(PIN_BOMBA[i], HIGH);  // HIGH = apagado en reposo (logica inversa)
  }
  // Botonera matriz 4x4: filas como OUTPUT alto, columnas como INPUT_PULLUP
  for (uint8_t r = 0; r < 4; r++) {
    pinMode(MATRIZ_FILAS[r], OUTPUT);
    digitalWrite(MATRIZ_FILAS[r], HIGH);  // reposo en HIGH
  }
  for (uint8_t c = 0; c < 4; c++) {
    pinMode(MATRIZ_COLUMNAS[c], INPUT_PULLUP);
  }

  ds1302_init();

  Serial.println();
  Serial.println(F("============================================"));
  Serial.println(F("    SISTEMA DE RIEGO AUTOMATICO v5.0       "));
  Serial.println(F("============================================"));

  TiempoRTC horaActual = ds1302_getDateTime();

  if (!ds1302_esValido(horaActual)) {
    Serial.println(F("[!] Reloj sin hora valida. Configure la hora:"));
    iniciarConfiguracionRTC();
    unsigned long t0 = millis();
    while (estadoConfig != NORMAL) {
      leerSerial();
      // Timeout de seguridad: si pasan 60s sin input, continuar
      // para que el log serial no quede completamente mudo.
      if (millis() - t0 > 60000UL) {
        estadoConfig = NORMAL;
        Serial.println(F("[!] Timeout config — use SET para configurar el reloj."));
        break;
      }
    }
  } else {
    Serial.print(F("Reloj OK: ")); imprimirTiempo(horaActual);
    Serial.println(F("Comandos: SET | HORA | ESTADO"));
  }

  Serial.println(F("--------------------------------------------"));
  Serial.println(F("Programacion de riego (hora exacta por bomba):"));
  for (uint8_t i = 0; i < 16; i++) {
    Serial.print(F("  Bomba ")); Serial.print(i + 1); Serial.print(F(": "));
    if (configBomba[i].horaActivacion   < 10) Serial.print(F("0"));
    Serial.print(configBomba[i].horaActivacion);   Serial.print(F(":"));
    if (configBomba[i].minutoActivacion < 10) Serial.print(F("0"));
    Serial.print(configBomba[i].minutoActivacion); Serial.print(F("  —  "));
    Serial.print(configBomba[i].duracionMinutos);  Serial.println(F(" min"));
  }
  Serial.println(F("============================================"));
}

// ============================================================
//  LOOP PRINCIPAL
// ============================================================
void loop() {
  unsigned long ahora_ms = millis();

  leerSerial();
  if (estadoConfig != NORMAL) return;

  // Una sola lectura del RTC por iteracion del loop.
  // Todas las secciones (A, C, E) reutilizan este valor.
  TiempoRTC ahora = ds1302_getDateTime();

  // ----------------------------------------------------------
  //  A. RESET DEL MARCADOR AL CAMBIAR DE MINUTO
  // ----------------------------------------------------------
  if (ahora.minuto != ultimoMinuto) {
    ultimoMinuto = ahora.minuto;
    for (uint8_t i = 0; i < 16; i++) disparadoEsteMinuto[i] = false;
  }

  // ----------------------------------------------------------
  //  B. APAGADO POR TIEMPO
  //     Si la bomba activa cumplio su tiempo, apagarla.
  //     Si hay secuencia de recuperacion activa, avanzar
  //     al siguiente paso. Si no, el automatico por hora
  //     se encarga de la siguiente (seccion C).
  // ----------------------------------------------------------
  if (bombaEncendida >= 0) {
    unsigned long duracion = (unsigned long)configBomba[bombaEncendida].duracionMinutos
                             * 60UL * 1000UL;
    if (ahora_ms - inicioEncendido >= duracion) {
      if (secRecIdx >= 0) {
        // Recuperacion activa: encender la siguiente bomba
        avanzarRecuperacion();
      } else {
        // Sin recuperacion: apagar y dejar que el RTC dispare la siguiente
        apagarActual();
      }
    }
  }

  // ----------------------------------------------------------
  //  C. DETECCION DE HORA DE DISPARO AUTOMATICO
  //     Cada bomba tiene su hora exacta en configBomba.
  //     Si coincide y aun no se disparo este minuto:
  //       - Si no hay bomba activa → encender.
  //       - Si hay bomba activa (ej: manual prolongada) → ignorar.
  // ----------------------------------------------------------
  for (uint8_t i = 0; i < 16; i++) {
    if (!disparadoEsteMinuto[i] &&
        ahora.hora   == configBomba[i].horaActivacion &&
        ahora.minuto == configBomba[i].minutoActivacion) {

      disparadoEsteMinuto[i] = true;

      if (bombaEncendida < 0) {
        encender(i, false);
      } else {
        Serial.print(F(">> Bomba ")); Serial.print(i + 1);
        Serial.println(F(" disparo ignorado (otra bomba activa)"));
      }
    }
  }

  // ----------------------------------------------------------
  //  D. BOTONERA MATRIZ 4x4
  //
  //  Boton 16 (indice 15) — comportamiento especial:
  //    · Sin secuencia activa → inicia recuperacion bombas 1-15
  //    · Con secuencia activa → cancela la secuencia
  //
  //  Botones 1-15 (indices 0-14):
  //    · Si hay recuperacion activa → la cancela (cualquier boton)
  //    · Sin recuperacion → toggle manual normal
  // ----------------------------------------------------------
  for (uint8_t r = 0; r < 4; r++) {
    digitalWrite(MATRIZ_FILAS[r], LOW);
    delayMicroseconds(50);

    for (uint8_t c = 0; c < 4; c++) {
      uint8_t idx = r * 4 + c;

      if (digitalRead(MATRIZ_COLUMNAS[c]) == LOW) {
        if (ahora_ms - ultimoRebote[idx] > DEBOUNCE_MS) {
          ultimoRebote[idx] = ahora_ms;

          if (idx == 15) {
            // --- BOTON 16: arranque / reinicio / cancelacion ---
            if (secRecIdx >= 0) {
              // Secuencia en curso → cancelar
              cancelarRecuperacion();
            } else {
              // Sin secuencia → iniciar (o reiniciar desde cero)
              iniciarRecuperacion();
            }

          } else {
            // --- BOTONES 1-15: modo manual normal ---
            // Si hay recuperacion activa, encender manualmente
            // la pausa — la secuencia se cancela porque el
            // usuario tomo el control explicitamente.
            if (secRecIdx >= 0) {
              cancelarRecuperacion();  // apaga bomba actual de la secuencia
            }
            if (bombaEncendida == (int8_t)idx) {
              // Misma bomba activa → apagar
              apagarActual();
            } else {
              // Otra o ninguna → encender en modo manual
              encender(idx, true);
            }
          }
        }
      }
    }

    digitalWrite(MATRIZ_FILAS[r], HIGH);
  }

  // ----------------------------------------------------------
  //  E. LOG CADA 10 SEGUNDOS  +  LCD CADA SEGUNDO
  // ----------------------------------------------------------
  static unsigned long ultimoPrint = 0;
  static unsigned long ultimoLCD   = 0;

  // -- Actualizar LCD cada 1 segundo --
  if (ahora_ms - ultimoLCD >= 1000UL) {
    ultimoLCD = ahora_ms;

    // Reutiliza la lectura RTC del inicio del loop (no releer)

    // Linea 0: "DD/MM  HH:MM:SS" (16 chars exactos)
    lcd.setCursor(0, 0);
    if (ahora.dia    < 10) lcd.print(F("0")); lcd.print(ahora.dia);
    lcd.print(F("/"));
    if (ahora.mes    < 10) lcd.print(F("0")); lcd.print(ahora.mes);
    lcd.print(F("  "));
    if (ahora.hora   < 10) lcd.print(F("0")); lcd.print(ahora.hora);
    lcd.print(F(":"));
    if (ahora.minuto < 10) lcd.print(F("0")); lcd.print(ahora.minuto);
    lcd.print(F(":"));
    if (ahora.segundo< 10) lcd.print(F("0")); lcd.print(ahora.segundo);
    lcd.print(F(" "));

    // Linea 1: estado actual
    lcd.setCursor(0, 1);
    if (bombaEncendida >= 0) {
      unsigned long transcurrido = (ahora_ms - inicioEncendido) / 1000UL;
      unsigned long total    = (unsigned long)configBomba[bombaEncendida].duracionMinutos * 60UL;
      unsigned long restante = (total > transcurrido) ? (total - transcurrido) : 0;
      lcd.print(secRecIdx >= 0 ? F("REC ") : (esManual ? F("MAN ") : F("AUT ")));
      lcd.print(F("B"));
      lcd.print(bombaEncendida + 1);
      lcd.print(F(" "));
      lcd.print(restante / 60);
      lcd.print(F("m"));
      if ((restante % 60) < 10) lcd.print(F("0"));
      lcd.print(restante % 60);
      lcd.print(F("s  "));
    } else {
      lcd.print(F("todas apagadas  "));
    }
  }

  // -- Log serial cada 10 segundos --
  if (ahora_ms - ultimoPrint >= 10000UL) {
    ultimoPrint = ahora_ms;

    // Reutiliza la lectura RTC del inicio del loop (no releer)
    if (!ds1302_esValido(ahora)) {
      Serial.println(F("[!] RTC sin respuesta — verifica cableado CLK=A1 DAT=A2 RST=A3"));
    } else {
      Serial.print(F("Hora: "));
      if (ahora.hora   < 10) Serial.print(F("0")); Serial.print(ahora.hora);
      Serial.print(F(":"));
      if (ahora.minuto < 10) Serial.print(F("0")); Serial.print(ahora.minuto);
      Serial.print(F(":"));
      if (ahora.segundo < 10) Serial.print(F("0")); Serial.print(ahora.segundo);

      if (bombaEncendida >= 0) {
        unsigned long transcurrido = (ahora_ms - inicioEncendido) / 1000UL;
        unsigned long total = (unsigned long)configBomba[bombaEncendida].duracionMinutos * 60UL;
        Serial.print(F("  | Bomba ")); Serial.print(bombaEncendida + 1);
        Serial.print(esManual ? F(" [MAN] ") : F(" [AUTO] "));
        Serial.print(transcurrido / 60); Serial.print(F("m"));
        Serial.print(transcurrido % 60); Serial.print(F("s / "));
        Serial.print(total / 60);        Serial.print(F("m"));
        Serial.print(total % 60);        Serial.print(F("s"));
      } else {
        Serial.print(F("  | todas apagadas"));
      }
      Serial.println();
    }
  }

  delay(50);
}

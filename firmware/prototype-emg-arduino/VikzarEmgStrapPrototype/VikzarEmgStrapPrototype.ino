/*
 * VIKZAR EMG Strap — Prototype Firmware, migrated onto the production BLE identity
 * ==================================================================================
 * Hardware : ESP32-C3 + 2x BioAmp Candy
 * Pins     : GPIO3 (Quads), GPIO4 (Hamstrings) -> ADC1 ONLY
 * Rate     : 500 Hz
 * Packet   : 20 bytes (5 samples x 4 bytes) -- raw ADC batches, NOT yet VDPP-framed.
 *
 * BLE identity migrated to match app/etl/receiver/vikzar_ble_uuids.py (the
 * Python production receiver's source of truth) so the existing, unmodified
 * discover_emg_band_address() / VikzarWearableTransport can discover, connect
 * to, and subscribe to this device:
 *   - Advertised name: unchanged ("VIKZAR_EMG_STRAP_1") -- matches
 *     EMG_BAND_PROTOTYPE_ADVERTISED_NAMES, the documented, temporary
 *     compatibility entry for this exact prototype.
 *   - Service UUID: VSDS (7b9e0001-...), not an invented placeholder.
 *   - Characteristic UUID: VSDS Stream (7b9e0002-...), the exact
 *     characteristic VikzarWearableTransport subscribes to.
 *
 * 31-byte legacy advertising limit, solved correctly: the primary
 * advertisement packet carries Flags + the 128-bit Service UUID
 * (3 + 18 = 21 bytes, fits in 31); the scan response packet -- a second,
 * independent 31-byte payload every active scanner (Bleak on macOS/
 * Windows/Linux included) requests and merges automatically -- carries
 * the full device name. Nothing is dropped from either packet; the two
 * pieces of information simply live in the two packets the BLE spec
 * provides for exactly this situation.
 *
 * Still NOT done here, deliberately: the 20-byte payload is still raw
 * ADC sample pairs, not a real VDPP SENSOR_DATA packet (22-byte header +
 * CRC + payload). PacketValidator/VDPPv1Decoder will discover, connect,
 * and receive notifications from this firmware, but will reject every
 * packet's CRC/framing until the production packet encoder is
 * integrated -- a separate, later step, not attempted here.
 *
 * VDTS Heartbeat characteristic added: VikzarWearableTransport.connect()
 * (app/etl/receiver/vikzar_wearable_transport.py) unconditionally
 * subscribes to BOTH the VSDS Stream characteristic AND the VDTS
 * Heartbeat characteristic (7b9e0011-...) on every connection -- this
 * matches the real ESP-IDF firmware's own GATT registration
 * (firmware/vikzar-pod-firmware/components/vikzar_ble/src/
 * vikzar_ble_gatt_svc.c), which this prototype never implemented. Added
 * here as the minimum needed for that subscribe call to succeed: the
 * VDTS service (7b9e0010-...) and the Heartbeat characteristic itself
 * (READ | NOTIFY, matching the real firmware's exact flags), with a
 * placeholder initial value. VDTS's other, real characteristic (Device
 * Metadata, 7b9e0012-...) is NOT added -- VikzarWearableTransport never
 * reads or subscribes to it, so it is not required for this fix and
 * adding it would be scope beyond "minimum". Also NOT added: any logic
 * to actually send periodic heartbeat notifications from loop() -- the
 * Python side's start_notify() call only needs the characteristic to
 * exist to succeed; it does not need to ever fire yet, the same
 * "identity/plumbing now, real data later" boundary already drawn for
 * the EMG stream's own VDPP-framing gap above.
 */

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>

// --- Configuration ---
#define DEVICE_NAME         "VIKZAR_EMG_STRAP_1"
#define SERVICE_UUID        "7b9e0001-6f34-4b2b-a1a8-8f0e4d2c0000"  // VSDS
#define CHARACTERISTIC_UUID "7b9e0002-6f34-4b2b-a1a8-8f0e4d2c0000"  // VSDS Stream (NOTIFY)
#define VDTS_SERVICE_UUID    "7b9e0010-6f34-4b2b-a1a8-8f0e4d2c0000"  // VDTS
#define HEARTBEAT_CHAR_UUID  "7b9e0011-6f34-4b2b-a1a8-8f0e4d2c0000"  // VDTS Heartbeat (READ, NOTIFY)

// Sensor Pins (ADC1 ONLY! ADC2 breaks when BLE radio is transmitting)
#define PIN_QUADS           3
#define PIN_HAMS            4

// Timing & Packing
#define SAMPLE_RATE_HZ      500
#define SAMPLE_INTERVAL_US  (1000000UL / SAMPLE_RATE_HZ)
#define SAMPLES_PER_PACKET  5
#define PACKET_SIZE         (SAMPLES_PER_PACKET * 4) // 20 bytes

// --- Globals ---
BLECharacteristic *pCharacteristic;
BLECharacteristic *pHeartbeatCharacteristic;  // VDTS Heartbeat -- see file header
uint8_t packet[PACKET_SIZE];
int sampleIndex = 0;
unsigned long lastSampleTime = 0;
bool deviceConnected = false;

// --- BLE Callbacks ---
class ServerCallbacks : public BLEServerCallbacks {
    void onConnect(BLEServer *pServer) override {
        deviceConnected = true;
        Serial.println("[BLE] Client connected!");
    }
    void onDisconnect(BLEServer *pServer) override {
        deviceConnected = false;
        Serial.println("[BLE] Client disconnected. Re-advertising...");
        BLEDevice::startAdvertising();
    }
};

// ==============================================================
//                           SETUP
// ==============================================================
void setup() {
    Serial.begin(115200);
    delay(1000); // Give USB CDC time to initialize on boot

    Serial.println("\n=====================================");
    Serial.println("   VIKZAR EMG STRAP (Cross-Platform) ");
    Serial.println("=====================================");

    // --- ADC Setup ---
    // 12-bit resolution (0-4095), 11dB attenuation allows full 3.3V range
    analogReadResolution(12);
    analogSetAttenuation(ADC_11db);

    // Flush out the first few noisy ADC reads
    for (int i = 0; i < 100; i++) {
        analogRead(PIN_QUADS);
        analogRead(PIN_HAMS);
        delay(1);
    }

    // Initialize packet array to zero
    memset(packet, 0, PACKET_SIZE);

    // --- BLE Setup ---
    BLEDevice::init(DEVICE_NAME);
    BLEServer *pServer = BLEDevice::createServer();
    pServer->setCallbacks(new ServerCallbacks());

    BLEService *pService = pServer->createService(SERVICE_UUID);

    pCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );

    // Set initial value so the client doesn't crash if it reads before subscribing
    pCharacteristic->setValue(packet, PACKET_SIZE);
    pService->start();

    // --- VDTS (minimum required: Heartbeat only, see file header) ---
    BLEService *pTelemetryService = pServer->createService(VDTS_SERVICE_UUID);

    pHeartbeatCharacteristic = pTelemetryService->createCharacteristic(
        HEARTBEAT_CHAR_UUID,
        BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY
    );

    // Placeholder value -- no real telemetry is sent yet, see file header.
    uint8_t heartbeatPlaceholder = 0;
    pHeartbeatCharacteristic->setValue(&heartbeatPlaceholder, sizeof(heartbeatPlaceholder));
    pTelemetryService->start();
    // -------------------------------------------

    // --- Production-identity advertising: UUID in the primary packet, ---
    // --- full name in the scan response -- see file header for why.   ---
    BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();

    pAdvertising->addServiceUUID(SERVICE_UUID);
    pAdvertising->setScanResponse(true);
    pAdvertising->setMinPreferred(0x06);
    pAdvertising->setMinPreferred(0x12);
    BLEDevice::startAdvertising();
    // -------------------------------------------

    Serial.println("[SETUP] Quads -> GPIO3 | Hams -> GPIO4");
    Serial.println("[SETUP] Broadcasting to Mac/Windows/Phone...\n");
}

// ==============================================================
//                           MAIN LOOP
// ==============================================================
void loop() {
    unsigned long now = micros();

    // Strict 500Hz non-blocking sampling
    if (now - lastSampleTime >= SAMPLE_INTERVAL_US) {
        lastSampleTime = now;

        // Read the analog sensors
        uint16_t quads = analogRead(PIN_QUADS);
        uint16_t hams  = analogRead(PIN_HAMS);

        // Pack into 20-byte array: [Q_Low, Q_High, H_Low, H_High]
        int idx = sampleIndex * 4;
        packet[idx]     = quads & 0xFF;        // Quads Low byte
        packet[idx + 1] = (quads >> 8) & 0xFF; // Quads High byte
        packet[idx + 2] = hams & 0xFF;         // Hams Low byte
        packet[idx + 3] = (hams >> 8) & 0xFF;  // Hams High byte

        sampleIndex++;

        // When we have 5 samples (20 bytes total), send via BLE
        if (sampleIndex >= SAMPLES_PER_PACKET) {
            if (deviceConnected) {
                pCharacteristic->setValue(packet, PACKET_SIZE);
                pCharacteristic->notify();
            }
            sampleIndex = 0; // Reset for next packet
        }
    }
}

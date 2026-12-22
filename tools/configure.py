"""Generate a private shared SoftAP configuration for a fresh checkout."""
from pathlib import Path
import secrets

ROOT = Path(__file__).resolve().parents[1]
BOARDS = ("A_Lamp_Keys", "B_Sensor_Keys", "C_Gateway")


def main():
    files = [ROOT / "firmware" / b / "main" / "lighting_config.h" for b in BOARDS]
    present = [f for f in files if f.exists()]
    if present:
        if len(present) == len(files) and len({f.read_bytes() for f in present}) == 1:
            print("All three configuration files already match. No changes.")
            return
        raise SystemExit("Partial or conflicting settings. Back up and reconcile all three headers first.")
    config = f'''#pragma once
#define LIGHTING_SSID "ESP32-Light-{secrets.token_hex(3)}"
#define LIGHTING_PSK "{secrets.token_hex(16)}"
#define LIGHTING_IP "192.168.4.1"
#define LIGHTING_MASK "255.255.255.0"
#define LIGHTING_CHANNEL 6
#define LIGHTING_MAX_CLIENTS 2
'''
    for f in files:
        with f.open("x", encoding="ascii", newline="\n") as stream:
            stream.write(config)
    print("Created three matching local headers. Build and flash all three boards.")


if __name__ == "__main__":
    main()

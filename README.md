# Voltnite MT1

Minimal ESP-IDF firmware foundation for the ESP32-S3 (also uses standard ESP32 Wi-Fi APIs).
Target ESP-IDF v5.5.x. Coding reference: [Espressif Wi-Fi NVS configuration example](https://github.com/espressif/esp-idf/blob/master/examples/wifi/wifi_nvs_config/main/wifi_nvs_config_main.c).
No Arduino, MQTT, MDB, display, payments or cloud dependencies in this milestone.

## Build and flash

Activate your ESP-IDF environment, then:

```sh
idf.py set-target esp32s3
idf.py build
idf.py -p YOUR_SERIAL_PORT flash monitor
```

For a classic ESP32 use `idf.py set-target esp32`. Console baud: 115200.

## Provisioning flow

1. At boot, load a versioned configuration record from NVS (namespace `mt1`, key `device_cfg`).
2. If SSID/password/token are missing or invalid, start an isolated WPA2 setup AP named `Voltnite-MT1-XXXXXX`. The temporary random AP password is shown on the serial console.
3. Join this AP with a phone/laptop and manually open **http://192.168.4.1/**. There is no DNS-based automatic captive portal in this milestone.
4. Enter Wi-Fi SSID, Wi-Fi password and machine token. The SSID and token are required; an empty password explicitly selects an open network. WPA2/WPA3 personal networks with a compatible password are intended; no enterprise or 64-character raw PSK support.
5. After validation and NVS commit, the HTTP server and hotspot shut down. STA mode connects using the saved record.
6. The firmware logs `DEVICE READY` after the station receives an IPv4 address. This does not imply internet reachability or token verification.
7. Reboots reuse the saved record. Disconnects trigger bounded retries (five attempts, 1/2/4/8-second backoff). After exhaustion, setup opens again; stored data is not automatically erased.

## Structure

- `main/main.c`: application flow and readiness.
- `main/nvs_manager.c/.h`: credential validation and persistent storage.
- `main/wifi_manager.c/.h`: AP/STA, event groups, retries.
- `main/portal_manager.c/.h`: local web form, bounded POST and URL decoding.
- `main/app_types.h`: shared configuration type.

## Security and limitations

The AP is WPA2-protected with a per-boot random setup password; the temporary AP password is printed on the physical serial console. Router password and machine token are not logged by application code, not compiled into firmware, and never placed in the URL. The portal is HTTP on the isolated AP, not HTTPS. A CSRF nonce and one-client limit reduce accidental setup access. The recovery AP remains available until provisioned. Restrict physical serial access. NVS encryption and flash encryption are not enabled in this prototype; provision them before production. No backend token validation is implemented. The firmware does not erase NVS automatically if initialization fails; diagnose storage errors rather than silently discarding data.

## Verification checklist (hardware pending)

- Fresh flash/erased NVS: protected AP is visible; form available at 192.168.4.1.
- Submit missing token or invalid password: rejected, AP remains available.
- Submit SSID/password with spaces, plus and ampersand: correctly decoded.
- Submit valid credentials: NVS committed, AP disappears, IP acquired, DEVICE READY logged.
- Reboot: no setup AP with valid saved credentials.
- Wrong Wi-Fi password or unavailable router: five bounded retries, then AP returns.
- Disconnect and restore router: not-ready then ready upon reconnect.
- Verify no router password or machine token in serial logs.
- Power-cycle during configuration: verify NVS recovery and no false ready.

Build and physical-device tests must be performed on the target before release.

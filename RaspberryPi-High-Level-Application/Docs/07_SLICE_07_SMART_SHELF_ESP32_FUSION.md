# 07 — Slice 07: ESP32 Smart Shelf (`MQTT`) & Triple Anti-Theft Cross-Verification

> **Slice Goal:** Connect **Tier 3 (`SARE-SHELF-CONTROL` ESP32 load-cell nodes)** over local Wi-Fi/MQTT to `Brain 1` (`Raspberry Pi 5`), and implement the **Triple Anti-Theft Fusion Engine** correlating **Store Shelf (`ESP32 -Δw`) ↔ Cart Shelves (`STM32 SH=1|2 +Δw`) ↔ Dual Cameras (`RPi 5`)**.  
> **Depends On:** [Slice 03](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) (STM32 `$EVT,WEIGHT_DELTA`), [Slice 04](04_SLICE_04_DUAL_CSI_CAMERAS_AND_VISION.md) (Vision), [Slice 06](06_SLICE_06_LOCALHOST_WEB_UI_AND_BACKEND.md) (Alerts UI) & `SARE-SHELF-CONTROL` (`ESP32` MQTT publishing).  
> **Produces:** Configured Mosquitto MQTT broker, ESP32↔RPi topic contract, Fusion Rules engine, Geofence push, and cross-tier verify suite.

---

## 1. Cross-Tier Synchronization Architecture (`Tier 1 ↔ Tier 2 ↔ Tier 3`)

Reference: [00_PROJECT_OVERVIEW_AND_PROGRESS.md §2](../../SARE-CART-CONTROL/Docs/00_PROJECT_OVERVIEW_AND_PROGRESS.md#2-store-smart-shelves-esp32--dual-shelf-cart-cross-verification-planned-feature) and [SARE-SHELF-CONTROL/main/main.c](../../SARE-SHELF-CONTROL/main/main.c).

### 1.1 MQTT Transport & Topic Contract (Proposed Standard)
* **Broker:** Local `mosquitto` running on RPi 5 (lab/single-cart mode) or central store broker (`port 1883`, QoS `1` for weight events).
* **ESP32 Store Shelf → Backend Topics:**
  * `sare/shelves/<shelf_id>/delta` — JSON payload: `shelf_id`, `sku_zone`, `delta_mg` (`-Δw` pickup / `+Δw` return), `current_mg`, `overload` (`bool`), `timestamp_ms`.
  * `sare/shelves/<shelf_id>/status` — LWT (`online`/`offline`), firmware version, tare state.
* **Backend / Alerts Topics:**
  * `sare/alerts/shrinkage` — Fired when a store shelf loses `-Δw` that never arrives in any active cart within the correlation window.
  * `sare/cart/<cart_id>/telemetry` — Optional store dashboard mirror.

---

## 2. Triple Cross-Verification Matrix (Fusion Engine Rules)

The Fusion Engine runs on `Brain 1` using a sliding correlation window (`T_window`, e.g., `8–12 s` tunable in config) and weight tolerance (`±Δtol`, e.g., `max(5000 mg, 5%)`):

| Store Shelf (`ESP32`) | Cart Shelf (`STM32 SH=1\|2`) | Cart Camera (`RPi 5`) | Fusion Interpretation & Action |
|---|---|---|---|
| **`-Δw` (Item Picked)** | **`+Δw` matching `SH=1\|2`** | Matches SKU & Weight | **Verified Add:** `CMD:ITEM_OK` + add to UI basket + close shelf pending event |
| **`+Δw` (Item Returned)** | **`-Δw` matching `SH=1\|2`** | Item removed | **Verified Return:** `CMD:ITEM_REMOVED` + remove from UI basket |
| **`-Δw` (Item Picked)** | **`0` (Expired `T_window`)** | Missing / Occluded | **Concealment / Pocketed Alert:** Log shrinkage incident + publish `sare/alerts/shrinkage` (customer may still be holding item before dropping into cart — alert fires only after timeout or checkout attempt!) |
| **`0` / No Store Match** | **`+Δw` on `SH=1\|2`** | Uncertain / Occluded | **Unscanned / Foreign Item Alert:** Send `CMD:CAM_RETRY` (Orange double flash) + prompt re-show or staff verification |
| **Overload (`> 50 kg`)** | — | — | Display maintenance warning on store dashboard |

### Geofence Push Synchronization (`CMD:GEOFENCE`)
* On STM32 connect (`$EVT,BOOT`), RPi 5 pushes store perimeter config from `/opt/sare/config/store.yaml`:
  * Production store coordinates: `CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>`
  * Indoor store mode (`radius_m=0`): any `>= 3 s` outdoor GPS fix triggers STM32 local `OUTDOOR_THEFT` alarm automatically even if RPi crashes!

---

## 3. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_07_install.sh` | Configures `mosquitto` listener & auth/ACL, opens port `1883` on LAN/Wi-Fi only, writes `/opt/sare/config/mqtt.yaml` & `/opt/sare/config/store.yaml` (fusion timeouts + geofence coordinates) |
| `scripts/slice_07_verify.sh` | Verifies Mosquitto broker pub/sub, simulates/receives ESP32 shelf `-Δw`/`+Δw` payloads, tests all 4 fusion matrix outcomes + `CMD:GEOFENCE` ack |
| `system/mosquitto/sare.conf` | Dedicated Mosquitto drop-in config |
| `src/fusion/` *(planned module)* | MQTT subscriber, sliding-window correlator, geofence sync, shrinkage alert publisher |

---

## 4. Install Script Plan (`slice_07_install.sh`)

### Execution Steps (Idempotent Order)
1. **Configure Mosquitto MQTT Broker:**
   * Install drop-in config `/etc/mosquitto/conf.d/sare.conf` enabling LAN listener (`1883`) for `ESP32` nodes, configuring clean logging & connection limits (local auth/credentials option for store deployment).
   * Enable and start `mosquitto.service`.
2. **Provision Fusion & Store Geofence Config:**
   * Create `/opt/sare/config/mqtt.yaml` (broker host/port, topic prefixes, QoS, client ID).
   * Create `/opt/sare/config/store.yaml` (`correlation_window_sec`, `weight_tolerance_mg`, `geofence_lat_e6`, `geofence_lon_e6`, `geofence_radius_m`).
3. **Update Backend Service Dependency:**
   * Add `After=mosquitto.service` and `Wants=mosquitto.service` to `sare-backend.service`.

---

## 5. Verify Script Plan (`slice_07_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V7.01** | Mosquitto Service & Port | `systemctl is-active mosquitto` + `mosquitto_pub`/`mosquitto_sub` loopback | Publishes and receives test payload in `< 50 ms` |
| **V7.02** | ESP32 Connectivity Check | *(When ESP32 node powered)* Listen on `sare/shelves/+/status` or ping node | `ESP32` connects over Wi-Fi and publishes shelf weight/status |
| **V7.03** | Happy-Path Fusion Match | Publish shelf `-330000 mg` + inject/trigger cart `SH=1 +330000 mg` + vision match | Fusion emits verified add (`CMD:ITEM_OK`) and closes pending shelf event |
| **V7.04** | Return-to-Shelf Match | Publish shelf `+330000 mg` + cart `SH=1 -330000 mg` | Fusion emits verified removal (`CMD:ITEM_REMOVED`) |
| **V7.05** | Concealment Shrinkage Test | Publish shelf `-330000 mg` with **no** cart delta for `T_window + 1 s` | Shrinkage alert emitted on `sare/alerts/shrinkage` and recorded in `audit_events` |
| **V7.06** | Unscanned Cart Item Test | Trigger cart `+330000 mg` with zero shelf event & uncertain camera | Emits `CMD:CAM_RETRY` and logs audit warning |
| **V7.07** | Geofence Sync Check | Trigger STM32 bridge connect sequence | Sends `CMD:GEOFENCE=...` and receives `$ACK,GEOFENCE,OK` |

---

## 6. Definition of Done (Slice 07 Gate)

* [ ] Mosquitto broker accepts connections from `ESP32` nodes cleanly (`V7.01`–`V7.02`).
* [ ] All 4 Fusion Engine scenarios + Geofence sync pass automated verification (`V7.03`–`V7.07`).
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md).

# 05 — Slice 05: USB Barcode Scanner, POS Visa & Local Product Database

> **Slice Goal:** Provision deterministic input handling for the **USB Barcode Scanner** (without relying on browser UI focus), define the **POS Visa Reader** pre-auth & checkout adapter (`CMD:POS_OK` / `CMD:PAID`), and initialize the local **SQLite Product Catalog** (prices, calories, nutrition, expected weights).  
> **Depends On:** [Slice 01](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) (`evdev`, `sqlite3`, `pyserial`) & [Slice 03](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) (`$EVT,NFC` & `CMD:POS_OK`/`PAID` flow).  
> **Produces:** Persistent barcode `udev` rule, exclusive `evdev` reader service, SQLite schema + seed data, POS adapter contract, and verify suite.

---

## 1. Subsystem Design Breakdown

### 1.1 USB Barcode Scanner (Focus-Independent `evdev` Grab)
Most USB barcode scanners emulate a USB HID keyboard (`Keyboard Wedge`), typing digits followed by `Enter`. On a Kiosk touchscreen, relying on Chromium having focus on a hidden `<input>` is fragile (tapping anywhere on the screen breaks scanning!).

* **SARE Design:**
  * Pin the scanner by USB VID/PID in `/etc/udev/rules.d/99-sare-barcode.rules` → `/dev/input/sare_barcode` (`GROUP="input", MODE="0660"`).
  * In Python (`evdev`), open `/dev/input/sare_barcode` with **exclusive grab (`device.grab()` / `EVIOCGRAB`)**!
  * **Benefit:** Chromium/Wayland never sees raw scanner keystrokes, scans work in **any** UI screen at any time, and scanned barcodes go straight to the backend to query product **Price, Calories, Ingredients, and Expected Weight** for display on the 7" LCD.
  * *(Alternative mode: if the scanner supports USB CDC Serial mode via configuration barcode, support `/dev/sare_barcode_serial` cleanly through the same adapter interface).*

### 1.2 Local Product Catalog & Session Database (`SQLite` with WAL Mode)
* **Location:** `/opt/sare/data/sare_cart.db` (`PRAGMA journal_mode=WAL;` for crash safety and concurrent UI/backend reads).
* **Planned Core Tables:**
  1. `products`: `sku_id`, `barcode` (indexed, unique), `vision_class_id`, `name_en`, `name_ar`, `price_cents`, `calories_kcal`, `protein_g`, `carbs_g`, `fat_g`, `nominal_weight_mg`, `weight_tol_mg`, `shelf_zone` (for Tier 3 ESP32 correlation).
  2. `shopping_sessions`: `session_id`, `nfc_uid`, `pos_auth_ref`, `state`, `started_at`, `paid_at`, `total_cents`.
  3. `cart_items`: `id`, `session_id`, `sku_id`, `shelf` (`1` or `2`), `measured_delta_mg`, `source` (`CAMERA`, `BARCODE`, `FUSION`), `status` (`ADDED`, `REMOVED`).
  4. `audit_events`: timestamped log of `$EVT` mismatches, `STAFF_CALL`, `CAM_RETRY`, and `OUTDOOR_THEFT` alerts.

### 1.3 POS Visa Reader Adapter (Hardware + Bench Mock Mode)
* **Trigger 1 — Session Start (Pre-Auth):**
  * STM32 sends `$EVT,NFC,UID=...,SAK=...,ATQA=...` while in `IDLE_WAIT_NFC` / `WAIT_POS`.
  * RPi 5 verifies customer / requests Visa pre-authorization from the POS device (or prompts customer on 7" UI to tap Visa card on POS reader).
  * On POS approval → RPi 5 sends **`CMD:POS_OK`** to STM32 (`WAIT_POS → SHOPPING`, Yellow Blink + `CART_READY` chime).
  * On POS decline/timeout → RPi 5 stays in `WAIT_POS`, shows retry message on 7" UI, does **not** send `CMD:POS_OK`.
* **Trigger 2 — Auto-Checkout (`CMD:PAID`):**
  * When customer taps "Checkout / Pay" on 7" UI (or passes exit checkout trigger), RPi 5 captures final basket amount via POS adapter.
  * On settlement approval → RPi 5 sends **`CMD:PAID`** (`SHOPPING → PAID_WAIT_3M`, Blue Blink, disables STM32 GPS theft alarm for 3 min).
* **Hardware Abstraction:** Provide two clean drivers behind one POS interface:
  * `pos_serial_ecr` / `pos_tcp_ecr` (for physical POS terminal protocol once wired).
  * `pos_mock` (for deterministic automated bench testing and demo fallback if network/gateway is offline).

---

## 2. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_05_install.sh` | Installs `udev` rule for barcode scanner, initializes SQLite DB schema + seed dataset, creates `/opt/sare/config/pos.yaml` |
| `scripts/slice_05_verify.sh` | Verifies barcode `/dev/input/sare_barcode` exclusive grab, SQLite schema/WAL/seed queries, and POS pre-auth + checkout contract |
| `system/udev/99-sare-barcode.rules` | Persistent `udev` symlink for USB barcode scanner |
| `data/schema.sql` & `data/seed_products.sql` *(planned)* | Catalog schema + realistic supermarket SKU test items with exact `mg` weights & calories |
| `src/barcode/`, `src/pos/`, `src/db/` *(planned modules)* | Isolated peripheral readers & database repository layer |

---

## 3. Install Script Plan (`slice_05_install.sh`)

### Execution Steps (Idempotent Order)
1. **Detect & Bind USB Barcode Scanner:**
   * Inspect `/dev/input/by-id/` and `udevadm info` for the plugged USB barcode scanner (`ID_VENDOR_ID`, `ID_MODEL_ID`), ignoring the 7" LCD USB touch device!
   * Write `/etc/udev/rules.d/99-sare-barcode.rules` creating `/dev/input/sare_barcode` (with fallback `--offline-template` flag if scanner isn't plugged yet) and reload `udevadm`.
2. **Initialize SQLite Database:**
   * Apply `data/schema.sql` idempotently (`CREATE TABLE IF NOT EXISTS ...`) to `/opt/sare/data/sare_cart.db`.
   * Enable `WAL` mode and foreign keys; load `data/seed_products.sql` (upserting sample SKUs only if missing or `--reseed` passed).
3. **Provision POS Configuration:**
   * Create `/opt/sare/config/pos.yaml` specifying adapter mode (`hardware` vs `mock`), serial/TCP endpoint, currency (`EGP`), and pre-auth timeout (`30 s`).
   * If POS uses USB-Serial, add optional `udev` rule `/etc/udev/rules.d/99-sare-pos.rules` → `/dev/sare_pos` so it never collides with `/dev/sare_stm32`.

---

## 4. Verify Script Plan (`slice_05_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V5.01** | Barcode `udev` & Non-Collision | Check `/dev/input/sare_barcode` vs touch device | Symlink exists, readable by `sare` (`input` group), distinct from 7" touch input |
| **V5.02** | Exclusive `evdev` Capture Test | *(Interactive/Injected `uinput`)* Grab `/dev/input/sare_barcode` and scan a test product barcode | Complete barcode string captured cleanly; zero characters leaked into terminal/Kiosk UI |
| **V5.03** | SQLite Schema & WAL Integrity | Run `sqlite3 /opt/sare/data/sare_cart.db "PRAGMA integrity_check; PRAGMA journal_mode;"` | Returns `ok` and `wal`; sample SKUs return valid price, calories, and `nominal_weight_mg` |
| **V5.04** | Barcode → DB Lookup Latency | Query scanned barcode against `products` table | Lookup resolves in `< 10 ms` with nutrition & weight specs |
| **V5.05** | POS Adapter Contract Test | Run mock/hardware POS pre-auth (`UID` → approve/decline) and capture cycle | Emits structured pass/fail result mapped cleanly to `CMD:POS_OK` / `CMD:PAID` decisions |

---

## 5. Definition of Done (Slice 05 Gate)

* [ ] Barcode scans work reliably regardless of UI state/focus and never type into Chromium (`V5.01`–`V5.02`).
* [ ] SQLite catalog DB operates in WAL mode with verified test products (`V5.03`–`V5.04`).
* [ ] POS adapter contract verified in mock mode (and hardware mode once POS unit is connected) (`V5.05`).
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md).

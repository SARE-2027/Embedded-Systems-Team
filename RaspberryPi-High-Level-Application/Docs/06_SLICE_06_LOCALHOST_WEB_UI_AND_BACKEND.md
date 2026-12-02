# 06 — Slice 06: Localhost Web Backend & 7-inch Touch Website UI

> **Slice Goal:** Build and integrate the **localhost Web Server (REST API + WebSocket)** and the **7-inch Touch Website UI**, binding together live STM32 telemetry/events, dual-camera item confirmations, barcode product lookups, and POS payment prompts on a 100% offline-capable local web stack.  
> **Depends On:** [Slice 02](02_SLICE_02_KIOSK_SHELL_AND_GOLDEN_IMAGE.md) (Kiosk browser), [Slice 03](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) (STM32 bridge), [Slice 04](04_SLICE_04_DUAL_CSI_CAMERAS_AND_VISION.md) (Vision), & [Slice 05](05_SLICE_05_BARCODE_POS_AND_DATABASE.md) (Barcode/POS/DB).  
> **Produces:** Localhost web service (`systemd`), offline Touch UI website, REST + WebSocket schema, and automated UI/API verify suite.

---

## 1. Localhost Web Stack Architecture

```mermaid
flowchart LR
    K["Chromium Kiosk (7-inch Touch LCD)\nhttp://localhost"] <-->|"HTTP + WebSocket (/ws/cart)"| NGX["nginx / Local ASGI Server (:80 / :8000)"]
    NGX <--> APP["SARE Brain 1 Core Service (FastAPI / Python)"]
    APP <--> STM["STM32 Bridge (/dev/sare_stm32)"]
    APP <--> VIS["Dual Camera Vision (CSI0/CSI1)"]
    APP <--> BAR["Barcode Reader (evdev)"]
    APP <--> POS["POS Visa Adapter"]
    APP <--> DB["SQLite Catalog & Session DB"]
```

### 1.1 Key Localhost, Touch & Kiosk Lockdown Rules
1. **Zero External Internet Dependency:** All CSS, icons, fonts, and JS bundles are served from local disk (`web/static/`) so the cart UI renders instantaneously even in an isolated store basement or lab.
2. **Real-Time WebSocket State Sync (`/ws/cart`):**
   * Pushes every `$EVT` (NFC scan, weight delta on `SH=1`/`SH=2`, staff call, battery low, outdoor theft) and periodic `$TLM` summary (`ST`, `W1_MG`, `W2_MG`, `W_MG`, `BAT_PCT`, `NFC_OK`, `HX1_OK`, `HX2_OK`) to the website in `< 100 ms`.
3. **7-Inch Touch Ergonomics & Cursor/OS Isolation:**
   * Designed specifically for `800×480` or `1024×600` touchscreens: large tap targets (`>= 48×48 px`), high-contrast status banner matching the physical RGB LED strip color, zero hover-only controls, no scrollbars on main screens.
   * Global CSS `cursor: none !important; user-select: none;` + disabled `contextmenu` / `dragstart` / text selection so the touch web app feels 100% like a native embedded appliance with zero visible mouse cursor or browser behavior.
4. **Screen-to-STM32-State Mapping:**

| STM32 `ST` / Alert | Website UI Screen / Overlay | Interactive Controls Available |
|---|---|---|
| `IDLE_WAIT_NFC` | **Welcome Screen:** "Tap Loyalty / Store NFC Card" | Diagnostics/Staff badge |
| `WAIT_POS` | **POS Authorization Screen:** "Tap Visa Card on POS Reader to Unlock Cart" | Cancel / Retry POS |
| `SHOPPING` | **Live Cart Screen:** Itemized list, subtotal, total weight (`W1` + `W2`), scan barcode hint | "Checkout & Pay", "Call Staff", Item Info |
| `ITEM_OK` (`3.5 s`) | **Green Toast Banner:** "+ Added `<Product Name>` (`price`, `calories`)" | Auto-dismisses with STM32 timer |
| `CAM_RETRY` (`3.5 s`) | **Orange Warning Modal:** "Camera Unsure — Please Re-show Item Clearly" | Rescan Barcode fallback |
| *(Barcode Scan)* | **Product Info Drawer:** Price, Calories (`kcal`), Nutrition facts, Shelf compatibility | Auto-closes or Add/Dismiss |
| `PAID_WAIT_3M` | **Receipt & Exit Screen:** QR/Summary, "Paid — Please Dock Cart Within 3 Min" | "Print/Done" |
| `THEFT=1` | **Full-Screen Red Security Lockout:** "Unauthorized Exit Detected — Staff Alerted" | Locked until `CMD:THEFT_OFF`/`RESET` |
| `BAT_LOW=1` | **Top Red Battery Pill:** Warning badge without blocking active cart list | — |

---

## 2. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_06_install.sh` | Deploys backend + static web bundle, configures `nginx` reverse proxy on `http://localhost:80` → FastAPI `:8000` (or direct `:8000`), registers `sare-backend.service`, updates `sare-kiosk.service` ordering (`After=sare-backend.service`) |
| `scripts/slice_06_verify.sh` | Verifies HTTP `200` on `http://localhost`, REST `/api/health` & `/api/products`, WebSocket live stream receipt, UI state transition test against STM32, and offline asset check |
| `system/systemd/sare-backend.service` | Managed Python backend + orchestrator service |
| `system/nginx/sare-localhost.conf` *(optional if using nginx)* | Reverse proxy for static assets + WebSocket `/ws/` upgrade |
| `src/api/` & `web/` *(planned modules)* | FastAPI routes, WebSocket hub, responsive 7" touch SPA |

---

## 3. Install Script Plan (`slice_06_install.sh`)

### Execution Steps (Idempotent Order)
1. **Build / Stage Frontend Assets:**
   * Ensure built static files exist in `/opt/sare/web/` (or repo `web/dist/`) with zero CDN links (`http://` / `https://` external font/script URLs forbidden).
2. **Configure Localhost Serving (`nginx` + `uvicorn`):**
   * Configure `nginx` site `sare-localhost` listening on `127.0.0.1:80` (serving `/static` directly and proxying `/api` and `/ws` to `127.0.0.1:8000`) **OR** bind `uvicorn` cleanly if single-process preferred.
   * Remove conflicting default `nginx` welcome site so `http://localhost/` always resolves to SARE Cart UI.
3. **Install & Enable `sare-backend.service`:**
   * Configure `systemd` service running `/opt/sare/venv/bin/uvicorn` as user `sare` (with `Restart=always`, `RestartSec=2`).
   * Update `sare-kiosk.service` dependency (`Wants=sare-backend.service`, `After=sare-backend.service`) + simple wait-for-port-ready pre-start check so Chromium never boots onto a `ERR_CONNECTION_REFUSED` page!
4. **Reload & Restart Services:**
   * `systemctl daemon-reload`, restart `sare-backend` and `sare-kiosk`.

---

## 4. Verify Script Plan (`slice_06_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V6.01** | Backend Service Healthy | `systemctl is-active sare-backend.service` + `curl -sf http://localhost/api/health` | HTTP `200`, reports `stm32_connected`, `db_ok`, `cameras_ok` |
| **V6.02** | Zero External Internet Calls | Inspect `web/` HTML/JS or verify page loads with Wi-Fi temporarily offline / blocked | `curl -sf http://localhost/` returns `200`; zero external CDN URLs |
| **V6.03** | WebSocket Real-Time Push | Connect WS test client to `ws://localhost/ws/cart` for `2 s` | Receives live state snapshot + `500 ms` telemetry updates |
| **V6.04** | Barcode & Catalog API | Request `GET /api/products/<test_barcode>` & trigger mock scan | Returns exact JSON (price, calories, weight) in `< 50 ms` |
| **V6.05** | Kiosk Startup Race Check | Restart `sare-backend` and `sare-kiosk` together | Chromium loads SARE UI cleanly with zero `ERR_CONNECTION_REFUSED` flash |
| **V6.06** | End-to-End UI ↔ STM32 Flow | Run simulated/real NFC → POS → Item Add → Checkout sequence | Website screens follow `IDLE → WAIT_POS → SHOPPING → ITEM_OK → PAID_WAIT_3M` live |

---

## 5. Definition of Done (Slice 06 Gate)

* [ ] `http://localhost` renders the full 7" Touch Cart UI cleanly on boot with zero internet connection (`V6.01`–`V6.02`, `V6.05`).
* [ ] WebSocket updates reflect STM32 state, dual-shelf weights, battery %, and barcode nutrition popups in real time (`V6.03`–`V6.06`).
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md).

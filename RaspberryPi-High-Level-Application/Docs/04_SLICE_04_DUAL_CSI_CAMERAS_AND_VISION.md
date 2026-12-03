# 04 — Slice 04: Dual CSI Cameras (`Shelf 1 & 2`) & AI Vision Pipeline

> **Slice Goal:** Provision both **Raspberry Pi Camera Module 3 (`imx708`)** sensors on `CSI0` and `CSI1`, deterministically map each camera to **Cart Shelf 1 (`PB0/PB1`)** and **Cart Shelf 2 (`PB12/PB13`)**, and integrate a low-latency product recognition pipeline triggered by STM32 weight events (`$EVT,WEIGHT_DELTA`).  
> **Depends On:** [Slice 01](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) (`picamera2`, `libcamera`, inference runtime) & [Slice 03](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) (`$EVT,WEIGHT_DELTA` correlation).  
> **Produces:** Deterministic dual-camera capture service + inference benchmark + camera-to-shelf verification suite.

---

## 1. Hardware & Shelf-Binding Design

From [SARE.png](../../Documents/SID/SARE.png) and [Power Calcs.pdf](../../Documents/Power%20Calcs/Power%20Calcs.pdf):
* **Sensors:** `2x Pi Camera Module 3` (`Sony IMX708`), `450 mA` nominal / `700 mA` max combined.
* **Ports on RPi 5:** Dual 22-pin MIPI CSI/DSI connectors (`CAM/DISP0` and `CAM/DISP1`).
* **Deterministic Shelf Mapping (Crucial!):**
  * Never rely on unstable `0`/`1` ordering alone without verifying the physical OF/I2C bus path (`i2c@0` vs `i2c@1` / `csi0` vs `csi1`).
  * Map explicit hardware device IDs in `/opt/sare/config/cameras.yaml`:
    * `CAM/DISP0` physical port → **`SHELF_1` (`SH=1` on STM32)**
    * `CAM/DISP1` physical port → **`SHELF_2` (`SH=2` on STM32)**

---

## 2. Event-Driven Vision Pipeline (Weight-Triggered, Low-Power)

Running heavy YOLO inference continuously on 2 cameras at 30 FPS wastes CPU, overheats the Pi 5, and drains the power bank. Instead, SARE uses **weight-gated + rolling-buffer vision**:

```mermaid
sequenceDiagram
    participant HX as STM32 HX711 (SH=1 or SH=2)
    participant BR as RPi STM32 Bridge
    participant CAM as Picamera2 Rolling Buffer
    participant AI as Vision Classifier
    participant DB as SQLite Catalog

    Note over CAM: Low-FPS ring buffer / idle standby (prevents cold-start delay)
    HX->>BR: $EVT,WEIGHT_DELTA,SH=1,W_MG=...,DLT_MG=+330000,TOT_MG=...,STB=1
    BR->>CAM: Capture N frames (e.g. 3 frames) from mapped camera (SH=1)
    CAM->>AI: Run product inference (top class + confidence)
    AI->>DB: Lookup expected_weight_mg ± tolerance_mg for predicted SKU
    alt High Confidence & Weight Matches
        BR->>HX: CMD:ITEM_OK (Green blink 3.5s + chime)
    else Low Confidence / Occlusion / Weight Mismatch
        BR->>HX: CMD:CAM_RETRY (Orange double flash 3.5s + warning buzz)
    end
```

### Key Engineering Rules
1. **Trigger Scope:** Only trigger **addition recognition** when `DLT_MG > 0` during active shopping (`SHOPPING` / `ITEM_OK` / `CAM_RETRY`). When `DLT_MG < 0`, correlate removal against existing items on that shelf (`SH=1` or `SH=2`) and verify with camera before sending `CMD:ITEM_REMOVED`.
2. **Focus Mode (`IMX708` Autofocus):** Camera Module 3 supports PDAF autofocus; lock or pre-configure focus distance (`AfMode=Continuous` or calibrated fixed `LensPosition` for exact cart shelf height) so close-range shelf objects aren't blurry!
3. **Model Format & Runtime:** Export trained product model to **NCNN** or **ONNX Runtime** (or **TFLite INT8**) sized (`320x320` or `640x640`) to keep per-event inference well under `300–500 ms` on Raspberry Pi 5 CPU.
4. **Power Check Under Dual-CSI Load:** Running dual cameras + AI spikes current; verify zero throttling (`vcgencmd get_throttled == 0x0`).

---

## 3. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_04_install.sh` | Verifies/applies dual `imx708` CSI config in `/boot/firmware/config.txt`, verifies `picamera2` + inference runtime packages, prepares `/opt/sare/models/` & `/opt/sare/config/cameras.yaml`, sets camera lens/resolution profile |
| `scripts/slice_04_verify.sh` | Checks `rpicam-hello --list-cameras` == `2`, captures test JPEGs from both ports simultaneously, runs dummy/real inference latency test, checks `get_throttled == 0x0`, validates `SH=1`/`SH=2` bus mapping |
| `src/vision/` *(planned module)* | Dual `Picamera2` manager, frame selector, inference engine wrapper, weight-to-class validator |
| `models/README.md` *(planned)* | Model version, input shape, class labels matching SQLite `vision_class_id` |

---

## 4. Install Script Plan (`slice_04_install.sh`)

### Execution Steps (Idempotent Order)
1. **Verify Kernel & `libcamera` Dual-CSI Support:**
   * Check `/boot/firmware/config.txt` for dual CSI overlay configuration (`camera_auto_detect=1` or explicit `dtoverlay=imx708,cam0` / `cam1` if auto-detect misses a ribbon port).
   * Ensure `gpu_mem` is **not** forced high on RPi 5 (Bookworm KMS/libcamera uses CMA dynamically).
2. **Validate Vision Dependencies:**
   * Confirm `python3-picamera2`, `rpicam-apps`, `cv2`, and selected inference runtime (`onnxruntime` / `ncnn` / `tflite`) inside `/opt/sare/venv`.
3. **Discover & Persist Camera Hardware Bus Paths:**
   * Query `rpicam-hello --list-cameras` (or `Picamera2.global_camera_info()`), record each sensor's immutable hardware `Id` string (`.../i2c@.../imx708@...`), and write `/opt/sare/config/cameras.yaml` binding `SH=1` and `SH=2`.
4. **Provision Model & Calibration Directory:**
   * Create `/opt/sare/models/active/` and `/opt/sare/logs/captures/` (capped retention for debugging misclassified frames without filling SD card).
   * Store default AF lens position / ROI crop bounds per shelf so background outside the cart basket is masked out.

---

## 5. Verify Script Plan (`slice_04_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V4.01** | Dual Camera Hardware Enumeration | Run `rpicam-hello --list-cameras` | Exactly `2` cameras detected (`imx708` on `0` and `1`) |
| **V4.02** | Immutable Shelf Bus Mapping | Inspect `/opt/sare/config/cameras.yaml` against `global_camera_info()` | Both `SH=1` and `SH=2` map to distinct physical CSI paths |
| **V4.03** | Concurrent Dual Capture | Capture `10` frames concurrently from `cam0` and `cam1` | Zero frame timeouts, zero CSI pipeline drops, valid non-black images |
| **V4.04** | Focus & ROI Sanity | Check exposure/sharpness metric or capture snapshot metadata | Focus settled (`AfState == Focused` or locked `LensPosition`) |
| **V4.05** | Inference Latency & Memory | Run `20` warm inference passes with active model (or baseline ONNX test model) | Mean latency `< 500 ms`, peak RAM `< 1.5 GB`, zero OOM |
| **V4.06** | Power & Thermal Stress | Read `vcgencmd get_throttled` and `measure_temp` right after dual capture + inference | `throttled=0x0` and temp `< 80°C` |
| **V4.07** | Interactive Shelf Discrimination | *(Interactive mode)* Cover `cam0` vs `cam1` and confirm brightness/frame shift triggers only on matching `SH=1` vs `SH=2` | Shelf 1 and Shelf 2 are never swapped |

---

## 6. Definition of Done (Slice 04 Gate)

* [ ] Both Pi Camera Module 3 units enumerate cleanly after cold reboot (`V4.01`).
* [ ] Physical `CSI0 ↔ Shelf 1` and `CSI1 ↔ Shelf 2` mapping verified (`V4.02`, `V4.07`).
* [ ] Concurrent capture + inference stays within latency and power limits (`V4.03`–`V4.06`).
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md).

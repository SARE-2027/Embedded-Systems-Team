# Wi-Fi, Hotspot & SSH/SCP Operations Guide (Always-Needed Reference)

> **Target Device:** `Raspberry Pi 5` (`sare@sare.local`)  
> **Scope:** Standalone day-to-day guide (separate from the feature Slices) for connecting the Pi to any Wi-Fi network, roaming with a phone hotspot, and using `SSH` / `SCP` from macOS without an HDMI monitor or keyboard.

---

## 1. Connect to Any New Wi-Fi Network (Run Inside `SSH` or Pi Console)

### Step 1 — Ensure Wi-Fi Radio & Country Code (`EG`) Are Unlocked
```bash
sudo rfkill unblock wifi
sudo raspi-config nonint do_wifi_country EG
```

### Step 2 — Scan & List Nearby Networks
> Always run `rescan` with `sudo` to avoid `not authorized` errors.

```bash
sudo nmcli device wifi rescan
nmcli device wifi list
```

### Step 3 — Connect Safely Using `--ask`
> **Important:** Always delete any stale/broken profile with the same SSID first, and use `--ask` instead of typing the password inside `"..."` quotes — otherwise special characters like `$`, `#`, or `&` in a password get corrupted by Bash variable expansion!

```bash
sudo nmcli connection delete "WIFI_SSID" 2>/dev/null || true
sudo nmcli --ask device wifi connect "WIFI_SSID"
```
Paste or type the Wi-Fi password when prompted (`Password (802-11-wireless-security.psk):`) and press **Enter**.  
NetworkManager automatically saves this profile so the Pi **auto-connects on every future reboot**.

### Step 4 — Verify Connection & IP Address
```bash
nmcli device status
ip -4 addr show wlan0
```
Confirm `wlan0` shows **`connected`** and has an IPv4 address (`inet ...`).

---

## 2. Managing Multiple Saved Wi-Fi Networks (Home, Lab, Hotspot)

You can pre-save multiple networks (e.g., Home Wi-Fi, Lab Router, and your Phone Hotspot) so the Pi automatically connects wherever you turn it on:

| Action | Command (on Raspberry Pi) |
|---|---|
| **List all saved profiles** | `nmcli connection show` |
| **Switch manually to another saved Wi-Fi** | `sudo nmcli connection up "WIFI_SSID"` |
| **Set auto-connect priority** *(higher number wins when both are in range)* | `sudo nmcli connection modify "WIFI_SSID" connection.autoconnect yes connection.autoconnect-priority 20` |
| **Delete a saved Wi-Fi profile** | `sudo nmcli connection delete "WIFI_SSID"` |
| **Check current Wi-Fi signal & SSID** | `nmcli -f ACTIVE,SSID,SIGNAL,SECURITY dev wifi` |

### Pro Tip — Pre-Save Your Phone Hotspot for Demo / Lab Days
When moving the cart to a new place (college lab, presentation hall) without an HDMI monitor:
1. Before leaving home, turn on your phone's hotspot once and save it on the Pi with a higher priority (`priority 20`) or keep it saved alongside home Wi-Fi.
2. At the lab/demo venue, turn on your phone hotspot, connect your **Mac** to the same hotspot, power on the Pi, and wait ~20 seconds.
3. Run `ssh sare@sare.local` from your Mac — **zero monitor or keyboard needed**.

*(Note: Some university/public routers enable **AP/Client Isolation**, which blocks devices on the same Wi-Fi from talking to each other via SSH. Using your phone hotspot or a dedicated lab router completely avoids this).*

---

## 3. Daily `SSH` & `SCP` Cheat Sheet (From MacBook Terminal)

### One-Time Passwordless Setup (Run on Mac Terminal — NOT inside Pi SSH!)
If you are still inside the Pi SSH session (`sare@sare:~ $`), run `exit` first so your terminal prompt is on your Mac (`... %`).

```bash
# 1. Check if you already have a public key on your Mac:
ls ~/.ssh/*.pub

# 2. ONLY if "No such file" appears above, generate a new key (press Enter for defaults):
ssh-keygen -t ed25519

# 3. Copy your Mac public key to the Raspberry Pi once (enables passwordless ssh AND scp):
ssh-copy-id sare@sare.local

# 4. Verify passwordless login:
ssh sare@sare.local
```

> Once this succeeds, **both `ssh` and `scp`** authenticate automatically using the same SSH key without asking for the Pi password. *(Note: `ssh-copy-id` only needs to be re-run if you flash a brand-new OS card that wasn't restored from your Golden Image).*

### Everyday Commands (Run on Mac)
| Task | Command |
|---|---|
| **Open SSH shell on Pi** | `ssh sare@sare.local` |
| **Copy single file (Mac → Pi)** | `scp path/to/file sare@sare.local:/home/sare/` |
| **Copy folder recursively (Mac → Pi)** | `scp -r path/to/folder sare@sare.local:/home/sare/` |
| **Download file (Pi → Mac)** | `scp sare@sare.local:/path/on/pi/file ./` |
| **Run single remote command without staying logged in** | `ssh sare@sare.local "nmcli device status"` |
| **Reboot / Power off Pi safely before pulling power** | `ssh sare@sare.local "sudo poweroff"` |

---

## 4. Quick Troubleshooting

| Symptom | Likely Cause | Fix |
|---|---|---|
| `ssh: connect to host sare.local port 22: Connection refused` | `ssh` service not started or host keys missing | On Pi console: `sudo ssh-keygen -A && sudo systemctl enable --now ssh` |
| `Secrets were required, but not provided` during `nmcli` | Stale SSID profile saved, or `$` inside `"..."` expanded by Bash | Run `sudo nmcli connection delete "SSID"` then `sudo nmcli --ask device wifi connect "SSID"` |
| `Error: ... wifi.scan request failed: not authorized` | `nmcli device wifi rescan` run without `sudo` | Use `sudo nmcli device wifi rescan` |
| `Could not resolve hostname sare.local` | Pi & Mac on different subnets, AP isolation enabled, or mDNS cache stale | Verify both are on the same hotspot/LAN; flush Mac mDNS if IP just changed (`sudo killall -HUP mDNSResponder`), or connect via IP (`ssh sare@<IP>`) |
| `ssh-copy-id` says `ERROR: No identities found` | Ran inside Pi (`sare@sare`) instead of Mac, or Mac has no `.pub` key yet | Run `exit` to return to Mac, check `ls ~/.ssh/*.pub`, run `ssh-keygen -t ed25519` if empty, then run `ssh-copy-id sare@sare.local` on Mac |
| `WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!` | You reflashed a new SD card / Golden Image with the same `sare.local` name | On Mac run: `ssh-keygen -R sare.local` then reconnect |

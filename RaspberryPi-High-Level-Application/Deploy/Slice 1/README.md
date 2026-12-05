# Slice 01 Deployment Bundle (`Headless OS & Base Tools`)

This folder contains the complete, self-contained **Slice 01** provisioning and verification bundle for `Raspberry Pi 5` (`sare@sare.local`).

## Bundle Contents
* `slice_01_install.sh` — Idempotent OS upgrade, headless guard (`multi-user.target`), base APT tools, `/opt/sare/venv` setup, Linux groups, and `/boot/firmware/config.txt` updates.
* `slice_01_verify.sh` — Non-destructive verification gate (`V1.01` – `V1.10`).
* `config_sare.txt` — Managed `/boot/firmware/config.txt` block (`usb_max_current_enable=1`, `camera_auto_detect=1`).
* `requirements-base.txt` — Core Python libraries installed inside `/opt/sare/venv`.

---

## Run From Your Mac Terminal (Via `SCP` & `SSH`)

### 1. Copy the Slice 01 Bundle into `~/deploy/slice_01` on Raspberry Pi 5
```bash
ssh sare@sare.local "mkdir -p ~/deploy"
scp -r "RaspberryPi-High-Level-Application/Deploy/Slice 1" sare@sare.local:~/deploy/slice_01
```

### 2. Run the Install Script on the Pi
```bash
ssh -t sare@sare.local "chmod +x ~/deploy/slice_01/*.sh && bash ~/deploy/slice_01/slice_01_install.sh"
```

### 3. Reboot (When Prompted) So Boot & Group Changes Activate
```bash
ssh sare@sare.local "sudo reboot"
```
Wait ~20 seconds for `sare.local` to come back online.

### 4. Run the Verification Gate (`V1.01` – `V1.10`)
```bash
ssh sare@sare.local "bash ~/deploy/slice_01/slice_01_verify.sh"
```

> Slice 01 is complete only when the summary prints **`FAIL=0`** across all checks (`V1.01`–`V1.10`).

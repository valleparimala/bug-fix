# Camera Onboarding

How to bring a camera or an NVR onto a Sentinel box, for any make. Two paths: **ONVIF discovery** from the dashboard (NVRs and most IP cameras), or **an RTSP URL through the API** (anything that streams). Both end with the same camera row; the edge reads only the cameras switched on in Settings.

## 1. What the box needs from a camera

| | Requirement | Why |
| :--- | :--- | :--- |
| Network | Static IP or DHCP reservation, reachable from the box (`ping`, then `curl -v http://<ip>:<port>/onvif/device_service` answers something). UPnP **off**. | Discovery and the stream use the address you type; a camera that changes IP disappears. UPnP opens the camera to the internet. |
| Stream | RTSP main stream, **H.264**, 1080p–3MP, 15–25 fps. | The AI and the live view read the main stream (the sub-stream is too small for plates). The box decodes in software on ARM; H.265 costs about twice the CPU, so set H.264 unless the box has hardware decode (`EDGE_HWACCEL`). Measure with `docker stats sentinel-ai-edge`. |
| Exposure | Anti-flicker / power-line frequency = local mains (**50 Hz** in India, EU, most of Asia; 60 Hz in the Americas). Shutter fast enough for moving plates (1/250 s or shorter at the gate). | A 60 Hz setting under 50 Hz lighting bands the image at night; motion blur is the first cause of unread plates. |
| Account | ONVIF enabled, with a username **and** a password. Change a blank factory password first. | The API refuses blank credentials; some vendors (Hikvision) need a separate ONVIF user, see the table below. |
| Time | NTP on the camera. | The box timestamps events itself; the camera's clock only matters for the OSD on the evidence picture. |

Vendor specifics the installer needs on site:

| Family | ONVIF port | Where to enable ONVIF / account | RTSP main stream |
| :--- | :--- | :--- | :--- |
| Hikvision (cameras, NVRs) | 80 | Configuration › Network › Advanced › Integration Protocol: enable ONVIF, add a user with *Media user* or *Operator* role | `rtsp://user:pass@ip:554/Streaming/Channels/101` (`201` = channel 2) |
| Dahua / Amcrest (cameras, NVRs) | 80 | Network › Access Platform › ONVIF: *Login authentication on*; the admin account works | `rtsp://user:pass@ip:554/cam/realmonitor?channel=1&subtype=0` |
| Uniview | 80 | Network › Protocol › ONVIF | `rtsp://user:pass@ip:554/media/video1` |
| Axis | 80 / 443 | System › ONVIF: create an ONVIF account | `rtsp://user:pass@ip/axis-media/media.amp` |
| Reolink | 8000 | Network › Advanced › Port Settings: ONVIF on | `rtsp://user:pass@ip:554/h264Preview_01_main` |
| TP-Link Tapo / VIGI | 2020 | Advanced › Camera account | `rtsp://user:pass@ip:554/stream1` |
| XM / ESEE / Sofia firmware (generic OEM cameras, "XMEye" app) | 8899 | On by default; set an admin password, factory is blank | `rtsp://ip:554/user=admin&password=<pass>&channel=1&stream=0.sdp?` |

Not on the list: open the camera's web page, look for *ONVIF* under Network, and note its port; the RTSP URL is in the vendor's manual or ONVIF discovery returns it. Check any RTSP URL on a laptop first: VLC › Open Network Stream, or `ffprobe "<url>"` — if that does not play, the box will not either.

## 2. Path A: ONVIF discovery (Settings › NVR)

1. Type the address: `192.168.5.220` (ONVIF on 80) or `192.168.5.220:8899` (another port), hostname allowed. Username and password of the ONVIF account. **Discover NVR**.
2. The API asks the device for its details, its media service path and every stream, keeps one camera per channel on its main stream, and saves them **switched off**. The banner says how many were found; cameras already registered are skipped, so running it again is safe.
3. Switch on the cameras to monitor (up to `MAX_ACTIVE_CAMERAS`) and give each its **Gate Role** (§4). The edge picks the change up within 5 s.

What the error under the field means:

| Message | Cause | Fix |
| :--- | :--- | :--- |
| `Nothing answered at <host:port>` | Wrong IP, or ONVIF is on another port | `ping`; try the vendor's port from the table |
| `<host:port> answered, but not as an ONVIF device` | That port is the web page, or ONVIF is disabled | Use the ONVIF port; enable ONVIF |
| `Authentication failed` | The device refused the account | ONVIF user and password (not always the web login, see Hikvision) |
| `Found 0 new camera(s)` | Every stream is already registered | Look in the list below the form |

The API log (`docker compose -f infra/docker/docker-compose.yml logs api`) has the raw reason for each failure, with host and step.

## 3. Path B: an RTSP URL (no ONVIF, or discovery finds nothing)

Any stream that plays in VLC can be registered directly. The gate dashboard has no form for it; use the API from the box or any machine on its network (`Backend_Url` in `.env`, port 8000):

```bash
curl -s -X POST http://localhost:8000/api/cameras \
  -H 'Content-Type: application/json' \
  -d '{"name":"Main gate","location":"192.168.5.220",
       "rtsp_url":"rtsp://admin:secret@192.168.5.220:554/Streaming/Channels/101",
       "gate_role":"entry"}'
```

`status` defaults to `active` (switched on) and counts against `MAX_ACTIVE_CAMERAS` (409 when full); `gate_role` to `general`. The password sits in the URL: keep the box's database and `.env` off shared drives. `PUT /api/cameras/{id}` changes any field later. **Switch a camera off rather than deleting it**: `DELETE /api/cameras/{id}` also deletes its event sessions and their review history (`ON DELETE CASCADE`); ledger visits stay, with that camera blanked.

## 4. Gate roles

| Role | Ledger behaviour | Use |
| :--- | :--- | :--- |
| `entry` | A read plate **opens** a visit; the vehicle appears as inside | The camera vehicles pass when coming in |
| `exit` | A read plate **closes** the open visit; no open visit = "no entry on file" alert | The camera vehicles pass when leaving |
| `general` | Events are recorded, the ledger ignores them; not in the review queue | Yard overview, parking, anything that is not a gate line |

Both gate roles put unread vehicles in **Review**, where the operator types the plate. A site with **one** camera on a two-way gate: give it `entry`. Every vehicle is then logged with its photo and plate and shows on the wallboard; the vehicle count "inside" is not meaningful on such a site, and exits are not recorded as exits. A log-only role for checkpoints such as weighbridges is a later release.

## 5. Check it works

```bash
docker logs sentinel-ai-edge 2>&1 | grep -E "camera connected|reconnecting|STATS"
docker stats sentinel-ai-edge --no-stream
```
* `camera connected` once per switched-on camera; `stream ended, reconnecting` repeating = the URL, the credentials or the network.
* `[STATS] in=… proc=…` with `proc` close to `in`; CPU well under 100 % of one core per camera. If not: lower the camera's fps or resolution, confirm H.264.
* Drive a vehicle through: `plate locked | … plate=…` in the log, the vehicle on the Gate Monitor within seconds, or in Review when the plate was not read.

## 6. Operating note until camera health ships

Nothing measures camera health yet: the bar says "N cameras monitored" (switched on), not "online", and a camera that stops streaming is retried silently every 5 s. The one visible sign is **no new vehicles for longer than the gate is ever quiet**. Then check the edge log for `reconnecting`, the camera's web page, and the NVR. A health column and an alert are planned (see README › Known gaps).

## 7. Per-site record

Fill one row per camera at installation and keep it with the box; it is what a remote engineer needs first.

| Site | Camera / location | Make, model, firmware | IP : ONVIF port | RTSP URL (no password) | Codec, resolution, fps | Mains Hz set | Gate role | Added via |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| | | | | | | | | ONVIF / RTSP |

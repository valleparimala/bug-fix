# 2.6 Ingestion Service Architecture

> **Removed (27 Oct 2026).** The Go ingestion service (`cmd/ingestion`, `internal/ingestion`) no longer exists. It pulled and
> decoded every camera a second time next to the C++ edge service. The C++ edge service now reads each camera once, runs
> the models and also publishes the dashboard live view (`frames.full.<camera>`, `EDGE_PREVIEW_FPS`, default 10 images/s, 640 px wide).
> NVR discovery and camera registration live in the API. The text below describes the old design and is kept for history.

This document details the configuration, parsing logic, streaming pipelines, and NVR integrations implemented within the Sentinel-AI Ingestion Service (`cmd/ingestion`).

---

## 1. Architectural Role of Ingestion

The Ingestion Service acts as the pipeline entry point, capturing raw video inputs and distributing individual JPEG frames to message queues. This layer processes diverse source formats (such as live RTSP streams or local video files) and standardizes them into structured, descaled byte payloads for downstream processing.

```
                  ┌────────────────────────────────────────┐
                  │          PostgreSQL Database           │
                  └───────────────────┬────────────────────┘
                                      │ (Poll Active Cameras)
                                      ▼
                  ┌────────────────────────────────────────┐
                  │        Dynamic Ingestion Engine        │
                  └────────┬──────────────────────┬────────┘
                           │                      │
                (RTSP URL or NVR)           (Video File Upload)
                           │                      │
                           ▼                      ▼
                    ┌─────────────┐        ┌─────────────┐
                    │ FFmpeg TCP  │        │ FFmpeg Loop │
                    └──────┬──────┘        └──────┬──────┘
                           │                      │
                           └───────────┬──────────┘
                                       │
                                       ▼ (Binary MJPEG Stream stdout)
                    ┌────────────────────────────────────────┐
                    │         Custom MJPEG Scanner           │
                    │        (Splits on SOI 0xFFD8)          │
                    └──────────────────┬─────────────────────┘
                                       │
                        ┌──────────────┴──────────────┐
                        ▼                             ▼
                (Publish Every Frame)         (Publish Every Nth Frame)
                        │                             │
                        ▼                             ▼
             [ frames.full.{cam_uuid} ]   [ frames.sampled.{cam_uuid} ]
```

---

## 2. Dynamic Ingestion Engine & Polling Loop

Instead of requiring manual container restarts, the Ingestion Service features a dynamic engine (`cmd/ingestion/main.go`) that continuously adapts to camera configuration changes in the database.

### 2.1 State Synchronization Logic
* **Polling Interval:** The service runs a background ticker (`time.NewTicker(5 * time.Second)`) to query the PostgreSQL `cameras` table every 5 seconds.
* **Worker Tracking:** An in-memory map tracks active workers associated with camera UUIDs:
  ```go
  workers := make(map[uuid.UUID]activeWorker)
  ```
* **Dynamic Lifecycle Management:**
  * **Start Transition:** If a camera status in the database is set to `active` but no worker thread exists in the in-memory map, the service instantiates a new worker and spawns it in a dedicated goroutine.
  * **Stop Transition:** If an active camera's status is changed to `inactive`, `error`, or the camera record is deleted entirely from the database, the manager calls its `context.CancelFunc` to terminate the ingestion loop and releases its tracking handle.

---

## 3. The FFmpeg Streaming Pipeline

The actual frame extraction is handled by spawning native `ffmpeg` OS subprocesses from the Go environment (`internal/ingestion/worker.go`).

### 3.1 Command Configuration & Optimizations
The execution parameters are tailored based on the input scheme:

1. **Network Cameras (RTSP):**
   * **TCP Transport Force:** When streaming via network protocols, `-rtsp_transport tcp` is appended. This prevents the packet loss and packet fragmentation common in UDP streaming.
2. **Uploaded Local Video Loops:**
   * **Continuous Simulation:** When targeting local disk paths (e.g., `/videos/sample.mp4`), `-re` (forces real-time framerate throttle) and `-stream_loop -1` (infinite looping) are injected. This simulates a live, continuous CCTV camera stream using file assets.

### 3.2 CLI Parameters Mapping
```go
args := []string{
    "-loglevel", "error",            // Restricts console noise to critical errors
    "-rtsp_transport", "tcp",         // (Appended only for network cameras)
    "-i", w.rtspURL,                 // Input stream URI source path
    "-an",                           // CRITICAL: Drops audio tracks (prevents FFmpeg exit errors)
    "-sn",                           // Drops subtitle tracks
    "-vf", "scale=1280:720",         // Downsamples frames to target dimensions
    "-q:v", "5",                     // Sets JPEG quality compression (1 to 31 range)
    "-f", "mjpeg",                   // Forces MJPEG envelope stream output format
    "pipe:1",                        // Pipes raw MJPEG output directly to stdout
}
```

*Note: Dropping audio (`-an`) is critical. Since video containers can drop audio packets or suffer from stream sync drift, keeping audio streams active often causes FFmpeg to exit abruptly with error status code 234.*

---

## 4. Custom MJPEG Scanner (SOI Parsing)

FFmpeg writes its compiled frame binary payload directly to standard output (`stdout`). To parse this raw byte stream into separate images without reading the entire stream into memory, the service uses a custom chunk scanner (`bufio.SplitFunc`).

### 4.1 SOI Boundary Splitting
A JPEG image always begins with a **Start of Image (SOI)** marker: `0xFF 0xD8`.

```go
func splitMJPEG(data []byte, atEOF bool) (advance int, token []byte, err error) {
	if len(data) < 2 {
		return 0, nil, nil
	}
	// Locate the next SOI after index 2 (skip the current frame's SOI marker)
	for i := 2; i < len(data)-1; i++ {
		if data[i] == 0xFF && data[i+1] == 0xD8 {
			return i, data[:i], nil // Returns the complete JPEG payload frame
		}
	}
	if atEOF && len(data) > 0 {
		return len(data), data, nil
	}
	return 0, nil, nil
}
```

* **High-Capacity Buffer:** The scanner uses a **4MB binary buffer pool** (`make([]byte, 4*1024*1024)`) to accommodate high-resolution JPEGs.
* **Auto-Reconnection:** If an RTSP stream fails, the Go worker catches the connection error and automatically initiates a reconnection loop with a **5-second backoff** delay.

---

## 5. Frame Sampling & Dual-Queue Routing

Rather than broadcasting every parsed frame to all consumers, the Ingestion Service divides traffic into two different RabbitMQ routing paths using the `Sampler` module (`internal/ingestion/sampler.go`):

1. **Direct Low-Latency Feed (`frames.full.{camera_id}`):**
   * **Frequency:** Standard stream input framerate (e.g., 25+ FPS).
   * **Destination:** Sent directly to the client's browser dashboard for real-time video grid views.
2. **AI Inference Feed (`frames.sampled.{camera_id}`):**
   * **Frequency:** Controlled by a downsampling ratio configured in the `.env` file (e.g., `FRAME_DESCALE_RATIO=5`). If the source stream runs at 25 FPS, the sampler forwards only every 5th frame, resulting in an effective **5 FPS** processing rate.
   * **Destination:** Directed to the Python YOLO worker, significantly reducing CPU/GPU processing loads.

---

## 6. ONVIF Discovery & NVR Profile Parsing

To simplify camera management, Sentinel-AI supports automated stream auto-discovery from physical Network Video Recorders (NVRs) using standard **ONVIF** specifications (`internal/api/handlers/onvif_helpers.go`).

### 6.1 WS-Security Password Digest Envelope
Most modern IP cameras reject insecure, plain-text ONVIF commands. The platform generates secure XML payloads containing cryptographic password digests:

$$\text{PasswordDigest} = \text{Base64}\Big(\text{SHA1}\big(\text{Nonce} + \text{CreatedTimestamp} + \text{Password}\big)\Big)$$

This digest, along with a base64-encoded random nonce and a UTC timestamp, is embedded directly within the `<s:Header>` section of each SOAP request.

```xml
<s:Header>
  <Security xmlns="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd"
            xmlns:wsu="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd">
    <UsernameToken>
      <Username>onvif_sentinel</Username>
      <Password Type="http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest">h72K...=</Password>
      <Nonce EncodingType="...#Base64Binary">a9E3...</Nonce>
      <wsu:Created>2026-05-10T14:32:00Z</wsu:Created>
    </UsernameToken>
  </Security>
</s:Header>
```

### 6.2 Service Mapping Workflow
When a developer triggers discovery by posting NVR parameters to `/api/cameras/discover`:

1. **Profile Discovery (`GetProfiles`):** The service calls `http://{nvr_ip}/onvif/media` with a SOAP `<trt:GetProfiles/>` request. This returns XML mappings of all registered cameras (profiles) connected to the NVR channels.
2. **RTSP URI Resolution (`GetStreamUri`):** For each profile token, the service requests its live RTSP link:
   ```xml
   <trt:GetStreamUri>
     <trt:StreamSetup>
       <tt:Transport><tt:Protocol>RTSP</tt:Protocol></tt:Transport>
     </trt:StreamSetup>
     <trt:ProfileToken>MediaProfile_Channel1_MainStream</trt:ProfileToken>
   </trt:GetStreamUri>
   ```
3. **Sub-Stream Overwrite:** By default, NVRs often return low-resolution sub-stream profiles (indicated by `subtype=1`). To ensure high-quality AI inference, the Go discover handler automatically identifies and overrides this parameter, replacing it with `subtype=0` to **force the high-resolution main stream**.
4. **Registration:** Discovered cameras are registered directly in the PostgreSQL `cameras` table, automatically activating the dynamic polling and ingestion workers.

### 6.3 Hardware Specification Auditing
Before the ingestion engine processes camera channels, the discovery module verifies the physical NVR signature using a standard ONVIF device service call:
* **The `GetDeviceInformation` Call:** The handler issues a SOAP request to the device service endpoint `http://{nvr_ip}/onvif/device_service` using the `tds:GetDeviceInformation` body tag.
* **Metadata Extraction:** This retrieves the NVR's manufacturer, model number, firmware version, and serial number. The system uses these variables to construct a hardware card in the user interface, verifying the physical recorder before loading profile URLs.

### 6.4 Stream Duplication Skipping
To protect the broker and database from duplicate stream assignments:
* The system pre-loads existing RTSP stream paths from PostgreSQL before running ONVIF queries.
* During channel parsing, resolved RTSP URLs are matched against the in-memory database cache.
* If a camera is already registered, the ingestion worker skips the database insertion, avoiding concurrent streaming processes from targeting the same network socket.

### 6.5 Prettified Camera Name Fallbacks
ONVIF profiles often contain generic names automatically generated by the camera's hardware (such as `MediaProfile_Channel1_MainStream` or `SubStream`). 
* The system parses these raw strings.
* If the camera profile name is blank or contains generic system strings, the discovery module applies an automated formatting filter to convert it into a clean, human-readable name using its physical NVR channel number (e.g., `Camera 1`, `Camera 2`).
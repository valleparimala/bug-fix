# 2.9 Web Dashboard Frontend Architecture

This document details the configuration, component layouts, state synchronization mechanics, real-time coordinate canvas rendering, and adaptive grid implementations of the Sentinel-AI Web Dashboard Frontend.

---

## 1. Architectural Overview

The Sentinel-AI Control Room Dashboard is built as a highly responsive React Single Page Application (SPA). Rather than relying on heavy compilation frameworks during development, it uses a lightweight runtime browser compilation stack (including React, Babel Standalone, and standard CSS Custom Properties) to deliver low-latency visual performance.

The frontend coordinates live state updates using a single WebSocket connection and localized memory structures to prevent rendering bottlenecks when multiple camera feeds are active.

```
                         [ WebSocket Connection ]
                                    │
                                    ▼ (Raw JSON Payload)
                     ┌──────────────────────────────┐
                     │     Root Event Listener      │
                     └──────────────┬───────────────┘
                                    │
                     ┌──────────────┴───────────────┐
                     ▼                              ▼
            (Update Global Cache)           (Dispatch System Event)
          "window.REAL_TIME_BOXES"              "ai-update"
                     │                              │
                     ▼                              ▼
         ┌──────────────────────┐       ┌──────────────────────┐
         │ Equalizer Charts &   │       │   Canvas Overlays    │
         │     KPI Metrics      │       │ (DetectionOverlays)  │
         └──────────────────────┘       └──────────────────────┘
```

---

## 2. File Structure & Component Directory

The interface is structured into modular JSX files loaded into `index.html`:

*   **`app.jsx`:** The core app shell. Manages global states (active navigation tab, current camera selections, unread alerts, and grid column configurations) and instantiates the WebSocket tunnel. In gate mode it skips the WebSocket (no video to draw on) and the full event-history poll (`/api/events?limit=50000`, used by Notifications and the Dashboard charts in the control room); it keeps the camera poll and adds the vehicle-session and unread-track polls.
*   **`ui.jsx`:** Shared visual atomic primitives (icons, type badges, status markers, and real-time bounding box canvas overlays). `Panel` takes its shadow from `--panel-shadow`, set by the gate theme only, so the control-room themes keep their flat panels.
*   **`data.jsx`:** Client-side mock configurations, seeded incident values, formatting functions, and the **Master Incident Taxonomy**.
*   **`tab-live.jsx`:** Standard monitoring grid containing direct MJPEG streams, camera registration overlays, and file upload forms.
*   **`tab-sentinel.jsx`:** Real-time AI analysis grid featuring active bounding box overlays, chronological logs, calendars, and detailed spotlight panels.
*   **`tab-dashboard.jsx`:** Real-time metrics dashboard featuring processing delay latency monitors, KPI trend lines, category distributions, and active vertical equalizer bars.
*   **`tab-vehicle.jsx`:** Vehicle Entry / Exit (control room) and Vehicles (gate mode): the visits table from `/api/vehicle-sessions` with status and date-range filters, pages of 10 and a details pane with the entry and exit photos (vehicle crops when the API carries boxes). The date range filters on the visit's entry day (exit day for an exit without entry); in gate mode it fetches the full, API-bounded list while a range is set, and the Authorization column is hidden.
*   **`tab-gate.jsx`:** Gate Monitor, the first tab of the client wallboard (`DASHBOARD_MODE=gate`). In gate mode `app.jsx` polls `/api/vehicle-sessions` with `since=<local midnight>`, `status=OPEN` and `status=PROLONGED` (merged by id) instead of the full list; "All dates" in the log fetches the full, API-bounded list on its own every 10 s. Turns the rows into ENTRY/EXIT events and shows the newest one as "Last identified vehicle" (snapshot, plate, details; a vehicle without a plate is not in the ledger, so it is in Review, not here: a strip above the photo, "3 vehicles passed since without a plate read", counts the unread tracks newer than the shown vehicle and opens Review) plus today's counts: entries, exits, inside now (`OPEN` + `PROLONGED`), needs review (`PROLONGED` + `ORPHAN_EXIT` today). Below: the last ten events as cards (clicking one pins it in the hero for 60 s, then the newest returns) and the event log with Today/All dates, plate search, event and camera filters, 10 rows per page and a CSV export of the filtered rows (built in the browser). No live video.
*   **`tab-review.jsx`:** Review, gate mode only. Three lists: Unidentified (`/api/events?unread=true`, gate cameras only, polled by `app.jsx` every 5 s; each card shows the vehicle crop, a plate field, Identify, Not a vehicle and Already logged — the same vehicle is in the log from another track of the same pass; both dismiss the track with a `reason`), Prolonged and No entry on file (from the vehicle sessions, Mark as reviewed, optional Show reviewed). As soon as the typed plate has a valid shape the card says what the ledger will do with it (`ledgerHint`, the server's rules: a plate already inside keeps its visit, a prolonged one gets a new entry, an exit closes the open visit or is logged as an exit without entry; look-alike characters folded like the server). The operator name (Settings, saved in the browser as `sentinel_operator`) is required: without it the buttons look locked and a click answers with a toast ("Type your name first") and focuses the name field instead of posting — nothing nags before that; it is sent with every action and stored server-side on the record, and the API refuses an action without it. The Review badge and the Gate Monitor's Needs review tile show the same count: unread tracks + unreviewed prolonged/orphan visits.
*   **`tab-notifications.jsx`:** Log catalog to browse, search, filter, and acknowledge incidents. The detail pane's button calls the `onAcknowledge` prop (`/api/events/{id}/acknowledge` in the control room). In gate mode (Alerts) the list is built in `app.jsx` from what the operator acts on: offline cameras, prolonged visits and exits without entry; rows show the plate and what to do instead of confidence and event id, every open item is listed whatever its day, the control-room category filter is bypassed, and "Mark as reviewed" calls `/api/vehicle-sessions/{id}/acknowledge` (locked until Settings → Operator has a name), so the item also leaves the Review tab. Each incident shows its snapshot (`snapshot_url`, served from `/media/`); an expired file shows "Image expired".
*   **`tab-settings.jsx`:** Configuration panel to modify model parameters (base thresholds, crowd count) and discover cameras via ONVIF credentials. In gate mode the menu is Operator (the name saved with review actions, kept in the browser as `sentinel_operator`) and NVR Settings; Appearance and Camera Layout are not shown.
*   **`image-slot.js`:** A custom, reusable web component used as an image placeholder that supports drag-and-drop uploading and interactive cropping.

---

## 3. WebSocket Event Handlers & State Sync

To handle high-volume event streams without causing UI lag, the dashboard bypasses standard React state setters for real-time bounding box coordinates. Instead, it uses **global memory caching** and **native browser event dispatching**.

### 3.1 Event Processing Lifecycle
1. **Connection:** Upon startup, `app.jsx` establishes a persistent WebSocket connection to the Go API:
   ```javascript
   const socket = new WebSocket('ws://localhost:8000/ws/events');
   ```
2. **Buffering:** When a frame detection message arrives, the data is mapped to a global memory dictionary:
   ```javascript
   window.REAL_TIME_BOXES[data.camera_id] = {
       timestamp: Date.now(),
       detections: data.detections.map(d => ({
           x: d.bbox.x, y: d.bbox.y, w: d.bbox.w, h: d.bbox.h,
           type: d.class_name, confidence: d.confidence, track_id: d.track_id
       }))
   };
   ```
3. **Dispatching:** Immediately after writing to the cache, the listener dispatches a custom browser event:
   ```javascript
   window.dispatchEvent(new Event('ai-update'));
   ```
4. **Targeted Redrawing:** Active video tiles listen for the `ai-update` event. When detected, they redraw their local canvas elements without triggering a full React component tree reconciliation.

---

## 4. Zero-Latency Coordinate Overlay Canvas

The rendering of object bounding boxes over live video is handled by the `DetectionOverlay` component inside `ui.jsx`.

### 4.1 CSS Percentage-Based Layouts
To ensure bounding boxes align with objects regardless of screen size, layouts use percentage-based positioning (`0-100%`) rather than **fixed pixels**:

```javascript
function DetectionBox({ box, large }) {
    const t = window.TYPE_BY_KEY[box.type] || window.TYPE_BY_KEY['unknown'];
    const c = t.hex;
    return (
        <div style={{
            position: 'absolute',
            left: `${box.x}%`,
            top: `${box.y}%`,
            width: `${box.w}%`,
            height: `${box.h}%`,
            border: `2px solid ${c}cc`,
            boxShadow: `0 0 0 1px ${c}33, inset 0 0 18px ${c}22`,
            borderRadius: 2,
            zIndex: 100,
            pointerEvents: 'none'
        }}>
            {/* Overlay Category Indicator Badge */}
            <div style={{
                position: 'absolute',
                top: large ? -18 : -14,
                left: large ? -18 : -14,
                display: 'flex',
                alignItems: 'center',
                justifyContent: 'center',
                width: large ? 36 : 28,
                height: large ? 36 : 28,
                borderRadius: '50%',
                background: c,
                border: '2px solid #0a0a0a',
                boxShadow: `0 2px 10px ${c}80`
            }}>
                <span style={{ fontSize: large ? 18 : 14, lineHeight: 1 }}>{t.emoji}</span>
            </div>
        </div>
    );
}
```

* **Responsive Design:** Using percentage styles (`top: Y%`, `left: X%`, `width: W%`, `height: H%`) allows the bounding boxes to scale automatically with the video tile container.
* **Incident Indicators:** The overlay displays the category's custom emoji and uses its signature hex color (e.g., `#ff4949` for fire, `#EC4899` for violence) to draw attention to active incidents.

---

## 5. Adaptive Grid Layout & HTML5 Drag-and-Drop

The camera grids in `tab-live.jsx` and `tab-sentinel.jsx` support dynamic resizing and manual reorganizing.

### 5.1 Dynamic Column Grids
The dashboard implements a flexible CSS Grid. The number of active columns is dynamically controlled via the `gridCols` settings parameter:

```javascript
<div style={{ display: 'grid', gridTemplateColumns: `repeat(${gridCols}, 1fr)`, gap: 12 }}>
    {orderedCams.map(c => ( ... ))}
</div>
```

---

### 5.2 HTML5 Drag-and-Drop Interface
Users can reorganize video tiles by dragging and dropping them into their preferred layout order.

```javascript
const handleDragStart = (id) => setDraggedId(id);

const handleDrop = (e, targetId) => {
    e.preventDefault();
    if (!draggedId || draggedId === targetId) return;
    
    const newOrder = [...camOrder];
    const dIdx = newOrder.indexOf(draggedId);
    const tIdx = newOrder.indexOf(targetId);
    
    // Swap positions within the layout state array
    [newOrder[dIdx], newOrder[tIdx]] = [newOrder[tIdx], newOrder[dIdx]];
    setCamOrder(newOrder);
    setDraggedId(null);
};
```

* **Persistence:** Swapped layout sequences and column adjustments are saved to the browser's `localStorage` namespace (`sentinel_grid_cols` and `sentinel_tab_fixed`) to maintain configuration states across page reloads.

---

### 5.3 Advanced NVR Form States & Local Hardware Persistence

The Settings panel (`tab-settings.jsx`) has been updated with client-side input validations, local storage state persistence, and responsive UI feedback elements to manage NVR connections:

#### 1. Proactive Client-Side IPv4 Validation
To minimize unnecessary backend connections, the NVR form validates user input before sending database queries:
* **IPv4 Regular Expression:** The form uses a strict IPv4 validation regex to ensure the IP field is properly formatted:
  ```javascript
  /^(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$/
  ```
* **Instant Inline Warnings:** If a user enters an invalid IP address, the interface displays an inline error warning and marks the input border in red using CSS state bindings.

#### 2. Last-Discovery Note (per browser)
The camera table is the database's list (`GET /api/cameras`), so every browser — the installer's laptop, the wallboard PC — sees the same cameras and can switch them on or set roles. The header above it is only this browser's note of its **last discovery**: the device address typed and the hardware it reported (Manufacturer, Model, Firmware, Serial Number).
* **Persistent Cache:** That note is saved in the browser's `localStorage` under `sentinel_nvr_hardware`; a browser that never ran discovery shows "Registered cameras" instead.
* **Dynamic Reset Trigger:** If the database camera count reaches zero (all registered cameras deleted), a React `useEffect` hook clears the note.
* The list is additive across devices: discovering a second NVR adds its channels and leaves the first NVR's cameras, their Monitor state and roles untouched; the Location column says which device each camera came from.

#### 3. Collapsible Channel Directories
Registered cameras are loaded into a collapsible table view:
* **Toggle State:** The table's visibility is managed via a boolean state (`isTableOpen`), allowing operators to collapse the channel lists and save vertical screen space.
* **Animated UI Indicators:** An SVG arrow indicator is mapped to the open/closed state, rotating smoothly using CSS transforms.

#### 4. Integrated Status Notifications
The NVR settings form replaces standard browser pop-up windows with non-blocking, integrated UI alerts:
* **Success Notifications:** Displayed in a green banner upon successful discovery: the number of new cameras (all switched off) and skipped duplicate streams; "All N stream(s) of this device are already registered; nothing changed." when discovery is run again on the same device; a note when the device offered no streams.
* **Error Notifications:** Displayed in a red warning block if NVR credentials are invalid, network endpoints are unreachable, or the API connection times out.

---

## 6. Snapshots
Incident cards use the `SnapshotImage` component: it loads `snapshot_url` from nginx (`/media/snapshots/...`, read-only volume) and shows "Image expired" once the cleaner has deleted the file (default after 7 days). There is no video clip playback.

Gate visits also carry the vehicle's position in the snapshot (`entry_box`/`exit_box`, percent of the frame, written by the archiver). `VehicleShot` (ui.jsx) scales and shifts the image with CSS so the vehicle plus some context fills the slot (never below 1:1, never more than the frame allows). A shot marked `zoomable` (the Gate Monitor hero, Review cards, Vehicles details, Alert details) carries zoom-out / zoom-in buttons: the operator steps out to the whole frame or in on the vehicle (up to 3× the default crop), drags the zoomed picture around (the view is clamped so the picture always fills the slot) and double-clicks to switch between the default crop and the whole frame; everything resets when the picture changes. The hero and the Details panel also show how long the vehicle stood at the camera (`entry_dwell_seconds` / `exit_dwell_seconds`): "At the gate for 6 s so far" while the vehicle is in view (the count follows the archiver's last sighting) and "Stayed at the gate for 11 s" as soon as it has not been seen for 10 s, even though its track stays open for `SESSION_IDLE_SECONDS` (90 s as shipped); and, for an open visit, a live "Inside 2 h 14 min" counted from `entry_time`. Strip cards and log thumbnails have no buttons because their click selects the row.

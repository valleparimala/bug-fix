/* ============================================================
   Sentinel-AI — Gate Monitor (client wallboard, DASHBOARD_MODE=gate)
   Shows the last identified vehicle and today's counts. Everything is
   derived from /api/vehicle-sessions (polled by app.jsx): one session
   gives an ENTRY event, an EXIT event, or both.
   ============================================================ */
(() => {
  const { useState, useEffect, useMemo } = React;
  const PAGE_SIZE = 10;
  const STRIP_SIZE = 10;
  const PIN_SECONDS = 60;
  const HISTORY_POLL_SECONDS = 10;
  const API_URL = window.BACKEND_URL || "http://localhost:8000";

  const STATUS_META = {
    OPEN: { label: "Inside", color: "var(--ac)" },
    CLOSED: { label: "Exited", color: "var(--ok)" },
    PROLONGED: { label: "Prolonged stay", color: "var(--warn)" },
    ORPHAN_EXIT: { label: "No entry on file", color: "var(--fire)" },
  };
  const EVENT_META = {
    ENTRY: { label: "ENTRY", bg: "var(--ac)", color: "#ffffff", text: "var(--ac)" },
    EXIT: { label: "EXIT", bg: "var(--warn)", color: "#ffffff", text: "var(--warn)" },
  };

  /* ==========================================================
     HELPERS
     ========================================================== */
  // KA36P6919 -> "KA 36 P 6919"; anything that is not a plain Indian plate stays as is.
  const spacedPlate = (plate) => {
    const m = /^([A-Z]{2})(\d{1,2})([A-Z]{1,3})(\d{4})$/.exec(plate || "");
    return m ? `${m[1]} ${m[2]} ${m[3]} ${m[4]}` : (plate || "—");
  };
  const titleCase = (s) => (s ? s.replace(/_/g, " ").replace(/^./, c => c.toUpperCase()) : "Vehicle");
  const sameDay = (a, b) => a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate();
  const ago = (date, now) => {
    const s = Math.max(0, Math.floor((now - date) / 1000));
    if (s < 60) return `${s} s ago`;
    if (s < 3600) return `${Math.floor(s / 60)} min ago`;
    if (s < 86400) return `${Math.floor(s / 3600)} h ago`;
    return fmtDate(date);
  };

  // "14 s", "2 min 05 s", "1 h 02 min": how long the vehicle stood in front of the camera.
  const fmtDwell = (sec) => {
    const s = Math.max(0, Math.round(sec)), m = Math.floor(s / 60);
    if (s < 60) return `${s} s`;
    if (m < 60) return `${m} min ${String(s % 60).padStart(2, "0")} s`;
    return `${Math.floor(m / 60)} h ${String(m % 60).padStart(2, "0")} min`;
  };
  // While the vehicle's track is open the count runs (the archiver records the last sighting every
  // few seconds, so it never runs on after the vehicle has left); once the track has closed it is final.
  const atGate = (e) => e.dwell == null ? null : e.live ? `At the gate for ${fmtDwell(e.dwell)} so far` : `Stayed at the gate for ${fmtDwell(e.dwell)}`;
  const atGateShort = (e) => e.dwell == null ? "—" : e.live ? `${fmtDwell(e.dwell)} so far` : fmtDwell(e.dwell);
  const insideFor = (session, now) => {
    if (!session.entry_time || !["OPEN", "PROLONGED"].includes(session.status)) return null;
    const m = Math.floor((now - new Date(session.entry_time)) / 60000);
    return m < 1 ? "Inside < 1 min" : m < 60 ? `Inside ${m} min` : `Inside ${Math.floor(m / 60)} h ${String(m % 60).padStart(2, "0")} min`;
  };

  // One session -> its ENTRY and/or EXIT events, newest first across all sessions.
  const toGateEvents = (sessions) => {
    const events = [];
    for (const s of sessions) {
      if (s.entry_time) events.push({ key: `${s.id}:entry`, type: "ENTRY", at: new Date(s.entry_time), camera: s.entry_camera_name, image: s.entry_image, box: s.entry_box, dwell: s.entry_dwell_seconds, live: !!s.entry_dwell_live, session: s });
      if (s.exit_time) events.push({ key: `${s.id}:exit`, type: "EXIT", at: new Date(s.exit_time), camera: s.exit_camera_name, image: s.exit_image, box: s.exit_box, dwell: s.exit_dwell_seconds, live: !!s.exit_dwell_live, session: s });
    }
    return events.filter(e => !Number.isNaN(e.at.getTime())).sort((a, b) => b.at - a.at);
  };

  /* ==========================================================
     PIECES
     ========================================================== */
  // `tint` is the icon's colour; the number uses `color` (defaults to the tint) so a zero can stay neutral.
  // A tile with `onClick` is one control: the whole card reacts to hover, click and Enter, and the
  // `link` text is its caption. Count-only tiles stay flat.
  const Tile = ({ label, value, sub, icon, tint = "var(--ac)", color = tint, link, onClick }) => (
    <div className={onClick ? "hoverable" : undefined} role={onClick ? "button" : undefined} tabIndex={onClick ? 0 : undefined}
      onClick={onClick} onKeyDown={onClick ? (e => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); onClick(); } }) : undefined}
      style={{ flex: 1, background: "var(--panel)", border: "1px solid color-mix(in srgb, var(--ac) 35%, var(--panel))", borderRadius: "var(--radius)", boxShadow: "var(--panel-shadow, none)", padding: "14px 18px", display: "flex", alignItems: "center", gap: 14, cursor: onClick ? "pointer" : "default" }}>
      <span aria-hidden="true" style={{ width: 40, height: 40, flex: "0 0 auto", borderRadius: 10, background: `color-mix(in srgb, ${tint} 12%, transparent)`, color: tint, display: "flex", alignItems: "center", justifyContent: "center" }}><Icon name={icon} size={20} /></span>
      <div style={{ display: "flex", flexDirection: "column", gap: 3, minWidth: 0 }}>
        <span style={{ fontSize: 12, fontWeight: 600, color: "var(--tx-3)" }}>{label}</span>
        <span className="disp" style={{ fontSize: 36, fontWeight: 700, lineHeight: 1, color, letterSpacing: "-.02em" }}>{value}</span>
        <span style={{ fontSize: 12, color: "var(--tx-3)", minHeight: 15 }}>{sub || ""}</span>
        {link && <span style={{ fontSize: 12.5, fontWeight: 600, color: "var(--ac)", textDecoration: "underline" }}>{link}</span>}
      </div>
    </div>
  );

  const DetailRow = ({ label, children, last }) => (
    <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center", gap: 12, padding: "11px 0", borderBottom: last ? "none" : "1px solid var(--line-soft)" }}>
      <span style={{ fontSize: 13, color: "var(--tx-3)" }}>{label}</span>
      <span style={{ fontSize: 14.5, fontWeight: 600, color: "var(--tx)", textAlign: "right" }}>{children}</span>
    </div>
  );

  const LastVehicleCard = ({ event, now }) => {
    if (!event) {
      return (
        <div style={{ aspectRatio: "16 / 9", display: "flex", alignItems: "center", justifyContent: "center", color: "var(--tx-3)", fontSize: 14, background: "var(--panel-2)", borderRadius: 8 }}>
          No vehicle recorded yet
        </div>
      );
    }
    const ev = EVENT_META[event.type];
    const gate = atGate(event), inside = event.type === "ENTRY" ? insideFor(event.session, now) : null;
    const chip = { background: "rgba(0,0,0,.65)", color: "#ffffff", fontSize: 13, padding: "5px 10px", borderRadius: 4 };
    return (
      <div style={{ position: "relative", flex: 1, aspectRatio: "16 / 9", background: "var(--panel-3)", borderRadius: 8, overflow: "hidden" }}>
        {event.image
          ? <VehicleShot src={event.image} box={event.box} zoomable alt={`${event.session.license_plate || "Vehicle"} at ${event.camera || "gate"}`} style={{ position: "absolute", inset: 0 }} />
          : <div style={{ width: "100%", height: "100%", display: "flex", alignItems: "center", justifyContent: "center", color: "var(--tx-3)", fontSize: 13 }}>No snapshot</div>}
        <div className="mono" style={{ position: "absolute", left: 16, top: 16, background: ev.bg, color: ev.color, fontWeight: 700, fontSize: 18, letterSpacing: ".12em", padding: "7px 16px", borderRadius: 6 }}>{ev.label}</div>
        <div className="mono" style={{ position: "absolute", left: 16, bottom: 16, background: "#ffffff", color: "#111111", border: "3px solid #111111", borderRadius: 6, padding: "5px 16px", fontWeight: 700, fontSize: 28, letterSpacing: ".1em" }}>{spacedPlate(event.session.license_plate)}</div>
        <div style={{ position: "absolute", right: 16, bottom: 16, display: "flex", flexDirection: "column", alignItems: "flex-end", gap: 6 }}>
          {inside && <span style={{ ...chip, background: "var(--ac)", fontWeight: 600 }}>{inside}</span>}
          {gate && <span style={{ ...chip, fontWeight: 600 }}>{gate}</span>}
          <span className="mono" style={chip}>{fmtDate(event.at)} {fmtTimeS(event.at)}</span>
        </div>
      </div>
    );
  };

  /* ==========================================================
     MAIN COMPONENT
     ========================================================== */
  const GateMonitor = ({ sessions = [], unreadCount = 0, unreadTracks = [], onOpenReview, onOpenVehicles }) => {
    const [now, setNow] = useState(() => new Date());
    useEffect(() => { const i = setInterval(() => setNow(new Date()), 1000); return () => clearInterval(i); }, []);

    const events = useMemo(() => toGateEvents(sessions), [sessions]);
    const newest = events[0] || null;
    // Vehicles the cameras saw after the newest identified one but could not read: they are in Review, not
    // in the ledger, so the hero says so instead of letting the older vehicle pass for the latest one.
    const unseen = unreadTracks.filter(t => !newest || new Date(t.occurred_at) > newest.at).length;

    // The operator can pin an older event in the hero; it goes back to the newest one on its own
    // after PIN_SECONDS so an unattended wallboard never shows stale data.
    const [pinnedKey, setPinnedKey] = useState(null);
    useEffect(() => {
      if (!pinnedKey) return;
      const t = setTimeout(() => setPinnedKey(null), PIN_SECONDS * 1000);
      return () => clearTimeout(t);
    }, [pinnedKey]);
    const pinned = pinnedKey ? events.find(e => e.key === pinnedKey) : null;
    const last = pinned || newest;
    const scrollRef = React.useRef(null);
    const showEvent = (key) => { setPinnedKey(key === (newest && newest.key) ? null : key); if (scrollRef.current) scrollRef.current.scrollTo({ top: 0, behavior: "smooth" }); };

    // ---- event log filters ----
    const [plateQuery, setPlateQuery] = useState("");
    const [eventFilter, setEventFilter] = useState("all");
    const [cameraFilter, setCameraFilter] = useState("all");
    const [scope, setScope] = useState("today");
    const [page, setPage] = useState(1);

    // The shared poll only carries today's visits and the vehicles inside (app.jsx). "All dates"
    // loads the full list (bounded by the API) while that scope is open, every HISTORY_POLL_SECONDS.
    const [history, setHistory] = useState([]);
    useEffect(() => {
      if (scope !== "all") return;
      const load = () => fetch(`${API_URL}/api/vehicle-sessions`).then(r => r.ok ? r.json() : [])
        .then(d => setHistory(Array.isArray(d) ? d : (d.items || []))).catch(() => {});
      load();
      const i = setInterval(load, HISTORY_POLL_SECONDS * 1000);
      return () => clearInterval(i);
    }, [scope]);
    const logSource = useMemo(() => scope === "all" ? toGateEvents(history) : events, [scope, history, events]);

    const cameraNames = useMemo(() => Array.from(new Set(logSource.map(e => e.camera).filter(Boolean))).sort(), [logSource]);
    const logRows = useMemo(() => {
      const q = plateQuery.trim().toUpperCase().replace(/\s+/g, "");
      return logSource.filter(e =>
        (scope === "all" || sameDay(e.at, now)) &&
        (eventFilter === "all" || e.type === eventFilter) &&
        (cameraFilter === "all" || e.camera === cameraFilter) &&
        (!q || (e.session.license_plate || "").toUpperCase().includes(q)));
    }, [logSource, plateQuery, eventFilter, cameraFilter, scope, now.getDate()]);
    useEffect(() => { setPage(1); }, [plateQuery, eventFilter, cameraFilter, scope]);
    const totalPages = Math.max(1, Math.ceil(logRows.length / PAGE_SIZE));
    const currentPage = Math.min(page, totalPages);
    const pageRows = logRows.slice((currentPage - 1) * PAGE_SIZE, currentPage * PAGE_SIZE);

    const exportCsv = () => {
      const esc = (v) => `"${String(v ?? "").replace(/"/g, '""')}"`;
      const head = ["Vehicle number", "Vehicle type", "Date", "Time", "Event", "Camera", "Visit", "Snapshot"];
      const lines = logRows.map(e => [e.session.license_plate, e.session.vehicle_type, fmtDate(e.at), fmtTimeS(e.at), e.type, e.camera, (STATUS_META[e.session.status] || {}).label || e.session.status, e.image].map(esc).join(","));
      const blob = new Blob([[head.map(esc).join(","), ...lines].join("\r\n")], { type: "text/csv;charset=utf-8" });
      const a = document.createElement("a");
      a.href = URL.createObjectURL(blob);
      a.download = `gate-events-${now.toISOString().slice(0, 10)}.csv`;
      a.click();
      URL.revokeObjectURL(a.href);
    };

    const today = useMemo(() => {
      const todays = events.filter(e => sameDay(e.at, now));
      const entries = todays.filter(e => e.type === "ENTRY");
      const exits = todays.filter(e => e.type === "EXIT");
      const inside = sessions.filter(s => s.status === "OPEN" || s.status === "PROLONGED");
      // Open review items, whatever day they are from: visits nobody has looked at yet plus the
      // unread tracks (passed in), the same number as the Review badge.
      const review = sessions.filter(s => (s.status === "PROLONGED" || s.status === "ORPHAN_EXIT") && !s.reviewed_by);
      return { entries, exits, inside, review };
    }, [events, sessions, now.getDate()]);

    const lastOf = (list) => list.length ? `last at ${fmtTimeS(list[0].at).slice(0, 5)}` : "none yet";
    const status = last ? STATUS_META[last.session.status] : null;

    return (
      <div ref={scrollRef} style={{ width: "100%", height: "100%", boxSizing: "border-box", padding: "24px 28px", overflowY: "auto", background: "var(--bg-0)" }}>

        {/* ---- last vehicle · details · today ---- */}
        <div style={{ display: "grid", gridTemplateColumns: "minmax(0, 1.9fr) minmax(280px, .8fr) minmax(200px, .5fr)", gap: 16, alignItems: "stretch" }}>

          <Panel title={pinned ? "Selected vehicle" : "Last identified vehicle"} pad={12} bodyStyle={{ display: "flex", flexDirection: "column" }}
            right={last && (
              <span style={{ display: "flex", alignItems: "center", gap: 10, fontSize: 12.5, color: "var(--tx-3)" }}>
                {last.camera || "Gate"} · {ago(last.at, now)}
                {pinned && <button type="button" onClick={() => setPinnedKey(null)} style={{ fontSize: 12, fontWeight: 600, color: "var(--ac)", padding: "3px 9px", border: "1px solid var(--line)", borderRadius: 6, background: "var(--panel-2)" }}>Back to latest</button>}
              </span>)}>
            {!pinned && unseen > 0 && (
              <button type="button" onClick={() => onOpenReview("unread")} style={{ display: "flex", alignItems: "center", gap: 10, width: "100%", boxSizing: "border-box", marginBottom: 10, padding: "8px 12px", textAlign: "left", fontSize: 13, color: "var(--tx-2)", background: "var(--panel-2)", border: "1px solid var(--line)", borderLeft: "4px solid var(--warn)", borderRadius: 8 }}>
                <span style={{ flex: 1 }}><strong style={{ color: "var(--tx)" }}>{unseen} vehicle{unseen === 1 ? "" : "s"}</strong> passed {newest ? "since" : "at the gate"} without a plate read</span>
                <span style={{ color: "var(--ac)", fontWeight: 600, textDecoration: "underline" }}>Open review queue</span>
              </button>
            )}
            <LastVehicleCard event={last} now={now} />
          </Panel>

          <Panel title="Details" pad={16} bodyStyle={{ display: "flex", flexDirection: "column" }}>
            {last ? (
              <div style={{ flex: 1, display: "flex", flexDirection: "column", justifyContent: "space-evenly" }}>
                <DetailRow label="Vehicle number"><span className="mono" style={{ fontSize: 16 }}>{last.session.license_plate || "—"}</span></DetailRow>
                <DetailRow label="Vehicle type">{titleCase(last.session.vehicle_type)}</DetailRow>
                <DetailRow label="Event"><span style={{ color: EVENT_META[last.type].text }}>{EVENT_META[last.type].label}</span></DetailRow>
                <DetailRow label="Camera">{last.camera || "—"}</DetailRow>
                <DetailRow label="Date">{fmtDate(last.at)}</DetailRow>
                <DetailRow label="Time"><span className="mono">{fmtTimeS(last.at)}</span></DetailRow>
                <DetailRow label="Visit">{status ? <span style={{ color: status.color }}>{status.label}</span> : last.session.status}</DetailRow>
                <DetailRow label="Time at gate">{atGateShort(last)}</DetailRow>
                {last.type === "ENTRY" && insideFor(last.session, now) && <DetailRow label="Inside for">{insideFor(last.session, now).replace("Inside ", "")}</DetailRow>}
                <DetailRow label="Read" last>{(() => { const by = last.type === "ENTRY" ? last.session.entry_read_by : last.session.exit_read_by; return by ? `By operator (${by})` : "Automatic"; })()}</DetailRow>
              </div>
            ) : <div style={{ fontSize: 13, color: "var(--tx-3)" }}>Details of the last vehicle appear here.</div>}
          </Panel>

          <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
            <div style={{ fontSize: 13, fontWeight: 600, color: "var(--tx-2)", padding: "4px 2px 0" }}>Today</div>
            <Tile icon="enter" label="Total entry today" value={today.entries.length} sub={lastOf(today.entries)} />
            <Tile icon="exit" tint="var(--warn)" label="Total exit today" value={today.exits.length} sub={lastOf(today.exits)} />
            <Tile icon="car" color="var(--tx)" label="Inside now" value={today.inside.length} sub={today.inside.length === 1 ? "vehicle on site" : "vehicles on site"} link="See who is inside" onClick={onOpenVehicles} />
            <Tile icon="review" tint="var(--fire)" color={today.review.length + unreadCount ? "var(--fire)" : "var(--tx)"} label="Needs review" value={today.review.length + unreadCount} sub={`${unreadCount} plate${unreadCount === 1 ? "" : "s"} not read · ${today.review.length} visit${today.review.length === 1 ? "" : "s"}`} link="Open review queue" onClick={() => onOpenReview(unreadCount ? "unread" : "orphan")} />
          </div>
        </div>

        {/* ---- last 10 entry and exit vehicles ---- */}
        <Panel title={`Last ${STRIP_SIZE} entry and exit vehicles`} style={{ marginTop: 16 }} pad={14}
          right={<span style={{ fontSize: 12.5, color: "var(--tx-3)" }}>Newest first · click a card to see its photo above</span>}>
          {events.length === 0
            ? <div style={{ fontSize: 13, color: "var(--tx-3)" }}>No vehicle recorded yet.</div>
            : <div style={{ display: "flex", gap: 10, overflowX: "auto", paddingBottom: 4 }}>
                {events.slice(0, STRIP_SIZE).map(e => <StripCard key={e.key} event={e} active={e.key === last.key} onClick={() => showEvent(e.key)} />)}
              </div>}
        </Panel>

        {/* ---- vehicle event log ---- */}
        <Panel title="Vehicle event log" style={{ marginTop: 16 }} pad={0}
          right={<span style={{ fontSize: 12.5, color: "var(--tx-3)" }}>{logRows.length} event{logRows.length === 1 ? "" : "s"}</span>}>
          <div style={{ display: "flex", alignItems: "center", gap: 10, padding: "12px 16px", borderBottom: "1px solid var(--line)", flexWrap: "wrap" }}>
            <Segmented size="sm" value={scope} onChange={setScope} options={[{ value: "today", label: "Today" }, { value: "all", label: "All dates" }]} />
            <div style={{ display: "flex", alignItems: "center", gap: 8, height: 34, padding: "0 10px", background: "var(--panel-2)", border: "1px solid var(--line)", borderRadius: 7 }}>
              <Icon name="search" size={14} style={{ color: "var(--tx-3)" }} />
              <input value={plateQuery} onChange={e => setPlateQuery(e.target.value)} placeholder="Find plate" style={{ ...selectStyle, border: "none", background: "transparent", height: 30, width: 130, padding: 0 }} />
            </div>
            <select value={eventFilter} onChange={e => setEventFilter(e.target.value)} style={selectStyle}>
              <option value="all">All events</option><option value="ENTRY">Entry</option><option value="EXIT">Exit</option>
            </select>
            <select value={cameraFilter} onChange={e => setCameraFilter(e.target.value)} style={selectStyle}>
              <option value="all">All cameras</option>{cameraNames.map(n => <option key={n} value={n}>{n}</option>)}
            </select>
            <button type="button" onClick={exportCsv} disabled={logRows.length === 0} style={{ marginLeft: "auto", height: 34, padding: "0 14px", display: "flex", alignItems: "center", gap: 8, fontSize: 12.5, fontWeight: 600, color: "var(--ac)", background: "var(--panel)", border: "1px solid var(--ac)", borderRadius: 7, opacity: logRows.length ? 1 : .5 }}>
              <Icon name="download" size={14} />Export CSV
            </button>
          </div>
          <div style={{ overflowX: "auto" }}>
            <table style={{ width: "100%", borderCollapse: "collapse" }}>
              <thead>
                <tr>{["Photo", "Vehicle number", "Vehicle type", "Date", "Time", "Event", "Camera", "Visit"].map(h => <th key={h} style={thStyle}>{h}</th>)}</tr>
              </thead>
              <tbody>
                {pageRows.length === 0 && <tr><td colSpan={8} style={{ ...tdStyle, textAlign: "center", color: "var(--tx-3)", padding: 28 }}>No events match.</td></tr>}
                {pageRows.map(e => {
                  const st = STATUS_META[e.session.status] || { label: e.session.status, color: "var(--tx-2)" };
                  const active = e.key === last.key;
                  return (
                    <tr key={e.key} className="hoverable" onClick={() => showEvent(e.key)} style={{ cursor: "pointer", background: active ? "var(--ac-glow)" : "transparent" }}>
                      <td style={tdStyle}>{e.image ? <VehicleShot src={e.image} box={e.box} alt="" style={{ width: 64, height: 42, borderRadius: 4 }} /> : <div style={{ width: 64, height: 42, borderRadius: 4, background: "var(--panel-3)" }} />}</td>
                      <td style={tdStyle}><span className="mono" style={{ fontWeight: 700 }}>{e.session.license_plate || "—"}</span></td>
                      <td style={tdStyle}>{titleCase(e.session.vehicle_type)}</td>
                      <td style={tdStyle}>{fmtDate(e.at)}</td>
                      <td style={tdStyle}><span className="mono">{fmtTimeS(e.at)}</span></td>
                      <td style={tdStyle}><EventBadge type={e.type} /></td>
                      <td style={tdStyle}>{e.camera || "—"}</td>
                      <td style={{ ...tdStyle, color: st.color, fontWeight: 600 }}>{st.label}</td>
                    </tr>);
                })}
              </tbody>
            </table>
          </div>
          {totalPages > 1 && (
            <div style={{ display: "flex", alignItems: "center", justifyContent: "flex-end", gap: 8, padding: "10px 16px", borderTop: "1px solid var(--line)", fontSize: 12.5, color: "var(--tx-3)" }}>
              Page {currentPage} of {totalPages}
              <button type="button" disabled={currentPage === 1} onClick={() => setPage(currentPage - 1)} style={pageBtnStyle}><Icon name="chevleft" size={14} /></button>
              <button type="button" disabled={currentPage === totalPages} onClick={() => setPage(currentPage + 1)} style={pageBtnStyle}><Icon name="chevright" size={14} /></button>
            </div>)}
        </Panel>
      </div>
    );
  };

  const selectStyle = { height: 34, padding: "0 10px", fontSize: 12.5, color: "var(--tx)", background: "var(--panel-2)", border: "1px solid var(--line)", borderRadius: 7, outline: "none", fontFamily: "inherit" };
  const thStyle = { textAlign: "left", fontSize: 11, fontWeight: 700, letterSpacing: ".05em", textTransform: "uppercase", color: "var(--tx-3)", background: "var(--panel-2)", padding: "10px 16px", borderBottom: "1px solid var(--line)", whiteSpace: "nowrap" };
  const tdStyle = { padding: "10px 16px", borderBottom: "1px solid var(--line-soft)", fontSize: 13.5, color: "var(--tx)", verticalAlign: "middle" };
  const pageBtnStyle = { width: 30, height: 30, display: "inline-flex", alignItems: "center", justifyContent: "center", border: "1px solid var(--line)", borderRadius: 6, background: "var(--panel)", color: "var(--tx-2)" };

  const EventBadge = ({ type }) => {
    const ev = EVENT_META[type];
    return <span className="mono" style={{ fontSize: 10.5, fontWeight: 700, letterSpacing: ".08em", padding: "3px 8px", borderRadius: 4, background: ev.bg, color: ev.color }}>{ev.label}</span>;
  };

  const StripCard = ({ event, active, onClick }) => (
    <button type="button" className="hoverable" onClick={onClick} style={{ flex: "0 0 232px", display: "flex", gap: 10, alignItems: "center", padding: 8, borderRadius: 10, textAlign: "left", background: active ? "var(--ac-glow)" : "var(--panel)", border: `${active ? 2 : 1}px solid ${active ? "var(--ac)" : "var(--line)"}` }}>
      {event.image
        ? <VehicleShot src={event.image} box={event.box} alt="" style={{ width: 84, height: 56, borderRadius: 6, flex: "0 0 auto" }} />
        : <div style={{ width: 84, height: 56, borderRadius: 6, background: "var(--panel-3)", flex: "0 0 auto" }} />}
      <div style={{ display: "flex", flexDirection: "column", gap: 3, minWidth: 0 }}>
        <span className="mono" style={{ fontWeight: 700, fontSize: 13.5, color: "var(--tx)", whiteSpace: "nowrap", overflow: "hidden", textOverflow: "ellipsis" }}>{event.session.license_plate || "—"}</span>
        <span style={{ fontSize: 11.5, color: "var(--tx-3)" }}>{fmtTimeS(event.at)} · {titleCase(event.session.vehicle_type)}</span>
        <EventBadge type={event.type} />
      </div>
    </button>
  );

  window.GateMonitor = GateMonitor;
})();

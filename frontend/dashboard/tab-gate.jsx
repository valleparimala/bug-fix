/* ============================================================
   Sentinel-AI — Gate Monitor (client wallboard, DASHBOARD_MODE=gate)
   Shows the last vehicle at the gate and today's counts. Everything is
   derived from /api/vehicle-sessions (polled by app.jsx): one session
   gives an ENTRY event, an EXIT event, or both.
   ============================================================ */
(() => {
  const { useState, useEffect, useMemo } = React;

  const STATUS_META = {
    OPEN: { label: "Inside", color: "var(--ac)" },
    CLOSED: { label: "Exited", color: "var(--ok)" },
    PROLONGED: { label: "Prolonged stay", color: "#b47814" },
    ORPHAN_EXIT: { label: "No entry on file", color: "#b43232" },
  };
  const EVENT_META = {
    ENTRY: { label: "ENTRY", bg: "var(--ac)", color: "#ffffff", text: "var(--ac)" },
    EXIT: { label: "EXIT", bg: "#b47814", color: "#ffffff", text: "#b47814" },
  };

  /* ==========================================================
     HELPERS
     ========================================================== */
  // KA36P6919 -> "KA 36 P 6919"; anything that is not a plain Indian plate stays as is.
  const spacedPlate = (plate) => {
    const m = /^([A-Z]{2})(\d{1,2})([A-Z]{1,3})(\d{4})$/.exec(plate || "");
    return m ? `${m[1]} ${m[2]} ${m[3]} ${m[4]}` : (plate || "—");
  };
  const titleCase = (s) => (s ? s.charAt(0).toUpperCase() + s.slice(1) : "Vehicle");
  const sameDay = (a, b) => a.getFullYear() === b.getFullYear() && a.getMonth() === b.getMonth() && a.getDate() === b.getDate();
  const ago = (date, now) => {
    const s = Math.max(0, Math.floor((now - date) / 1000));
    if (s < 60) return `${s} s ago`;
    if (s < 3600) return `${Math.floor(s / 60)} min ago`;
    if (s < 86400) return `${Math.floor(s / 3600)} h ago`;
    return fmtDate(date);
  };

  // One session -> its ENTRY and/or EXIT events, newest first across all sessions.
  const toGateEvents = (sessions) => {
    const events = [];
    for (const s of sessions) {
      if (s.entry_time) events.push({ key: `${s.id}:entry`, type: "ENTRY", at: new Date(s.entry_time), camera: s.entry_camera_name, image: s.entry_image, session: s });
      if (s.exit_time) events.push({ key: `${s.id}:exit`, type: "EXIT", at: new Date(s.exit_time), camera: s.exit_camera_name, image: s.exit_image, session: s });
    }
    return events.filter(e => !Number.isNaN(e.at.getTime())).sort((a, b) => b.at - a.at);
  };

  /* ==========================================================
     PIECES
     ========================================================== */
  const Tile = ({ label, value, sub, color = "var(--tx)", accent }) => (
    <div style={{ background: "var(--panel)", border: `1px solid ${accent || "var(--line)"}`, borderRadius: "var(--radius)", padding: "16px 18px", display: "flex", flexDirection: "column", gap: 6 }}>
      <span style={{ fontSize: 12, fontWeight: 600, color: "var(--tx-3)" }}>{label}</span>
      <span className="disp" style={{ fontSize: 40, fontWeight: 700, lineHeight: 1, color, letterSpacing: "-.02em" }}>{value}</span>
      <span style={{ fontSize: 12, color: "var(--tx-3)", minHeight: 15 }}>{sub || ""}</span>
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
    return (
      <div style={{ position: "relative", aspectRatio: "16 / 9", background: "var(--panel-3)", borderRadius: 8, overflow: "hidden" }}>
        {event.image
          ? <SnapshotImage src={event.image} alt={`${event.session.license_plate || "Vehicle"} at ${event.camera || "gate"}`} style={{ width: "100%", height: "100%", objectFit: "cover", display: "block" }} />
          : <div style={{ width: "100%", height: "100%", display: "flex", alignItems: "center", justifyContent: "center", color: "var(--tx-3)", fontSize: 13 }}>No snapshot</div>}
        <div className="mono" style={{ position: "absolute", left: 16, top: 16, background: ev.bg, color: ev.color, fontWeight: 700, fontSize: 18, letterSpacing: ".12em", padding: "7px 16px", borderRadius: 6 }}>{ev.label}</div>
        <div className="mono" style={{ position: "absolute", left: 16, bottom: 16, background: "#ffffff", color: "#111111", border: "3px solid #111111", borderRadius: 6, padding: "5px 16px", fontWeight: 700, fontSize: 28, letterSpacing: ".1em" }}>{spacedPlate(event.session.license_plate)}</div>
        <div className="mono" style={{ position: "absolute", right: 16, bottom: 16, background: "rgba(0,0,0,.65)", color: "#ffffff", fontSize: 13, padding: "5px 10px", borderRadius: 4 }}>{fmtDate(event.at)} {fmtTimeS(event.at)}</div>
      </div>
    );
  };

  /* ==========================================================
     MAIN COMPONENT
     ========================================================== */
  const GateMonitor = ({ sessions = [], cameras = [] }) => {
    const [now, setNow] = useState(() => new Date());
    useEffect(() => { const i = setInterval(() => setNow(new Date()), 1000); return () => clearInterval(i); }, []);

    const events = useMemo(() => toGateEvents(sessions), [sessions]);
    const last = events[0] || null;

    const today = useMemo(() => {
      const todays = events.filter(e => sameDay(e.at, now));
      const entries = todays.filter(e => e.type === "ENTRY");
      const exits = todays.filter(e => e.type === "EXIT");
      const inside = sessions.filter(s => s.status === "OPEN" || s.status === "PROLONGED");
      const review = sessions.filter(s => (s.status === "PROLONGED" || s.status === "ORPHAN_EXIT")
        && [s.entry_time, s.exit_time].some(t => t && sameDay(new Date(t), now)));
      return { entries, exits, inside, review };
    }, [events, sessions, now.getDate()]);

    const camerasOnline = cameras.filter(c => c.status !== "offline").length;
    const lastOf = (list) => list.length ? `last at ${fmtTimeS(list[0].at).slice(0, 5)}` : "none yet";
    const status = last ? STATUS_META[last.session.status] : null;

    return (
      <div style={{ width: "100%", height: "100%", boxSizing: "border-box", padding: "24px 28px", overflowY: "auto", background: "var(--bg-0)" }}>

        {/* ---- top bar: title, system status, clock ---- */}
        <div style={{ display: "flex", alignItems: "center", gap: 18, marginBottom: 20, flexWrap: "wrap" }}>
          <h1 style={{ margin: 0, fontSize: 24, fontWeight: 700, color: "var(--tx)", flex: 1 }}>Gate Monitor</h1>
          <div style={{ display: "flex", alignItems: "center", gap: 9, background: "var(--panel)", border: "1px solid var(--line)", borderRadius: 999, padding: "7px 14px" }}>
            <StatusDot status={camerasOnline > 0 ? "live" : "offline"} />
            <span style={{ fontSize: 13, fontWeight: 600, color: "var(--tx-2)" }}>{camerasOnline > 0 ? `${camerasOnline} camera${camerasOnline === 1 ? "" : "s"} online` : "No camera online"}</span>
          </div>
          <div style={{ display: "flex", flexDirection: "column", alignItems: "flex-end", lineHeight: 1.15 }}>
            <span className="mono" style={{ fontSize: 22, fontWeight: 600, color: "var(--tx)" }}>{fmtTimeS(now)}</span>
            <span style={{ fontSize: 12, color: "var(--tx-3)" }}>{fmtDate(now)}</span>
          </div>
        </div>

        {/* ---- last vehicle · details · today ---- */}
        <div style={{ display: "grid", gridTemplateColumns: "minmax(0, 1.9fr) minmax(280px, .8fr) minmax(200px, .5fr)", gap: 16, alignItems: "start" }}>

          <Panel title="Last vehicle at the gate" right={last && <span style={{ fontSize: 12.5, color: "var(--tx-3)" }}>{last.camera || "Gate"} · {ago(last.at, now)}</span>} pad={12}>
            <LastVehicleCard event={last} now={now} />
          </Panel>

          <Panel title="Details" pad={16}>
            {last ? (
              <div>
                <DetailRow label="Vehicle number"><span className="mono" style={{ fontSize: 16 }}>{last.session.license_plate || "—"}</span></DetailRow>
                <DetailRow label="Vehicle type">{titleCase(last.session.vehicle_type)}</DetailRow>
                <DetailRow label="Event"><span style={{ color: EVENT_META[last.type].text }}>{EVENT_META[last.type].label}</span></DetailRow>
                <DetailRow label="Camera">{last.camera || "—"}</DetailRow>
                <DetailRow label="Date">{fmtDate(last.at)}</DetailRow>
                <DetailRow label="Time"><span className="mono">{fmtTimeS(last.at)}</span></DetailRow>
                <DetailRow label="Visit">{status ? <span style={{ color: status.color }}>{status.label}</span> : last.session.status}</DetailRow>
                <DetailRow label="Read" last>Automatic</DetailRow>
              </div>
            ) : <div style={{ fontSize: 13, color: "var(--tx-3)" }}>Details of the last vehicle appear here.</div>}
          </Panel>

          <div style={{ display: "flex", flexDirection: "column", gap: 12 }}>
            <div style={{ fontSize: 13, fontWeight: 600, color: "var(--tx-2)", padding: "4px 2px 0" }}>Today</div>
            <Tile label="Total entry today" value={today.entries.length} sub={lastOf(today.entries)} color="var(--ac)" />
            <Tile label="Total exit today" value={today.exits.length} sub={lastOf(today.exits)} color="#b47814" />
            <Tile label="Inside now" value={today.inside.length} sub={today.inside.length === 1 ? "vehicle on site" : "vehicles on site"} accent="var(--ac)" />
            <Tile label="Needs review" value={today.review.length} sub="prolonged or no entry on file" color={today.review.length ? "#b43232" : "var(--tx)"} />
          </div>
        </div>
      </div>
    );
  };

  window.GateMonitor = GateMonitor;
})();

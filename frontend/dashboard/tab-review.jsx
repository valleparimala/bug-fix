/* ============================================================
   Sentinel-AI — Review (client wallboard, DASHBOARD_MODE=gate)
   What the gate operator has to look at: vehicles whose plate the OCR
   did not read (identify or dismiss), prolonged visits and exits with
   no entry on file (mark as reviewed). Every action carries the
   operator's name from Settings; the server stores it with the record.
   ============================================================ */
(() => {
  const { useState, useMemo } = React;
  const API_URL = window.BACKEND_URL || "http://localhost:8000";

  const SEGMENTS = [
    { value: "unread", label: "Unidentified" },
    { value: "prolonged", label: "Prolonged" },
    { value: "orphan", label: "No entry on file" },
  ];
  const titleCase = (s) => (s ? s.charAt(0).toUpperCase() + s.slice(1) : "Vehicle");
  const when = (iso) => { const d = new Date(iso); return Number.isNaN(d.getTime()) ? "—" : `${fmtDate(d)} ${fmtTimeS(d)}`; };
  const post = (path, body) => fetch(`${API_URL}${path}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
    .then(async r => { if (!r.ok) throw new Error((await r.text()).trim() || `HTTP ${r.status}`); return r.json(); });

  /* ---------- one unread track: photo, facts, plate box, Identify / Dismiss ---------- */
  const UnreadCard = ({ track, operator, onDone }) => {
    const [plate, setPlate] = useState("");
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState(null);
    const box = track.metadata && track.metadata.snapshot_box;
    const act = (path, body) => { setBusy(true); setError(null); post(path, body).then(onDone).catch(e => { setError(e.message); setBusy(false); }); };
    return (
      <div style={cardStyle}>
        <VehicleShot src={track.snapshot_url} box={box} alt="" style={{ width: "100%", aspectRatio: "16 / 9", borderRadius: 8 }} />
        <div style={{ display: "flex", justifyContent: "space-between", gap: 8, fontSize: 12.5, color: "var(--tx-3)" }}>
          <span>{track.camera_name || "Camera"} · {titleCase(String(track.event_type))}</span>
          <span className="mono">{when(track.occurred_at)}</span>
        </div>
        <form onSubmit={e => { e.preventDefault(); if (plate.trim()) act(`/api/events/${track.id}/identify`, { plate: plate.trim(), operator }); }} style={{ display: "flex", gap: 8 }}>
          <input value={plate} onChange={e => setPlate(e.target.value.toUpperCase())} placeholder="Type the plate, e.g. KA 36 P 6919" disabled={busy} className="mono"
            style={{ flex: 1, height: 38, padding: "0 12px", fontSize: 15, fontWeight: 700, letterSpacing: ".06em", color: "var(--tx)", background: "var(--panel-2)", border: "1px solid var(--line)", borderRadius: 7, outline: "none" }} />
          <button type="submit" disabled={busy || !plate.trim()} style={{ ...btnStyle, background: "var(--ac)", color: "#ffffff", border: "1px solid var(--ac)", opacity: busy || !plate.trim() ? .5 : 1 }}>Identify</button>
          <button type="button" disabled={busy} onClick={() => act(`/api/events/${track.id}/dismiss`, { operator })} style={btnStyle}>Not a vehicle</button>
        </form>
        {error && <div style={{ fontSize: 12.5, color: "var(--fire)" }}>{error}</div>}
      </div>
    );
  };

  /* ---------- one prolonged / orphan visit: photo, facts, Mark as reviewed ---------- */
  const VisitCard = ({ visit, operator, onDone }) => {
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState(null);
    const orphan = visit.status === "ORPHAN_EXIT";
    const img = orphan ? visit.exit_image : visit.entry_image;
    const box = orphan ? visit.exit_box : visit.entry_box;
    const at = orphan ? visit.exit_time : visit.entry_time;
    const camera = orphan ? visit.exit_camera_name : visit.entry_camera_name;
    const hours = Math.floor((visit.duration_seconds || 0) / 3600);
    return (
      <div style={cardStyle}>
        {img ? <VehicleShot src={img} box={box} alt="" style={{ width: "100%", aspectRatio: "16 / 9", borderRadius: 8 }} />
             : <div style={{ width: "100%", aspectRatio: "16 / 9", borderRadius: 8, background: "var(--panel-3)", display: "flex", alignItems: "center", justifyContent: "center", color: "var(--tx-3)", fontSize: 13 }}>No snapshot</div>}
        <div style={{ display: "flex", justifyContent: "space-between", alignItems: "baseline", gap: 8 }}>
          <span className="mono" style={{ fontSize: 17, fontWeight: 700, color: "var(--tx)" }}>{visit.license_plate}</span>
          <span style={{ fontSize: 12.5, fontWeight: 600, color: orphan ? "var(--fire)" : "var(--warn)" }}>{orphan ? "Exit without entry" : `Inside ${hours} h, no exit`}</span>
        </div>
        <div style={{ display: "flex", justifyContent: "space-between", gap: 8, fontSize: 12.5, color: "var(--tx-3)" }}>
          <span>{camera || "Camera"} · {titleCase(visit.vehicle_type)}</span>
          <span className="mono">{when(at)}</span>
        </div>
        {visit.reviewed_by
          ? <div style={{ fontSize: 12.5, color: "var(--ok)", fontWeight: 600 }}>Reviewed by {visit.reviewed_by} · {when(visit.reviewed_at)}</div>
          : <button type="button" disabled={busy} onClick={() => { setBusy(true); post(`/api/vehicle-sessions/${visit.id}/acknowledge`, { operator }).then(onDone).catch(e => { setError(e.message); setBusy(false); }); }} style={{ ...btnStyle, alignSelf: "flex-start" }}>Mark as reviewed</button>}
        {error && <div style={{ fontSize: 12.5, color: "var(--fire)" }}>{error}</div>}
      </div>
    );
  };

  /* ---------- the tab ---------- */
  const ReviewQueue = ({ unread = [], sessions = [], operator, onOperatorChange, onChanged, initialSegment }) => {
    const [segment, setSegment] = useState(initialSegment || "unread");
    const [showReviewed, setShowReviewed] = useState(false);
    const visits = useMemo(() => {
      const status = segment === "prolonged" ? "PROLONGED" : "ORPHAN_EXIT";
      return sessions.filter(s => s.status === status && (showReviewed || !s.reviewed_by));
    }, [sessions, segment, showReviewed]);
    const counts = {
      unread: unread.length,
      prolonged: sessions.filter(s => s.status === "PROLONGED" && !s.reviewed_by).length,
      orphan: sessions.filter(s => s.status === "ORPHAN_EXIT" && !s.reviewed_by).length,
    };
    const list = segment === "unread" ? unread : visits;
    return (
      <div style={{ width: "100%", height: "100%", boxSizing: "border-box", padding: "24px 28px", overflowY: "auto", background: "var(--bg-0)" }}>
        <div style={{ display: "flex", alignItems: "center", gap: 14, marginBottom: 18, flexWrap: "wrap" }}>
          <Segmented value={segment} onChange={setSegment} options={SEGMENTS.map(s => ({ value: s.value, label: `${s.label}${counts[s.value] ? ` (${counts[s.value]})` : ""}` }))} />
          {segment !== "unread" && (
            <label style={{ display: "flex", alignItems: "center", gap: 6, fontSize: 13, color: "var(--tx-2)" }}>
              <input type="checkbox" checked={showReviewed} onChange={e => setShowReviewed(e.target.checked)} /> Show reviewed
            </label>)}
          <div style={{ marginLeft: "auto", display: "flex", alignItems: "center", gap: 8, fontSize: 13, color: "var(--tx-2)" }}>
            Operator
            <input value={operator} onChange={e => onOperatorChange(e.target.value)} placeholder="your name" style={{ height: 34, width: 140, padding: "0 10px", fontSize: 13, color: "var(--tx)", background: "var(--panel)", border: `1px solid ${operator ? "var(--line)" : "var(--warn)"}`, borderRadius: 7, outline: "none" }} />
          </div>
        </div>
        {!operator && <div style={{ marginBottom: 14, padding: "10px 14px", borderRadius: 8, background: "rgba(224,123,42,.10)", color: "var(--warn)", fontSize: 13, fontWeight: 600 }}>Type your name first: it is saved with every plate you identify and every visit you review.</div>}
        {list.length === 0
          ? <div style={{ padding: 40, textAlign: "center", color: "var(--tx-3)", fontSize: 14 }}>Nothing to review here.</div>
          : <div style={{ display: "grid", gridTemplateColumns: "repeat(auto-fill, minmax(340px, 1fr))", gap: 14 }}>
              {segment === "unread"
                ? unread.map(t => <UnreadCard key={t.id} track={t} operator={operator || "operator"} onDone={onChanged} />)
                : visits.map(v => <VisitCard key={v.id} visit={v} operator={operator || "operator"} onDone={onChanged} />)}
            </div>}
      </div>
    );
  };

  const cardStyle = { background: "var(--panel)", border: "1px solid var(--line)", borderRadius: "var(--radius)", padding: 12, display: "flex", flexDirection: "column", gap: 10 };
  const btnStyle = { height: 38, padding: "0 14px", fontSize: 13, fontWeight: 600, color: "var(--tx-2)", background: "var(--panel)", border: "1px solid var(--line)", borderRadius: 7, whiteSpace: "nowrap" };

  window.ReviewQueue = ReviewQueue;
})();

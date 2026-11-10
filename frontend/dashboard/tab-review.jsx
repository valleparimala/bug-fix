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
    { value: "unread", label: "Unidentified", empty: "Every vehicle today has a plate on record." },
    { value: "prolonged", label: "Prolonged", empty: "No vehicle has stayed past the limit." },
    { value: "orphan", label: "No entry on file", empty: "Every exit today matched an entry." },
  ];
  // Same layouts the server accepts (internal/plate): a hint for the operator, not a gate; the
  // server repairs look-alike characters, so the form is still submitted when the hint is amber.
  const PLATE_SHAPE = /^([A-Z]{2}\d{1,2}[A-Z]{1,3}\d{4}|\d{2}BH\d{4}[A-Z]{1,2})$/;
  const titleCase = (s) => (s ? s.replace(/_/g, " ").replace(/^./, c => c.toUpperCase()) : "Vehicle");
  const when = (iso) => { const d = new Date(iso); return Number.isNaN(d.getTime()) ? "—" : `${fmtDate(d)} ${fmtTimeS(d)}`; };
  const post = (path, body) => fetch(`${API_URL}${path}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) })
    .then(async r => { if (!r.ok) throw new Error((await r.text()).trim() || `HTTP ${r.status}`); return r.json(); });

  /* ---------- shared pieces ---------- */
  const Photo = ({ src, box, chip, chipColor = "var(--ac)" }) => (
    <div style={{ position: "relative", width: "100%", aspectRatio: "16 / 9", borderRadius: 8, overflow: "hidden", background: "var(--panel-3)" }}>
      {src ? <VehicleShot src={src} box={box} alt="" style={{ position: "absolute", inset: 0 }} />
           : <div style={{ position: "absolute", inset: 0, display: "flex", alignItems: "center", justifyContent: "center", color: "var(--tx-3)", fontSize: 13 }}>No snapshot</div>}
      {chip && <span style={{ position: "absolute", left: 10, top: 10, padding: "4px 9px", borderRadius: 6, background: chipColor, color: "#ffffff", fontSize: 11.5, fontWeight: 700, letterSpacing: ".02em" }}>{chip}</span>}
    </div>
  );
  const Facts = ({ left, right }) => (
    <div style={{ display: "flex", justifyContent: "space-between", alignItems: "center", gap: 8, fontSize: 12.5, color: "var(--tx-3)" }}>
      <span style={{ minWidth: 0, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}>{left}</span>
      <span className="mono" style={{ flex: "0 0 auto" }}>{right}</span>
    </div>
  );
  const Card = ({ children }) => {
    const [hover, setHover] = useState(false);
    return (
      <div onMouseEnter={() => setHover(true)} onMouseLeave={() => setHover(false)}
        style={{ ...cardStyle, boxShadow: hover ? "var(--shadow-md)" : "var(--panel-shadow, none)", transform: hover ? "translateY(-2px)" : "none", transition: "box-shadow .15s ease, transform .15s ease" }}>
        {children}
      </div>
    );
  };
  const ErrorLine = ({ error }) => error ? <div style={{ fontSize: 12.5, color: "var(--fire)", fontWeight: 600 }}>{error}</div> : null;

  /* ---------- one unread track: photo, facts, plate box, Identify / Dismiss ---------- */
  const UnreadCard = ({ track, operator, onDone }) => {
    const [plate, setPlate] = useState("");
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState(null);
    const box = track.metadata && track.metadata.snapshot_box;
    const compact = plate.replace(/[^A-Z0-9]/g, "");
    const shape = compact ? (PLATE_SHAPE.test(compact) ? "ok" : "odd") : null;
    const act = (path, body) => { setBusy(true); setError(null); post(path, body).then(onDone).catch(e => { setError(e.message); setBusy(false); }); };
    return (
      <Card>
        <Photo src={track.snapshot_url} box={box} chip={track.camera_name || "Camera"} />
        <Facts left={<b style={{ color: "var(--tx-2)", fontWeight: 600 }}>{titleCase(String(track.event_type))}</b>} right={when(track.occurred_at)} />
        <form onSubmit={e => { e.preventDefault(); if (compact) act(`/api/events/${track.id}/identify`, { plate: compact, operator }); }} style={{ display: "flex", flexDirection: "column", gap: 8 }}>
          <label style={{ display: "flex", flexDirection: "column", gap: 4, fontSize: 12, fontWeight: 600, color: "var(--tx-3)" }}>
            Plate as you read it
            <input value={plate} onChange={e => setPlate(e.target.value.toUpperCase())} placeholder="AP 21 AB 1234" disabled={busy} className="mono"
              style={{ width: "100%", height: 40, padding: "0 12px", fontSize: 15, fontWeight: 600, letterSpacing: ".04em", color: "var(--tx)", background: "var(--panel-2)", border: `1px solid ${shape === "odd" ? "var(--warn)" : shape === "ok" ? "var(--ok)" : "var(--line)"}`, borderRadius: 8, outline: "none" }} />
          </label>
          <div style={{ display: "flex", gap: 8 }}>
            <button type="submit" disabled={busy || !compact} style={{ ...btnStyle, flex: 1, background: "var(--ac)", color: "#ffffff", border: "1px solid var(--ac)", opacity: busy || !compact ? .5 : 1 }}>{busy ? "Saving…" : "Identify"}</button>
            <button type="button" disabled={busy} onClick={() => act(`/api/events/${track.id}/dismiss`, { operator })} style={btnStyle}>Not a vehicle</button>
          </div>
        </form>
        {shape === "odd" && !error && <div style={{ fontSize: 12, color: "var(--warn)" }}>Does not look like an Indian plate yet (state, district, series, 4 digits).</div>}
        <ErrorLine error={error} />
      </Card>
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
    const color = orphan ? "var(--fire)" : "var(--warn)";
    return (
      <Card>
        <Photo src={img} box={box} chip={orphan ? "Exit without entry" : `Inside ${hours} h, no exit`} chipColor={color} />
        <div style={{ display: "flex", justifyContent: "space-between", alignItems: "baseline", gap: 8 }}>
          <span className="mono" style={{ fontSize: 18, fontWeight: 700, color: "var(--tx)", letterSpacing: ".04em" }}>{visit.license_plate}</span>
          <span style={{ fontSize: 12.5, color: "var(--tx-3)" }}>{titleCase(visit.vehicle_type)}</span>
        </div>
        <Facts left={camera || "Camera"} right={when(at)} />
        {visit.reviewed_by
          ? <div style={{ display: "flex", alignItems: "center", gap: 6, fontSize: 12.5, color: "var(--ok)", fontWeight: 600 }}><Icon name="check" size={14} />Reviewed by {visit.reviewed_by} · {when(visit.reviewed_at)}</div>
          : <button type="button" disabled={busy} onClick={() => { setBusy(true); post(`/api/vehicle-sessions/${visit.id}/acknowledge`, { operator }).then(onDone).catch(e => { setError(e.message); setBusy(false); }); }} style={{ ...btnStyle, alignSelf: "stretch" }}>{busy ? "Saving…" : "Mark as reviewed"}</button>}
        <ErrorLine error={error} />
      </Card>
    );
  };

  /* ---------- operator name: a pill when set, the field when not (or on click) ---------- */
  const OperatorField = ({ operator, onChange }) => {
    const [editing, setEditing] = useState(false);
    if (operator && !editing) {
      return (
        <button type="button" onClick={() => setEditing(true)} title="Change operator" style={{ display: "flex", alignItems: "center", gap: 8, height: 36, padding: "0 12px 0 8px", borderRadius: 999, background: "var(--panel)", border: "1px solid var(--line)", color: "var(--tx)", fontSize: 13, fontWeight: 600 }}>
          <span style={{ width: 22, height: 22, borderRadius: "50%", background: "var(--ac)", color: "#ffffff", display: "inline-flex", alignItems: "center", justifyContent: "center", fontSize: 11, fontWeight: 700 }}>{operator.trim().charAt(0).toUpperCase()}</span>
          <span style={{ color: "var(--tx-3)", fontWeight: 500 }}>Operator</span> {operator}
        </button>
      );
    }
    return (
      <label style={{ display: "flex", alignItems: "center", gap: 8, fontSize: 13, color: "var(--tx-2)" }}>
        Operator
        <input autoFocus={editing} value={operator} onChange={e => onChange(e.target.value)} onBlur={() => setEditing(false)} onKeyDown={e => { if (e.key === "Enter") setEditing(false); }} placeholder="your name"
          style={{ height: 36, width: 150, padding: "0 10px", fontSize: 13, color: "var(--tx)", background: "var(--panel)", border: `1px solid ${operator ? "var(--line)" : "var(--warn)"}`, borderRadius: 8, outline: "none" }} />
      </label>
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
    const open = counts.unread + counts.prolonged + counts.orphan;
    const list = segment === "unread" ? unread : visits;
    const current = SEGMENTS.find(s => s.value === segment);
    return (
      <div style={{ width: "100%", height: "100%", boxSizing: "border-box", padding: "24px 28px", overflowY: "auto", background: "var(--bg-0)" }}>
        <div style={{ display: "flex", alignItems: "flex-end", justifyContent: "space-between", gap: 16, marginBottom: 18, flexWrap: "wrap" }}>
          <div>
            <h1 style={{ margin: 0, fontSize: 22, fontWeight: 700, color: "var(--tx)", letterSpacing: "-.01em" }}>Review queue</h1>
            <div style={{ marginTop: 4, fontSize: 13, color: "var(--tx-3)" }}>{open === 0 ? "Nothing waiting for the operator." : `${open} item${open === 1 ? "" : "s"} waiting · every action is saved with the operator's name`}</div>
          </div>
          <OperatorField operator={operator} onChange={onOperatorChange} />
        </div>

        <div style={{ display: "flex", alignItems: "center", gap: 14, marginBottom: 16, flexWrap: "wrap" }}>
          <Segmented value={segment} onChange={setSegment} options={SEGMENTS.map(s => ({ value: s.value, label: `${s.label}${counts[s.value] ? ` (${counts[s.value]})` : ""}` }))} />
          {segment !== "unread" && (
            <label style={{ display: "flex", alignItems: "center", gap: 6, fontSize: 13, color: "var(--tx-2)" }}>
              <input type="checkbox" checked={showReviewed} onChange={e => setShowReviewed(e.target.checked)} /> Show reviewed
            </label>)}
        </div>

        {!operator && (
          <div style={{ display: "flex", alignItems: "center", gap: 10, marginBottom: 16, padding: "10px 14px", borderRadius: 8, background: "rgba(224,123,42,.10)", border: "1px solid rgba(224,123,42,.25)", color: "var(--warn)", fontSize: 13, fontWeight: 600 }}>
            <Icon name="person" size={16} />Type your name first: it is saved with every plate you identify and every visit you review.
          </div>)}

        {list.length === 0
          ? <div style={{ padding: "56px 20px", display: "flex", flexDirection: "column", alignItems: "center", gap: 10, textAlign: "center", color: "var(--tx-3)", background: "var(--panel)", border: "1px dashed var(--line-strong)", borderRadius: "var(--radius)" }}>
              <span style={{ width: 44, height: 44, borderRadius: "50%", background: "rgba(42,157,106,.12)", color: "var(--ok)", display: "inline-flex", alignItems: "center", justifyContent: "center" }}><Icon name="check" size={22} /></span>
              <span style={{ fontSize: 15, fontWeight: 600, color: "var(--tx)" }}>Nothing to review</span>
              <span style={{ fontSize: 13 }}>{current.empty}</span>
            </div>
          : <div style={{ display: "grid", gridTemplateColumns: "repeat(auto-fill, minmax(320px, 1fr))", gap: 16 }}>
              {segment === "unread"
                ? unread.map(t => <UnreadCard key={t.id} track={t} operator={operator || "operator"} onDone={onChanged} />)
                : visits.map(v => <VisitCard key={v.id} visit={v} operator={operator || "operator"} onDone={onChanged} />)}
            </div>}
      </div>
    );
  };

  const cardStyle = { background: "var(--panel)", border: "1px solid var(--line)", borderRadius: "var(--radius)", padding: 12, display: "flex", flexDirection: "column", gap: 10 };
  const btnStyle = { height: 40, padding: "0 14px", fontSize: 13, fontWeight: 600, color: "var(--tx-2)", background: "var(--panel)", border: "1px solid var(--line-strong)", borderRadius: 8, whiteSpace: "nowrap" };

  window.ReviewQueue = ReviewQueue;
})();

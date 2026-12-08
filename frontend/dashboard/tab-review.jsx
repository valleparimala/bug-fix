/* ============================================================
   Sentinel-AI — Review (client wallboard, DASHBOARD_MODE=gate)
   What the gate operator has to look at: vehicles whose plate the OCR
   did not read (identify or dismiss), prolonged visits and exits with
   no entry on file (mark as reviewed). Every action carries the
   operator's name from Settings; the server stores it with the record.
   ============================================================ */
(() => {
  const { useState, useMemo, useRef, useEffect } = React;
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
      {src ? <VehicleShot src={src} box={box} zoomable alt="" style={{ position: "absolute", inset: 0 }} />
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
  // The card itself does nothing; its buttons act, so it has no hover of its own.
  const Card = ({ children }) => <div style={cardStyle}>{children}</div>;
  const ErrorLine = ({ error }) => error ? <div style={{ fontSize: 12.5, color: "var(--fire)", fontWeight: 600 }}>{error}</div> : null;

  /* ---------- what the ledger will do with a plate, told before the button is pressed ---------- */
  // Look-alike characters folded the way the server compares plates (internal/plate ConfusableFrom/To),
  // so the hint finds the same visit the ledger will.
  const canonPlate = (s) => String(s || "").toUpperCase().replace(/[OQDILZSGB]/g, c => "000112568"["OQDILZSGB".indexOf(c)]);
  const samePlate = (a, b) => a === b || canonPlate(a) === canonPlate(b);
  // Identify runs ProcessLicensePlate with the track's camera and time, so these are the server's rules:
  // one OPEN visit per plate (an entry read of a vehicle already inside refreshes its visit, never adds a
  // row); a PROLONGED visit gets a new entry unless the vehicle has been standing at the camera all along
  // (the server decides that from the visit's last refresh); an exit closes the open visit, joins an exit
  // of the same plate recorded in the last minute, or, with no entry on file, is logged as an exit without
  // entry. The exit is never invented.
  const ledgerHint = (plate, track, sessions, cameras) => {
    if (!plate) return null;
    const cam = cameras.find(c => c.id === track.camera_id);
    const role = cam ? String(cam.gate_role || "").toLowerCase() : "";
    const open = sessions.filter(s => (s.status === "OPEN" || s.status === "PROLONGED") && samePlate(plate, s.license_plate))
      .sort((a, b) => (a.status === "OPEN" ? 0 : 1) - (b.status === "OPEN" ? 0 : 1) || new Date(b.entry_time) - new Date(a.entry_time));
    const inside = open[0];
    const since = (s) => `${s.license_plate}, inside since ${when(s.entry_time)}${s.entry_camera_name ? ` (${s.entry_camera_name})` : ""}`;
    if (role === "entry") {
      if (inside && inside.status === "OPEN") return { warn: false, text: `${since(inside)}. Identify keeps that visit, no second one is opened. If this picture is the same pass, Already logged is enough.` };
      if (inside) return { warn: true, text: `${inside.license_plate} has a prolonged visit since ${when(inside.entry_time)} with no exit. Identify records a new entry; the old visit stays in Review.` };
      return { warn: false, text: "Opens a new visit (entry)." };
    }
    if (role === "exit") {
      if (inside) return { warn: false, text: `Closes the visit of ${since(inside)}.` };
      const t = new Date(track.occurred_at).getTime();
      const justClosed = sessions.find(s => s.status === "CLOSED" && s.exit_time && samePlate(plate, s.license_plate) && Math.abs(new Date(s.exit_time).getTime() - t) <= 60000);
      if (justClosed) return { warn: false, text: `The exit of ${justClosed.license_plate} at ${when(justClosed.exit_time)} is already recorded; nothing new is added.` };
      return { warn: true, text: "No entry on file for this plate: it will be logged as an exit without entry and stay in Review." };
    }
    return { warn: false, text: "This camera has no gate role: the plate is saved on the picture only, the visit log is not changed." };
  };
  const Hint = ({ hint }) => hint ? (
    <div style={{ fontSize: 12, lineHeight: 1.45, color: hint.warn ? "var(--warn)" : "var(--tx-2)", padding: "6px 10px", borderLeft: `3px solid ${hint.warn ? "var(--warn)" : "var(--ac)"}`, background: "var(--panel-2)", borderRadius: "0 6px 6px 0" }}>{hint.text}</div>
  ) : null;

  // Every action is saved with the operator's name. Without one the buttons look locked but still take
  // the click: it is answered with a toast and the name field (onLocked), not swallowed, so the operator
  // learns why at the moment it matters and nothing nags before that. The API refuses the action anyway.
  const hasName = (operator) => !!(operator && operator.trim());
  const lockedStyle = (named, busy) => ({ opacity: named && !busy ? 1 : .5, cursor: named ? (busy ? "default" : "pointer") : "not-allowed" });

  /* ---------- one unread track: photo, facts, plate box, Identify / Not a vehicle / Already logged ---------- */
  const UnreadCard = ({ track, operator, sessions, cameras, onDone, onLocked }) => {
    const [plate, setPlate] = useState("");
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState(null);
    const box = track.metadata && track.metadata.snapshot_box;
    const compact = plate.replace(/[^A-Z0-9]/g, "");
    const shape = compact ? (PLATE_SHAPE.test(compact) ? "ok" : "odd") : null;
    const named = hasName(operator);
    const hint = shape === "ok" ? ledgerHint(compact, track, sessions, cameras) : null;
    const act = (path, body) => { setBusy(true); setError(null); post(path, body).then(onDone).catch(e => { setError(e.message); setBusy(false); }); };
    // Runs the action only with a name; otherwise asks for it. preventDefault keeps a locked submit from posting.
    const guarded = (e, run) => { e.preventDefault(); if (busy) return; if (!named) { onLocked(); return; } run(); };
    const dismiss = (reason) => act(`/api/events/${track.id}/dismiss`, { operator, reason });
    const secondary = { ...btnStyle, flex: 1, ...lockedStyle(named, busy) };
    return (
      <Card>
        <Photo src={track.snapshot_url} box={box} chip={track.camera_name || "Camera"} />
        <Facts left={<b style={{ color: "var(--tx-2)", fontWeight: 600 }}>{titleCase(String(track.event_type))}</b>} right={when(track.occurred_at)} />
        <form onSubmit={e => guarded(e, () => { if (compact) act(`/api/events/${track.id}/identify`, { plate: compact, operator }); })} style={{ display: "flex", flexDirection: "column", gap: 8 }}>
          <label style={{ display: "flex", flexDirection: "column", gap: 4, fontSize: 12, fontWeight: 600, color: "var(--tx-3)" }}>
            Plate as you read it
            <input value={plate} onChange={e => setPlate(e.target.value.toUpperCase())} placeholder="Enter vehicle number" disabled={busy} autoComplete="off" spellCheck={false} className="mono"
              style={{ width: "100%", height: 40, padding: "0 12px", fontSize: 15, fontWeight: 600, letterSpacing: ".04em", color: "var(--tx)", background: "var(--panel-2)", border: `1px solid ${shape === "odd" ? "var(--warn)" : shape === "ok" ? "var(--ok)" : "var(--line)"}`, borderRadius: 8, outline: "none" }} />
          </label>
          {shape === "odd" && !error && <div style={{ fontSize: 12, color: "var(--warn)" }}>Does not look like an Indian plate yet (state, district, series, 4 digits).</div>}
          <Hint hint={hint} />
          <button type="submit" disabled={!compact} aria-disabled={!named || busy} style={{ ...btnStyle, background: "var(--ac)", color: "#ffffff", border: "1px solid var(--ac)", ...lockedStyle(named, busy), opacity: compact && named && !busy ? 1 : .5 }}>{busy ? "Saving…" : "Identify"}</button>
          <div style={{ display: "flex", gap: 8 }}>
            <button type="button" aria-disabled={!named || busy} title="Nothing to identify in this picture" onClick={e => guarded(e, () => dismiss("not_a_vehicle"))} style={secondary}>Not a vehicle</button>
            <button type="button" aria-disabled={!named || busy} title="This vehicle is already in the log from another picture of the same pass" onClick={e => guarded(e, () => dismiss("already_logged"))} style={secondary}>Already logged</button>
          </div>
        </form>
        <ErrorLine error={error} />
      </Card>
    );
  };

  /* ---------- one prolonged / orphan visit: photo, facts, Mark as reviewed ---------- */
  const VisitCard = ({ visit, operator, onDone, onLocked }) => {
    const [busy, setBusy] = useState(false);
    const [error, setError] = useState(null);
    const named = hasName(operator);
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
          : <button type="button" aria-disabled={!named || busy} onClick={() => { if (busy) return; if (!named) { onLocked(); return; } setBusy(true); post(`/api/vehicle-sessions/${visit.id}/acknowledge`, { operator }).then(onDone).catch(e => { setError(e.message); setBusy(false); }); }} style={{ ...btnStyle, alignSelf: "stretch", ...lockedStyle(named, busy) }}>{busy ? "Saving…" : "Mark as reviewed"}</button>}
        <ErrorLine error={error} />
      </Card>
    );
  };

  /* ---------- operator name: a pill when set, the field when not (or on click) ---------- */
  // focusSignal changes when a locked action was tried: the field opens, takes the focus and pulses once.
  const OperatorField = ({ operator, onChange, focusSignal = 0 }) => {
    const [editing, setEditing] = useState(false);
    const [pulse, setPulse] = useState(false);
    const inputRef = useRef(null);
    useEffect(() => {
      if (!focusSignal) return;
      setEditing(true);
      setPulse(true);
      const focus = setTimeout(() => inputRef.current && inputRef.current.focus(), 0);
      const calm = setTimeout(() => setPulse(false), 1200);
      return () => { clearTimeout(focus); clearTimeout(calm); };
    }, [focusSignal]);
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
        <input ref={inputRef} autoFocus={editing} value={operator} onChange={e => onChange(e.target.value)} onBlur={() => setEditing(false)} onKeyDown={e => { if (e.key === "Enter") setEditing(false); }} placeholder="your name"
          style={{ height: 36, width: 150, padding: "0 10px", fontSize: 13, color: "var(--tx)", background: "var(--panel)", border: `1px solid ${operator ? "var(--line)" : "var(--warn)"}`, borderRadius: 8, outline: "none", boxShadow: pulse ? "0 0 0 4px rgba(224,123,42,.35)" : "none", transition: "box-shadow .4s ease" }} />
      </label>
    );
  };

  /* ---------- the tab ---------- */
  const ReviewQueue = ({ unread = [], sessions = [], cameras = [], operator = "", onOperatorChange, onChanged, notify = () => {}, initialSegment }) => {
    const [segment, setSegment] = useState(initialSegment || "unread");
    const [showReviewed, setShowReviewed] = useState(false);
    const [nameSignal, setNameSignal] = useState(0);
    const requireName = () => { notify("Type your name first", "Every action is saved with the operator's name."); setNameSignal(n => n + 1); };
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
          <OperatorField operator={operator} onChange={onOperatorChange} focusSignal={nameSignal} />
        </div>

        <div style={{ display: "flex", alignItems: "center", gap: 14, marginBottom: 16, flexWrap: "wrap" }}>
          <Segmented value={segment} onChange={setSegment} options={SEGMENTS.map(s => ({ value: s.value, label: `${s.label}${counts[s.value] ? ` (${counts[s.value]})` : ""}` }))} />
          {segment !== "unread" && (
            <label style={{ display: "flex", alignItems: "center", gap: 6, fontSize: 13, color: "var(--tx-2)" }}>
              <input type="checkbox" checked={showReviewed} onChange={e => setShowReviewed(e.target.checked)} /> Show reviewed
            </label>)}
        </div>

        {list.length === 0
          ? <div style={{ padding: "56px 20px", display: "flex", flexDirection: "column", alignItems: "center", gap: 10, textAlign: "center", color: "var(--tx-3)", background: "var(--panel)", border: "1px dashed var(--line-strong)", borderRadius: "var(--radius)" }}>
              <span style={{ width: 44, height: 44, borderRadius: "50%", background: "rgba(42,157,106,.12)", color: "var(--ok)", display: "inline-flex", alignItems: "center", justifyContent: "center" }}><Icon name="check" size={22} /></span>
              <span style={{ fontSize: 15, fontWeight: 600, color: "var(--tx)" }}>Nothing to review</span>
              <span style={{ fontSize: 13 }}>{current.empty}</span>
            </div>
          : <div style={{ display: "grid", gridTemplateColumns: "repeat(auto-fill, minmax(320px, 1fr))", gap: 16 }}>
              {segment === "unread"
                ? unread.map(t => <UnreadCard key={t.id} track={t} operator={operator} sessions={sessions} cameras={cameras} onDone={onChanged} onLocked={requireName} />)
                : visits.map(v => <VisitCard key={v.id} visit={v} operator={operator} onDone={onChanged} onLocked={requireName} />)}
            </div>}
      </div>
    );
  };

  const cardStyle = { background: "var(--panel)", border: "1px solid var(--line)", borderRadius: "var(--radius)", boxShadow: "var(--panel-shadow, none)", padding: 12, display: "flex", flexDirection: "column", gap: 10 };
  const btnStyle = { height: 40, padding: "0 14px", fontSize: 13, fontWeight: 600, color: "var(--tx-2)", background: "var(--panel)", border: "1px solid var(--line-strong)", borderRadius: 8, whiteSpace: "nowrap" };

  window.ReviewQueue = ReviewQueue;
})();

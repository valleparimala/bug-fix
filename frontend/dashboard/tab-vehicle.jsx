(() => {
  const { useState, useMemo, useEffect } = React;
  const PAGE_SIZE = 10;
  // The gate wallboard has no authorization workflow yet, so the column would always read "—".
  const GATE = window.DASHBOARD_MODE === 'gate';
  const API_URL = window.BACKEND_URL || "http://localhost:8000";
  const COLUMNS = GATE ? 7 : 8;
  // "YYYY-MM-DD" of a timestamp in the browser's time zone, the same form the date inputs give.
  const localDay = (value) => {
    if (!value) return '';
    const d = new Date(value);
    return Number.isNaN(d.getTime()) ? '' : `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, '0')}-${String(d.getDate()).padStart(2, '0')}`;
  };
  const STATUS_META = {
    OPEN: { label: "Inside", bg: "rgba(49,95,145,.09)", color: "var(--ac)" },
    CLOSED: { label: "Exited", bg: "rgba(67,133,99,.10)", color: "var(--ok)" },
    PROLONGED: {
      label: "Prolonged",
      bg: "rgba(180,120,20,.12)",
      color: "#b47814",
    },
    ORPHAN_EXIT: {
      label: "No entry on file",
      bg: "rgba(180,50,50,.12)",
      color: "#b43232",
    },
  };

  /* ============================================================
     MAIN COMPONENT
     ============================================================ */
  const VehicleEntryExit = ({ sessions = [] }) => {
    const [statusFilter, setStatusFilter] = useState('all');
    const [selectedId, setSelectedId] = useState(null);
    const [page, setPage] = useState(1);
    const [calendarOpen, setCalendarOpen] = useState(false);
    const [fromDate, setFromDate] = useState('');
    const [toDate, setToDate] = useState('');
    const [draftFromDate, setDraftFromDate] = useState('');
    const [draftToDate, setDraftToDate] = useState('');

    const dateRangeLabel = useMemo(() => {
      if (!fromDate && !toDate) return "All Dates";
      if (fromDate && !toDate) return `From ${fromDate}`;
      if (!fromDate && toDate) return `Until ${toDate}`;
      return `${fromDate} to ${toDate}`;
    }, [fromDate, toDate]);

    /* ==========================================================
       HELPERS
       ========================================================== */
    const formatDateTime = (value) => {
      if (!value) return "—";
      const date = new Date(value);
      // Same date and 24 h clock as the other tabs (data.jsx).
      return Number.isNaN(date.getTime()) ? "—" : `${fmtDate(date)} ${fmtTimeS(date)}`;
    };

    const formatDuration = (item) => {
      if (item.duration_seconds === 0 && item.status === "OPEN") return "Just arrived";
      if (item.duration_seconds === 0) return "—";
      const seconds = Number(item.duration_seconds);
      const hours = Math.floor(seconds / 3600), minutes = Math.floor((seconds % 3600) / 60), secs = seconds % 60;
      const text = hours > 0 ? `${hours}h ${minutes}m` : minutes > 0 ? `${minutes}m ${secs}s` : `${secs}s`;
      return (item.status === "OPEN" || item.status === "PROLONGED") ? `${text} so far` : text;
    };
    // How long the vehicle stood at the camera (its track's first to last sighting). "live" means it
    // is still in front of the camera and the count is still running.
    const atGateText = (seconds, live) => {
      if (seconds == null) return "—";
      const s = Math.round(seconds), m = Math.floor(s / 60);
      const text = s < 60 ? `${s}s` : m < 60 ? `${m}m ${s % 60}s` : `${Math.floor(m / 60)}h ${m % 60}m`;
      return live ? `${text} so far` : text;
    };

    /* ==========================================================
       STRICT FILTERING
       ========================================================== */
    // The gate wallboard's shared list only carries today's visits and the vehicles inside (app.jsx);
    // a date range needs the full list, bounded by the API, fetched while the range is set.
    const [history, setHistory] = useState(null);
    useEffect(() => {
      if (!GATE || (!fromDate && !toDate)) { setHistory(null); return; }
      let live = true;
      fetch(`${API_URL}/api/vehicle-sessions`).then(r => r.ok ? r.json() : []).then(d => { if (live) setHistory(Array.isArray(d) ? d : (d.items || [])); }).catch(() => {});
      return () => { live = false; };
    }, [fromDate, toDate]);
    const source = history || sessions;

    const filteredSessions = useMemo(() => {
      return source.filter(item => {
        if (!item.entry_time && item.status !== "ORPHAN_EXIT") return false;
        // Date range: the visit's day is its entry day, or the exit day for an exit without entry.
        const day = localDay(item.entry_time || item.exit_time);
        if (fromDate && day < fromDate) return false;
        if (toDate && day > toDate) return false;
        if (statusFilter === "inside" && item.status !== "OPEN") return false;
        if (statusFilter === "exited" && item.status !== "CLOSED" && item.status !== "ORPHAN_EXIT") return false;
        if (statusFilter === "review" && item.status !== "PROLONGED" && item.status !== "ORPHAN_EXIT") return false;
        return true;
      });
    }, [source, statusFilter, fromDate, toDate]);

    useEffect(() => { setPage(1); }, [statusFilter, fromDate, toDate]);
    useEffect(() => {
      if (!selectedId) return;
      if (!filteredSessions.some(item => item.id === selectedId)) setSelectedId(null);
    }, [filteredSessions, selectedId]);

    const totalPages = Math.max(1, Math.ceil(filteredSessions.length / PAGE_SIZE));
    const currentPage = Math.min(page, totalPages);
    const currentRows = filteredSessions.slice((currentPage - 1) * PAGE_SIZE, currentPage * PAGE_SIZE);

    const paginationPages = useMemo(() => {
      if (totalPages <= 5) return Array.from({ length: totalPages }, (_, i) => i + 1);
      let start = Math.max(1, currentPage - 2), end = Math.min(totalPages, start + 4);
      if (end - start < 4) start = Math.max(1, end - 4);
      return Array.from({ length: end - start + 1 }, (_, i) => start + i);
    }, [totalPages, currentPage]);

    const selected = filteredSessions.find(item => item.id === selectedId) || null;

    /* ==========================================================
       CALENDAR ACTIONS
       ========================================================== */
    const openCalendar = () => { setDraftFromDate(fromDate); setDraftToDate(toDate); setCalendarOpen(prev => !prev); };
    const applyDateRange = () => { setFromDate(draftFromDate); setToDate(draftToDate); setCalendarOpen(false); };
    const clearDateRange = () => { setDraftFromDate(''); setDraftToDate(''); setFromDate(''); setToDate(''); setCalendarOpen(false); };

    /* ==========================================================
       RENDER
       ========================================================== */
    return (
      <div style={{ width: '100%', height: '100%', boxSizing: 'border-box', padding: '32px', overflowY: 'auto', background: 'var(--bg-0)' }}>

        <div style={{ marginBottom: 24 }}>
          <h1 style={{ margin: 0, fontSize: GATE ? 22 : 27, fontWeight: 700, color: 'var(--tx)' }}>{GATE ? 'Vehicles' : 'Vehicle Entry / Exit'}</h1>
          {GATE && <p style={{ margin: '4px 0 0', color: 'var(--tx-3)', fontSize: 13 }}>Today's visits and every vehicle still inside; pick a date range for earlier days. Click a row for its photos.</p>}
        </div>

        <div style={{ display: 'flex', alignItems: 'center', gap: 12, marginBottom: 18, flexWrap: 'wrap' }}>

          <div style={{ position: 'relative' }}>
            <button type="button" onClick={openCalendar} style={{ height: 42, minWidth: 275, padding: '0 14px', display: 'flex', alignItems: 'center', gap: 10, background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 7, color: 'var(--tx-2)', cursor: 'pointer' }}>
              <Icon name="calendar" size={16} style={{ color: 'var(--tx-3)' }} />
              <span style={{ fontSize: 12.5, fontWeight: 500 }}>{dateRangeLabel}</span>
              <Icon name="chevdown" size={14} style={{ marginLeft: 'auto', color: 'var(--tx-3)', transform: calendarOpen ? 'rotate(180deg)' : 'rotate(0deg)', transition: 'transform .2s ease' }} />
            </button>

            {calendarOpen && (
              <div style={{ position: 'absolute', top: 49, left: 0, zIndex: 100, width: 350, padding: 16, boxSizing: 'border-box', background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 9, boxShadow: '0 12px 30px rgba(0,0,0,.12)' }}>
                <div style={{ marginBottom: 14, fontSize: 13, fontWeight: 650, color: 'var(--tx)' }}>Select Date Range</div>
                <div style={{ display: 'grid', gridTemplateColumns: '1fr 1fr', gap: 10 }}>
                  <div><label style={{ display: 'block', marginBottom: 6, fontSize: 10.5, fontWeight: 600, color: 'var(--tx-3)' }}>FROM</label><input type="date" value={draftFromDate} max={draftToDate || undefined} onChange={(e) => setDraftFromDate(e.target.value)} style={dateInputStyle} /></div>
                  <div><label style={{ display: 'block', marginBottom: 6, fontSize: 10.5, fontWeight: 600, color: 'var(--tx-3)' }}>TO</label><input type="date" value={draftToDate} min={draftFromDate || undefined} onChange={(e) => setDraftToDate(e.target.value)} style={dateInputStyle} /></div>
                </div>
                <div style={{ display: 'flex', justifyContent: 'flex-end', gap: 8, marginTop: 16, paddingTop: 14, borderTop: '1px solid var(--line-soft)' }}>
                  <button type="button" onClick={clearDateRange} style={secondaryButtonStyle}>Clear</button>
                  <button type="button" onClick={applyDateRange} style={primaryButtonStyle}>Apply</button>
                </div>
              </div>
            )}
          </div>

          <select value={statusFilter} onChange={(e) => setStatusFilter(e.target.value)} style={{ height: 42, minWidth: 220, padding: '0 13px', background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 7, color: 'var(--tx-2)', fontSize: 12.5, cursor: 'pointer', outline: 'none' }}>
            <option value="all">All Entered Vehicles</option>
            <option value="inside">Currently Inside</option>
            <option value="exited">Exited Vehicles</option>
            <option value="review">Review</option>
          </select>
        </div>

        <div style={{ display: 'grid', gridTemplateColumns: selected ? 'minmax(0, 1fr) 320px' : 'minmax(0, 1fr)', gap: 16, alignItems: 'stretch' }}>

          <div style={{ background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 9, overflow: 'hidden', boxShadow: 'var(--shadow-sm)' }}>
            <div style={{ overflowX: 'auto' }}>
              <table style={{ width: '100%', borderCollapse: 'collapse', tableLayout: 'auto' }}>
                <thead>
                  <tr style={{ background: "var(--panel)" }}>
                    <th style={headerStyle}>Plate Number</th>
                    <th style={headerStyle}>Vehicle Type</th>
                    <th style={headerStyle}>Entry Time</th>
                    <th style={headerStyle}>Exit Time</th>
                    <th style={headerStyle}>Entry Camera</th>
                    <th style={headerStyle}>Exit Camera</th>
                    {!GATE && <th style={headerStyle}>Authorization</th>}
                    <th style={headerStyle}>Status</th>
                  </tr>
                </thead>
                <tbody>
                  {currentRows.length === 0 ? (
                    <tr>
                      <td colSpan={COLUMNS} style={{ height: 420, textAlign: 'center', color: 'var(--tx-3)', fontSize: 12 }}>
                        <div style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', justifyContent: 'center', gap: 8 }}>
                          <Icon name="car" size={25} style={{ color: 'var(--tx-3)' }} />
                          <span>No vehicle records found.</span>
                        </div>
                      </td>
                    </tr>
                  ) : (
                    currentRows.map((item) => {
                      const active = selectedId === item.id;
                      return (
                        <tr key={item.id} className="hoverable" onClick={() => setSelectedId(item.id)} style={{ cursor: "pointer", background: active ? "var(--ac-glow)" : "transparent" }}>
                          <td style={cellStyle}><span style={{ color: "var(--tx)", fontWeight: 600 }}>{item.license_plate}</span></td>
                          <td style={cellStyle}>
                            <div style={{ display: "flex", alignItems: "center", gap: 7 }}>
                              <Icon name="car" size={14} style={{ color: "var(--tx-3)" }} />
                              <span style={{ textTransform: "capitalize" }}>{item.vehicle_type || "—"}</span>
                            </div>
                          </td>
                          <td style={cellStyle}>{formatDateTime(item.entry_time)}</td>
                          <td style={cellStyle}>{formatDateTime(item.exit_time)}</td>
                          <td style={cellStyle}>{item.entry_camera_name || "—"}</td>
                          <td style={cellStyle}>{item.exit_camera_name || "—"}</td>
                          {!GATE && <td style={{ ...cellStyle, textTransform: "capitalize", color: "var(--tx-2)" }}>
                            {item.authorization_status ? item.authorization_status.replace('_', ' ') : "—"}</td>}
                          <td style={cellStyle}><VehicleStatusBadge item={item} /></td>
                        </tr>
                      );
                    })
                  )}
                </tbody>
              </table>
            </div>

            <div style={{ minHeight: 52, display: "flex", alignItems: "center", padding: "0 16px", borderTop: "1px solid var(--line)" }}>
              <span style={{ fontSize: 11, color: "var(--tx-3)" }}>
                {filteredSessions.length === 0
                  ? "Showing 0 records"
                  : `Showing ${(currentPage - 1) * PAGE_SIZE + 1} to ${Math.min(currentPage * PAGE_SIZE, filteredSessions.length)} of ${filteredSessions.length} records`}
              </span>
              <div style={{ marginLeft: "auto", display: "flex", alignItems: "center", gap: 5 }}>
                <button type="button" disabled={currentPage <= 1} onClick={() => setPage(Math.max(1, currentPage - 1))} style={{ ...paginationButton, opacity: currentPage <= 1 ? 0.45 : 1, cursor: currentPage <= 1 ? "default" : "pointer" }}>‹</button>
                {paginationPages.map((number) => (
                  <button type="button" key={number} onClick={() => setPage(number)} style={{ ...paginationButton, background: currentPage === number ? "var(--ac)" : "var(--panel)", color: currentPage === number ? "#fff" : "var(--tx-2)", borderColor: currentPage === number ? "var(--ac)" : "var(--line)" }}>{number}</button>
                ))}
                <button type="button" disabled={currentPage >= totalPages} onClick={() => setPage(Math.min(totalPages, currentPage + 1))} style={{ ...paginationButton, opacity: currentPage >= totalPages ? 0.45 : 1, cursor: currentPage >= totalPages ? "default" : "pointer" }}>›</button>
              </div>
            </div>
          </div>

          {selected && (
            <div style={{ background: "var(--panel)", border: "1px solid var(--line)", borderRadius: 9, boxShadow: "var(--shadow-sm)", overflow: "hidden" }}>
              <div style={{ padding: "18px 18px 15px", fontSize: 15, fontWeight: 650, color: "var(--tx)", borderBottom: "1px solid var(--line-soft)" }}>
                Vehicle Details
              </div>
              <div style={{ padding: "14px 18px 20px" }}>
                {(selected.entry_image || selected.exit_image) && (
                  <div style={{ display: "grid", gridTemplateColumns: selected.entry_image && selected.exit_image ? "1fr 1fr" : "1fr", gap: 8, marginBottom: 14 }}>
                    {selected.entry_image && (
                      <div>
                        <VehicleShot src={selected.entry_image} box={selected.entry_box} zoomable alt="Vehicle at entry" style={{ width: "100%", height: 140, borderRadius: 7 }} />
                        <div style={{ fontSize: 10, color: "var(--tx-3)", marginTop: 4, textAlign: "center" }}>Entry</div>
                      </div>
                    )}
                    {selected.exit_image && (
                      <div>
                        <VehicleShot src={selected.exit_image} box={selected.exit_box} zoomable alt="Vehicle at exit" style={{ width: "100%", height: 140, borderRadius: 7 }} />
                        <div style={{ fontSize: 10, color: "var(--tx-3)", marginTop: 4, textAlign: "center" }}>Exit</div>
                      </div>
                    )}
                  </div>
                )}

                <VehicleDetailRow label="Plate Number" value={selected.license_plate} strong />
                <div style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 15, padding: "11px 0" }}>
                  <span style={{ color: "var(--tx-3)", fontSize: 11.5 }}>Status</span>
                  <VehicleStatusBadge item={selected} />
                </div>
                <VehicleDetailRow label="Vehicle Type" value={selected.vehicle_type} />
                <VehicleDetailRow label="Entry Camera" value={selected.entry_camera_name} />
                <VehicleDetailRow label="Exit Camera" value={selected.exit_camera_name} />
                <VehicleDetailRow label="Entry Time" value={formatDateTime(selected.entry_time)} />
                <VehicleDetailRow label="Exit Time" value={formatDateTime(selected.exit_time)} />
                <VehicleDetailRow label="Duration" value={formatDuration(selected)} />
                <VehicleDetailRow label="At entry gate" value={atGateText(selected.entry_dwell_seconds, selected.entry_dwell_live)} />
                <VehicleDetailRow label="At exit gate" value={atGateText(selected.exit_dwell_seconds, selected.exit_dwell_live)} />
              </div>
            </div>
          )}
        </div>
      </div>
    );
  };

  function VehicleStatusBadge({ item }) {
    const status = String(item.status || "").toUpperCase();
    const meta = STATUS_META[status] || { label: "Unknown", bg: "var(--panel-2)", color: "var(--tx-3)" };

    return (
      <span style={{ display: "inline-flex", alignItems: "center", gap: 6, padding: "4px 8px", borderRadius: 6, background: meta.bg, color: meta.color, fontSize: 10.5, fontWeight: 600 }}>
        <span style={{ width: 6, height: 6, borderRadius: "50%", background: meta.color }} />
        {meta.label}
      </span>
    );
  }

  function VehicleDetailRow({ label, value, strong = false }) {
    return (
      <div style={{ display: 'grid', gridTemplateColumns: '105px 1fr', gap: 12, alignItems: 'center', padding: '11px 0' }}>
        <span style={{ color: 'var(--tx-3)', fontSize: 11.5 }}>{label}</span>
        <span style={{ color: 'var(--tx)', fontSize: 12, fontWeight: strong ? 650 : 500, textAlign: 'right', wordBreak: 'break-word', textTransform: 'capitalize' }}>{value || '—'}</span>
      </div>
    );
  }

  const headerStyle = { padding: '13px 16px', textAlign: 'left', color: 'var(--tx-3)', fontSize: 10.5, fontWeight: 600, whiteSpace: 'nowrap', borderBottom: '1px solid var(--line)' };
  const cellStyle = { padding: '13px 16px', color: 'var(--tx-2)', fontSize: 11.5, whiteSpace: 'nowrap', borderBottom: '1px solid var(--line-soft)' };
  const dateInputStyle = { width: '100%', height: 38, boxSizing: 'border-box', padding: '0 9px', background: 'var(--panel-2)', border: '1px solid var(--line)', borderRadius: 6, color: 'var(--tx)', fontSize: 11.5, outline: 'none' };
  const primaryButtonStyle = { padding: '7px 14px', background: 'var(--ac)', border: 'none', borderRadius: 6, color: '#fff', fontSize: 11.5, fontWeight: 600, cursor: 'pointer' };
  const secondaryButtonStyle = { padding: '7px 12px', background: 'transparent', border: '1px solid var(--line)', borderRadius: 6, color: 'var(--tx-2)', fontSize: 11.5, cursor: 'pointer' };
  const paginationButton = { minWidth: 28, height: 28, display: 'flex', alignItems: 'center', justifyContent: 'center', padding: '0 8px', background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 5, color: 'var(--tx-2)', fontSize: 11, cursor: 'pointer' };

  window.VehicleEntryExit = VehicleEntryExit;
})();
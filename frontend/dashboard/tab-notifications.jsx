const API_URL = window.BACKEND_URL || "http://localhost:8000";
(() => {
  const { useState, useEffect, useMemo, useRef } = React;
  // The gate wallboard lists what the operator acts on (app.jsx builds that list); confidence, event
  // ids and the control room's category filter mean nothing there.
  const GATE = window.DASHBOARD_MODE === 'gate';

  function getCamera(notification) {
    const x = notification?.inc || {};
    const cameras = window.CAMERAS || [];
    // Live cameras first; a deleted camera is no longer in the list, so fall back to the name the event
    // carries from the API, and only then to the id.
    return cameras.find(camera => String(camera.id) === String(x.camId)) || { id: x.camId || '', name: x.camName || x.camId || 'Camera', location: '' };
  }

  function getConfidence(notification) {
    const value = Number(notification?.inc?.conf);
    if (!Number.isFinite(value)) return null;
    return value <= 1 ? Math.round(value * 100) : Math.round(value);
  }

  function getNotificationTitle(notification) {
    const x = notification?.inc || {};
    if (x.note) return String(x.note);
    if (x.type) {
      const label = String(x.type).replaceAll('_', ' ').trim().toUpperCase();
      return label.endsWith('DETECTED') ? label : `${label} DETECTED`;
    }
    return 'DETECTION';
  }

  function safeText(value) { return (value === undefined || value === null) ? '' : String(value); }
  function normalizeSeverity(value) { return String(value || '').trim().toLowerCase(); }

  function formatTime(value) {
    if (!value) return '—';
    const date = new Date(value);
    if (Number.isNaN(date.getTime())) return '—';
    // Same 24 h clock as the header and the other tabs (data.jsx).
    return typeof fmtTimeS === 'function' ? fmtTimeS(date) : date.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' });
  }

  function formatDateTime(value) {
    if (!value) return '—';
    const date = new Date(value);
    if (Number.isNaN(date.getTime())) return '—';
    return typeof fmtDate === 'function' ? `${fmtDate(date)} ${fmtTimeS(date)}` : date.toLocaleString([], { month: 'short', day: '2-digit', year: 'numeric', hour: '2-digit', minute: '2-digit', second: '2-digit' });
  }

  function relativeTime(value) {
    if (!value) return '';
    /* Reuse your application's existing relative-time helper when available. */
    if (typeof window.relTime === 'function') return window.relTime(value);
    const date = new Date(value);
    if (Number.isNaN(date.getTime())) return '';
    const seconds = Math.max(0, Math.floor((Date.now() - date.getTime()) / 1000));
    if (seconds < 60) return `${seconds}s ago`;
    const minutes = Math.floor(seconds / 60);
    if (minutes < 60) return `${minutes}m ago`;
    const hours = Math.floor(minutes / 60);
    if (hours < 24) return `${hours}h ago`;
    return `${Math.floor(hours / 24)}d ago`;
  }

  function toInputDate(value) {
    if (!value) return '';
    const date = new Date(value);
    if (Number.isNaN(date.getTime())) return '';
    return `${date.getFullYear()}-${String(date.getMonth() + 1).padStart(2, '0')}-${String(date.getDate()).padStart(2, '0')}`;
  }

  function formatSelectedDate(value) {
    if (!value) return 'All Dates';
    const date = new Date(`${value}T00:00:00`);
    if (Number.isNaN(date.getTime())) return 'All Dates';
    return date.toLocaleDateString([], { month: 'short', day: 'numeric', year: 'numeric' });
  }

  function getSnapshot(notification) {
    const x = notification?.inc || {};
    return x.snapshot_url || x.snapshotUrl || x.image_url || x.imageUrl || x.frame_url || x.frameUrl || x.thumbnail_url || x.thumbnailUrl || notification.snapshot_url || notification.snapshotUrl || notification.image_url || notification.imageUrl || null;
  }

  /* ============================================================
     SEVERITY BADGE
     ============================================================ */
  function NotificationSeverity({ severity }) {
    const value = normalizeSeverity(severity);
    let color = 'var(--tx-3)', background = 'var(--panel-2)', border = 'var(--line)';

    if (value === 'critical' || value === 'high') { color = 'var(--fire)'; background = 'rgba(178,83,83,.08)'; border = 'rgba(178,83,83,.18)'; }
    else if (value === 'medium') { color = '#a46b1b'; background = 'rgba(164,107,27,.08)'; border = 'rgba(164,107,27,.18)'; }
    else if (value === 'low') { color = 'var(--ac)'; background = 'rgba(49,95,145,.08)'; border = 'rgba(49,95,145,.16)'; }

    return (
      <span style={{ display: 'inline-flex', alignItems: 'center', gap: 6, padding: '5px 9px', borderRadius: 999, background, border: `1px solid ${border}`, color, fontSize: 10.5, fontWeight: 650, whiteSpace: 'nowrap', textTransform: 'capitalize' }}>
        <span style={{ width: 6, height: 6, borderRadius: '50%', background: color }} />
        {value ? value.charAt(0).toUpperCase() + value.slice(1) : 'Unknown'}
      </span>
    );
  }

  /* ============================================================
     STATUS
     ============================================================ */
  function NotificationStatus({ read }) {
    return (
      <span style={{ display: 'inline-flex', alignItems: 'center', gap: 6, color: read ? 'var(--tx-3)' : 'var(--ok)', fontSize: 11.5, fontWeight: 600 }}>
        <span style={{ width: 7, height: 7, borderRadius: '50%', background: read ? 'var(--tx-4)' : 'var(--ok)' }} />
        {read ? 'Read' : 'New'}
      </span>
    );
  }

  /* ============================================================
     DETAIL ROW
     ============================================================ */
  function NotificationDetailRow({ label, value }) {
    return (
      <div style={{ display: 'grid', gridTemplateColumns: '100px 1fr', gap: 14, alignItems: 'start', padding: '11px 0' }}>
        <span style={{ color: 'var(--tx-3)', fontSize: 11.5 }}>{label}</span>
        <span style={{ color: 'var(--tx)', fontSize: 12, fontWeight: 500, lineHeight: 1.45, textAlign: 'right', overflowWrap: 'anywhere' }}>{value || '—'}</span>
      </div>
    );
  }

  /* ============================================================
     NOTIFICATION ROW
     ============================================================ */
  function NotifRow({ n, active, onClick }) {
    const x = n?.inc || {}, camera = getCamera(n), confidence = getConfidence(n), unread = !n.read;
    return (
      <button type="button" className="hoverable" onClick={onClick} style={{ width: '100%', display: 'grid', gridTemplateColumns: GATE ? '8px 36px 110px minmax(190px,1.4fr) minmax(150px,.9fr) 100px 96px 18px' : '8px 36px 58px minmax(190px,1.4fr) minmax(150px,.9fr) 100px 96px 18px', gap: 12, alignItems: 'center', padding: '14px 16px', background: active ? 'rgba(49,95,145,.055)' : 'var(--panel)', border: active ? '1px solid var(--ac)' : '1px solid var(--line)', borderRadius: 9, textAlign: 'left', cursor: 'pointer', transition: 'background .15s ease, border-color .15s ease' }}>
        {/* UNREAD INDICATOR */}
        <span style={{ width: 7, height: 7, borderRadius: '50%', background: unread ? 'var(--fire)' : 'transparent' }} />
        {/* DETECTION ICON */}
        <div style={{ width: 32, height: 32, display: 'flex', alignItems: 'center', justifyContent: 'center' }}><TypeBadge type={x.type} size="m" withLabel={false} /></div>
        {/* CONFIDENCE (control room) / PLATE (gate) */}
        {GATE
          ? <span className="mono" style={{ justifySelf: 'start', color: 'var(--tx)', fontSize: 12.5, fontWeight: 700, whiteSpace: 'nowrap' }}>{x.plate || ''}</span>
          : <span className="mono" style={{ justifySelf: 'start', padding: '4px 6px', borderRadius: 5, background: 'rgba(49,95,145,.08)', border: '1px solid rgba(49,95,145,.14)', color: 'var(--ac)', fontSize: 11, fontWeight: 700 }}>{confidence !== null ? `${confidence}%` : '—'}</span>}

        {/* DETECTION NAME */}
        <div style={{ minWidth: 0 }}>
          <div style={{ color: 'var(--tx)', fontSize: 13, fontWeight: 700, whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis', textTransform: 'uppercase' }}>{getNotificationTitle(n)}</div>
          {/* EVENT ID (control room) / WHAT TO DO (gate) */}
          {GATE
            ? <div style={{ marginTop: 3, color: n.read ? 'var(--tx-4)' : 'var(--tx-3)', fontSize: 11.5 }}>{n.read ? `Reviewed by ${x.reviewedBy || 'operator'}` : (x.action || '')}</div>
            : <div className="mono" style={{ marginTop: 3, color: 'var(--tx-4)', fontSize: 10.5 }}>{safeText(n.id).substring(0, 8)}</div>}
        </div>

        {/* CAMERA / VIDEO SOURCE */}
        <div style={{ minWidth: 0, display: 'flex', alignItems: 'center', gap: 7 }}>
          <Icon name="camera" size={13} style={{ flexShrink: 0, color: 'var(--tx-3)' }} />
          <span style={{ color: 'var(--tx-2)', fontSize: 12, whiteSpace: 'nowrap', overflow: 'hidden', textOverflow: 'ellipsis' }}>{camera.name}</span>
        </div>

        {/* TIME */}
        <div style={{ textAlign: 'right' }}>
          <div className="mono" style={{ color: 'var(--tx)', fontSize: 11.5 }}>{formatTime(x.ts)}</div>
          <div style={{ marginTop: 3, color: unread ? 'var(--fire)' : 'var(--tx-4)', fontSize: 10 }}>{relativeTime(x.ts)}</div>
        </div>

        {/* SEVERITY & DETAILS ARROW */}
        <NotificationSeverity severity={x.sev} />
        <Icon name="chevright" size={15} style={{ color: 'var(--tx-3)' }} />
      </button>
    );
  }

  /* ============================================================
     NOTIFICATION DETAILS
     Data remains based on the same n.inc notification object.
     ============================================================ */
  function NotifDetail({ n, onClose, onAcknowledge, operator = '', onLocked = () => {} }) {
    if (!n) return null;
    const x = n.inc || {}, camera = getCamera(n), snapshot = getSnapshot(n);
    // A camera alert clears itself when the camera is back; everything else can be acknowledged once.
    const canAck = typeof onAcknowledge === 'function' && !n.read && !String(n.id).startsWith('camera-');
    // The gate review is saved with the operator's name: without one the button looks locked and a
    // click asks for the name (onLocked) instead of posting.
    const needName = GATE && !String(operator).trim();

    return (
      <div style={{ background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 9, boxShadow: 'var(--shadow-sm)', overflow: 'hidden' }}>
        {/* HEADER */}
        <div style={{ minHeight: 58, display: 'flex', alignItems: 'center', padding: '0 18px', borderBottom: '1px solid var(--line-soft)' }}>
          <span style={{ color: 'var(--tx)', fontSize: 15, fontWeight: 650 }}>{GATE ? 'Alert details' : 'Notification Details'}</span>
          <button type="button" onClick={onClose} style={{ marginLeft: 'auto', width: 30, height: 30, display: 'flex', alignItems: 'center', justifyContent: 'center', padding: 0, background: 'transparent', border: 'none', color: 'var(--tx-3)', cursor: 'pointer' }}><Icon name="x" size={17} /></button>
        </div>

        {/* CONTENT */}
        <div style={{ padding: '18px' }}>
          {/* ALERT TYPE */}
          <div style={{ display: 'grid', gridTemplateColumns: '100px 1fr', gap: 14, alignItems: 'center', padding: '11px 0' }}>
            <span style={{ color: 'var(--tx-3)', fontSize: 11.5 }}>Alert Type</span>
            <div style={{ display: 'flex', justifyContent: 'flex-end' }}><NotificationSeverity severity={x.sev} /></div>
          </div>
          {/* PLATE (gate alerts carry one) */}
          {x.plate && <NotificationDetailRow label="Plate" value={<span className="mono" style={{ fontWeight: 700 }}>{x.plate}</span>} />}
          {/* CAMERA */}
          <NotificationDetailRow label="Camera" value={camera.name} />
          {/* LOCATION ONLY IF REAL LOCATION EXISTS */}
          {camera.location && <NotificationDetailRow label="Location" value={camera.location} />}
          {/* TIME */}
          <NotificationDetailRow label="Time" value={formatDateTime(x.ts)} />
          {/* STATUS */}
          <div style={{ display: 'grid', gridTemplateColumns: '100px 1fr', gap: 14, alignItems: 'center', padding: '11px 0' }}>
            <span style={{ color: 'var(--tx-3)', fontSize: 11.5 }}>Status</span>
            <div style={{ display: 'flex', justifyContent: 'flex-end' }}><NotificationStatus read={n.read} /></div>
          </div>

          {/* SEPARATOR */}
          <div style={{ height: 1, margin: '11px 0 17px', background: 'var(--line)' }} />

          {/* SUMMARY */}
          <div style={{ display: 'grid', gridTemplateColumns: '100px 1fr', gap: 14, alignItems: 'start' }}>
            <span style={{ color: 'var(--tx-3)', fontSize: 11.5 }}>Summary</span>
            <span style={{ color: 'var(--tx)', fontSize: 12.5, lineHeight: 1.55 }}>{getNotificationTitle(n)}</span>
          </div>

          {/* SNAPSHOT */}
          {snapshot && (
            <div style={{ marginTop: 22 }}>
              <div style={{ marginBottom: 9, color: 'var(--tx-3)', fontSize: 11.5 }}>Snapshot</div>
              {GATE && x.box
                ? <VehicleShot src={snapshot} box={x.box} zoomable alt="Vehicle snapshot" style={{ width: '100%', aspectRatio: '16 / 9', borderRadius: 8, border: '1px solid var(--line)' }} />
                : <SnapshotImage src={snapshot} alt="Detection snapshot" style={{ width: '100%', display: 'block', maxHeight: 280, objectFit: 'contain', background: 'var(--panel-2)', border: '1px solid var(--line)', borderRadius: 8 }} />}
            </div>
          )}

          {/* ACTION */}
          {canAck && (
            <button type="button" aria-disabled={needName} onClick={() => needName ? onLocked() : onAcknowledge(n.id)} style={{ marginTop: 20, width: '100%', height: 40, borderRadius: 8, background: 'var(--ac)', color: '#ffffff', fontSize: 13, fontWeight: 600, opacity: needName ? .5 : 1, cursor: needName ? 'not-allowed' : 'pointer' }}>
              {GATE ? 'Mark as reviewed' : 'Acknowledge'}
            </button>
          )}
        </div>
      </div>
    );
  }

  /* ============================================================
     MAIN NOTIFICATIONS COMPONENT
     Keeps the original real: list, date filtering, active category
     filtering, camera filtering, type filtering
     ============================================================ */
  function Notifications({ list = [], onAcknowledge, operator = '', onLocked }) {
    /* Original state behavior retained. The gate wallboard starts on every open item, whatever day
       it is from: a vehicle that came in yesterday and is still inside must be on the list. */
    const [allDays, setAllDays] = useState(GATE);
    const [day, setDay] = useState(typeof NOW !== 'undefined' ? NOW : new Date());
    const [types, setTypes] = useState(window.INCIDENT_TYPES ? window.INCIDENT_TYPES.map(type => type.key) : []);
    const [camId, setCamId] = useState('all');
    const [selectedId, setSelectedId] = useState(null);

    /* New UI-only filters. */
    const [severityFilter, setSeverityFilter] = useState('all');
    const [search, setSearch] = useState('');
    const [selectedDate, setSelectedDate] = useState('');
    const dateInputRef = useRef(null);

    /* ==========================================================
       ORIGINAL FILTER LOGIC PRESERVED
       ========================================================== */
    const filtered = useMemo(() => {
      const query = search.trim().toLowerCase();
      return (list || []).filter(notification => {
        const x = notification.inc;
        if (!x) return false;

        /* ORIGINAL DATE LOGIC */
        if (!allDays && typeof sameDay === 'function' && !sameDay(x.ts, day)) return false;

        /* ORIGINAL INCIDENT TYPE LOGIC (control room only: the gate list is already what the operator acts on) */
        if (!GATE) {
          const resolvedType = typeof window.resolveIncidentKey === 'function' ? window.resolveIncidentKey(x.type) : x.type;
          const activeCategories = window.ACTIVE_CATEGORIES || [];
          if (activeCategories.length > 0 && !activeCategories.includes(resolvedType)) return false;
          if (types.length > 0 && !types.includes(resolvedType)) return false;
        }

        /* ORIGINAL CAMERA FILTER */
        if (camId !== 'all' && x.camId !== camId) return false;

        /* NEW SINGLE DATE UI */
        if (selectedDate && toInputDate(x.ts) !== selectedDate) return false;

        /* SEVERITY UI FILTER */
        if (severityFilter !== 'all' && normalizeSeverity(x.sev) !== severityFilter) return false;

        /* SEARCH UI */
        if (query) {
          const camera = getCamera(notification), confidence = getConfidence(notification);
          const searchable = [getNotificationTitle(notification), notification.id, camera.name, camera.location, x.type, x.note, x.sev, confidence].map(safeText).join(' ').toLowerCase();
          if (!searchable.includes(query)) return false;
        }

        return true;
      })
      /* newest first */
      .sort((a, b) => new Date(b?.inc?.ts || 0).getTime() - new Date(a?.inc?.ts || 0).getTime());
    }, [list, allDays, day, types, camId, selectedDate, severityFilter, search, window.ACTIVE_CATEGORIES]);

    /* ==========================================================
       SELECTED NOTIFICATION
       ========================================================== */
    const selected = (list || []).find(notification => notification.id === selectedId) || null;

    useEffect(() => {
      if (!selectedId) return;
      if (!filtered.some(notification => notification.id === selectedId)) setSelectedId(null);
    }, [filtered, selectedId]);

    /* ==========================================================
       DATE PICKER
       ========================================================== */
    const openDatePicker = () => {
      const input = dateInputRef.current;
      if (!input) return;
      if (typeof input.showPicker === 'function') input.showPicker();
      else { input.focus(); input.click(); }
    };

    /* ==========================================================
       RENDER
       ========================================================== */
    return (
      <div style={{ width: '100%', height: '100%', boxSizing: 'border-box', padding: '30px 32px', overflowY: 'auto', background: 'var(--bg-0)' }}>

        {/* ====================================================
            HEADER
            ==================================================== */}
        <div style={{ flexShrink: 0, marginBottom: 24 }}>
          <h1 style={{ margin: 0, color: 'var(--tx)', fontSize: GATE ? 22 : 27, fontWeight: 700 }}>{GATE ? 'Alerts' : 'Notifications'}</h1>
          {GATE && <p style={{ margin: '4px 0 0', color: 'var(--tx-3)', fontSize: 13 }}>Offline cameras, prolonged visits and exits without an entry on file. Click an alert for its photo and to mark it reviewed.</p>}
        </div>

        {/* ====================================================
            MAIN AREA
            ==================================================== */}
        <div style={{ flex: 1, minHeight: 0, display: 'grid', gridTemplateColumns: selected ? 'minmax(0, 1fr) 360px' : 'minmax(0, 1fr)', gap: 16, alignItems: 'start' }}>

          {/* LEFT */}
          <div style={{  display: 'flex', flexDirection: 'column', minWidth: 0, height: '100%'}}>
            {/* FILTER BAR */}
            <div style={{ display: 'grid', gridTemplateColumns: '220px 200px minmax(250px,1fr)', gap: 10, marginBottom: 16 }}>
              {/* DATE */}
              <div style={{ position: 'relative' }}>
                <button type="button" onClick={openDatePicker} style={{ width: '100%', height: 42, padding: '0 13px', display: 'flex', alignItems: 'center', gap: 9, background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 7, color: 'var(--tx-2)', cursor: 'pointer' }}>
                  <Icon name="calendar" size={16} style={{ color: 'var(--tx-3)' }} />
                  <span style={{ fontSize: 12.5, fontWeight: 500 }}>{formatSelectedDate(selectedDate)}</span>
                  <Icon name="chevdown" size={14} style={{ marginLeft: 'auto', color: 'var(--tx-3)' }} />
                </button>
                <input ref={dateInputRef} type="date" value={selectedDate} onChange={event => {
                  const value = event.target.value;
                  setSelectedDate(value); setSelectedId(null);
                  if (value) { setDay(new Date(`${value}T00:00:00`)); setAllDays(false); } else setAllDays(true);
                }} style={{ position: 'absolute', width: 1, height: 1, opacity: 0, pointerEvents: 'none' }} />
              </div>

              {/* SEVERITY */}
              <select value={severityFilter} onChange={event => { setSeverityFilter(event.target.value); setSelectedId(null); }} style={{ height: 42, padding: '0 13px', background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 7, color: 'var(--tx-2)', fontSize: 12.5, outline: 'none', cursor: 'pointer' }}>
                <option value="all">All Severities</option>
                <option value="critical">Critical</option>
                <option value="high">High</option>
                <option value="medium">Medium</option>
                <option value="low">Low</option>
              </select>

              {/* SEARCH */}
              <div style={{ height: 42, display: 'flex', alignItems: 'center', gap: 9, padding: '0 13px', background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 7 }}>
                <Icon name="search" size={16} style={{ color: 'var(--tx-3)' }} />
                <input value={search} onChange={event => setSearch(event.target.value)} placeholder={GATE ? "Search alerts…" : "Search notifications..."} style={{ flex: 1, minWidth: 0, border: 'none', outline: 'none', background: 'transparent', color: 'var(--tx)', fontSize: 12.5 }} />
              </div>
            </div>

            {/* CLEAR DATE */}
            {selectedDate && (
              <div style={{ margin: '-7px 0 12px' }}>
                <button type="button" onClick={() => { setSelectedDate(''); setSelectedId(null); setAllDays(true); }} style={{ padding: 0, border: 'none', background: 'transparent', color: 'var(--ac)', fontSize: 11, cursor: 'pointer' }}>Clear date filter</button>
              </div>
            )}

            {/* NOTIFICATION LIST */}
            <div style={{ flex: 1, overflowY: 'auto', minHeight: 0, display: 'flex', flexDirection: 'column', gap: 8, paddingRight: 6  }}>
              {filtered.length === 0 ? (
                <div style={{ minHeight: 420, display: 'flex', flexDirection: 'column', alignItems: 'center', justifyContent: 'center', gap: 9, background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: 9, color: 'var(--tx-3)' }}>
                  <Icon name="bell" size={27} />
                  <span style={{ fontSize: 12 }}>{GATE ? 'No alerts. Every camera is online and every visit is in order.' : 'No notifications found.'}</span>
                </div>
              ) : filtered.map(notification => (
                <NotifRow key={notification.id} n={notification} active={selectedId === notification.id} onClick={() => setSelectedId(notification.id)} />
              ))}
            </div>
          </div>

        {/* DETAILS — ONLY AFTER CLICK */}
          {selected && (
            <div style={{ position: 'sticky', top: 30, alignSelf: 'start', maxHeight: 'calc(100vh - 60px)', overflowY: 'auto', paddingRight: 4 }}>
              <NotifDetail n={selected} onClose={() => setSelectedId(null)} onAcknowledge={onAcknowledge} operator={operator} onLocked={onLocked} />
            </div>
          )}
        </div>
      </div>
    );
  }

  /* ============================================================
     EXPORTS
     ============================================================ */
  Object.assign(window, { Notifications, NotifRow, NotifDetail });
})();
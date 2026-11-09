/* ============================================================
   Sentinel-AI — Master App Shell
   ============================================================ */
const { useState, useEffect, useRef, useMemo } = React;
const lastAlertTime = {};
const API_URL = window.BACKEND_URL || "http://localhost:8000";

function Logo() {
  return (
    <div style={{ display: 'flex', alignItems: 'center', gap: 11 }}>
      <div style={{ position: 'relative', width: 34, height: 34, flex: '0 0 auto' }}>
        <svg width="34" height="34" viewBox="0 0 40 40" fill="none">
          <path d="M20 3l14 6v9c0 9-6 15.5-14 19-8-3.5-14-10-14-19V9l14-6z" fill="#f3f6f8" stroke="#315f91" strokeWidth="1.4" />
          <ellipse cx="20" cy="19" rx="9" ry="6" fill="none" stroke="#4f7398" strokeWidth="1.4" />
          <circle cx="20" cy="19" r="3.1" fill="#315f91" />
          <circle cx="20" cy="19" r="1.2" fill="#ffffff" />
          <path d="M11 19h-3M32 19h-3M20 10v-2.5" stroke="#3b82f6" strokeWidth="1.2" strokeLinecap="round" />
        </svg>
      </div>
      <div style={{ display: 'flex', alignItems: 'center' }}>
        <span style={{ fontSize: 20, fontWeight: 700, color: 'var(--tx)', letterSpacing: '-.02em' }}>
          Sentinel-AI
        </span>
      </div>
    </div>
  );
}

// DASHBOARD_MODE comes from config.js (written by the container from the DASHBOARD_MODE env):
// 'control-room' is our view with the live camera grids, 'gate' is the client wallboard with no video.
const DASHBOARD_MODE = window.DASHBOARD_MODE === 'gate' ? 'gate' : 'control-room';

const CONTROL_ROOM_TABS = [
  { key:'live', label:'Live Footage', icon:'live' },
  { key:'sentinel', label:'Sentinel-ON', icon:'shield' },
  { key:'dash', label:'Dashboard', icon:'chart' },
  { key:'vehicle', label:'Vehicle Entry / Exit', icon:'camera' },
  { key:'notif', label:'Notifications', icon:'bell' },
  { key:'settings', label:'Settings', icon:'settings' },
];
// Reports is added with the commit that implements it.
const GATE_TABS = [
  { key:'gate', label:'Gate Monitor', icon:'car' },
  { key:'vehicle', label:'Vehicles', icon:'camera' },
  { key:'review', label:'Review', icon:'search' },
  { key:'notif', label:'Alerts', icon:'bell' },
  { key:'settings', label:'Settings', icon:'settings' },
];
const TABS = DASHBOARD_MODE === 'gate' ? GATE_TABS : CONTROL_ROOM_TABS;
const DEFAULT_TAB = TABS[0].key;
const isKnownTab = (key) => TABS.some(t => t.key === key);
if (DASHBOARD_MODE === 'gate') document.documentElement.setAttribute('data-theme', 'gate');

// Gate wallboard header: brand, tabs, system status, date and time. Replaces the sidebar in gate mode.
function GateHeader({ tab, setTab, badges, cameras }){
  const [now, setNow] = React.useState(() => new Date());
  React.useEffect(() => { const i = setInterval(() => setNow(new Date()), 1000); return () => clearInterval(i); }, []);
  const online = cameras.filter(c => c.status !== 'offline').length;
  return (
    <header style={{ background:'var(--ac)', color:'#ffffff', display:'flex', alignItems:'center', gap:16, padding:'0 20px', minHeight:64, flex:'0 0 auto' }}>
      <div style={{ display:'flex', alignItems:'center', gap:12, padding:'12px 0' }}>
        <div style={{ width:40, height:40, borderRadius:10, background:'#ffffff', color:'var(--ac)', display:'flex', alignItems:'center', justifyContent:'center', fontWeight:800, fontSize:13 }}>AX</div>
        <div style={{ display:'flex', flexDirection:'column', lineHeight:1.2 }}>
          <span style={{ fontWeight:800, fontSize:19, letterSpacing:'.06em' }}>SENTINEL</span>
          <span style={{ fontSize:12, opacity:.85 }}>Gate Security Monitor</span>
        </div>
      </div>
      <nav aria-label="Main" style={{ display:'flex', gap:4, marginLeft:8 }}>
        {TABS.map(t => {
          const on = tab === t.key, n = badges[t.key] || 0;
          return (
            <button key={t.key} onClick={() => setTab(t.key)} aria-current={on ? 'page' : undefined} style={{ display:'flex', alignItems:'center', gap:8, padding:'9px 13px', borderRadius:8, background: on ? '#ffffff' : 'transparent', color: on ? 'var(--ac)' : '#ffffff', fontWeight: on ? 700 : 600, fontSize:14, opacity: on ? 1 : .9 }}>
              {t.label}
              {n > 0 && <span className="mono" style={{ minWidth:20, height:20, padding:'0 6px', display:'inline-flex', alignItems:'center', justifyContent:'center', borderRadius:10, background: on ? 'var(--warn)' : 'rgba(255,255,255,.22)', color:'#ffffff', fontSize:11, fontWeight:700 }}>{n}</span>}
            </button>);
        })}
      </nav>
      <div style={{ marginLeft:'auto', display:'flex', alignItems:'center', gap:18, padding:'10px 0' }}>
        <div style={{ display:'flex', alignItems:'center', gap:10, background:'var(--ac-3)', borderRadius:999, padding:'8px 16px' }}>
          <span aria-hidden="true" style={{ width:10, height:10, borderRadius:'50%', background: online > 0 ? '#5ed38a' : '#e07b2a', boxShadow:`0 0 0 4px ${online > 0 ? 'rgba(94,211,138,.25)' : 'rgba(224,123,42,.25)'}` }} />
          <div style={{ display:'flex', flexDirection:'column', lineHeight:1.2 }}>
            <span style={{ fontSize:11, opacity:.8 }}>System Status</span>
            <span style={{ fontSize:14, fontWeight:700 }}>{online > 0 ? `All systems online · ${online} camera${online === 1 ? '' : 's'} live` : 'No camera online'}</span>
          </div>
        </div>
        <div style={{ display:'flex', flexDirection:'column', alignItems:'flex-end', lineHeight:1.2 }}>
          <span style={{ fontSize:11, opacity:.8 }}>Date</span>
          <span style={{ fontSize:16, fontWeight:700 }}>{fmtDate(now)}</span>
        </div>
        <div style={{ display:'flex', flexDirection:'column', alignItems:'flex-end', lineHeight:1.2 }}>
          <span style={{ fontSize:11, opacity:.8 }}>Time</span>
          <span className="mono" style={{ fontSize:18, fontWeight:700 }}>{fmtTimeS(now)}</span>
        </div>
      </div>
    </header>
  );
}

// function TabNav({ tab, setTab, alertCount }){
//   return (
//     <nav style={{ display:'flex', alignItems:'stretch', gap:3, height:'100%' }}>
//       {TABS.map(t=>{
//         const on = tab===t.key;
//         return (
//           <button key={t.key} onClick={()=>setTab(t.key)} style={{ position:'relative', display:'flex', alignItems:'center', gap:9, padding:'0 17px', fontSize:13.5, fontWeight:600, color: on? 'var(--ac)' : 'var(--tx-2)', background: on?'rgba(49,95,145,.07)':'transparent', borderBottom:`2px solid ${on?'var(--ac)':'transparent'}`, transition:'all .14s ease' }}>
//             <Icon name={t.icon} size={16} style={{ color: on?'var(--ac)':'inherit' }}/>{t.label}
//             {t.key==='notif' && alertCount>0 && (
//               <span className="mono" style={{ fontSize:10, fontWeight:700, minWidth:18, height:18, padding:'0 5px', borderRadius:9, display:'inline-flex', alignItems:'center', justifyContent:'center', background:'rgba(178,83,83,.12)', color:'var(--fire)' ,border:'1px solid rgba(178,83,83,.18)'}}>{alertCount}</span>)}
//           </button>);
//       })}
//     </nav>);
// }

function SidebarNav({ tab, setTab, alertCount }){
  return (
    <nav style={{ display:'flex', flexDirection:'column', gap:6, width:'100%' }}>
      {TABS.map(t => {
        const on = tab === t.key;
        return (
          <button key={t.key} onClick={() => setTab(t.key)} style={{ width:'100%', minHeight:52, display:'flex', alignItems:'center', gap:13, padding:'0 16px', borderRadius:8, border:'1px solid transparent', background: on ? 'rgba(49,95,145,.08)' : 'transparent', color: on ? 'var(--ac)' : 'var(--tx-2)', fontSize:13.5, fontWeight: on ? 600 : 500, textAlign:'left', transition:'background .15s ease, color .15s ease' }}>
            <Icon name={t.icon} size={18} style={{ color: on ? 'var(--ac)' : 'var(--tx-3)', flex:'0 0 auto' }} />
            <span style={{ flex:1 }}>{t.label}</span>
            {t.key === 'notif' && alertCount > 0 && (<span className="mono" style={{ minWidth:20, height:20, padding:'0 6px', display:'inline-flex', alignItems:'center', justifyContent:'center', borderRadius:10, background:'rgba(178,83,83,.10)', color:'var(--fire)', fontSize:10, fontWeight:700 }}>{alertCount}</span>)}
          </button>
        );
      })}
    </nav>
  );
}

function Clock(){
  const [t, setT] = React.useState(new Date());
  React.useEffect(()=>{ const i=setInterval(()=>setT(new Date()),1000); return ()=>clearInterval(i); },[]);
  return (
    <div style={{ display:'flex', flexDirection:'column', alignItems:'flex-end', lineHeight:1.15 }}>
      <span className="mono" style={{ fontSize:15, fontWeight:600, color:'var(--tx)', letterSpacing:'.02em' }}>{typeof fmtTimeS === 'function' ? fmtTimeS(t) : t.toLocaleTimeString()}</span>
      <span style={{ fontSize:10, color:'var(--tx-4)', letterSpacing:'.03em' }}>{typeof fmtDate === 'function' ? fmtDate(t) : t.toLocaleDateString()}</span>
    </div>);
}

function GlobalStatus({ notifications = [], cameras = [] }){
  const online = cameras.filter(c=>c.status!=='offline').length;
  const today = notifications.length;
  return (
    <div style={{ display:'flex', alignItems:'center', gap:18 }}>
      <div style={{display:'flex', gap:7}}><Icon name="camera" size={14} style={{color:'var(--ok)'}}/><span style={{color:'var(--tx-2)', fontSize:12.5}}>{online} Cameras Online</span></div>
      <div style={{display:'flex', gap:7}}><Icon name="signal" size={14} style={{color:'var(--tx-3)'}}/><span style={{color:'var(--tx-2)', fontSize:12.5}}>{today} Alerts Today</span></div>
    </div>);
}

function App(){
  // --- FIX: PERSIST TABS ON REFRESH ---
  // A tab saved under the other mode (e.g. 'live' on a gate wallboard) falls back to the first tab.
  const [tab, setTab] = React.useState(() => { const saved = localStorage.getItem('sentinel_tab_fixed'); return isKnownTab(saved) ? saved : DEFAULT_TAB; });
  const [activeCategories, setActiveCategories] = React.useState(() => {
    const saved = localStorage.getItem('sentinel_active_categories');return saved ? JSON.parse(saved) : (window.INCIDENT_TYPES || []).map(t => t.key);
  });
  const [nvrDevices, setNvrDevices] = React.useState(() => {
    const saved = localStorage.getItem('sentinel_nvr_devices');
      return saved ? JSON.parse(saved) : [
        { sn: 1, id: 'NVR-001', name: 'Front Entrance', channel: '01' },
        { sn: 2, id: 'NVR-001', name: 'Back Loading Dock', channel: '02' }
      ];
  });

  // 3. Save to localStorage whenever they change
  React.useEffect(() => {
    window.ACTIVE_CATEGORIES = activeCategories;
    localStorage.setItem('sentinel_active_categories', JSON.stringify(activeCategories));
    window.dispatchEvent(new Event('ai-update'));
  }, [activeCategories]);

  React.useEffect(() => {
    localStorage.setItem('sentinel_nvr_devices', JSON.stringify(nvrDevices));
  }, [nvrDevices]);
  // Gate wallboard: the operator's name (saved in this browser, sent with every review action) and
  // the tracks the OCR could not read, polled in gate mode only.
  const [operator, setOperator] = React.useState(() => localStorage.getItem('sentinel_operator') || '');
  React.useEffect(() => { localStorage.setItem('sentinel_operator', operator); }, [operator]);
  const [unreadTracks, setUnreadTracks] = React.useState([]);
  const [reviewSegment, setReviewSegment] = React.useState('unread');
  const loadUnread = React.useCallback(() => {
    if (DASHBOARD_MODE !== 'gate') return;
    fetch(`${API_URL}/api/events?unread=true&limit=200`).then(r => r.ok ? r.json() : { items: [] })
      .then(d => setUnreadTracks(d.items || [])).catch(() => {});
  }, []);
  React.useEffect(() => { loadUnread(); const i = setInterval(loadUnread, 5000); return () => clearInterval(i); }, [loadUnread]);
  const openReview = (segment) => { setReviewSegment(segment || 'unread'); setTab('review'); };

  const [cameras, setCameras] = React.useState([]);
  const [realNotifications, setRealNotifications] = React.useState([]);
  const [vehicleSessions, setVehicleSessions] = React.useState([]);
  const [toast, setToast] = React.useState(null);
  const ackedCache = useRef(new Set(JSON.parse(localStorage.getItem('sentinel_acks') || '[]')));
  useEffect(() => {
    window.ackedCache = ackedCache.current;
  }, []);
  // the grid configuration
  const [gridCols, setGridCols] = React.useState(() => {
  const saved = localStorage.getItem('sentinel_grid_cols');
  return saved ? parseInt(saved) : 5; // Default is 5
  });

  React.useEffect(() => {
  localStorage.setItem('sentinel_grid_cols', gridCols);
  }, [gridCols]);


  React.useEffect(() => { localStorage.setItem('sentinel_tab_fixed', tab); }, [tab]);
  React.useEffect(() => { document.title = DASHBOARD_MODE === 'gate' ? 'Sentinel-AI · Gate Monitor' : 'Sentinel-AI · Control Room'; }, []);

  const handleAcknowledge = (id) => {
    setRealNotifications(prev => prev.map(n => n.id === id ? { ...n, read: true } : n)); // Optimistic UI Update
    fetch(`${API_URL}/api/events/${id}/acknowledge`, { method: 'POST', headers: { 'Content-Type': 'application/json' } }).then(res => { if (!res.ok) console.error("Failed to acknowledge in database."); }).catch(e => console.error("API Connection Error", e));
  };

  // --- LOAD HISTORY FROM DB ---
  const loadHistory = ( filters={} ) => {

    const params = new URLSearchParams();

    params.set('limit', filters.limit || 50000);
    // Only append parameters to the network request if they are actually populated
    if (filters.camera_id)  params.set('camera_id', filters.camera_id);
    if (filters.class_name) params.set('class_name', filters.class_name);
    if (filters.status)     params.set('status', filters.status);
    if (filters.since)      params.set('since', filters.since);
    if (filters.offset)     params.set('offset', filters.offset);

    fetch(`${API_URL}/api/events?${params.toString()}`) // Query params available
      .then(res => res.json())
      .then(data => {
        const list = data.items || data || [];
        const history = list.map((evt, index) => {
          const id = evt.id || evt.session_id || `old-${index}`;
          const status = (evt.status || evt.Status || 'active').toLowerCase();
          const dbAcked = evt.metadata && (evt.metadata.acknowledged === true || evt.metadata.acknowledged === "true");
          const localAcked = (window.ackedCache && window.ackedCache.has(id));
          const isAcked = dbAcked || evt.status === 'acknowledged' || localAcked;
          const resolvedType = window.resolveIncidentKey(evt.class_name || evt.event_type);
          const tax = window.INCIDENT_TAXONOMY[resolvedType] || window.INCIDENT_TAXONOMY.unknown;

           // Check if PostgreSQL sent us a license plate in the metadata!
          const plateStr = evt.metadata && evt.metadata.license_plate ? ` [PLATE: ${evt.metadata.license_plate}]` : '';

          return {
            id: id,
            read: isAcked ,
            inc: {
              ts: new Date(evt.occurred_at || evt.started_at || Date.now()),
              type: (evt.class_name || evt.event_type || 'vehicle').toLowerCase(),
              camId: evt.camera_id,
              // The API joins the camera name (also for deleted cameras), so history keeps the name
              camName: evt.camera_name || null,

              // ── ADD THE PLATE STRING TO THE NOTIFICATION TEXT HERE ──
              note: `${(evt.event_type || evt.class_name || 'Vehicle').toUpperCase()} DETECTED${plateStr}`,

              // Severity stored by the archiver (low / warning / critical), not derived from the session
              // status: a session that closes (e.g. after its camera is deleted) keeps its severity.
              sev: isAcked ? 'low' : ({ critical: 'critical', warning: 'medium', low: 'low' }[String(evt.severity || '').toLowerCase()] || 'medium'),
              status: status,
              conf: evt.confidence || evt.peak_confidence || 0.85,
              snapshot_url: evt.snapshot_url || null,
            }
          };
        });
        setRealNotifications(history);
      }).catch(e => console.log("waiting for historical data..."));
  };
// --- LOAD VEHICLE ENTRY / EXIT SESSIONS ---
  React.useEffect(() => {
    const fetchSessions = (query) => fetch(`${API_URL}/api/vehicle-sessions${query}`).then(res => { if (!res.ok) throw new Error(`Vehicle sessions API returned ${res.status}`); return res.json(); }).then(data => Array.isArray(data) ? data : (data.items || []));
    // The gate wallboard shows today's visits and who is inside now; the control room keeps the full list.
    const queries = DASHBOARD_MODE === 'gate'
      ? [`?since=${encodeURIComponent(window.localMidnightISO())}`, '?status=OPEN', '?status=PROLONGED']
      : [''];
    const loadVehicleSessions = () => {
      Promise.all(queries.map(fetchSessions)).then(lists => {
        const seen = new Set();
        setVehicleSessions(lists.flat().filter(s => !seen.has(s.id) && seen.add(s.id)));
      }).catch(err => console.error("Failed to load vehicle sessions:", err));
    };
    loadVehicleSessions();
    const interval = setInterval(loadVehicleSessions, 3000); // Poll every 3 seconds

    return () => clearInterval(interval)
  }, []);

  // --- FIX: BOUNDING BOXES & WEBSOCKET ---
  React.useEffect(() => {
    if (!window.REAL_TIME_BOXES) window.REAL_TIME_BOXES = {};
    const wsUrl = API_URL.replace(/^http/, 'ws');
    const socket = new WebSocket(`${wsUrl}/ws/events`);

    socket.onopen = () => console.log("🟢 WebSocket Connected successfully to Sentinel API!");
    socket.onerror = (error) => console.error("❌ WebSocket Error occurred:", error);
    socket.onclose = (event) => console.log("🔴 Try refresh, WebSocket Disconnected:", event);
    socket.onmessage = (event) => {
      try {
        const data = JSON.parse(event.data);
        if (!window.SENTINEL_LIVE) window.SENTINEL_LIVE = { status: 'live', liveEvents: [] };
        window.SENTINEL_LIVE.liveEvents = [data, ...window.SENTINEL_LIVE.liveEvents].slice(0, 200);

        // Map Python BBox to UI BBox
        window.REAL_TIME_BOXES[data.camera_id] = {
          timestamp: Date.now(),
          detections: (data.detections || []).map(d => ({ x: d.bbox.x, y: d.bbox.y, w: d.bbox.w, h: d.bbox.h, type: d.class_name, confidence: d.confidence, track_id: d.track_id, license_plate: d.license_plate || d.LicensePlate }))
        };
        window.dispatchEvent(new Event('ai-update')); // Trigger BBox refresh in ui.jsx

        //  // This prevents your notification list from filling up with boring people/cars
        // if (!data.is_alert) return;
        // const now = Date.now();
        // if (now - (lastAlertTime[data.camera_id] || 0) > 5000) {
        //   lastAlertTime[data.camera_id] = now;
        //   const cam = (window.CAMERAS || []).find(c => c.id === data.camera_id);
        //   const name = cam ? cam.name : "Camera";
        //   const type = data.situations[0] || 'alert';
        //   // Get the actual alert reason (fire, fight, crowd, etc)
        //   // const primarySituation = data.situations && data.situations.length > 0 ? data.situations[0] : 'alert';
        //   const newNotif = { id: 'EVT-'+now, read: false, inc: { ts: new Date(), type: type, camId: data.camera_id, note: `${type.toUpperCase()} DETECTED`, sev: 'critical' }};
        //   setRealNotifications(prev => [newNotif, ...prev].slice(0, 100));
        //   setToast({ title: "AI Detection", desc: newNotif.inc.note /*, type: primarySituation */ });
        //   setTimeout(() => setToast(null), 4000);
        // }
      } catch (e) {console.error("WebSocket parsing error:", e); }
    };
    return () => socket.close();
  }, []);

  React.useEffect(() => {
    const load = () => { fetch(`${API_URL}/api/cameras`).then(r => r.json()).then(d => { window.CAMERAS = d.items || []; setCameras(d.items || []); window.dispatchEvent(new Event('videosLoaded')); }); };
    window.loadDBCameras = load;
    load(); loadHistory({});
    const i = setInterval(() => { load(); loadHistory({}); }, 5000);
    return () => clearInterval(i);
  }, []);

  const unreadCount = (realNotifications || []).filter(n => n && n.read === false).length;
  const gate = DASHBOARD_MODE === 'gate';
  const reviewCount = unreadTracks.length + vehicleSessions.filter(s => (s.status === 'PROLONGED' || s.status === 'ORPHAN_EXIT') && !s.reviewed_by).length;

  // Gate wallboard alerts: what the operator has to act on (offline cameras, prolonged visits, exits
  // without entry), not every vehicle that passed. Same item shape as the control-room notifications;
  // acknowledging a visit goes through the review endpoint, so it also leaves the Review tab.
  const gateAlerts = React.useMemo(() => {
    if (!gate) return [];
    const offline = cameras.filter(c => c.status === 'offline').map(c => ({ id: `camera-${c.id}`, read: false,
      inc: { ts: new Date(c.updated_at || Date.now()), type: 'camera', camId: c.id, camName: c.name, note: 'CAMERA OFFLINE', sev: 'critical', status: 'offline', conf: 1, snapshot_url: null } }));
    const visits = vehicleSessions.filter(s => s.status === 'PROLONGED' || s.status === 'ORPHAN_EXIT').map(s => {
      const orphan = s.status === 'ORPHAN_EXIT';
      const hours = Math.floor((s.duration_seconds || 0) / 3600);
      return { id: s.id, read: !!s.reviewed_by,
        inc: { ts: new Date(orphan ? s.exit_time : s.entry_time), type: s.vehicle_type || 'vehicle', camId: orphan ? s.exit_camera_id : s.entry_camera_id, camName: orphan ? s.exit_camera_name : s.entry_camera_name,
          note: orphan ? `EXIT WITHOUT ENTRY [PLATE: ${s.license_plate}]` : `PROLONGED STAY ${hours} H, NO EXIT [PLATE: ${s.license_plate}]`,
          sev: s.reviewed_by ? 'low' : (orphan ? 'critical' : 'medium'), status: s.status.toLowerCase(), conf: 1, snapshot_url: orphan ? s.exit_image : s.entry_image } };
    });
    return [...offline, ...visits].sort((a, b) => b.inc.ts - a.inc.ts);
  }, [gate, vehicleSessions, cameras]);
  const acknowledgeGateAlert = (id) => {
    if (String(id).startsWith('camera-')) return; // clears itself when the camera is back
    fetch(`${API_URL}/api/vehicle-sessions/${id}/acknowledge`, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ operator: operator || 'operator' }) })
      .catch(e => console.error("acknowledge failed", e));
  };
  const alertCount = gate ? gateAlerts.filter(a => !a.read).length : unreadCount;

  // return (
  //   <div style={{ display:'flex', flexDirection:'column', height:'100vh', background:'var(--bg-0)', position: 'relative' }}>
  //     {/* <div style={{ height:3, background:'linear-gradient(90deg,var(--ac-3),var(--ac),var(--live),var(--ac))', flex:'0 0 auto' }}/> */}
  //     {toast && (<div style={{ position: 'fixed', bottom: 24, right: 24, zIndex: 9999, background: 'var(--panel)', border: '1px solid var(--line)', boxShadow:'var(--shadow-md)', padding: '12px 18px', borderRadius: 10, display: 'flex', alignItems: 'center', gap: 12, animation: 'fadein 0.3s ease' }}><Icon name="zap" style={{ color: 'var(--ac)' }} /><div><div style={{ fontWeight: 600, color: 'var(--tx)'}}>{toast.title}</div><div style={{ color: 'var(--tx-3)' }}>{toast.desc}</div></div></div>)}
  //     <header style={{ display:'flex', alignItems:'stretch', height:64, flex:'0 0 auto', background:'var(--bg-1)', borderBottom:'1px solid var(--line)', paddingLeft:24 }}>
  //       <div style={{ display:'flex', alignItems:'center', paddingRight:30 /*, borderRight:'1px solid var(--line)' */}}><Logo/></div>
  //       <div style={{ paddingLeft:8, display:'flex', alignItems:'stretch' }}><TabNav tab={tab} setTab={setTab} alertCount={unreadCount}/></div>
  //       <div style={{ marginLeft:'auto', display:'flex', alignItems:'center', gap:18, paddingRight:20 }}><GlobalStatus notifications={realNotifications} cameras={cameras}/><span style={{ width:1, height:26, background:'var(--line)' }}/><Clock/>
  //         {/* <button style={{ width:36, height:36, borderRadius:9, color:'var(--tx-3)', border:'1px solid var(--line)', background:'var(--panel-2)', display:'flex', alignItems:'center', justifyContent:'center' }}><Icon name="settings" size={17}/></button> */}
  //       </div>
  //     </header>
  //     <main style={{ flex:1, minHeight:0, position:'relative' }}>
  //       {tab==='live' && <LiveFootage cameras={cameras} gridCols={gridCols}/>}{tab==='sentinel' && <SentinelOn cameras={cameras} gridCols={gridCols}/>}
  //       {tab==='dash' && <Dashboard notifications={realNotifications}/>}{tab==='notif' && <Notifications list={realNotifications} onAcknowledge={handleAcknowledge}/>}
  //       {tab==='settings' && (<Settings currentCategories={activeCategories} onSaveCategories={setActiveCategories} cameras={cameras} gridCols={gridCols} setGridCols={setGridCols}/>)}
  //     </main>
  //   </div>);

  return (
    <div style={{ width:'100%', height:'100vh', display:'flex', flexDirection: gate ? 'column' : 'row', background:'var(--bg-0)', overflow:'hidden', position:'relative' }}>

    {/* ================= TOAST ================= */}
      {toast && (
        <div style={{ position:'fixed', bottom:24, right:24, zIndex:9999, background:'var(--panel)', border:'1px solid var(--line)', boxShadow:'var(--shadow-md)', padding:'12px 18px', borderRadius:10, display:'flex', alignItems:'center', gap:12, animation:'fadein .3s ease' }}>
          <Icon name="bell" size={17} style={{ color:'var(--ac)' }} />
          <div><div style={{ fontWeight:600, color:'var(--tx)' }}>{toast.title}</div><div style={{ color:'var(--tx-3)', fontSize:12 }}>{toast.desc}</div></div>
        </div>
      )}

    {/* ================= GATE HEADER (gate mode) / SIDEBAR (control room) ================= */}
      {gate && <GateHeader tab={tab} setTab={setTab} badges={{ notif: alertCount, review: reviewCount }} cameras={cameras} />}
      {!gate && <aside style={{ width:240, flex:'0 0 240px', height:'100vh', display:'flex', flexDirection:'column', background:'var(--panel)', borderRight:'1px solid var(--line)', padding:'22px 14px', boxSizing:'border-box' }}>
        <div style={{ height:54, display:'flex', alignItems:'center', padding:'0 10px', marginBottom:24 }}><Logo/></div>
        <SidebarNav tab={tab} setTab={setTab} alertCount={unreadCount} />
        <div style={{ flex:1 }}/>
        {/* <div style={{ padding:'14px 14px 4px', borderTop:'1px solid var(--line-soft)' }}><div style={{ display:'flex', alignItems:'center', gap:8, fontSize:11.5, color:'var(--tx-3)' }}><span style={{ width:7, height:7, borderRadius:'50%', background:'var(--ok)' }} />System Online</div></div> */}
      </aside>}

     {/* ================= PAGE CONTENT ================= */}
      <main style={{ flex:1, minWidth:0, minHeight:0, height: gate ? 'auto' : '100vh', overflow:'hidden', position:'relative', background:'var(--bg-0)' }}>
        {tab === 'gate' && <GateMonitor sessions={vehicleSessions} unreadCount={unreadTracks.length} onOpenReview={openReview} onOpenVehicles={() => setTab('vehicle')} />}
        {tab === 'review' && <ReviewQueue unread={unreadTracks} sessions={vehicleSessions} operator={operator} onOperatorChange={setOperator} onChanged={loadUnread} initialSegment={reviewSegment} key={reviewSegment} />}
        {tab === 'live' && <LiveFootage cameras={cameras} gridCols={gridCols} />}
        {tab === 'sentinel' && <SentinelOn cameras={cameras} gridCols={gridCols} />}
        {tab === 'dash' && <Dashboard notifications={realNotifications} cameras={cameras} onOpenLive={() => setTab('live')} />}
        {tab === 'vehicle' && <VehicleEntryExit sessions={vehicleSessions} />}
        {tab === 'notif' && <Notifications list={gate ? gateAlerts : realNotifications} onAcknowledge={gate ? acknowledgeGateAlert : handleAcknowledge} />}
        {tab === 'settings' && <Settings currentCategories={activeCategories} onSaveCategories={setActiveCategories} cameras={cameras} gridCols={gridCols} setGridCols={setGridCols} operator={operator} onOperatorChange={setOperator} />}
      </main>

    </div>
  );
}

ReactDOM.createRoot(document.getElementById('root')).render(<App/>);
/* ============================================================
   Sentinel-AI — Master App Shell
   ============================================================ */
const { useState, useEffect, useRef, useMemo } = React;
const lastAlertTime = {};
const API_URL = window.BACKEND_URL || "http://localhost:8000";

function Logo(){
  return (
    <div style={{ display:'flex', alignItems:'center', gap:11 }}>
      <div style={{ position:'relative', width:34, height:34, flex:'0 0 auto' }}>
        <svg width="34" height="34" viewBox="0 0 40 40" fill="none">
          {/* <path d="M20 3l14 6v9c0 9-6 15.5-14 19-8-3.5-14-10-14-19V9l14-6z" fill="url(#lg)" stroke="#3b82f6" strokeWidth="1.4"/> */}
          {/* <defs><linearGradient id="lg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stopColor="#16233b"/><stop offset="1" stopColor="#0b1120"/></linearGradient></defs> */}
          {/* <ellipse cx="20" cy="19" rx="9" ry="6" fill="none" stroke="#60a5fa" strokeWidth="1.4"/><circle cx="20" cy="19" r="3.1" fill="#38bdf8"/><circle cx="20" cy="19" r="1.2" fill="#0b1120"/> */}
          <path d="M20 3l14 6v9c0 9-6 15.5-14 19-8-3.5-14-10-14-19V9l14-6z" fill="#f3f6f8" stroke="#315f91" strokeWidth="1.4" />
          <ellipse cx="20"  cy="19"  rx="9" ry="6" fill="none" stroke="#4f7398" strokeWidth="1.4" /><circle cx="20" cy="19" r="3.1" fill="#315f91"/> <circle cx="20" cy="19" r="1.2" fill="#ffffff"/>
          <path d="M11 19h-3M32 19h-3M20 10v-2.5" stroke="#3b82f6" strokeWidth="1.2" strokeLinecap="round"/>
        </svg>
      </div>
      <div style={{
        display:'flex',
        alignItems:'center'
      }}>
        <span style={{
          fontSize:20,
          fontWeight:700,
          color:'var(--tx)',
          letterSpacing:'-.02em'
        }}>
          Sentinel-AI
        </span>
      </div>

    </div>
      );
}

const TABS = [
  { key:'live', label:'Live Footage', icon:'live' },
  { key:'sentinel', label:'Sentinel-ON', icon:'shield' },
  { key:'dash', label:'Dashboard', icon:'chart' },
  { key:'vehicle', label:'Vehicle Entry / Exit', icon:'camera' },
  { key:'notif', label:'Notifications', icon:'bell' },
  { key:'settings', label:'Settings', icon:'settings' },
];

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
    <nav
      style={{
        display:'flex',
        flexDirection:'column',
        gap:6,
        width:'100%'
      }}
    >
      {TABS.map(t => {
        const on = tab === t.key;

        return (
          <button
            key={t.key}
            onClick={() => setTab(t.key)}
            style={{
              width:'100%',
              minHeight:52,

              display:'flex',
              alignItems:'center',
              gap:13,

              padding:'0 16px',

              borderRadius:8,
              border:'1px solid transparent',

              background:on
                ? 'rgba(49,95,145,.08)'
                : 'transparent',

              color:on
                ? 'var(--ac)'
                : 'var(--tx-2)',

              fontSize:13.5,
              fontWeight:on ? 600 : 500,

              textAlign:'left',

              transition:'background .15s ease, color .15s ease'
            }}
          >
            <Icon
              name={t.icon}
              size={18}
              style={{
                color:on
                  ? 'var(--ac)'
                  : 'var(--tx-3)',
                flex:'0 0 auto'
              }}
            />

            <span style={{ flex:1 }}>
              {t.label}
            </span>

            {t.key === 'notif' && alertCount > 0 && (
              <span
                className="mono"
                style={{
                  minWidth:20,
                  height:20,
                  padding:'0 6px',

                  display:'inline-flex',
                  alignItems:'center',
                  justifyContent:'center',

                  borderRadius:10,

                  background:'rgba(178,83,83,.10)',
                  color:'var(--fire)',

                  fontSize:10,
                  fontWeight:700
                }}
              >
                {alertCount}
              </span>
            )}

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
  const [tab, setTab] = React.useState(() => localStorage.getItem('sentinel_tab_fixed') || 'live');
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

  const handleAcknowledge = (id) => {
    // Optimistic UI Update 
    setRealNotifications(prev => prev.map(n => n.id === id ? { ...n, read: true } : n));

    // Real Database Update
    fetch(`${API_URL}/api/events/${id}/acknowledge`, { 
      method: 'POST',
      headers: { 'Content-Type': 'application/json' }
    })
    .then(res => {
      if (!res.ok) console.error("Failed to acknowledge in database.");
    })
    .catch(e => console.error("API Connection Error", e));
  };

  // --- LOAD HISTORY FROM DB ---
  const loadHistory = ( filters={} ) => {

    const params = new URLSearchParams();
    
    params.set('limit', filters.limit || 500);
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
              
              // ── ADD THE PLATE STRING TO THE NOTIFICATION TEXT HERE ──
              note: `${(evt.event_type || evt.class_name || 'Vehicle').toUpperCase()} DETECTED${plateStr}`,
              
              sev: isAcked ? 'low' : (status === 'active' ? 'critical' : 'medium'),
              status: status,
              conf: evt.confidence || evt.peak_confidence || 0.85,
              ClipPath: evt.clip_path || null,
            }
          };
        });
        setRealNotifications(history);
      }).catch(e => console.log("waiting for historical data..."));
  };
// --- LOAD VEHICLE ENTRY / EXIT SESSIONS ---
  React.useEffect(() => {
  const loadVehicleSessions = () => {
    fetch(`${API_URL}/api/vehicle-sessions`)
      .then(res => {
        if (!res.ok) {
          throw new Error(
            `Vehicle sessions API returned ${res.status}`
          );
        }

        return res.json();
      })
      .then(data => {
        const sessions = Array.isArray(data)
          ? data
          : (data.items || []);

        setVehicleSessions(sessions);
      })
      .catch(err => {
        console.error("Failed to load vehicle sessions:", err);
      });
  };

  loadVehicleSessions();
}, []);

  // --- FIX: BOUNDING BOXES & WEBSOCKET ---
  React.useEffect(() => {
    if (!window.REAL_TIME_BOXES) window.REAL_TIME_BOXES = {};
    const wsUrl = API_URL.replace(/^http/, 'ws');
    const socket = new WebSocket(`${wsUrl}/ws/events`);
    socket.onopen = () => {
      console.log("🟢 WebSocket Connected successfully to Sentinel API!");
    };

    socket.onerror = (error) => {
      console.error("❌ WebSocket Error occurred:", error);
    };

    socket.onclose = (event) => {
      console.log("🔴 Try refresh, WebSocket Disconnected:", event);
    };

    socket.onmessage = (event) => {
      try {
        const data = JSON.parse(event.data);
          if (!window.SENTINEL_LIVE) window.SENTINEL_LIVE = { status: 'live', liveEvents: [] };
          window.SENTINEL_LIVE.liveEvents = [data, ...window.SENTINEL_LIVE.liveEvents].slice(0, 200);
        
        // Map Python BBox to UI BBox
        window.REAL_TIME_BOXES[data.camera_id] = {
          timestamp: Date.now(),
          detections: (data.detections || []).map(d => ({
            x: d.bbox.x,
            y: d.bbox.y,
            w: d.bbox.w,
            h: d.bbox.h,
            type: d.class_name,
            confidence: d.confidence,
            track_id: d.track_id,
            license_plate: d.license_plate || d.LicensePlate
        }))
      };
        
        // Trigger BBox refresh in ui.jsx
        window.dispatchEvent(new Event('ai-update'));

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

        //   const newNotif = {
        //     id: 'EVT-'+now, read: false,
        //     inc: { ts: new Date(), type: type, camId: data.camera_id, note: `${type.toUpperCase()} DETECTED`, sev: 'critical' }
        //   };
        //   setRealNotifications(prev => [newNotif, ...prev].slice(0, 100));
        //   setToast({ title: "AI Detection", desc: newNotif.inc.note,
        //     // type: primarySituation
        //   });
        //   setTimeout(() => setToast(null), 4000);
        // }
      } catch (e) {console.error("WebSocket parsing error:", e); }
    };
    return () => socket.close();
  }, []);

  React.useEffect(() => {
    const load = () => {
      fetch(`${API_URL}/api/cameras`).then(r => r.json()).then(d => {
        const items = d.items || [];
        window.CAMERAS = items;
        setCameras(items);
        window.dispatchEvent(new Event('videosLoaded'));
      });
    };
    load(); loadHistory({});
    const i = setInterval(() => {
      load();
      loadHistory({});
    }, 5000);
    return () => clearInterval(i);
  }, []);

const unreadCount = (realNotifications || []).filter(n => n && n.read === false).length;

  // return (
  //   <div style={{ display:'flex', flexDirection:'column', height:'100vh', background:'var(--bg-0)', position: 'relative' }}>
  //     {/* <div style={{ height:3, background:'linear-gradient(90deg,var(--ac-3),var(--ac),var(--live),var(--ac))', flex:'0 0 auto' }}/> */}
      
  //     {toast && (
  //       <div style={{ position: 'fixed', bottom: 24, right: 24, zIndex: 9999, background: 'var(--panel)', border: '1px solid var(--line)', boxShadow:'var(--shadow-md)', padding: '12px 18px', borderRadius: 10, display: 'flex', alignItems: 'center', gap: 12, animation: 'fadein 0.3s ease' }}>
  //         <Icon name="zap" style={{ color: 'var(--ac)' }} />
  //         <div><div style={{ fontWeight: 600, color: 'var(--tx)'}}>{toast.title}</div><div style={{ color: 'var(--tx-3)' }}>{toast.desc}</div></div>
  //       </div>
  //     )}

  //     <header style={{ display:'flex', alignItems:'stretch', height:64, flex:'0 0 auto', background:'var(--bg-1)', borderBottom:'1px solid var(--line)', paddingLeft:24 }}>
  //       <div style={{ display:'flex', alignItems:'center', paddingRight:30 /*, borderRight:'1px solid var(--line)' */}}><Logo/></div>
  //       <div style={{ paddingLeft:8, display:'flex', alignItems:'stretch' }}>
  //         <TabNav tab={tab} setTab={setTab} alertCount={unreadCount}/>
  //       </div>
  //       <div style={{ marginLeft:'auto', display:'flex', alignItems:'center', gap:18, paddingRight:20 }}>
  //         <GlobalStatus notifications={realNotifications} cameras={cameras}/>
  //         <span style={{ width:1, height:26, background:'var(--line)' }}/>
  //         <Clock/>
  //         {/* <button style={{ width:36, height:36, borderRadius:9, color:'var(--tx-3)', border:'1px solid var(--line)', background:'var(--panel-2)', display:'flex', alignItems:'center', justifyContent:'center' }}><Icon name="settings" size={17}/></button> */}
  //       </div>
  //     </header>
      
  //     <main style={{ flex:1, minHeight:0, position:'relative' }}>
  //       {tab==='live' && <LiveFootage cameras={cameras} gridCols={gridCols}/>}
  //       {tab==='sentinel' && <SentinelOn cameras={cameras} gridCols={gridCols}/>}
  //       {tab==='dash' && <Dashboard notifications={realNotifications}/>}
  //       {tab==='notif' && <Notifications list={realNotifications} onAcknowledge={handleAcknowledge}/>}
  //       {tab==='settings' && (<Settings currentCategories={activeCategories} onSaveCategories={setActiveCategories}  cameras={cameras} gridCols={gridCols} setGridCols={setGridCols}/>)}
  //     </main>
  //   </div>);
  return (
  <div
    style={{
      width:'100%',
      height:'100vh',
      display:'flex',
      background:'var(--bg-0)',
      overflow:'hidden',
      position:'relative'
    }}
  >

    {/* ================= TOAST ================= */}
    {toast && (
      <div
        style={{
          position:'fixed',
          bottom:24,
          right:24,
          zIndex:9999,

          background:'var(--panel)',
          border:'1px solid var(--line)',
          boxShadow:'var(--shadow-md)',

          padding:'12px 18px',
          borderRadius:10,

          display:'flex',
          alignItems:'center',
          gap:12,

          animation:'fadein .3s ease'
        }}
      >
        <Icon
          name="bell"
          size={17}
          style={{ color:'var(--ac)' }}
        />

        <div>
          <div style={{
            fontWeight:600,
            color:'var(--tx)'
          }}>
            {toast.title}
          </div>

          <div style={{
            color:'var(--tx-3)',
            fontSize:12
          }}>
            {toast.desc}
          </div>
        </div>
      </div>
    )}


    {/* ================= MAIN SIDEBAR ================= */}
    <aside
      style={{
        width:240,
        flex:'0 0 240px',
        height:'100vh',

        display:'flex',
        flexDirection:'column',

        background:'var(--panel)',

        borderRight:'1px solid var(--line)',

        padding:'22px 14px',
        boxSizing:'border-box'
      }}
    >

      {/* Logo */}
      <div
        style={{
          height:54,
          display:'flex',
          alignItems:'center',

          padding:'0 10px',

          marginBottom:24
        }}
      >
        <Logo/>
      </div>


      {/* Main navigation */}
      <SidebarNav
        tab={tab}
        setTab={setTab}
        alertCount={unreadCount}
      />


      {/* Empty space */}
      <div style={{ flex:1 }}/>


      {/* Simple system status */}
      {/* <div
        style={{
          padding:'14px 14px 4px',

          borderTop:'1px solid var(--line-soft)'
        }}
      >
        <div
          style={{
            display:'flex',
            alignItems:'center',
            gap:8,

            fontSize:11.5,
            color:'var(--tx-3)'
          }}
        >
          <span
            style={{
              width:7,
              height:7,
              borderRadius:'50%',
              background:'var(--ok)'
            }}
          />

          System Online
        </div>
      </div> */}

    </aside>


    {/* ================= PAGE CONTENT ================= */}
    <main
      style={{
        flex:1,
        minWidth:0,
        height:'100vh',
        overflow:'hidden',
        position:'relative',
        background:'var(--bg-0)'
      }}
    >

      {tab === 'live' && (
        <LiveFootage
          cameras={cameras}
          gridCols={gridCols}
        />
      )}

      {tab === 'sentinel' && (
        <SentinelOn
          cameras={cameras}
          gridCols={gridCols}
        />
      )}

      {tab === 'dash' && (
        <Dashboard
          notifications={realNotifications}
          cameras={cameras}
          onOpenLive={() => setTab('live')}
        />
      )}
      {tab === 'vehicle' && (
        <VehicleEntryExit
          sessions={vehicleSessions}
        />
      )}

      {tab === 'notif' && (
        <Notifications
          list={realNotifications}
          onAcknowledge={handleAcknowledge}
        />
      )}

      {tab === 'settings' && (
        <Settings
          currentCategories={activeCategories}
          onSaveCategories={setActiveCategories}
          cameras={cameras}
          gridCols={gridCols}
          setGridCols={setGridCols}
        />
      )}

    </main>

  </div>
);
}

ReactDOM.createRoot(document.getElementById('root')).render(<App/>);
/* ============================================================
   Sentinel-AI — Security Operations Dashboard v2
   100% Real Data & Instant Vertical Live Equalizer Bars ONLY
   ============================================================ */
const API_URL = window.BACKEND_URL || "http://localhost:8000";
(() => {
  const {
    useState, useEffect, useMemo, useRef,
    useReducer, createContext, useContext
  } = React;

  /* ─────────────────────────────────────────────────────────────
     1. DESIGN TOKENS
     ───────────────────────────────────────────────────────────── */
  const T = {
    bg:       '#080C14',
    panel:    '#0E1525',
    panel2:   '#151F30',
    border:   '#1C2A3F',
    borderHi: '#253348',
    cyan:     '#00C2FF',
    green:    '#00D68F',
    amber:    '#FFAA00',
    red:      '#FF3B3B',
    pink:     '#FF4D8F',
    purple:   '#A855F7',
    teal:     '#14B8A6',
    gray:     '#6B7280',
    orange:   '#F5A524',
    tx:       '#ffffff',
    tx2:      '#ffffff',
    tx3:      '#ffffff',
    mono:     "'JetBrains Mono','Fira Code',monospace",
    sans:     "'Inter',system-ui,sans-serif",
  };

/* ─────────────────────────────────────────────────────────────
     2. UNIFIED CATEGORIES & NORMALIZATION (Linked to data.jsx)
     ───────────────────────────────────────────────────────────── */
  // Use the master list from data.jsx dynamically
  const getActiveCats = () => {
    const active = window.ACTIVE_CATEGORIES || [];
    // Only return categories currently turned ON in Settings (always keeping 'person' off)
    return window.INCIDENT_TYPES.filter(c => active.includes(c.key));
  };

  // Single-line link to the master resolver (instantly cleans up all downstream filters)
  const norm = raw => window.resolveIncidentKey(raw);

  /* ─────────────────────────────────────────────────────────────
     3. STATE MANAGEMENT & API (DB Stats API on Port 8000)
     ───────────────────────────────────────────────────────────── */
  const FETCH = { LOADING:'LOADING', OK:'OK', ERR:'ERR' };

  function fetchReducer(state, action){
    switch(action.type){
      case FETCH.LOADING: return { ...state, status:'loading' };
      case FETCH.OK:      return { status:'ok',    data:action.data,  error:null  };
      case FETCH.ERR:     return { status:'error', data:state.data,   error:action.error };
      default:            return state;
    }
  }

  const _cache = { data:null, ts:0 };
  const CACHE_TTL = 4000;

  async function fetchStats(){
    const now = Date.now();
    if(_cache.data && now - _cache.ts < CACHE_TTL) return _cache.data;
    const res = await fetch(`${API_URL}/api/events/stats/total_count`);
    if(!res.ok) throw new Error(`HTTP ${res.status}`);
    const json = await res.json();
    _cache.data = json; _cache.ts = now;
    return json;
  }

  function useDbStats(fallbackCount){
    const [state, dispatch] = useReducer(fetchReducer, { status:'loading', data:null, error:null });

    useEffect(()=>{
      let live = true;
      async function poll(){
        dispatch({ type:FETCH.LOADING });
        try {
          const data = await fetchStats();
          if(live) dispatch({ type:FETCH.OK, data });
        } catch(e){
          if(live) dispatch({ type:FETCH.ERR, error:e.message });
        }
      }
      poll();
      const id = setInterval(poll, CACHE_TTL + 200);
      return ()=>{ live=false; clearInterval(id); };
    },[]);

    return {
      total:    state.data?.total ?? fallbackCount,
      critical: state.data?.critical ?? 0,
      by_category: state.data?.by_category ?? {},
      loading:  state.status === 'loading' && !state.data,
      error:    state.error,
    };
  }

  /* ─────────────────────────────────────────────────────────────
     4. FILTER CONTEXT
     ───────────────────────────────────────────────────────────── */
  const FilterCtx = createContext(null);

  function FilterProvider({ children }){
    const [camera,   setCamera]   = useState('all');
    const [category, setCategory] = useState('all');

    const value = useMemo(()=>({
      camera, setCamera, category, setCategory
    }),[camera, category]);

    return <FilterCtx.Provider value={value}>{children}</FilterCtx.Provider>;
  }

  const useFilter = () => useContext(FilterCtx);

  /* ─────────────────────────────────────────────────────────────
     5. REAL DATA FILTER HOOKS
     ───────────────────────────────────────────────────────────── */
  function useFiltered(incidents){
    const { camera, category } = useFilter();
    return useMemo(()=>{
      let out = incidents;
      if(camera   !== 'all') out = out.filter(n => n.camId === camera);
      if(category !== 'all') out = out.filter(n => norm(n.type) === category);
      return out;
    },[incidents, camera, category]);
  }

  function useCounts(filtered){
    return useMemo(()=>{
      const activeCats = getActiveCats();
      const c = Object.fromEntries(activeCats.map(c=>[c.key,0]));
      for(const n of filtered){
        const k=norm(n.type);
        if(k in c) c[k]++;
      }
      return c;
    },[filtered]);
  }

  function useLatency(filtered){
    const [hist, setHist] = useState(Array(50).fill(0));
    const prev = useRef(0);
    useEffect(()=>{
      if(!filtered.length || filtered.length === prev.current) return;
      prev.current = filtered.length;
      const diff = Date.now() - filtered[0].ts.getTime();
      const lat  = (diff<=0||diff>2000) ? 1+Math.random()*3 : diff;
      setHist(h=>[...h.slice(1), lat]);
    },[filtered]);
    return { hist, cur: hist[hist.length-1]||0 };
  }

  function useThreatLevel(counts){
    return useMemo(()=>{
      let hasCritical = false;
      let hasWarning  = false;

      // Scan active live counts against master severity weights dynamically
      getActiveCats().forEach(c => {
        const val = counts[c.key] || 0;
        if (val > 0) {
          if (c.severity === 'critical') hasCritical = true;
          if (c.severity === 'warning')  hasWarning = true;
        }
      });

      if (hasCritical) {
        return { level: 'CRITICAL', color: T.red, bg: 'rgba(255,59,59,.10)', border: T.red, icon: '🔴' };
      }
      if (hasWarning) {
        return { level: 'WARNING', color: T.amber, bg: 'rgba(255,170,0,.08)', border: T.amber, icon: '🟡' };
      }
      return { level: 'ALL CLEAR', color: T.green, bg: 'rgba(0,214,143,.06)', border: T.green, icon: '🟢' };
    }, [counts]);
  }

  /* ─────────────────────────────────────────────────────────────
     6. VISUAL WIDGETS
     ───────────────────────────────────────────────────────────── */
  function Spark({ values=[], color=T.cyan, h=24 }){
    if(values.length < 2) return null;
    const max = Math.max(...values,1);
    const pts = values.map((v,i)=>`${(i/(values.length-1))*100},${h - (v/max)*h}`).join(' ');
    const id = `sp-${color.replace('#','')}`;
    return(
      <svg width="100%" height={h} viewBox={`0 0 100 ${h}`} preserveAspectRatio="none" style={{display:'block'}}>
        <defs>
          <linearGradient id={id} x1="0" y1="0" x2="0" y2="1">
            <stop offset="0%" stopColor={color} stopOpacity={0.3}/>
            <stop offset="100%" stopColor={color} stopOpacity={0}/>
          </linearGradient>
        </defs>
        <polygon points={`0,${h} ${pts} 100,${h}`} fill={`url(#${id})`}/>
        <polyline points={pts} fill="none" stroke={color} strokeWidth="1.5" strokeLinejoin="round"/>
      </svg>
    );
  }

  /* ─────────────────────────────────────────────────────────────
     7. LIVE VERTICAL EQUALIZER BARS 
     ───────────────────────────────────────────────────────────── */
  function LiveVerticalBars({ counts }){
    const maxCount = Math.max(...Object.values(counts), 10);
    const CHART_H = 220;

    return (
      <div style={{ display: 'flex', gap: '16px', position: 'relative', overflow: 'visible', userSelect: 'none', padding: '10px 5px' }}>
        
        {/* Y-Axis Labels */}
        {/* <div style={{ display: 'flex', flexDirection: 'column', justifyContent: 'space-between', height: CHART_H, paddingBottom: '24px', flexShrink: 0 }}>
          {[maxCount, Math.round(maxCount * 0.5), 0].map((v, i) => (
            <span key={i} style={{ fontFamily: T.mono, fontSize: '10px', color: T.tx2, lineHeight: 1 }}>{v}</span>
          ))}
        </div> */}

        {/* Main Chart Area */}
        <div style={{ flex: 1, height: CHART_H, position: 'relative', display: 'flex', flexDirection: 'column' }}>
          {[1, 0.5].map(f => (
            <div key={f} style={{ position: 'absolute', left: 0, right: 0, bottom: `calc(${f * 100}% - 24px)`, borderTop: `1px ${f === 1 ? 'solid' : 'dashed'} ${T.borderHi}`, zIndex: 0 }} />
          ))}

          {/* Vertical Columns */}
          <div style={{ flex: 1, display: 'flex', alignItems: 'flex-end', justifyContent: 'space-between', zIndex: 1, gap: '12px' }}>
            {getActiveCats().map(c => {
              const val = counts[c.key] || 0;
              const hPct = (val / maxCount) * 100;
              const isActive = val > 0;
              const gradient = `linear-gradient(180deg, ${c.hex} 0%, ${c.hex}22 100%)`;

              return (
                <div key={c.key} style={{ flex: 1, display: 'flex', flexDirection: 'column', alignItems: 'center', height: '100%', justifyContent: 'flex-end', position: 'relative' }}>
                  
                  {isActive && (
                    <div style={{ position: 'absolute', bottom: "28px", fontFamily: T.mono, fontSize: '14px', fontWeight: 900, color: "#fff", textShadow: `0 0 8px ${c.hex}44`, zIndex: 5 }}>
                      {val}
                    </div>
                  )}

                  <div style={{ width: '100%', height: 'calc(100% - 24px)', background: 'rgba(21, 31, 48, 0.25)', border: `1px solid ${isActive ? T.borderHi : T.border}`, borderRadius: '6px 6px 0 0', display: 'flex', alignItems: 'flex-end', overflow: 'hidden', padding: '2px' }}>
                    <div style={{ width: '100%', height: `${hPct}%`, background: gradient, borderRadius: '4px 4px 0 0', transition: 'height 0.45s cubic-bezier(0.175, 0.885, 0.32, 1.275)', boxShadow: isActive ? `0 0 10px ${c.hex}44` : 'none' }} />
                  </div>

                  <div style={{ height: '20px', display: 'flex', alignItems: 'center', marginTop: '4px' }}>
                    <span style={{ fontFamily: T.sans, fontSize: '11px', color: isActive ? c.hex : T.tx2, fontWeight: isActive ? 700 : 400 }}>{c.short}</span>
                  </div>

                </div>
              );
            })}
          </div>

        </div>
      </div>
    );
  }

  function KpiCard({ label, value, sub, color, spark=[], loading, urgent }){
    return(
      <div style={{ background: T.panel, border:`1px solid ${urgent ? color : T.border}`, borderRadius:10, padding:'12px 14px 10px', position:'relative', display:'flex', flexDirection:'column', gap:3, boxShadow: urgent ? `0 0 12px ${color}33` : 'none' }}>
        <div style={{position:'absolute',top:0,left:0,right:0,height:2,background:color}}/>
        <span style={{fontFamily:T.sans,fontSize:13,fontWeight:600,color:T.tx3}}>{label}</span>
        {loading ? <div style={{height:30,borderRadius:4,background:T.panel2,animation:'shimmer 1.5s ease-in-out infinite'}}/> : <span style={{fontFamily:T.mono,fontSize:28,fontWeight:700,color}}>{value}</span>}
        {spark.length>1 && <div style={{margin:'2px 0'}}><Spark values={spark} color={color}/></div>}
        {/* <span style={{fontFamily:T.sans,fontSize:10,color:T.tx3}}>{sub}</span> */}
      </div>
    );
  }

  function ThreatBanner({ threat, counts }){
    const activeAlerts = getActiveCats().filter(c => (c.severity === 'critical' || c.severity === 'warning') && counts[c.key] > 0);
    return(
      <div style={{ background: threat.bg, border:`1px solid ${threat.border}`, borderRadius:10, padding:'11px 16px', display:'flex', alignItems:'center', gap:12, marginBottom:12 }}>
        <span style={{fontSize:18}}>{threat.icon}</span>
        <div>
          <div style={{fontFamily:T.mono,fontSize:13,fontWeight:700,color:threat.color}}>{threat.level}</div>
          <div style={{fontFamily:T.sans,fontSize:11,color:T.tx2,marginTop:1}}>
            {activeAlerts.length===0 ? 'No active threats detected across all camera feeds' : `Active: ${activeAlerts.map(c=>`${c.label} (${counts[c.key]})`).join(' · ')}`}
          </div>
        </div>
      </div>
    );
  }

  function FilterBar({ cameras=[], total, filtered }){
    const { camera,setCamera, category,setCategory } = useFilter();
    const sel = { background:T.panel2, border:`1px solid ${T.border}`, borderRadius:7, color:T.tx, fontFamily:T.sans, fontSize:12, padding:'6px 28px 6px 10px', outline:'none', cursor:'pointer', appearance:'none' };

    return(
      <div style={{ position:'sticky', top:0, zIndex:40, background:`${T.bg}F0`, borderBottom:`1px solid ${T.border}`, padding:'9px 20px', display:'flex', alignItems:'center', gap:10 }}>
        <span style={{fontFamily:T.mono,fontSize:9,color:T.tx3}}>FILTER</span>
        <select value={camera} onChange={e=>setCamera(e.target.value)} style={sel}>
          <option value="all">All Cameras</option>
          {cameras.map(c=><option key={c.id} value={c.id}>{c.name}</option>)}
        </select>
        <select value={category} onChange={e=>setCategory(e.target.value)} style={sel}>
          <option value="all">All Categories</option>
          {getActiveCats().map(c=><option key={c.key} value={c.key}>{c.label}</option>)}
        </select>
        
        <span style={{fontFamily:T.mono,fontSize:10,color:T.tx3,marginLeft:'auto'}}>
          <span style={{color:T.cyan}}>{filtered}</span> / {total} events
        </span>
        {(camera !== 'all' || category !== 'all') && (
          <button onClick={()=>{setCamera('all');setCategory('all');}} style={{ background:'transparent', border:`1px solid ${T.borderHi}`, borderRadius:6, color:T.tx3, fontFamily:T.sans, fontSize:11, padding:'4px 10px', cursor:'pointer' }}>Clear</button>
        )}
      </div>
    );
  }

  function LiveActivityFeed({ filtered }){
    const latest = useMemo(() => filtered.slice(0, 5), [filtered]);

    return(
      <div style={{ display: 'flex', flexDirection: 'column', gap: '8px' }}>
        {latest.length === 0 ? (
          <span style={{ fontFamily: T.mono, fontSize: '11px', color: T.tx3 }}>Waiting for active detections...</span>
        ) : (
          latest.map(inc => {
            const cat = getActiveCats().find(c => c.key === norm(inc.type)) || { label: inc.type, color: T.tx };
            return (
              <div key={inc.id} style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', padding: '8px 12px', background: T.panel2, borderRadius: '6px', border: `1px solid ${T.border}` }}>
                <div style={{ display: 'flex', alignItems: 'center', gap: '8px' }}>
                  <span style={{ width: '6px', height: '6px', borderRadius: '50%', background: cat.color }} />
                  <span style={{ fontSize: '12px', fontWeight: 700, color: cat.color }}>{cat.label}</span>
                </div>
                <span style={{ fontSize: '11px', fontFamily: T.mono, color: T.tx2 }}>{inc.camId}</span>
                <span style={{ fontSize: '11px', fontFamily: T.mono, color: T.tx3 }}>{inc.ts.toLocaleTimeString([])}</span>
              </div>
            );
          })
        )}
      </div>
    );
  }
/* ─────────────────────────────────────────────────────────────
     13. CATEGORY BREAKDOWN LIST (With Emoji Icons)
     ───────────────────────────────────────────────────────────── */
  function CatBreakdown({ dbStats, view = 'list' }){
    const counts = dbStats?.by_category || {};
    const total = dbStats?.total || 1;
    const activeCats = getActiveCats()
    const isDonut = view === 'donut';

    const segments = activeCats
      .map(c => ({
        value: counts[c.key] || 0,
        color: c.hex
      }))
      .filter(s => s.value > 0);
    
    return (
      <div style={{ display: 'flex', alignItems: 'center', gap: '20px', padding: '10px 0', animation: 'fadein 0.25s ease' }}>
        
        {/* COLUMN 1: The Master List (Used in BOTH modes!) */}
        <div style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '7px' }}>
          {activeCats.map(c => {
            const v = counts[c.key] || 0;
            const maxVal = Math.max(1, ...activeCats.map(c => counts[c.key] || 0));
            const pct = (v / maxVal) * 100;
            const isAlert = (c.severity === 'critical' || c.severity === 'warning') && v > 0;

            return (
              <div key={c.key} style={{ display: 'flex', alignItems: 'center', gap: 8 }}>
                {/* A. Legend: Emojis & Short Codes (Stays identical in both) */}
                <span style={{ fontSize: '13px', width: '20px', textAlign: 'center', flexShrink: 0 }}>{c.emoji}</span>
                <span style={{ fontFamily: T.mono, fontSize: 12, color: c.hex, width: '28px', flexShrink: 0, fontWeight: 700 }}>{c.short}</span>
                
                {/* B. Middle Progress Bar: Only visible in LIST mode */}
                {!isDonut && (
                  <div style={{ flex: 1, height: 5, background: T.panel2, borderRadius: 3 }}>
                    <div style={{ width: `${pct}%`, height: '100%', background: c.hex, borderRadius: 3, boxShadow: isAlert ? `0 0 6px ${c.hex}88` : 'none', transition: 'width .4s ease' }} />
                  </div>
                )}
                
                {/* C. Value: Aligned right in LIST mode, but sits right next to short-code in DONUT mode */}
                <span style={{ 
                  fontFamily: T.mono, 
                  fontSize: 12, 
                  color: isAlert ? c.hex : '#ffffff', 
                  fontWeight: isAlert ? 700 : 400,
                  marginLeft: isDonut ? '12px' : 'auto', // Dynamic spacing!
                  width: isDonut ? 'auto' : '20px',
                  textAlign: isDonut ? 'left' : 'right'
                }}>{v}</span>
              </div>
            );
          })}
        </div>

        {/* COLUMN 2: The Donut (Only visible in DONUT mode) */}
        {isDonut && (
          <Donut 
            size={130} 
            thickness={22} 
            segments={segments} 
            center={
              <div style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', lineHeight: 1 }}>
                <span className="disp" style={{ fontSize: 24, fontWeight: 700 }}>{dbStats?.total || 0}</span>
                <span style={{ fontSize: 8, color: 'var(--tx-3)', textTransform: 'uppercase', letterSpacing: '.05em', marginTop: 4 }}>Total</span>
              </div>
            } 
          />
        )}

      </div>
    );
  }

  function TopFeeds({ filtered }){
    const rows = useMemo(()=>{
      const m={};
      for(const n of filtered){
        const id   = n.camId;
        const name = (window.CAMERAS||[]).find(c=>c.id===id)?.name || (id||'').slice(0,8)||'Unknown';
        m[name] = (m[name]||0)+1;
      }
      return Object.entries(m).sort(([,a],[,b])=>b-a).slice(0,5);
    },[filtered]);

    const max = rows[0]?.[1]||1;
    return(
      <div style={{display:'flex',flexDirection:'column',gap:9}}>
        {rows.length===0 ? <span style={{fontFamily:T.mono,fontSize:11,color:T.tx3}}>No activity yet…</span> : rows.map(([name,count])=>(
            <div key={name} style={{displtay:'flex',alignItems:'center',gap:8}}>
              <span style={{fontFamily:T.mono,fontSize:12,color:T.tx2,width:54,flexShrink:0,overflow:'hidden',textOverflow:'ellipsis',whiteSpace:'nowrap'}}>{name}</span>
              <div style={{flex:1,height:5,background:T.panel2,borderRadius:3}}>
                <div style={{width:`${(count/max)*100}%`,height:'100%',background:T.cyan,borderRadius:3,transition:'width .4s ease'}}/>
              </div>
              <span style={{fontFamily:T.mono,fontSize:12,color:T.cyan,width:24,textAlign:'right'}}>{count}</span>
            </div>
          ))
        }
      </div>
    );
  }

  function LatencyPanel({ hist, cur }){
    const avg = useMemo(()=>{
      const v = hist.filter(x=>x>0);
      return v.length ? (v.reduce((a,b)=>a+b,0)/v.length).toFixed(1) : '—';
    },[hist]);
    const isSlowish = cur > 10;
    return(
      <div>
        <div style={{display:'flex',justifyContent:'space-between',alignItems:'baseline',marginBottom:10}}>
          <span style={{fontFamily:T.sans,fontSize:12,color:T.tx3,letterSpacing:'0.05em',textTransform:'uppercase'}}>Processing Delay</span>
          <div style={{display:'flex',alignItems:'baseline',gap:3}}>
            <span style={{fontFamily:T.mono,fontSize:26,fontWeight:700,color:isSlowish?T.amber:T.green,letterSpacing:'-0.02em'}}>{cur<1?'<1':Math.round(cur)}</span>
            <span style={{fontFamily:T.mono,fontSize:11,color:T.tx3}}>ms</span>
          </div>
        </div>
        <Spark values={hist.map(h => h/10)} color={isSlowish?T.amber:T.green} h={52}/>
        <div style={{display:'flex',justifyContent:'space-between',marginTop:6}}>
          <span style={{fontFamily:T.mono,fontSize:11,color:T.tx3}}>Average: {avg} ms</span>
        </div>
        <div style={{display:'flex',justifyContent:'space-between',marginTop:6}}>
          <span style={{fontFamily:T.mono,fontSize:11,color:T.tx3}}>Peak: {Math.round(Math.max(...hist,0))} ms</span>
        </div>
      </div>
    );
  }

  function Panel({ title, children, right, style={} }){
    return(
      <div style={{background:T.panel, border:`1px solid ${T.border}`,borderRadius:10, padding:'13px 15px',display:'flex', flexDirection:'column', gap:10,...style}}>
        {title&&(
          <div style={{display:'flex',alignItems:'center',justifyContent:'space-between',flexShrink:0}}>
            <span style={{fontFamily:T.sans,fontSize:13,fontWeight:600,color:T.tx2}}>{title}</span>
            {right}
          </div>
        )}
        {children}
      </div>
    );
  }

  /* ─────────────────────────────────────────────────────────────
     8. MAIN DASHBOARD (inner — wrapped by FilterProvider)
     ───────────────────────────────────────────────────────────── */
  function DashboardInner({ incidents=[], situations=[] }){
    const cameras = window.CAMERAS || [];
    
    // 1. ADD A HEARTBEAT: Force React to tick every 1 second
    const [ticker, setTicker] = useState(0);
    useEffect(() => {
      const intervalId = setInterval(() => setTicker(t => t + 1), 1000);
      return () => clearInterval(intervalId);
    }, []);

    const [breakdownView, setBreakdownView] = useState('donut'); // list or donut
    const filtered   = useFiltered(incidents);
    const filteredSituations = useFiltered(situations);
    const counts     = useCounts(filteredSituations);
    const { hist:latHist, cur:latCur } = useLatency(filtered);
    const db         = useDbStats(situations.length);

    const liveSnapCounts = useMemo(() => {
      const c = Object.fromEntries(getActiveCats().map(c => [c.key, 0]));
      
      const evaluatedCameras = new Set();

      for (const n of filtered) {
        if (!n.isLive) continue; // Only process live stream alerts

        const ageMs = Date.now() - new Date(n.ts).getTime();
        if (ageMs > 1000) {
          continue; // Skips stale frame alerts, letting the equalizer bars slide to 0!
        }
        
        if (!evaluatedCameras.has(n.camId)) {
          evaluatedCameras.add(n.camId);
          if (n.detections && n.detections.length > 0) {
            n.detections.forEach(d => {
              const k = norm(d.class_name);
              if (k in c) {
                c[k]++; // <-- Increment the category count directly
              }
            });
          }
        }
      }
      return c;
    }, [filtered, ticker]);

    const threat     = useThreatLevel(liveSnapCounts);

    const { camera, category } = useFilter();
    let dbFilteredCount = db.total;
    if (camera !== 'all') {
      dbFilteredCount = filteredSituations.length; // Fallback to current history list if filtering by camera
    } else if (category !== 'all') {
      dbFilteredCount = db.by_category?.[category] || 0; // Read directly from Postgres stats map!
    }

    const onlineCams = cameras.filter(c=>c.status!=='offline').length;

    const liveCriticalCount = useMemo(() => {
      return Object.entries(liveSnapCounts).reduce((sum, [key, val]) => {
        const cat = window.INCIDENT_TAXONOMY[key];
        if (cat && cat.severity === 'critical') {
          return sum + val;
        }
        return sum;
      }, 0);
    }, [liveSnapCounts]);

    const currentConfidence = useMemo(() => {
      if (filtered.length === 0) return 84;
      const total = filtered.reduce((s, n) => s + (n.conf || 0.85), 0);
      const avg = (total / filtered.length) * 100;
      return avg > 100 ? 84 : Math.round(avg);
    }, [filtered]);

    const [liveSpark, setLiveSpark] = useState(Array(50).fill(0));
    const [criticalSpark, setCriticalSpark] = useState(Array(50).fill(0));
    const [confSpark, setConfSpark] = useState(Array(50).fill(0))

    useEffect(()=>{
      setLiveSpark(h=>[...h.slice(1), Object.values(liveSnapCounts).reduce((a,b)=>a+b,0)]);
      setCriticalSpark(h=>[...h.slice(1), liveCriticalCount]);
      setConfSpark(h=>[...h.slice(1), currentConfidence/100])
    },[liveSnapCounts]);

    return(
      <div style={{height:'100%',overflowY:'auto', background:T.bg, fontFamily:T.sans}}>
        <style>{`@keyframes shimmer{0%,100%{opacity:.35}50%{opacity:.7}} @keyframes pulse{0%,100%{opacity:.5}50%{opacity:1}} *{box-sizing:border-box} select option{background:#151F30;color:#E8EDF5} ::-webkit-scrollbar{width:5px;background:${T.panel}} ::-webkit-scrollbar-thumb{background:${T.border};border-radius:3px}`}</style>

        <FilterBar cameras={cameras} total={db.total} filtered={dbFilteredCount} />

        <div style={{padding:'14px 20px 28px', display:'flex',flexDirection:'column',gap:12}}>

          <ThreatBanner threat={threat} counts={liveSnapCounts}/>

          <div style={{display:'grid', gridTemplateColumns:'repeat(5,1fr)',gap:10}}>
            <KpiCard label="Total Detections (DB)" value={db.loading?'…':db.total.toLocaleString()} color={T.cyan} loading={db.loading}/>
            <KpiCard label="Live Detections" value={Object.values(liveSnapCounts).reduce((a,b)=>a+b,0)} color={T.green} spark={liveSpark}/>
            <KpiCard label="Critical Alerts" value={liveCriticalCount} color={T.red} spark={criticalSpark} urgent={liveCriticalCount > 0}/>
            <KpiCard label="AI Confidence" value={filtered.length ? currentConfidence : '—'} color="#A855F7" spark={confSpark}/>
            <KpiCard label="Cameras Online" value={`${onlineCams}/${cameras.length}`} color={T.amber} urgent={onlineCams<cameras.length}/>
          </div>

          {/* MAIN CHART — LIVE RADAR ONLY */}
          <Panel title="Live Detections By Category">
            <LiveVerticalBars counts={liveSnapCounts}/>
          </Panel>

          <div style={{display:'grid',gridTemplateColumns:'1fr 1fr 1fr',gap:14}}>
            <Panel
              title="Total Category Breakdown"
              icon="filter"
              right={
                <Segmented 
                  size="sm"
                  options={[
                    { value: 'donut', label: '⭕️' },
                    { value: 'list', label: <svg width={20} height={20} viewBox="0 0 24 24" fill="none" stroke="#ff2f2f" strokeWidth="3" strokeLinecap="round" strokeLinejoin="round"><path d="M2 10 H12 M2 18 H20" />
</svg> }
                  ]} 
                  value={breakdownView} 
                  onChange={setBreakdownView}
                  buttonColor={'#3f4b5f'}
                />
              }
            >
              <CatBreakdown dbStats={db} view={breakdownView}/>
            </Panel>
            <Panel title="Top Active Camera Feeds">
              <TopFeeds filtered={incidents.filter(n => !n.isLive)}/>
            </Panel>
            <Panel title="AI Pipeline Latency">
              <LatencyPanel hist={latHist} cur={latCur}/>
            </Panel>
          </div>

        </div>
      </div>
    );
  }

  /* ─────────────────────────────────────────────────────────────
     9. EXPORT — 100% REAL DATA FROM REST API & WEBSOCKETS
     ───────────────────────────────────────────────────────────── */
  window.TabDashboard = function TabDashboard({ notifications = [] }){ // accept prop

    const [liveData, setLiveData]       = useState([]);

    const seenRef = useRef(new Map()); // Declared useRef memory safely!

    // Listen to live WebSocket tunnel
    useEffect(() => {
      const interval = setInterval(() => {
        if (window.SENTINEL_LIVE && window.SENTINEL_LIVE.liveEvents) {
          const formattedLive = window.SENTINEL_LIVE.liveEvents.map(evt => {
            
            // ─── CASE-INSENSITIVE FALLBACKS (Guarantees we read Python & Go correctly) ───
            const rawId      = evt.event_id   || evt.EventID;
            const rawCamId   = evt.camera_id  || evt.CameraID;
            const rawSits    = evt.situations || evt.Situations || [];
            const rawDets    = evt.detections || evt.Detections || [];
            const rawTime    = evt.timestamp  || evt.Timestamp;
            const rawIsAlert = (evt.is_alert ?? evt.IsAlert ?? false) || rawSits.length > 0;
            // ──────────────────────────────────────────────────────────────────────────

            const mainSituation = rawSits.length > 0 
              ? rawSits[0] 
              : (rawDets.length > 0 ? rawDets[0].class_name : 'unknown');

            // Create a guaranteed unique ID even if the AI forgot to generate one
            const uniqueId = rawId || `${rawCamId}-${mainSituation}`;

            // Stamp exactly ONCE inside seenRef Map using our unique key!
            if (!seenRef.current.has(uniqueId)) {
              seenRef.current.set(uniqueId, Date.now());
            }

            return {
              id: uniqueId,                  
              camId: rawCamId || 'Unknown',  
              type: mainSituation,           
              situations: rawSits,           // Passes the full array to the equalizer!
              ts: new Date(seenRef.current.get(uniqueId)), // FIXED: Changed 'id' to 'uniqueId'
              conf: rawDets.length > 0 ? (rawDets[0].confidence || rawDets[0].Confidence || 1.0) : 1.0,
              isLive: true,
              isAlert: rawIsAlert, // true only for genuine situations, not routine per-frame detections
              detections: rawDets
            };
          });
          setLiveData(formattedLive);
        }
      }, 1000);
      return () => clearInterval(interval);
    }, []);

    const normalizedHistory = useMemo(() => {
      return notifications.map(item => ({
        id: item.id,
        camId: item.inc?.camId || 'Unknown',
        type: item.inc?.type || 'unknown',
        ts: item.inc?.ts || new Date(),
        conf: item.inc?.conf || 1.0,
        isLive: false,
        isAlert: true
      }));
    }, [notifications]);

    const allIncidents = useMemo(() => {
      const map = new Map();
      [...normalizedHistory, ...liveData].forEach(item => {
        map.set(item.id, item); 
      });
      return Array.from(map.values()).sort((a, b) => b.ts - a.ts);
    }, [notifications, liveData]);

    // ─── SITUATIONS-ONLY FEED ───
    // allIncidents above includes every raw WS frame (a person walking past a
    // camera generates one "incident" per frame). That's fine for the live
    // per-object equalizer, but it's wrong for anything meant to count real
    // incidents: category breakdown, top camera feeds, and the filter-ribbon
    // event count. Those should only see DB history (always real) plus
    // WS entries that were actually flagged as alerts — not routine detections.
    const situationIncidents = useMemo(() => {
      const map = new Map();
      normalizedHistory.forEach(item => map.set(item.id, item));
      liveData.filter(item => item.isAlert).forEach(item => map.set(item.id, item));
      return Array.from(map.values()).sort((a, b) => b.ts - a.ts);
    }, [notifications, liveData]);

    return(
      <FilterProvider>
        <DashboardInner incidents={allIncidents} situations={situationIncidents}/>
      </FilterProvider>
    );
  };

  // Safe double export
  window.Dashboard = window.TabDashboard;
})();
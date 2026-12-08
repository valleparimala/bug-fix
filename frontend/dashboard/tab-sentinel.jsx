/* ============================================================
   Tab 2 — Sentinel-ON (AI detection + playback + history)
   ============================================================ */

const SPEEDS = [0.5, 1, 2, 4];

// function sentinelCols(n, camCount){ 
//   if (camCount <= 1) return 1; 
//   if (camCount === 2) return 2; 
//   return n === 2 ? 2 : (({4:2, 6:3, 9:3, 12:4, 16:4})[n] || 2); 
// }

function SentinelOn({ /*cameras = [] */ cameras, notifications,gridCols}){
  const [grid, setGrid] = React.useState(4);
  const [sel, setSel] = React.useState(null);
  const [date, setDate] = React.useState(NOW);
  const [live, setLive] = React.useState(true);
  const camCount = (cameras || []).length;
  const [camOrder, setCamOrder] = React.useState((cameras || []).map(c => c.id));
  const [draggedId, setDraggedId] = React.useState(null);
  // const [enabledAI, setEnabledAI] = React.useState(['CAM-01', 'CAM-05', 'CAM-09', 'CAM-13']);

  //Adaptive Selector Logic
  // const visibleOpts = GRID_OPTS.filter(opt => {
  //   if (camCount < 4) return false; 
  //   return opt.value <= camCount + 2;
  // });

  React.useEffect(() => {
    if (cameras.length > 0) {
      setCamOrder(cameras.map(c => c.id));
    }
  }, [cameras]);
  // const toggleAI = (id) => setEnabledAI(prev => prev.includes(id) ? prev.filter(x => x !== id) : [...prev, id]);

  const handleDragStart = (id) => setDraggedId(id);
  const handleDragOver = (e) => e.preventDefault();
  const handleDrop = (e, targetId) => {
    e.preventDefault();
    if (!draggedId || draggedId === targetId) return;
    const newOrder = [...camOrder];
    const dIdx = newOrder.indexOf(draggedId);
    const tIdx = newOrder.indexOf(targetId);
    [newOrder[dIdx], newOrder[tIdx]] = [newOrder[tIdx], newOrder[dIdx]];
    setCamOrder(newOrder);
    setDraggedId(null);
  };

  const orderedCams = camOrder.map(id => cameras.find(c => c.id === id)).filter(Boolean);
  // const columns = sentinelCols(grid, camCount);

  // THE FOOTER: Contains the timeline and history
  const footer = sel && (
    <div style={{ display:'flex', flexDirection:'column', gap:12, marginTop:12, flexShrink:0 }}>
      {/* <Panel pad={14} style={{ background:'var(--panel)' }}>
        <PlaybackBar live={live} setLive={setLive} date={date}/>
      </Panel> */}
      <div style={{ display:'grid', gridTemplateColumns:'288px 1fr', gap:12 }}>
        <Panel title="History" icon="calendar" pad={14} style={{ alignSelf: 'stretch' }}>
          <Calendar selected={date} onPick={d=>{ setDate(d); setLive(sameDay(d,NOW)); }}/>
        </Panel>
        <Panel icon="alert" title={`Incidents Log · ${sel.name}`} pad={14} style={{ alignSelf: 'stretch', height: 260 }}>
          <CameraIncidentLog date={date} cam={sel}/>
        </Panel>
      </div>
    </div>
  );

  return (
    <div style={{ display:'flex', flexDirection:'column', height:'100%', gap:14, padding:'16px 20px 18px', boxSizing:'border-box', background:'var(--bg-0)' }}>
      <header style={{ display:'flex', alignItems:'center', justifyContent:'space-between', flexShrink:0 }}>
        <div style={{ display:'flex', alignItems:'center', gap:12 }}>
          <h2 className="disp" style={{ margin:0, fontSize:17, fontWeight:600 }}>Sentinel-ON</h2>
          <span style={{ fontSize:11, fontWeight:700, color:'var(--live)', padding:'4px 10px', borderRadius:9, background:'rgba(56,189,248,.1)', border:'1px solid rgba(56,189,248,.3)' }}>
            AI ANALYSIS ACTIVE</span>
        </div>
        {/* {!sel && visibleOpts.length > 0 && <Segmented size="sm" options={visibleOpts} value={grid} onChange={setGrid}/>} */}
      </header>

      <div style={{ flex:1, minHeight:0, overflowY:'auto' }}>
        {sel ? (
          <SpotlightView cams={orderedCams} selected={sel} onSelect={setSel} onClose={()=>setSel(null)} detect={true} footer={footer} isSentinel={true}/>
        ) : (
          // <div style={{ display:'grid', gridTemplateColumns:`repeat(5,1fr)`, gap:12 }}>
          <div style={{ display:'grid', gridTemplateColumns:`repeat(${gridCols}, 1fr)`, gap:12 }}>
            {orderedCams.map(c=>(
              <div key={c.id} draggable="true" onDragStart={()=>handleDragStart(c.id)} onDragOver={handleDragOver} onDrop={(e)=>handleDrop(e, c.id)}
                style={{ position:'relative', aspectRatio:'16/9' }}>
                
                <CameraTile cam={c} onSelect={setSel} detect={true}/>
                
                {/* <div style={{ position:'absolute', bottom:8, left:8, zIndex:50, display:'flex', alignItems:'center', gap:6, background:'rgba(5,10,20,0.85)', padding:'4px 8px', borderRadius:6, border:'1px solid var(--line-strong)' }}>
                  <span className="mono" style={{ fontSize:9, fontWeight:800, color:enabledAI.includes(c.id)?'var(--live)':'var(--tx-4)' }}>AI</span>
                  <button onClick={(e) => { e.stopPropagation(); toggleAI(c.id); }} style={{ width:26, height:13, borderRadius:7, background:enabledAI.includes(c.id)?'var(--ac)':'#334155', position:'relative', border:'none', cursor:'pointer' }}>
                    <div style={{ position:'absolute', top:2, left:enabledAI.includes(c.id)?14:2, width:9, height:9, borderRadius:'50%', background:'#fff', transition:'all .2s' }}/>
                  </button>
                </div> */}
              </div>
            ))}
          </div>
        )}
      </div>
    </div>);
}

// SUB-COMPONENTS
function Calendar({ selected, onPick }){
  const year = NOW.getFullYear(), month = NOW.getMonth();
  const first = new Date(year, month, 1);
  const startDow = first.getDay();
  const days = new Date(year, month+1, 0).getDate();
  const cells = [];
  for (let i=0;i<startDow;i++) cells.push(null);
  for (let d=1;d<=days;d++) cells.push(new Date(year, month, d));
  return (
    <div style={{ display:'grid', gridTemplateColumns:'repeat(7,1fr)', gap:4 }}>
      {cells.map((d,i)=>{
        if(!d) return <div key={i}/>;
        const on = selected && sameDay(d, selected);
        return <button key={i} onClick={()=>onPick(d)} style={{ aspectRatio:'1', borderRadius:4, fontSize:11, background:on?'var(--ac)':'transparent', color:on?'#fff':'var(--tx-2)', border:'none', cursor:'pointer' }}>{d.getDate()}</button>;
      })}
    </div>);
}

// NEW COMPONENT: Auto-filters notifications for this specific camera & date
function CameraIncidentLog({ cam, date }){
  const [tick, setTick] = React.useState(0);
  
  React.useEffect(() => {
    const h = () => setTick(t => t + 1);
    window.addEventListener('ai-update', h);
    return () => window.removeEventListener('ai-update', h);
  }, []);

  const liveBoxes = window.detectionsFor ? window.detectionsFor(cam.id) : [];
  const allNotifs = window.NOTIFICATIONS || [];
  
  let history = allNotifs.filter(n => n.inc.camId === cam.id);
  if (date && window.sameDay) {
     const dayMatches = history.filter(n => window.sameDay(n.inc.ts, date));
     if (dayMatches.length > 0) history = dayMatches; 
  }
  return (
    <div style={{ display: 'flex', flexDirection: 'column', height: '100%', maxHeight: 200, overflowY: 'auto', paddingRight: 4 }}>
      
      {/* SECTION 1: LIVE STREAM */}
      {liveBoxes.length > 0 && (
         <div style={{ marginBottom: 12 }}>
            <div style={{ position: 'sticky', top: 0, background: 'var(--panel)', zIndex: 10, paddingBottom: 6, marginBottom: 4, borderBottom: '1px solid var(--line)' }}>
               <div style={{ fontSize: 10, color: 'var(--live)', fontWeight: 700, letterSpacing: '.05em', display: 'flex', alignItems: 'center', gap: 6 }}>
                  <span style={{ width: 6, height: 6, borderRadius: '50%', background: 'var(--live)', animation: 'pulse-dot 1.2s infinite' }}/>
                  LIVE ANALYSIS STREAM
               </div>
            </div>
            
            <div style={{ display: 'flex', flexDirection: 'column', gap: 2 }}>
              {liveBoxes.map((box, i) => {
                 const t = (window.TYPE_BY_KEY && window.TYPE_BY_KEY[box.type]) || window.TYPE_BY_KEY['unknown'];
                 return (
                   <div key={i} style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '4px 6px', borderRadius: 4, transition: 'background 0.2s', ':hover': { background: 'rgba(255,255,255,0.05)' } }}>
                      <span className="mono" style={{ fontSize: 11, color: 'var(--live)', width: 45 }}>LIVE</span>
                      <span style={{ fontSize: 13, lineHeight: 1 }}>{t.emoji}</span>
                      <span style={{ fontSize: 13, color: '#fff', fontWeight: 600 }}>{t.label}</span>
                      <span style={{ fontSize: 12, color: 'var(--tx-4)' }}>detected in frame ({Math.round((box.conf || 0.8)*100)}% conf)</span>
                   </div>
                 )
              })}
            </div>
         </div>
      )}

      {/* SECTION 2: PAST HISTORICAL INCIDENTS */}
      {history.length > 0 && (
         <div>
            <div style={{ position: 'sticky', top: liveBoxes.length > 0 ? 0 : 0, background: 'var(--panel)', zIndex: 9, paddingBottom: 6, marginBottom: 4, borderBottom: '1px solid var(--line)' }}>
               <div style={{ fontSize: 10, color: 'var(--tx-4)', fontWeight: 700, letterSpacing: '.05em' }}>
                  RECORDED LOG - {window.fmtDateShort ? window.fmtDateShort(date) : 'TODAY'}
               </div>
            </div>
            
            <div style={{ display: 'flex', flexDirection: 'column', gap: 2 }}>
               {history.map(n => {
                 // Dynamically resolve raw class strings to master categories
                 const resolvedType = window.resolveIncidentKey(n.inc.type);
                 // Look up using the clean, resolved category key
                 const t = (window.TYPE_BY_KEY && window.TYPE_BY_KEY[resolvedType]) || window.TYPE_BY_KEY['unknown'];
                 return (
                   <div key={n.id} style={{ display: 'flex', alignItems: 'center', gap: 10, padding: '4px 6px', borderRadius: 4, opacity: 0.85 }}>
                      <span className="mono" style={{ fontSize: 11, color: 'var(--tx-4)', width: 45 }}>{window.fmtTime ? window.fmtTime(n.inc.ts) : 'Past'}</span>
                      <span style={{ fontSize: 13, lineHeight: 1 }}>{t.emoji}</span>
                      <span style={{ fontSize: 13, color: 'var(--tx-2)', fontWeight: 500 }}>{t.label}</span>
                      <span style={{ fontSize: 12, color: 'var(--tx-4)' }}>- {n.inc.note}</span>
                   </div>
                 )
               })}
            </div>
         </div>
      )}

      {/* EMPTY STATE */}
      {history.length === 0 && liveBoxes.length === 0 && (
         <div style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', justifyContent: 'center', height: '100%', color: 'var(--tx-4)', gap: 10 }}>
           <span style={{ fontSize: 22, opacity: 0.5 }}>🛡️</span>
           <span style={{ fontSize: 12, fontWeight: 500 }}>Secure area. No activity detected.</span>
         </div>
      )}
      
    </div>
  );
}

Object.assign(window, { SentinelOn, Calendar, CameraIncidentLog });
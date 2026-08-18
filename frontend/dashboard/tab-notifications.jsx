/* ============================================================
   Tab 4 — Notifications (Clean Integrated Version)
   ============================================================ */
const API_URL = window.BACKEND_URL || "http://localhost:8000";
const TIME_BUCKETS = [
  { value:'all',   label:'All day',    test:()=>true },
  { value:'night', label:'Night',      test:h=>h<6 },
  { value:'morn',  label:'Morning',    test:h=>h>=6&&h<12 },
  { value:'noon',  label:'Afternoon',  test:h=>h>=12&&h<18 },
  { value:'eve',   label:'Evening',    test:h=>h>=18 },
];

function ChannelChips({ channels }){
  if (!channels || channels.length === 0) return null;
  return (
    <div style={{ display:'flex', gap:4 }}>
      {channels.map(c=>(
        <span key={c} className="mono" style={{ fontSize:9, letterSpacing:'.03em', padding:'2px 5px',
          borderRadius:4, color:'var(--ac-2)', background:'rgba(59,130,246,.12)',
          border:'1px solid rgba(59,130,246,.25)' }}>{c.toUpperCase()}</span>))}
    </div>);
}

function FilterChecks({ selected, onToggle }){
  const activeTypes = window.INCIDENT_TYPES.filter(t => (window.ACTIVE_CATEGORIES || []).includes(t.key));
  return (
    <div style={{ display:'flex', flexDirection:'column', gap:7 }}>
      {activeTypes.map(t=>{
        const on = selected.includes(t.key);
        
        const emoji = t.emoji;

        return (
          <button key={t.key} onClick={()=>onToggle(t.key)} style={{ display:'flex', alignItems:'center',
            gap:10, padding:'7px 9px', borderRadius:7, background: on?'var(--panel-2)':'transparent',
            border:`1px solid ${on?t.hex+'55':'var(--line)'}`, textAlign:'left' }}>
            <span style={{ width:16, height:16, borderRadius:5, flex:'0 0 auto', display:'flex',
              alignItems:'center', justifyContent:'center', background: on?t.hex:'transparent',
              border:`1.5px solid ${on?t.hex:'var(--tx-4)'}` }}>
              {on && <Icon name="check" size={11} stroke={3} style={{ color:'#0a0e16' }}/>}</span>
            <span style={{ fontSize: 14, lineHeight: 1, display: 'flex', alignItems: 'center' }}>{emoji}</span>
            <span style={{ fontSize:12.5, color: on?'var(--tx)':'var(--tx-3)' }}>{t.label}</span>
          </button>);
      })}
    </div>);
}

function NotifDetail({ n, onClose, onAck }){
  if(!n) return null;
  const x = n.inc || {}; 
  const isRead = n.read;
  const camerasList = window.CAMERAS || [];
  const cam = camerasList.find(c => c.id === x.camId) || { name: 'Camera', location: 'General', id: x.camId, status: 'live' };

  // Securely Fetch Pre-signed S3 URL from Go API
  const [clipUrl, setClipUrl] = React.useState(null);
  // const clipUrl = x.ClipPath
  // let finalUrl = clipUrl;
  // if (finalUrl && finalUrl.includes('//minio:9000')) {
  //         finalUrl = finalUrl.replace('//minio:9000', '//localhost:9000');
  //       }
  const [loading, setLoading] = React.useState(true);

  React.useEffect(() => {
    setLoading(true);
    fetch(`${API_URL}/api/events/${n.id}/clip`)
      .then(res => {
        if (!res.ok) throw new Error();
        return res.json();
      })
      .then(data => {
        setClipUrl(data.clip_url);
        setLoading(false);
      })
      .catch(() => {
        setClipUrl(null);
        setLoading(false);
      });
  }, [n.id]);

  return (
    <div style={{ position:'absolute', top:0, right:0, bottom:0, width:360, zIndex:40,
      background:'var(--panel)', borderLeft:'1px solid var(--line-strong)', boxShadow:'-12px 0 40px rgba(0,0,0,.4)',
      display:'flex', flexDirection:'column' }}>
      
      {/* HEADER */}
      <div style={{ display:'flex', alignItems:'center', gap:10, padding:'13px 16px', borderBottom:'1px solid var(--line)' }}>
        <TypeBadge type={x.type}/>
        <SevBadge sev={x.sev}/>
        <button onClick={onClose} style={{ marginLeft:'auto', color:'var(--tx-3)' }}><Icon name="x" size={18}/></button>
      </div>

      <div style={{ flex:1, overflowY:'auto', padding:16, display:'flex', flexDirection:'column', gap:16 }}>
        
        {/* VIDEO SNAPSHOT AREA */}
        <div style={{ position:'relative', aspectRatio:'16/9', borderRadius:9, overflow:'hidden', border: '1px solid var(--line)', background: '#0a0a0a' }}>
          
          {/* HTML5 Secured Video Stream Player */}
          {loading ? (
            <div style={{ position: 'absolute', inset: 0, display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--tx-3)', fontFamily: 'var(--font-mono)', fontSize: '11px' }}>
              Retrieving secure video stream...
            </div>
          ) : clipUrl ? (
            <video 
              src={clipUrl} 
              autoPlay 
              loop 
              muted 
              playsInline
              controls
              style={{ width: '100%', height: '100%', objectFit: 'cover' }} 
            />
          ) : (
            <div style={{ position: 'absolute', inset: 0, display: 'flex', alignItems: 'center', justifyContent: 'center', color: 'var(--tx-4)', fontFamily: 'var(--font-mono)', fontSize: '11px' }}>
              Video clip unavailable
            </div>
          )}
          
          {/* SNIPPET BADGE */}
          <div style={{ position: 'absolute', top: 8, left: 8, background: 'rgba(239, 68, 68, 0.85)', color: '#fff', fontSize: 9, padding: '3px 6px', borderRadius: 4, fontWeight: 700, letterSpacing: '.05em', backdropFilter: 'blur(4px)', zIndex: 15 }}>
            <span style={{ display:'inline-block', width:6, height:6, borderRadius:'50%', background:'#fff', marginRight:5, animation:'blink 1.5s infinite' }}></span>
            SNIPPET
          </div>

          {/* OVERLAY CONTROLS */}
          {/* <div style={{ position:'absolute', bottom:0, left:0, right:0, background:'linear-gradient(to top, rgba(0,0,0,0.9), transparent)', padding:'30px 12px 10px', display:'flex', alignItems:'center', gap:12, zIndex: 10 }}>
            <button style={{ width:28, height:28, borderRadius:'50%', background:'var(--ac)', color:'#fff', display:'flex', alignItems:'center', justifyContent:'center', border:'none', cursor:'pointer' }}>
              <Icon name="play" size={14} fill="#fff" />
            </button>
            <div style={{ flex:1, height:4, background:'rgba(255,255,255,0.3)', borderRadius:2, position:'relative' }}>
              <div style={{ width:'40%', height:'100%', background:'var(--ac)', borderRadius:2 }}>
                <div style={{ position:'absolute', left:'40%', top:-3, width:10, height:10, borderRadius:'50%', background:'#fff', transform:'translateX(-50%)' }}></div>
              </div>
            </div>
            <span className="mono" style={{ fontSize:10, color:'#fff', fontWeight:600 }}>-00:08</span>
          </div> */}
        </div>

        {/* TEXT TITLES */}
        <div>
          <div style={{ fontSize:15, fontWeight:600, marginBottom:3 }}>{x.note}</div>
          <div className="mono" style={{ fontSize:11.5, color:'var(--tx-4)' }}>{n.id} · trigger {x.id}</div>
        </div>

        {/* DETAILS GRID */}
        <div style={{ display:'grid', gridTemplateColumns:'1fr 1fr', gap:13 }}>
          {[
            ['Camera', cam.name],
            ['Zone', cam.location || 'General'],
            ['Detected', typeof fmtTimeS === 'function' ? fmtTimeS(x.ts) : 'Recently'],
            ['Date', typeof fmtDate === 'function' ? fmtDate(x.ts) : 'Today'],
            ['Confidence', `${Math.round((x.conf || 0.85) * 100)}%`],
            ['Sensor', cam.id.substring(0,8)]
          ].map(([k,v])=>(
            <div key={k}>
              <div style={{ fontSize:10, letterSpacing:'.06em', textTransform:'uppercase', color:'var(--tx-4)', marginBottom:3 }}>{k}</div>
              <div style={{ fontSize:13, color:'var(--tx)', fontWeight:500 }}>{v}</div>
            </div>
          ))}
        </div>

        {/* STATUS INFO */}
        <div style={{ padding:13, borderRadius:9, background:'var(--panel-2)', border:'1px solid var(--line)', display:'flex', flexDirection:'column', gap:11 }}>
          <div className="disp" style={{ fontSize:11, fontWeight:600, letterSpacing:'.05em', textTransform:'uppercase', color:'var(--tx-3)' }}>Notification</div>
          <div style={{ display:'flex', alignItems:'center', justifyContent:'space-between' }}>
            <span style={{ fontSize:12, color:'var(--tx-3)' }}>Status</span>
            <span style={{ display:'inline-flex', alignItems:'center', gap:6, fontSize:11, fontWeight:600, color: 'var(--ok)' }}>
              <Icon name="check" size={12}/>Logged</span>
          </div>
        </div>

        {/* ACKNOWLEDGE BUTTON */}
        <button 
          onClick={() => onAck(n)} 
          disabled={isRead} 
          style={{ height:42, borderRadius:9, fontWeight:600, fontSize:13.5,
            color: isRead ? 'var(--tx-3)' : '#fff', 
            background: isRead ? 'var(--panel-2)' : 'var(--ac)',
            border: `1px solid ${isRead ? 'var(--line)' : 'var(--ac)'}`, 
            transition: 'all 0.2s ease',
            boxShadow: isRead ? 'none' : '0 4px 16px var(--ac-glow)', 
            cursor: isRead ? 'default' : 'pointer',
            display:'flex', alignItems:'center', justifyContent:'center', gap:8 
          }}>
          <Icon name="check" size={16}/>
          {isRead ? 'Acknowledged' : 'Acknowledge incident'}
        </button>
      </div>
    </div>);
}

function NotifRow({ n, active, onClick }){
  const x = n.inc; 
  const cam = (window.CAMERAS || []).find(c=>c.id===x.camId) || { name: 'Network Stream', id: x.camId };
  
  const isUnread = !n.read;
  const confidencePercent = Math.round((x.conf || 0.85) * 100);
  const rowStyle = {
    display:'flex', alignItems:'center', gap:13, width:'100%', textAlign:'left',
    padding:'11px 14px', borderRadius:9, transition:'all .2s ease', cursor:'pointer',
    background: active ? 'var(--panel-3)' : (isUnread ? 'rgba(239, 68, 68, 0.05)' : 'var(--panel)'),
    border: `1px solid ${active ? 'var(--ac)' : (isUnread ? 'rgba(239, 68, 68, 0.3)' : 'var(--line)')}`,
    boxShadow: isUnread && !active ? 'inset 4px 0 0 var(--fire), 0 0 15px rgba(239, 68, 68, 0.1)' : 'none'
  };

  return (
    <button 
      onClick={onClick} style={rowStyle} onMouseEnter={e=>{ if(!active){e.currentTarget.style.background=isUnread?'rgba(239, 68, 68, 0.1)':'var(--panel-2)';}}}
      onMouseLeave={e=>{ if(!active){e.currentTarget.style.background=isUnread?'rgba(239, 68, 68, 0.05)':'var(--panel)';}}}>
      <span style={{ width: 8, height: 8, borderRadius:'50%', flex:'0 0 auto',background: isUnread ? 'var(--fire)' : 'transparent', 
        boxShadow: isUnread ? '0 0 8px var(--fire)' : 'none',animation: isUnread ? 'pulse-dot 1.5s infinite' : 'none'}}/>

      <TypeBadge type={x.type} size="m" withLabel={false}/>
      
      <div style={{ minWidth:0, flex:'0 0 196px' }}>
        <span className="mono" style={{ fontSize: 14, fontWeight: 700, color: 'var(--ac-2)', background: 'rgba(59, 130, 246, 0.15)', padding: '1px 4px', borderRadius: 3, border: '1px solid rgba(59, 130, 246, 0.2)' }}>
            {confidencePercent}%
        </span>
      </div>
      
      <div style={{ minWidth:0, flex:'0 0 196px' }}>
        <div style={{ fontSize:13, fontWeight:600, color: isUnread ? '#fff' : 'var(--tx)', overflow:'hidden', textOverflow:'ellipsis', whiteSpace:'nowrap' }}>{x.note}</div>
        <div className="mono" style={{ fontSize:10.5, color:'var(--tx-4)' }}>{n.id.substring(0,8)}</div>
      </div>
      
      <div style={{ display:'flex', alignItems:'center', gap:7, minWidth:0, flex:1 }}>
        <Icon name="camera" size={13} style={{ color:'var(--tx-4)' }}/>
        <span style={{ fontSize:12.5, color:'var(--tx-2)', overflow:'hidden', textOverflow:'ellipsis', whiteSpace:'nowrap' }}>{cam.name}</span>
      </div>
      
      <div style={{ textAlign:'right', flex:'0 0 auto', width:78 }}>
        <div className="mono" style={{ fontSize:12, color:'var(--tx)' }}>{fmtTime(x.ts)}</div>
        <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'flex-end', gap: 6, marginTop: 2 }}>
            <div className="mono" style={{ fontSize:10, color: isUnread ? 'var(--fire)' : 'var(--tx-4)' }}>
                {window.relTime ? window.relTime(x.ts) : 'Just now'}
            </div>
        </div>
      </div>
      
      <SevBadge sev={x.sev}/>
    </button>);
}

function Notifications({ list = [], onAcknowledge }){
  const [allDays, setAllDays] = useState(false);
  const [day, setDay] = useState(NOW);
  const [types, setTypes] = useState(window.INCIDENT_TYPES.map(t => t.key)); 
  const [camId, setCamId] = useState('all');
  const [sel, setSel] = useState(null);

  const camOpts = [{value:'all',label:'All cameras'}, ...(window.CAMERAS || []).map(c=>({value:c.id,label:c.name}))];

  const filtered = useMemo(()=> (list || []).filter(n=>{
    const x = n.inc;
    if(!allDays && !sameDay(x.ts, day)) return false;
    const resolvedType = window.resolveIncidentKey(x.type);
    const activeCats = window.ACTIVE_CATEGORIES || [];
    if (!activeCats.includes(resolvedType)) return false;
    if(!types.includes(resolvedType)) return false;
    if(camId!=='all' && x.camId!==camId) return false;
    return true;
  }),[list, allDays, day, types, camId, window.ACTIVE_CATEGORIES]);

  const ack = n => { 
    if (onAcknowledge) onAcknowledge(n.id); 
    setSel({...n, read: true}); 
  };

  return (
    <div style={{ position:'relative', height:'100%', display:'flex', flexDirection:'column', padding:'16px 20px 18px', gap:14 }}>
      <div style={{ display:'flex', alignItems:'center', gap:12 }}>
          <h2 className="disp" style={{ margin:0, fontSize:17 }}>Notifications Log ({filtered.length})</h2>
          <span style={{ fontSize:12, color:'var(--tx-3)' }}>AI Live Feed Active</span>
      </div>

      <div style={{ display:'grid', gridTemplateColumns:'258px 1fr', gap:14, flex:1, minHeight:0 }}>
        {/* SIDEBAR */}
        <div style={{ display:'flex', flexDirection:'column', gap:12, overflowY:'auto', minHeight: 0, paddingBottom: 50, paddingRight: 4 }}>
          <Panel title="Date" icon="calendar" pad={14} style={{ flexShrink: 0 }}>
            <Calendar selected={day} onPick={d=>{ setDay(d); setAllDays(false); }}/>
          </Panel>
          
          <Panel title="Incident Type" icon="filter" pad={14} style={{ flexShrink: 0 }}>
            <FilterChecks selected={types} onToggle={k => setTypes(t=>t.includes(k)?t.filter(x=>x!==k):[...t,k])}/>
          </Panel>
          <Panel title="Camera Source" icon="camera" pad={14} style={{ flexShrink: 0 }}>
            {/*DROPDOWN */}
            <div style={{ position: 'relative' }}>
              <select 
                value={camId} 
                onChange={(e) => setCamId(e.target.value)}
                style={{ 
                  width: '100%', appearance: 'none', background: 'var(--panel-2)', 
                  border: '1px solid var(--line)', color: 'var(--tx)', 
                  padding: '9px 12px', borderRadius: 8, fontSize: 13, cursor: 'pointer',
                  fontWeight: 500, outline: 'none'
                }}
              >
                {camOpts.map(opt => (
                  <option key={opt.value} value={opt.value} style={{ background: '#0a0e16', color: '#fff' }}>
                    {opt.label}
                  </option>
                ))}
              </select>
              <Icon name="chevdown" size={15} style={{ position: 'absolute', right: 12, top: 10, color: 'var(--tx-3)', pointerEvents: 'none' }}/>
            </div>
          </Panel>
        </div>

        {/* LIST */}
        <div style={{ display:'flex', flexDirection:'column', gap:8, overflowY:'auto' }}>
          {filtered.length===0 ? (
            <div style={{ textAlign:'center', color:'var(--tx-4)', marginTop:100 }}>
              <Icon name="bell" size={32}/><p>Listening for detections...</p>
            </div>
          ) : (
            filtered.map(n=>(<NotifRow key={n.id} n={n} active={sel&&sel.id===n.id} onClick={()=>setSel(n)}/>))
          )}
        </div>
      </div>
      {sel && <NotifDetail n={sel} onClose={()=>setSel(null)} onAck={ack}/>}
    </div>);
}

function tabBtn(on){
  return { padding:'7px 12px', borderRadius:7, fontSize:12, fontWeight:600,
    color: on?'#fff':'var(--tx-3)', background: on?'var(--ac)':'var(--panel-2)',
    border:`1px solid ${on?'var(--ac)':'var(--line)'}`, cursor:'pointer', flex:'0 0 auto' };
}

Object.assign(window, { Notifications, NotifRow, NotifDetail });
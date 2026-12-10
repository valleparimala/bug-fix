/* ============================================================
   Sentinel-AI — shared UI kit
   ============================================================ */
const { useState, useEffect, useRef, useMemo } = React;
const API_URL = window.BACKEND_URL || "http://localhost:8000";

/* ---------- icons ---------- */
const ICON_PATHS = {
  live:        '<circle cx="12" cy="12" r="3.2"/><path d="M5.5 5.5a9 9 0 0 0 0 13M18.5 5.5a9 9 0 0 1 0 13M8 8a5 5 0 0 0 0 8M16 8a5 5 0 0 1 0 8"/>',
  grid:        '<rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/>',
  shield:      '<path d="M12 3l7 3v5c0 4.5-3 8-7 10-4-2-7-5.5-7-10V6l7-3z"/><path d="M9 12l2 2 4-4"/>',
  chart:       '<path d="M4 20V10M10 20V4M16 20v-7M22 20H2"/>',
  bell:        '<path d="M18 8a6 6 0 1 0-12 0c0 7-3 9-3 9h18s-3-2-3-9"/><path d="M13.7 21a2 2 0 0 1-3.4 0"/>',
  camera:      '<path d="M23 7l-7 5 7 5V7z"/><rect x="1" y="5" width="15" height="14" rx="2"/>',
  expand:      '<path d="M15 3h6v6M9 21H3v-6M21 3l-7 7M3 21l7-7"/>',
  collapse:    '<path d="M4 14h6v6M20 10h-6V4M14 10l7-7M10 14l-7 7"/>',
  play:        '<path d="M6 4l14 8-14 8z"/>',
  pause:       '<path d="M7 5h3v14H7zM14 5h3v14h-3z"/>',
  prev:        '<path d="M19 5v14L9 12zM6 5v14"/>',
  next:        '<path d="M5 5v14l10-7zM18 5v14"/>',
  calendar:    '<rect x="3" y="4" width="18" height="17" rx="2"/><path d="M3 9h18M8 2v4M16 2v4"/>',
  filter:      '<path d="M3 5h18l-7 8v6l-4-2v-4z"/>',
  search:      '<circle cx="11" cy="11" r="7"/><path d="M21 21l-4-4"/>',
  chevdown:    '<path d="M6 9l6 6 6-6"/>',
  chevright:   '<path d="M9 6l6 6-6 6"/>',
  chevleft:    '<path d="M15 6l-6 6 6 6"/>',
  alert:       '<path d="M12 9v4M12 17h.01M10.3 3.9 1.8 18a2 2 0 0 0 1.7 3h17a2 2 0 0 0 1.7-3L13.7 3.9a2 2 0 0 0-3.4 0z"/>',
  check:       '<path d="M20 6 9 17l-5-5"/>',
  x:           '<path d="M18 6 6 18M6 6l12 12"/>',
  dot:         '<circle cx="12" cy="12" r="6"/>',
  helmet:      '<path d="M3 16a9 9 0 0 1 18 0M2 16h20v2H2zM8 16V9a4 4 0 0 1 8 0v7"/>',
  flame:       '<path d="M12 3c2 4 6 5 6 9a6 6 0 0 1-12 0c0-2 1-3 2-4 .5 1.5 1.5 2 2 2-1-3 0-5 2-7z"/>',
  zap:         '<path d="M13 2L3 14h9l-1 8 10-12h-9l1-8z"/>',
  cloud:       '<path d="M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z"/>',
  person:      '<circle cx="12" cy="6" r="3"/><path d="M5 21c0-4 3.5-7 7-7s7 3 7 7"/>',
  fight:       '<path d="M5 12l3-3 3 3-2 5zM19 12l-3-3-3 3 2 5M8 9 6 5M16 9l2-4"/>',
  rec:         '<circle cx="12" cy="12" r="5"/>',
  signal:      '<path d="M4 20v-4M9 20v-8M14 20v-12M19 20V4"/>',
  clock:       '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
  map:         '<path d="M9 4 3 6v14l6-2 6 2 6-2V4l-6 2zM9 4v14M15 6v14"/>',
  download:    '<path d="M12 3v12M7 10l5 5 5-5M4 21h16"/>',
  settings:    '<circle cx="12" cy="12" r="3"/><path d="M12 2v3M12 19v3M2 12h3M19 12h3M5 5l2 2M17 17l2 2M19 5l-2 2M7 17l-2 2"/>',
  pin:         '<path d="M12 21s7-6 7-11a7 7 0 0 0-14 0c0 5 7 11 7 11z"/><circle cx="12" cy="10" r="2.5"/>',
  enter: '<path d="M15 3h4a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2h-4M10 17l5-5-5-5M15 12H3"/>',
  exit: '<path d="M9 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h4M16 17l5-5-5-5M21 12H9"/>',
  car: '<path d="M5 17h14l1-5-2-5H6l-2 5 1 5z"/><circle cx="7.5" cy="17.5" r="1.5"/><circle cx="16.5" cy="17.5" r="1.5"/><path d="M6 12h12"/>',
  zoomin:  '<circle cx="11" cy="11" r="7"/><path d="M21 21l-4-4M11 8v6M8 11h6"/>',
  zoomout: '<circle cx="11" cy="11" r="7"/><path d="M21 21l-4-4M8 11h6"/>',
  review: '<path d="M9 4H7a2 2 0 0 0-2 2v13a2 2 0 0 0 2 2h10a2 2 0 0 0 2-2V6a2 2 0 0 0-2-2h-2"/><rect x="9" y="2" width="6" height="4" rx="1"/><path d="M9 13l2 2 4-4"/>',
  sun:'<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.42 1.42M17.66 17.66l1.41 1.41M2 12h2M20 12h2M4.93 19.07l1.42-1.42M17.66 6.34l1.41-1.41"/>',
  moon:'<path d="M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8z"/>',
};
function Icon({ name, size = 18, stroke = 1.7, fill = 'none', style, ...rest }){
  return (
    <svg width={size} height={size} viewBox="0 0 24 24" fill={fill} stroke="currentColor"
      strokeWidth={stroke} strokeLinecap="round" strokeLinejoin="round"
      style={{ flex:'0 0 auto', ...style }} {...rest}
      dangerouslySetInnerHTML={{ __html: ICON_PATHS[name] || '' }} />
  );
}

/* ---------- atoms ---------- */
function StatusDot({ status }){
  const map = { live:'var(--live)', recording:'var(--fire)', offline:'var(--tx-4)' };
  const c = map[status] || 'var(--tx-3)';
  return <span style={{ width:8, height:8, borderRadius:'50%', background:c, flex:'0 0 auto',
    // boxShadow: status!=='offline' ? `0 0 8px ${c}` : 'none',
    // animation: status==='live' ? 'pulse-dot 2.4s ease-in-out infinite' : 'none',
    boxShadow:'none',
    animation:'none',
    display:'inline-block' }} />;
}

function LiveTag({ status }){
  if (status === 'offline') return (
    <span className="mono" style={{ fontSize:10, letterSpacing:'.1em', color:'var(--tx-4)',
      border:'1px solid var(--line)', padding:'2px 6px', borderRadius:4 }}>OFFLINE</span>);
  if (status === 'recording') return (
    <span className="mono" style={{ display:'inline-flex', alignItems:'center', gap:4, fontSize:10,
      letterSpacing:'.08em', color:'var(--ac)', fontWeight:600 , background:'rgba(49,95,145,.08)', border:'1px solid rgba(49,95,145,.15)', padding:'3px 7px', borderRadius:5}}>
      <Icon name="rec" size={9} fill="var(--fire)" stroke="0" style={{animation:'blink 1.4s step-end infinite'}}/>REC</span>);
  return (
    <span className="mono" style={{ display:'inline-flex', alignItems:'center', gap:5, fontSize:9.5,
      letterSpacing:'.04em', color:'var(--live)', fontWeight:600 }}>
      <StatusDot status="live"/>LIVE</span>);
}

function TypeBadge({ type, size = 'md', withLabel = true }){
  // Resolve 'car', 'truck', 'bus', 'motorcycle' to the 'vehicle' style
  const resolvedType = window.resolveIncidentKey ? window.resolveIncidentKey(type) : type;
  const t = (window.TYPE_BY_KEY && window.TYPE_BY_KEY[resolvedType]) || window.TYPE_BY_KEY['vehicle'] || window.TYPE_BY_KEY['unknown'];
  if (!t) return null; const s = size === 'sm';
  return (
    <span style={{ display:'inline-flex', alignItems:'center', gap:6, padding: s ? '2px 7px' : '3px 9px', borderRadius:999, fontSize: s?10.5:12, fontWeight:600, color:'var(--tx-2)', background:'var(--panel-2)', border:'1px solid var(--line)', whiteSpace:'nowrap' }}>
      {/* <span style={{ fontSize: s ? 11 : 13, lineHeight: 1, display: 'flex', alignItems: 'center'  }}>{t.emoji}</span>{withLabel && t.short} */}
      <span style={{ width:6, height:6, borderRadius:'50%', background:t.hex, display:'inline-block'}} />
    </span>
  );
}
function SevBadge({ sev }){
  const s = (window.SEVERITY_STYLES && window.SEVERITY_STYLES[sev]) || { label: 'UNKNOWN', color: 'var(--tx-4)' }; const c = s.color;
  return <span className="mono" style={{ fontSize: 9.5, letterSpacing: '.08em', fontWeight: 700, color: c, padding: '2px 6px', borderRadius: 4, background: c === 'var(--tx-4)' ? 'var(--panel-2)' : `${c}12`, border: `1px solid ${c}25` }}>{s.label}</span>;
}

// function SevBadge({ sev }){
//   const map = { critical:['CRITICAL','var(--fire)'], high:['HIGH','var(--ppe)'],
//     medium:['MEDIUM','var(--ac-2)'], low:['LOW','var(--tx-3)'] };
//   const [txt,c] = map[sev] || map.low;
//   return <span className="mono" style={{ fontSize:9.5, letterSpacing:'.08em', fontWeight:700,
//     color:c, padding:'2px 6px', borderRadius:4, background:`${c==='var(--tx-3)'?'#ffffff10':c+'1a'}`,
//     border:`1px solid ${c}40` }}>{txt}</span>;
// }

function IconBtn({ icon, label, active, onClick, danger, size = 34, title }){
  return (
    <button onClick={onClick} title={title || label} style={{
      display:'inline-flex', alignItems:'center', justifyContent:'center', gap:7,
      height:size, padding: label ? '0 13px' : 0, width: label ? 'auto' : size,
      borderRadius:8, fontSize:13, fontWeight:500, letterSpacing:'.01em',
      color: active ? '#fff' : 'var(--tx-2)',
      background: active ? 'var(--ac)' : 'var(--panel-2)',
      border:`1px solid ${active ? 'var(--ac)' : 'var(--line)'}`,
      // boxShadow: active ? '0 0 0 1px var(--ac), 0 4px 14px var(--ac-glow)' : 'none',
      boxShadow:'none',
      transition:'all .14s ease' }}
      onMouseEnter={e=>{ if(!active){e.currentTarget.style.background='var(--hover)';e.currentTarget.style.color='var(--tx)';}}}
      onMouseLeave={e=>{ if(!active){e.currentTarget.style.background='var(--panel-2)';e.currentTarget.style.color='var(--tx-2)';}}}>
      {icon && <Icon name={icon} size={16}/>}{label}
    </button>);
}

function Segmented({ options, value, onChange, size = 'md', buttonColor = 'var(--ac)'}){
  const s = size === 'sm';
  return (
    <div style={{ display:'inline-flex', gap:3, padding:3, borderRadius:9,
      background:'var(--bg-2)', border:'1px solid var(--line)' }}>
      {options.map(o => {
        const val = typeof o === 'object' ? o.value : o;
        const lab = typeof o === 'object' ? o.label : o;
        const on = val === value;
        return (
          <button key={val} onClick={()=>onChange(val)} style={{
            padding: s ? '4px 9px' : '6px 13px', borderRadius:6, fontSize: s?12:13, fontWeight:600,
            letterSpacing:'.01em', color: on ? '#fff' : 'var(--tx-3)',
            background: on ? buttonColor : 'transparent',
            transition:'all .13s ease', whiteSpace:'nowrap' }}
            onMouseEnter={e=>{ if(!on) e.currentTarget.style.color='var(--tx)'; }}
            onMouseLeave={e=>{ if(!on) e.currentTarget.style.color='var(--tx-3)'; }}>{lab}</button>);
      })}
    </div>);
}

function Panel({ title, icon, right, children, pad = 16, style, bodyStyle }){
  return (
    <div style={{ background:'var(--panel)', border:'1px solid var(--line)', borderRadius:'var(--radius)',
      boxShadow:'var(--panel-shadow, none)', display:'flex', flexDirection:'column', minHeight:0, ...style }}>
      {title && (
        <div style={{ display:'flex', alignItems:'center', gap:9, padding:'12px 16px',
          borderBottom:'1px solid var(--line)' }}>
          {icon && <Icon name={icon} size={15} style={{ color:'var(--tx-3)', flex:'0 0 auto' }}/>}
          <span className="disp" style={{ fontSize:13, fontWeight:600, letterSpacing:'0',
            textTransform:'none', color:'var(--tx-2)', flex:1, minWidth:0, whiteSpace:'nowrap',
            overflow:'hidden', textOverflow:'ellipsis' }}>{title}</span>
          <div style={{ flex:'0 0 auto' }}>{right}</div>
        </div>)}
      <div style={{ padding:pad, minHeight:0, flex:1, ...bodyStyle }}>{children}</div>
    </div>);
}

/* ---------- detection overlay ---------- */
function Reticle({ color, w = 14 }){
  const c = { position:'absolute', width:w, height:w, borderColor:color, borderStyle:'solid' };
  return (<>
    <span style={{ ...c, top:-1, left:-1, borderWidth:'2px 0 0 2px' }}/>
    <span style={{ ...c, top:-1, right:-1, borderWidth:'2px 2px 0 0' }}/>
    <span style={{ ...c, bottom:-1, left:-1, borderWidth:'0 0 2px 2px' }}/>
    <span style={{ ...c, bottom:-1, right:-1, borderWidth:'0 2px 2px 0' }}/>
  </>);
}

// FIX 1: BOUNDING BOXES 0-100 PERCENTAGES WITH ALPR BANNER
function DetectionBox({ box, large }){
  // const t = (window.TYPE_BY_KEY && window.TYPE_BY_KEY[box.type]) || window.TYPE_BY_KEY['vehicle'] || window.TYPE_BY_KEY['unknown'];
  // const c = t ? t.hex : '#3B82F6';
  const left = box.x;
  const top = box.y;
  const width = box.w;
  const height = box.h;

  // Extract license plate text
  const plateText = box.license_plate || box.plate || null;

   // 2. Format the text label (e.g., 'CAR', 'TRUCK', 'BUS')
  const vehicleType = (box.type || 'VEHICLE').toUpperCase();

  // const c = plateText ? '#4f8068' : '#607d94';
  const c = '#607d94';
  // const displayEmoji = plateText ? '📸' : (t ? t.emoji : '🚘');

  // Formatting: e.g. "CAR · AP05JEO" or "TRUCK"
  // const labelText = plateText
  //   ? `${vehicleType} · ${plateText}`
  //   : vehicleType;

  const rawConfidence = box.confidence ?? box.conf ?? 0.85;

  const confidence = Math.round(
    Math.min(1, Math.max(0, rawConfidence)) * 100
  );

const labelText = plateText
  ? `${vehicleType} · ${plateText} · ${confidence}%`
  : `${vehicleType} · ${confidence}%`;

  return (
    <div style={{
      position:'absolute', left:left+'%', top:top+'%', width:width+'%', height:height+'%',
      border:`1.5px solid ${c}`,
      boxShadow:'none',
      // boxShadow:`0 0 0 1px ${c}40, inset 0 0 14px ${c}22`,
      borderRadius:3, zIndex: 100, pointerEvents: 'none',
      transition: 'border-color 0.2s ease'
    }}>
      {/* High-Tech Industry Standard ALPR Floating Pill */}
      <div className="mono" style={{
        position: 'absolute',
        top: top < 6 ? 3 : (large ? -27 : -22),
        // top: large ? -27 : -22, left: -1,
        display: 'flex', alignItems: 'center',
        padding: large ? '4px 10px' : '3px 6px',
        borderRadius: 3,
        background: 'rgba(22, 27, 32, 0.88)',  color:'#ffffff',
        fontSize: large ? 11 : 9, fontWeight: 600,
        letterSpacing: '0', whiteSpace: 'nowrap',
        // boxShadow: `0 4px 12px ${c}60`
        boxShadow:'none'
      }}>
        {labelText}
        {/* <span style={{ fontSize: large ? 14 : 11, lineHeight: 1 }}>{t ? t.emoji : '🚘'}</span>
        <span>{labelText}</span> */}
      </div>
    </div>
  );
}


function DetectionOverlay({ camId, large /*, scanning = true */}){
  const [tick, setTick] = React.useState(0);
  React.useEffect(() => {
    const h = () => setTick(t => t + 1);
    window.addEventListener('ai-update', h);
    const timer = setInterval(h, 1000);
    return () => {
      window.removeEventListener('ai-update', h);
      clearInterval(timer);
    }
  }, []);

  const boxes = window.detectionsFor(camId);
  return (
    <div style={{ position:'absolute', inset:0, pointerEvents:'none', overflow:'hidden', zIndex: 50 }}>
      {/* {scanning && (
        <div style={{ position:'absolute', left:0, right:0, height:2, top:0,
          background:'linear-gradient(90deg,transparent,var(--live),transparent)', opacity:.55,
          animation:'scan 4.5s linear infinite' }}/>)} */}
      {boxes.map((b,i)=><DetectionBox key={i} box={b} large={large}/>)}
    </div>);
}

/* ---------- live detection status pill (Bottom Left of Camera) ---------- */
const SEVERITY_RANK = {
  'fire': 100, 'fight': 90, 'violence': 90, 'smoke': 80, 'ppe': 70, 'ppe-violation': 70,
  'crowd': 60, 'person': 50, 'vehicle': 40, 'animal': 30, 'unknown': 0
};

function ActiveDetectionPill({ camId }) {
  const [tick, setTick] = React.useState(0);

  React.useEffect(() => {
    const h = () => setTick(t => t + 1);
    window.addEventListener('ai-update', h);
    return () => window.removeEventListener('ai-update', h);
  }, []);

  const boxes = window.detectionsFor ? window.detectionsFor(camId) : [];
  if (!boxes || boxes.length === 0) return null; // Hide if nothing is detected

   let uniqueTypes = [...new Set(boxes.map(b => b.type))];

  // 2. Filter ONLY medium-to-critical severities (Rank 60+)
  // This ignores standard people/cars but keeps Fire, Smoke, Violence, PPE, Crowd
  uniqueTypes = uniqueTypes.filter(type => (SEVERITY_RANK[type] || 0) >= 60);
  if (uniqueTypes.length === 0) return null;

  // 3. Sort so highest severity emoji is on the left
  uniqueTypes.sort((a, b) => (SEVERITY_RANK[b] || 0) - (SEVERITY_RANK[a] || 0));

  const typesToDisplay = uniqueTypes.map(type => (window.TYPE_BY_KEY && window.TYPE_BY_KEY[type])).filter(Boolean);

  return (
    <div style={{
      position: 'absolute', bottom: 12, left: 12, zIndex: 20,
      display: 'flex', alignItems: 'center', gap: 10,
      background: 'rgba(10, 14, 22, 0.85)', backdropFilter: 'blur(6px)',
      padding: '6px 12px', borderRadius: 20,
      border: `1px solid rgba(255,255,255,0.15)`, boxShadow: `0 4px 12px rgba(0,0,0,0.5)`
    }}>
      {typesToDisplay.map((t, i) => (
         <div key={i} style={{ display: 'flex', alignItems: 'center', gap: 4 }}>
            <span style={{ fontSize: 18, lineHeight: 1 }}>{t.emoji}</span>
            <span style={{ width: 5, height: 5, borderRadius: '50%', background: t.hex, boxShadow: `0 0 6px ${t.hex}` }} />
         </div>
      ))}
    </div>
  );
}

function CameraDangerTint({ camId, isSpotlight }) {
  const [tick, setTick] = React.useState(0);

  React.useEffect(() => {
    const h = () => setTick(t => t + 1);
    window.addEventListener('ai-update', h);
    return () => window.removeEventListener('ai-update', h);
  }, []);

  // HIDE if in spotlight view!
  if (isSpotlight) return null;

  const boxes = window.detectionsFor ? window.detectionsFor(camId) : [];
  if (!boxes || boxes.length === 0) return null;
  const hasThreat = boxes.some(b => (SEVERITY_RANK[b.type] || 0) >= 60);

  if (!hasThreat) return null;

  // If a threat exists, always tint the screen with strict security RED
  const dangerRed = '#fc3232';

  return (
    <div style={{
      position: 'absolute', inset: 0, zIndex: 12, pointerEvents: 'none',
      boxShadow: `inset 0 0 70px ${dangerRed}65`, // Creates a strong colored glow on the edges
      background: `${dangerRed}15`, // Light transparent overlay over the whole video
      border: `1px solid ${dangerRed}80`,
      animation: 'pulse-tint 2s infinite ease-in-out',
      transition: 'all 0.3s ease'
    }} />
  );
}

/* ---------- camera tile ---------- */
function CameraTile({ cam, onSelect, detect = false, active = false, compact = false, large = false, allowDelete = false ,fit = 'cover' }){
  const [version, setVersion] = React.useState(0);
  const [streamError, setStreamError] = React.useState(false);
  const [isDeleting, setIsDeleting] = React.useState(false)

  React.useEffect(() => {
    const refresh = () => {
      setVersion(v => v + 1);
      setStreamError(false);
    };
    window.addEventListener('videosLoaded', refresh);
    window.addEventListener('liveEventsUpdated', refresh);
    return () => {
      window.removeEventListener('videosLoaded', refresh);
      window.removeEventListener('liveEventsUpdated', refresh);
    }
  }, []);

  const videoSrc = window.VIDEO_REGISTRY ? window.VIDEO_REGISTRY[cam.id] : null;
  const off = cam.status === 'offline';

   return (
    <div className="cam-tile" style={{ position:'relative', width:'100%', height:'100%', borderRadius:8, overflow:'hidden', border: active ?'2px solid var(--ac)' : '1px solid var(--line)', background:'#0a0a0a', boxShadow:active ? '0 0 0 1px rgba(49,95,145,.08)': 'none',transition:'border-color .15s ease, box-shadow .15s ease'}}>
      {/* Interaction Shield */}
      <div onClick={(e) => { if (onSelect) { e.stopPropagation(); onSelect(cam); } }} style={{ position:'absolute', inset:0, zIndex:10, cursor:'pointer' }} />
      {off ? (
        <div style={{ position:'absolute', inset:0, display:'flex', flexDirection:'column', alignItems:'center', justifyContent:'center', gap:7, color:'#aeb5bc', background:'#20252a' }}>
          <Icon name="camera" size={22}/><span style={{ fontSize:11.5, fontWeight:500 }}>Camera Offline</span>
        </div>
        // <div style={{ position:'absolute', inset:0, display:'flex', alignItems:'center', justifyContent:'center', color:'var(--tx-4)', background:'#000' }}>
        //   <Icon name="camera" size={22}/><span className="mono" style={{ fontSize:11, marginLeft:8 }}>OFFLINE</span>
        // </div>
      ) : (
        <div style={{ position:'absolute', inset:0 }}>
          {/* Priority 1: Direct Local Video Playback */}
          {videoSrc ? ( <video key={videoSrc} src={videoSrc} autoPlay loop muted playsInline style={{ width:'100%', height:'100%', objectFit:'fit' }} /> ) : (!streamError ? (
            /* Priority 2: Real-time Live Stream from Go API */
            <img src={`${API_URL}/api/cameras/${cam.id}/stream`} alt={cam.name} onError={() => setStreamError(true)} style={{ width:'100%', height:'100%', objectFit:'cover' }} />
          ) : (
            /* Priority 3: Fallback scene if server stream is unavailable */
            <div style={{ width:'100%', height:'100%', background:'#111' }}>
               <div style={{ position:'absolute', inset:0, display:'flex', alignItems:'center', justifyContent:'center', background:'rgba(0,0,0,0.4)' }}>
                  {/* <span className="mono" style={{ fontSize:9, color:'rgba(255,255,255,0.4)', textAlign:'center' }}>Stream Offline</span> */}
                  <div style={{ display:'flex', flexDirection:'column', alignItems:'center', gap:7, color:'#b5bcc3' }}><Icon name="camera" size={20}/><span style={{ fontSize:11.5, fontWeight:500 }}>Video unavailable</span></div>
               </div>
            </div>
          ))}
        </div>
      )}

      {/* Standard Overlays (Labels/Status) */}
      <div style={{ position:'absolute', left:0, right:0, bottom:0, height:'38%', pointerEvents:'none', background:'linear-gradient(180deg, transparent, rgba(0,0,0,.52))', zIndex:4 }} />
      <div style={{ position:'absolute', left:10, bottom:9, display:'flex', alignItems:'center', gap:7, maxWidth:'70%', padding:'5px 8px', borderRadius:5, background:'rgba(20,24,28,.78)', backdropFilter:'blur(3px)', zIndex:8, pointerEvents:'none' }}>
        <span style={{ width:7, height:7, borderRadius:'50%', background: cam.status === 'offline' ? '#8c96a0' : '#3ca66b', flex:'0 0 auto' }} />
        <span style={{ color:'#fff', fontSize:11.5, fontWeight:600, overflow:'hidden', textOverflow:'ellipsis', whiteSpace:'nowrap' }}>{cam.name || 'Camera'}</span>
      </div>
      {/* <div style={{ position:'absolute', inset:0, pointerEvents:'none', background:'linear-gradient(180deg,rgba(0,0,0,0.3),transparent,rgba(0,0,0,0.4))' }}/> */}
      {/* <div style={{ position:'absolute', top:0, left:0, right:0, display:'flex', padding:9, pointerEvents:'none', zIndex:5 }}><StatusDot status={cam.status}/><span style={{ fontSize:12, fontWeight:600, color:'#fff', marginLeft:8 }}>{cam.name}</span></div> */}

      {/* Dynamic Upper-Right Container for ID and Delete Action */}
      <div style={{ position:'absolute', top:9, right:9, display:'flex', alignItems:'center', gap:8, zIndex:15 }}>
        {/* <span className="mono" style={{ fontSize:10, color:'rgb(255, 255, 255)', pointerEvents:'none', textShadow: '0 2px 4px rgba(0,0,0,0.8)' }}>{cam.id.substring(0,8)}</span> */}
        {/* Delete Button */}
        {allowDelete && (
          <button onClick={(e) => { e.stopPropagation(); /* Prevent opening the spotlight view */ if (confirm(`Are you sure you want to permanently delete camera "${cam.name}"?`)) { setIsDeleting(true); fetch(`${API_URL}/api/cameras/${cam.id}`, { method: 'DELETE' }).then(() => { if (window.loadDBCameras) { window.loadDBCameras(); } /* Refresh grid instantly */ console.log("Successfully deleted camera in DB:", cam.name, " - ", cam.id); }).catch(err => { console.error("failed deleting camera", err); setIsDeleting(false); }); } }} title="Delete Camera" style={{ width: 22, height: 22, borderRadius: 4, /* background:'rgba(30,35,40,.70)', border:'1px solid rgba(255,255,255,.18)', */ background:'rgba(20,24,28,.68)', border:'1px solid rgba(255,255,255,.12)', color:'#ffffff', /* background: 'rgba(239, 68, 68, 0.2)', border: '1px solid rgba(239, 68, 68, 0.4)', color: '#f87171', */ cursor: 'pointer', display: 'flex', alignItems: 'center', justifyContent: 'center', transition: 'background 0.15s' }} onMouseEnter={e => e.currentTarget.style.background = 'rgba(178,83,83,.85)'} onMouseLeave={e => e.currentTarget.style.background = 'rgba(30,35,40,.70)'}>
            <Icon name="x" size={11} stroke={2.5} />
          </button>
        )}
      </div>

      {detect && !off && <DetectionOverlay camId={cam.id} large={large} scanning={!compact}/>}

      {isDeleting && (
        <div style={{ position: 'absolute', inset: 0, background: 'rgba(5, 5, 10, 0.85)', backdropFilter: 'blur(4px)', display: 'flex', flexDirection: 'column', alignItems: 'center', justifyContent: 'center', gap: 8, zIndex: 100 /* Covers the stream and buttons instantly */ }}>
          {/* Re-uses your flashing RED indicator dot */}
          <Icon name="rec" size={24} fill="var(--fire)" stroke="0" style={{ animation: 'blink 1.4s step-end infinite' }} />
          <span className="mono" style={{ fontSize: 10, fontWeight: 700, color:'#ffffff', letterSpacing: '.12em' }}>DELETING...</span>
        </div>
      )}
      {/* {detect && !off && <CameraDangerTint camId={cam.id} isSpotlight={large} />}
      {detect &&!off && <ActiveDetectionPill camId={cam.id} />} */}
    </div>
  );
}

/* ---------- charts (SVG) ---------- */
function StackedBars({ data, height = 200, max, onHover }){
  const W = 100; const m = max || Math.max(1, ...(data||[]).map(d=>d.total||0));
  const bw = 100 / ((data||[]).length||1);
  return (
    <svg viewBox={`0 0 100 ${height}`} preserveAspectRatio="none" style={{ width:'100%', height }}>
      {[0,.25,.5,.75,1].map(g=>(
        <line key={g} x1="0" x2="100" y1={height*g} y2={height*g} stroke="var(--line)" strokeWidth=".4" vectorEffect="non-scaling-stroke"/>))}
      {(data||[]).map((d,i)=>{
        let acc = 0; const x = i*bw + bw*0.18; const w = bw*0.64;
        return (
          <g key={i} onMouseEnter={()=>onHover&&onHover(d,i)} onMouseLeave={()=>onHover&&onHover(null)}>
            <rect x={i*bw} y="0" width={bw} height={height} fill="transparent"/>
            {(window.INCIDENT_TYPES||[]).map(t=>{
              const v = d.byType && d.byType[t.key]; if(!v) return null;
              const h = (v/m)*height*0.94; const y = height - acc - h; acc += h;
              return <rect key={t.key} x={x} y={y} width={w} height={Math.max(h,0)} fill={t.hex} rx="0.6"/>;
            })}
          </g>);
      })}
    </svg>);
}

function AreaSpark({ values, color = 'var(--ac)', height = 54, fill = true }){
  const m = Math.max(1, ...(values||[])); const n = (values||[]).length;
  if(n===0) return <div style={{height}}/>;
  const pts = values.map((v,i)=>[ (i/(n-1))*100, height - (v/m)*height*0.9 - 2 ]);
  const d = pts.map((p,i)=>(i?'L':'M')+p[0].toFixed(1)+' '+p[1].toFixed(1)).join(' ');
  const area = d + ` L100 ${height} L0 ${height} Z`;
  const id = 'sp'+Math.round(values.reduce((a,b)=>a+b,0))+n;
  return (
    <svg viewBox={`0 0 100 ${height}`} preserveAspectRatio="none" style={{ width:'100%', height }}>
      {fill && <><defs><linearGradient id={id} x1="0" y1="0" x2="0" y2="1">
        <stop offset="0" stopColor={color} stopOpacity=".35"/><stop offset="1" stopColor={color} stopOpacity="0"/>
      </linearGradient></defs><path d={area} fill={`url(#${id})`}/></>}
      <path d={d} fill="none" stroke={color} strokeWidth="1.6" vectorEffect="non-scaling-stroke"
        strokeLinejoin="round" strokeLinecap="round"/>
    </svg>);
}

function Donut({ segments, size = 160, thickness = 22, center }){
  const total = (segments||[]).reduce((a,s)=>a+s.value,0) || 1;
  const r = (size - thickness)/2; const C = 2*Math.PI*r; let off = 0;
  return (
    <div style={{ position:'relative', width:size, height:size }}>
      <svg width={size} height={size} style={{ transform:'rotate(-90deg)' }}>
        <circle cx={size/2} cy={size/2} r={r} fill="none" stroke="var(--panel-3)" strokeWidth={thickness}/>
        {(segments||[]).map((s,i)=>{
          const len = (s.value/total)*C; const el = <circle key={i} cx={size/2} cy={size/2} r={r} fill="none"
            stroke={s.color} strokeWidth={thickness} strokeDasharray={`${len} ${C-len}`}
            strokeDashoffset={-off} strokeLinecap="butt"/>; off += len; return el;
        })}
      </svg>
      <div style={{ position:'absolute', inset:0, display:'flex', flexDirection:'column',
        alignItems:'center', justifyContent:'center' }}>
        {center}
      </div>
    </div>);
}

// FIX 3: HBARS WIDTH LIMIT (Prevents spilling out of the box)
function HBars({ rows, max, color = 'var(--ac)' }){
  const m = max || Math.max(1, ...(rows||[]).map(r=>r.value));
  return (
    <div style={{ display:'flex', flexDirection:'column', gap:9 }}>
      {(rows||[]).map((r,i)=>(
        <div key={i} style={{ display:'flex', alignItems:'center', gap:11 }}>
          <span style={{ width:140, fontSize:12.5, color:'var(--tx-2)', overflow:'hidden',
            textOverflow:'ellipsis', whiteSpace:'nowrap', flex:'0 0 auto', display: 'flex', alignItems: 'center', gap: 6 }}>
            {r.emoji && <span style={{ fontSize: 14 }}>{r.emoji}</span>}{r.label}</span>
          <div style={{ flex:1, height:9, borderRadius:5, background:'var(--panel-3)', overflow:'hidden' }}>
            <div style={{ width:`${(r.value/m)*100}%`, height:'100%', borderRadius:5,
              background: r.color || color, transition:'width .5s ease' }}/>
          </div>
          <span className="mono" style={{ width:30, textAlign:'right', fontSize:12, color:'var(--tx)',
            fontWeight:600, flex:'0 0 auto' }}>{r.value}</span>
        </div>))}
    </div>);
}

function Stat({ label, value, sub, color = 'var(--tx)', icon, trend }){
  return (
    <div style={{ display:'flex', flexDirection:'column', gap:5 }}>
      <div style={{ display:'flex', alignItems:'center', gap:7 }}>
        {icon && <Icon name={icon} size={13} style={{ color:'var(--tx-3)' }}/>}
        <span style={{ fontSize:11, letterSpacing:'.06em', textTransform:'uppercase', color:'var(--tx-3)',
          fontWeight:600 }}>{label}</span>
      </div>
      <div style={{ display:'flex', alignItems:'baseline', gap:8 }}>
        <span className="disp" style={{ fontSize:30, fontWeight:700, color, lineHeight:1, letterSpacing:'-.01em' }}>{value}</span>
        {trend && <span className="mono" style={{ fontSize:12, fontWeight:600,
          color: trend[0]==='+' ? 'var(--fire)' : 'var(--ok)' }}>{trend}</span>}
      </div>
      {sub && <span style={{ fontSize:11.5, color:'var(--tx-3)' }}>{sub}</span>}
    </div>);
}

/* legend */
function TypeLegend({ totals, vertical }){
  return (
    <div style={{ display:'flex', flexDirection: vertical?'column':'row', gap: vertical?9:16, flexWrap:'wrap' }}>
      {(totals||[]).map(t=>(
        <div key={t.key} style={{ display:'flex', alignItems:'center', gap:8 }}>
          {t.emoji && <span style={{ fontSize: 15, lineHeight: 1 }}>{t.emoji}</span>}
          <span style={{ width:10, height:10, borderRadius:3, background:t.hex, flex:'0 0 auto' }}/>
          <span style={{ fontSize:12.5, color:'var(--tx-2)' }}>{t.label}</span>
          {t.count!=null && <span className="mono" style={{ fontSize:12.5, color:'var(--tx)', fontWeight:600,
            marginLeft: vertical?'auto':4 }}>{t.count}</span>}
        </div>))}
    </div>);
}

// FIX 4: PREVENT NEGATIVE TIME (Docker drift issue)
window.relTime = function(date) {
  const seconds = Math.floor((Date.now() - new Date(date).getTime()) / 1000);
  if (seconds <= 0) return "Just now";
  if (seconds < 60) return seconds + "s ago";
  return Math.floor(seconds/60) + "m ago";
};


// Retry temporary snapshot failures before showing an unavailable image.
function SnapshotImage({ src, alt, style }){
  const [attempt, setAttempt] = React.useState(0);
  const [failed, setFailed] = React.useState(false);
  const maxRetries = 3;

  React.useEffect(() => {
    setAttempt(0);
    setFailed(false);
  }, [src]);

  React.useEffect(() => {
    if (!failed || !src || attempt >= maxRetries) return;

    const timer = setTimeout(() => {
      setAttempt(value => value + 1);
      setFailed(false);
    }, 2000);

    return () => clearTimeout(timer);
  }, [failed, attempt, src]);

  let imageSrc = src;

  if (src && attempt > 0) {
    const url = new URL(src, window.location.href);
    url.searchParams.set('_snapshot_retry', String(attempt));
    imageSrc = url.href;
  }

  if (failed || !src) {
    return (
      <div style={{
        ...style,
        transform: 'none',
        display:'flex',
        alignItems:'center',
        justifyContent:'center',
        color:'var(--tx-3)',
        fontSize:11.5,
        minHeight:70,
        background:'var(--panel-2)',
        border:'1px dashed var(--line)',
        borderRadius:8
      }}>
        {src && attempt < maxRetries
          ? 'Loading image...'
          : 'Image unavailable'}
      </div>
    );
  }

  return (
    <img
      key={imageSrc}
      src={imageSrc}
      alt={alt}
      style={style}
      draggable={false}
      onError={() => setFailed(true)}
    />
  );
}


// A snapshot shown around the vehicle. `box` is where the vehicle is in the frame, in percent
// ({x,y,w,h}, from the archiver); the image is scaled and shifted with CSS so that the box plus
// some context fills the slot, no re-encoding. Without a box, or with zoom off, the whole frame shows.
// `mult` scales that default crop (below 1 steps out towards the whole frame, never beyond it;
// above 1 steps in) and `pan` moves the centre, in frame %. The view is always clamped so the
// picture fills the slot.
const SHOT_MARGIN = 0.4;    // context around the box, as a share of the box size
const SHOT_MIN_CROP = 30;   // never zoom into less than this % of the frame width/height
function vehicleShotScale(box){
  if (!box || !(box.w > 0) || !(box.h > 0)) return 1;
  const w = Math.max(SHOT_MIN_CROP, box.w * (1 + 2 * SHOT_MARGIN));
  const h = Math.max(SHOT_MIN_CROP, box.h * (1 + 2 * SHOT_MARGIN));
  return Math.max(1, Math.min(100 / w, 100 / h)); // never smaller than the frame itself
}
function vehicleShotCentre(box){
  return box && box.w > 0 && box.h > 0 ? { x: box.x + box.w / 2, y: box.y + box.h / 2 } : { x: 50, y: 50 };
}
// Keeps the centre where the visible span still lies inside the frame.
function clampShotCentre(c, s){
  const half = 50 / s;
  const f = (v) => Math.min(100 - half, Math.max(half, v));
  return { x: f(c.x), y: f(c.y) };
}
function vehicleShotView(box, mult = 1, pan = { x:0, y:0 }){
  const s = Math.max(1, vehicleShotScale(box) * mult);
  if (s === 1) return { s, transform: undefined };
  const c0 = vehicleShotCentre(box);
  const c = clampShotCentre({ x: c0.x + pan.x, y: c0.y + pan.y }, s);
  return { s, transform: `scale(${s.toFixed(3)}) translate(${(50 - c.x).toFixed(2)}%, ${(50 - c.y).toFixed(2)}%)` };
}
// `zoomable` adds zoom-out / zoom-in on the picture: the operator steps out to the whole frame or
// in on the vehicle (up to SHOT_MAX_MULT times the default crop), drags the zoomed picture around,
// and double-clicks to switch between the default crop and the whole frame. Everything resets when
// the picture changes. Thumbnails inside another button (strip cards, log rows) leave it off.
const SHOT_STEP = 1.3;
const SHOT_MAX_MULT = 3;
const shotBtn = { width:32, height:28, display:'inline-flex', alignItems:'center', justifyContent:'center', color:'#ffffff', padding:0 };
function VehicleShot({ src, box, zoom = true, alt = '', style, zoomable = false }){
  const [level, setLevel] = React.useState(0);         // steps from the default crop (negative = out)
  const [pan, setPan] = React.useState({ x:0, y:0 });  // frame % away from the vehicle centre
  const [dragging, setDragging] = React.useState(false);
  const drag = React.useRef(null);  // { x, y, px, py } while a pointer is down
  const slot = React.useRef(null);
  React.useEffect(() => { setLevel(0); setPan({ x:0, y:0 }); }, [src]);
  const mult = Math.pow(SHOT_STEP, level);
  const active = zoom || level !== 0;
  const { s, transform } = active ? vehicleShotView(box, mult, pan) : { s:1, transform:undefined };
  React.useEffect(() => { if (s === 1 && (pan.x !== 0 || pan.y !== 0)) setPan({ x:0, y:0 }); }, [s]);
  const canOut = s > 1, canIn = mult < SHOT_MAX_MULT, canDrag = zoomable && s > 1;
  const stepsToFrame = Math.ceil(Math.log(vehicleShotScale(box)) / Math.log(SHOT_STEP));
  const step = (d) => (e) => { e.stopPropagation(); setLevel(l => l + d); };
  const onPointerDown = (e) => {
    if (!canDrag || e.button > 0) return;
    drag.current = { x:e.clientX, y:e.clientY, px:pan.x, py:pan.y };
    setDragging(true);
    try { e.currentTarget.setPointerCapture(e.pointerId); } catch (_) { /* synthetic pointer: no capture */ }
  };
  const onPointerMove = (e) => {
    const d = drag.current, r = slot.current && slot.current.getBoundingClientRect();
    if (!d || !r) return;
    // one slot width shows 100/s % of the frame; dragging right moves the centre left
    const want = { x: d.px - (e.clientX - d.x) * (100 / s) / r.width, y: d.py - (e.clientY - d.y) * (100 / s) / r.height };
    const c0 = vehicleShotCentre(box), c = clampShotCentre({ x: c0.x + want.x, y: c0.y + want.y }, s);
    setPan({ x: c.x - c0.x, y: c.y - c0.y });
  };
  const onPointerUp = () => { drag.current = null; setDragging(false); };
  const onDoubleClick = zoomable ? (e) => { e.stopPropagation(); setLevel(l => l === 0 ? -stepsToFrame : 0); } : undefined;
  return (
    <div ref={slot} onPointerDown={onPointerDown} onPointerMove={onPointerMove} onPointerUp={onPointerUp} onPointerCancel={onPointerUp} onDoubleClick={onDoubleClick}
      style={{ position:'relative', overflow:'hidden', background:'var(--panel-3)', userSelect:'none',
        cursor: canDrag ? (dragging ? 'grabbing' : 'grab') : undefined, touchAction: canDrag ? 'none' : undefined, ...style }}>
      <SnapshotImage src={src} alt={alt} style={{ position:'absolute', inset:0, width:'100%', height:'100%',
        objectFit:'cover', display:'block', transformOrigin:'50% 50%', transform, transition: dragging ? 'none' : 'transform .25s ease' }} />
      {zoomable && src && (
        <span onPointerDown={e => e.stopPropagation()} onDoubleClick={e => e.stopPropagation()}
          style={{ position:'absolute', right:8, top:8, display:'flex', alignItems:'center', borderRadius:7, background:'rgba(0,0,0,.55)', padding:'1px 2px' }}>
          <button type="button" onClick={step(-1)} disabled={!canOut} aria-label="Zoom out" title="Zoom out" style={{ ...shotBtn, opacity: canOut ? 1 : .35 }}><Icon name="zoomout" size={16} /></button>
          <span aria-hidden="true" style={{ width:1, height:14, background:'rgba(255,255,255,.3)' }} />
          <button type="button" onClick={step(1)} disabled={!canIn} aria-label="Zoom in" title="Zoom in" style={{ ...shotBtn, opacity: canIn ? 1 : .35 }}><Icon name="zoomin" size={16} /></button>
        </span>)}
    </div>
  );
}

Object.assign(window, {
  Icon, StatusDot, LiveTag, TypeBadge, SevBadge, IconBtn, Segmented, Panel,
  DetectionOverlay, DetectionBox, Reticle, CameraTile,
  StackedBars, AreaSpark, Donut, HBars, Stat, TypeLegend, SnapshotImage, VehicleShot,
});
/* ============================================================
   Sentinel-AI — mock data layer
   Deterministic so charts & feeds stay stable across renders.
   ============================================================ */

const NOW = new Date() //2026, 5, 10, 14, 32, 18); // Wed Jun 10 2026, 14:32
window.VIDEO_REGISTRY = {};

// ─── THE MASTER TAXONOMY REGISTRY ───
window.INCIDENT_TAXONOMY = {
  person: {
    label: 'People',
    short: 'PPL',
    emoji: '👤',
    hex: '#468dff', // Electric Blue
    icon: 'person',
    severity: 'low',
    yolo_classes: ['person']
  },
  vehicle: {
    label: 'Vehicles',
    short: 'VEH',
    emoji: '🚗',
    hex: '#ffaa22', // Orange
    icon: 'camera',
    severity: 'low',
    yolo_classes: ['car', 'truck', 'bus', 'motorcycle', 'bicycle', 'vehicle']
  },
  animal: {
    label: 'Animals',
    short: 'ANM',
    emoji: '🐾',
    hex: '#A855F7', // Purple
    icon: 'zap',
    severity: 'low',
    yolo_classes: ['bird', 'cat', 'dog', 'horse', 'sheep', 'cow', 'elephant', 'bear', 'zebra', 'giraffe', 'animal']
  },
  crowd: {
    label: 'Crowd Detected',
    short: 'CRW',
    emoji: '👥',
    hex: '#f755df', // Pink
    icon: 'person',
    severity: 'warning',
    yolo_classes: ['crowd']
  },
  fire: {
    label: 'Fire Detected',
    short: 'FIR',
    emoji: '🔥',
    hex: '#ff4949', // Red
    icon: 'flame',
    severity: 'critical',
    yolo_classes: ['fire', 'fire_smoke', 'fire-smoke', 'flame']
  },
  smoke: {
    label: 'Smoke Detected',
    short: 'SMK',
    emoji: '💨',
    hex: '#9dff00', // Lime
    icon: 'cloud',
    severity: 'warning',
    yolo_classes: ['smoke', 'grey_smoke', 'black_smoke']
  },
  fight: {
    label: 'Violence Detected',
    short: 'VIO',
    emoji: '👊',
    hex: '#EC4899', // Pink
    icon: 'fight',
    severity: 'critical',
    yolo_classes: ['fight', 'violence', 'brawl']
  },
  'ppe-violation': {
    label: 'PPE Violation',
    short: 'PPE',
    emoji: '🦺',
    hex: '#1cffe4', // Cyan
    icon: 'helmet',
    severity: 'warning',
    yolo_classes: ['NO-Safety Vest', 'NO-Mask', 'NO-Hardhat', 'ppe-violation', 'ppe_violation', 'no_helmet', 'no-helmet']
  },
  unknown: {
    label: 'Unknown Incident',
    short: 'UNK',
    emoji: '❓',
    hex: '#fffeed',
    icon: 'alert',
    severity: 'warning',
    yolo_classes: ['unknown']
  }
};

window.SEVERITY_STYLES = {
  critical: { label: 'CRITICAL', color: 'var(--fire)' },  // Red
  warning:     { label: 'WARNING',     color: 'rgb(255, 170, 0)' },   // Orange
  low:      { label: 'LOW',      color: 'var(--tx-4)' }   // Muted Slate
};

// Derive list of incident types dynamically for filters/selectors
window.INCIDENT_TYPES = Object.entries(window.INCIDENT_TAXONOMY).map(([key, val]) => ({ key, ...val }));
window.TYPE_BY_KEY = window.INCIDENT_TAXONOMY;

// ─── DYNAMIC CLASS RESOLVER ───
// This single, clean function completely replaces CLASS_MAP and REMAP across the entire app
window.resolveIncidentKey = (rawClass) => {
  if (!rawClass) return 'unknown';
  const normalized = rawClass.trim().toLowerCase();
  
  for (const [key, config] of Object.entries(window.INCIDENT_TAXONOMY)) {
    if (key === normalized || config.yolo_classes.some(yc => yc.toLowerCase() === normalized)) {
      return key;
    }
  }
  return 'unknown';
};

/* seeded PRNG (mulberry32) */
function rng(seed){
  return function(){
    seed |= 0; seed = (seed + 0x6D2B79F5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

const pick = (r, arr) => arr[Math.floor(r() * arr.length)];

const CAMERAS = [
  {
    id: '00-00-00-01',
    name: 'FAKE-CAM2',
    rstp_url: '',
    location: 'Back Room',
    status: 'inactive',
    fps_target: 96,
    created_at: '2000-01-01 10:16:32.521408+00',
    updated_at: '2000-01-02 10:16:32.521408+00'
  }
];

function detectionsFor(camId){ 
  if (window.REAL_TIME_BOXES && window.REAL_TIME_BOXES[camId]) {
    const session = window.REAL_TIME_BOXES[camId];

    if (Date.now() - session.timestamp > 2000) {
      delete window.REAL_TIME_BOXES[camId]; // Clean up memory
      return [];
    }

    return session.detections.map(b => {
      const uiType = window.resolveIncidentKey(b.type);  
      return {
        x: b.x, // Read directly: already percentages (0-100) from Python!
        y: b.y,
        w: b.w,
        h: b.h,
        type: uiType,
        conf: b.confidence,
        track_id: b.track_id
      };
    })
    .filter(b => {
      // If settings aren't loaded yet, show everything by default
      if (!window.ACTIVE_CATEGORIES) return true;
      return window.ACTIVE_CATEGORIES.includes(b.type);
    });
  }
  return []; 
}

/* ---- incident log over the past 14 days ---- */
const ISSUE_NOTES = {   //added
  ppe:  ['Worker without hard hat','Hi-vis vest missing','Helmet removed in zone','No eye protection'],
  fire: ['Smoke plume detected','Open flame near racking','Thermal anomaly','Smoke at panel'],
  sparks: ['Excessive sparks near combustible','Welding without screen','Grinding sparks anomaly'],
  gas:  ['Pressurized leak visible','Aerosol cloud detected','Vapor anomaly near valve'],
  fall: ['Person collapsed','Worker fallen, no motion','Possible faint','Motionless > 90s'],
  fight:['Physical altercation','Aggressive contact','Shoving detected','Crowd disturbance'],
};
const SEVERITY = {
  fire:'critical',
  smoke:'medium',
  // gas:'critical',
  fight:'critical',
  // fall:'high',
  // sparks:'high',
  ppe:'medium'
};

/* ---- derived aggregates ---- */
const dayKey = d => `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,'0')}-${String(d.getDate()).padStart(2,'0')}`;
const sameDay = (a,b) => dayKey(a) === dayKey(b);

function dailySeries(days = 14){
  const series = [];
  for (let i = days - 1; i >= 0; i--){
    const d = new Date(NOW); d.setDate(NOW.getDate() - i); d.setHours(0,0,0,0);
    const rows = INCIDENTS.filter(x => sameDay(x.ts, d));
    const byType = Object.fromEntries(INCIDENT_TYPES.map(t => [t.key, rows.filter(x=>x.type===t.key).length]));
    series.push({ date:d, label:d.toLocaleDateString('en-US',{month:'short',day:'numeric'}),
      dow:d.toLocaleDateString('en-US',{weekday:'short'}), total:rows.length, byType });
  }
  return series;
}

function hourlySeries(forDate = NOW){
  const arr = Array.from({length:24}, (_,h)=>({hour:h, total:0,
    byType:Object.fromEntries(INCIDENT_TYPES.map(t=>[t.key,0]))}));
  INCIDENTS.filter(x => sameDay(x.ts, forDate)).forEach(x=>{
    arr[x.ts.getHours()].total++; arr[x.ts.getHours()].byType[x.type]++;
  });
  return arr;
}

function typeTotals(rows){
  return INCIDENT_TYPES.map(t => ({ ...t, count: rows.filter(x=>x.type===t.key).length }));
}

function camTotals(rows){
  return CAMERAS.map(c => ({ cam:c, count: rows.filter(x=>x.camId===c.id).length }))
    .sort((a,b)=>b.count-a.count);
}

const todayIncidents = () => INCIDENTS.filter(x => sameDay(x.ts, NOW));

/* ---- notifications (escalated from high/critical incidents) ---- */
// const CHANNELS = ['Push','SMS','Email','Radio'];
const CHANNELS = ['Push','SMS'];
const RECIPIENTS = ['Shift Supervisor','Safety Officer','Security Desk','Site Manager','Floor Lead'];

/* ---- formatting helpers ---- */
const fmtTime = d => d.toLocaleTimeString('en-US',{hour:'2-digit',minute:'2-digit',hour12:false});

const fmtTimeS = d => d.toLocaleTimeString('en-US',{hour:'2-digit',minute:'2-digit',second:'2-digit',hour12:false});

const fmtDate = d => d.toLocaleDateString('en-US',{month:'short',day:'numeric',year:'numeric'});

const fmtDateShort = d => d.toLocaleDateString('en-US',{month:'short',day:'numeric'});

function relTime(d){
  const s = Math.floor((NOW - d)/1000);
  if (s < 60) return s+'s ago';
  if (s < 3600) return Math.floor(s/60)+'m ago';
  if (s < 86400) return Math.floor(s/3600)+'h ago';
  return Math.floor(s/86400)+'d ago';
}

Object.assign(window, {
  NOW, CAMERAS, SEVERITY, SEVERITY_STYLES,
  detectionsFor, dailySeries, hourlySeries, typeTotals, camTotals, todayIncidents, dayKey, sameDay, fmtTime, fmtTimeS, fmtDate, fmtDateShort, relTime, CHANNELS,
});

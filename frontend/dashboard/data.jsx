/* ============================================================
   Sentinel-AI — mock data layer
   Deterministic so charts & feeds stay stable across renders.
   ============================================================ */

const NOW = new Date(); // Wed Jun 10 2026, 14:32
window.VIDEO_REGISTRY = {};

// ─── THE MASTER TAXONOMY REGISTRY (Cleaned up: only baseline categories remain) ───
window.INCIDENT_TAXONOMY = {
  // person: {
  //   label: 'People',
  //   short: 'PPL',
  //   emoji: '👤',
  //   hex: '#468dff', // Electric Blue
  //   icon: 'person',
  //   severity: 'low',
  //   yolo_classes: ['person']
  // },
  vehicle: {
    label: 'Vehicles',
    short: 'VEH',
    emoji: '🚗',
    hex: '#ffaa22', // Orange
    icon: 'camera',
    severity: 'medium',
    yolo_classes: ['car', 'truck', 'bus', 'motorcycle', 'bicycle', 'vehicle']
  },
  // animal: {
  //   label: 'Animals',
  //   short: 'ANM',
  //   emoji: '🐾',
  //   hex: '#A855F7', // Purple
  //   icon: 'zap',
  //   severity: 'low',
  //   yolo_classes: ['bird', 'cat', 'dog', 'horse', 'sheep', 'cow', 'elephant', 'bear', 'zebra', 'giraffe', 'animal']
  // },
  // crowd: {
  //   label: 'Crowd Detected',
  //   short: 'CRW',
  //   emoji: '👥',
  //   hex: '#f755df', // Pink
  //   icon: 'person',
  //   severity: 'warning',
  //   yolo_classes: ['crowd']
  // },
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
  warning:  { label: 'WARNING',  color: 'rgb(255, 170, 0)' },   // Orange
  low:      { label: 'LOW',      color: 'var(--tx-4)' }   // Muted Slate
};

// Derive list of incident types dynamically for filters/selectors
window.INCIDENT_TYPES = Object.entries(window.INCIDENT_TAXONOMY).map(([key, val]) => ({ key, ...val }));
window.TYPE_BY_KEY = window.INCIDENT_TAXONOMY;

// ─── DYNAMIC CLASS RESOLVER ───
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
        x: b.x,
        y: b.y,
        w: b.w,
        h: b.h,
        type: b.type,
        conf: b.confidence,
        track_id: b.track_id,
        license_plate: b.license_plate || b.LicensePlate
      };
    })
    .filter(b => {
      if (!window.ACTIVE_CATEGORIES) return true;
      return window.ACTIVE_CATEGORIES.includes(b.type) || window.ACTIVE_CATEGORIES.includes('vehicle');
    });
  }
  return [];
}

/* ---- incident log over the past 14 days ---- */
const ISSUE_NOTES = {
  person:  ['Person detected in secure zone', 'Movement in zone'],
  vehicle: ['Vehicle entering perimeter', 'Vehicle detected in bay'],
  animal:  ['Animal on site', 'Wildlife detected near gate'],
  crowd:   ['High density group gathered']
};

const SEVERITY = {
  person: 'low',
  vehicle: 'medium',
  animal: 'low',
  crowd: 'medium',
  unknown: 'low'
};

/* ---- derived aggregates ---- */
const dayKey = d => `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,'0')}-${String(d.getDate()).padStart(2,'0')}`;
const sameDay = (a,b) => dayKey(a) === dayKey(b);

function dailySeries(days = 14){
  const series = [];
  for (let i = days - 1; i >= 0; i--){
    const d = new Date(NOW); d.setDate(NOW.getDate() - i); d.setHours(0,0,0,0);
    const rows = []; // Keep it empty for clean baseline history
    const byType = Object.fromEntries(INCIDENT_TYPES.map(t => [t.key, 0]));
    series.push({ date:d, label:d.toLocaleDateString('en-US',{month:'short',day:'numeric'}),
      dow:d.toLocaleDateString('en-US',{weekday:'short'}), total:0, byType });
  }
  return series;
}

function hourlySeries(forDate = NOW){
  const arr = Array.from({length:24}, (_,h)=>({hour:h, total:0,
    byType:Object.fromEntries(INCIDENT_TYPES.map(t=>[t.key,0]))}));
  return arr;
}

function typeTotals(rows){
  return INCIDENT_TYPES.map(t => ({ ...t, count: 0 }));
}

function camTotals(rows){
  return CAMERAS.map(c => ({ cam:c, count: 0 }));
}

const todayIncidents = () => [];

/* ---- notifications ---- */
const CHANNELS = ['Push','SMS'];
const RECIPIENTS = ['Shift Supervisor','Safety Officer','Security Desk','Site Manager','Floor Lead'];

/* ---- formatting helpers ---- */
const fmtTime = d => d.toLocaleTimeString('en-US',{hour:'2-digit',minute:'2-digit',hour12:false});
const fmtTimeS = d => d.toLocaleTimeString('en-US',{hour:'2-digit',minute:'2-digit',second:'2-digit',hour12:false});
const fmtDate = d => d.toLocaleDateString('en-US',{month:'short',day:'numeric',year:'numeric'});
const fmtDateShort = d => d.toLocaleDateString('en-US',{month:'short',day:'numeric'});
// Start of the local day as the API wants it (RFC3339, UTC): the gate wallboard's "today".
const localMidnightISO = () => { const d = new Date(); d.setHours(0,0,0,0); return d.toISOString(); };

function relTime(d){
  const s = Math.floor((NOW - d)/1000);
  if (s < 60) return s+'s ago';
  if (s < 3600) return Math.floor(s/60)+'m ago';
  if (s < 86400) return Math.floor(s/3600)+'h ago';
  return Math.floor(s/86400)+'d ago';
}

Object.assign(window, {
  NOW, CAMERAS, SEVERITY, SEVERITY_STYLES,
  detectionsFor, dailySeries, hourlySeries, typeTotals, camTotals, todayIncidents, dayKey, sameDay, fmtTime, fmtTimeS, fmtDate, fmtDateShort, localMidnightISO, relTime, CHANNELS,
});
const { useState, useEffect } = React;
const API_URL = window.BACKEND_URL || "http://localhost:8000";

const CATEGORY_DEFS = window.INCIDENT_TYPES.filter(pair => pair.key != 'person')

const SETTINGS_MENU = [
  // { id: 'ai', icon: 'zap', label: 'AI Model Thresholds' },
    { id:'appearance', icon:'sun', label:'Appearance' },
    { id: 'nvr', icon: 'camera', label: 'NVR Settings' },
    { id: 'grid', icon: 'grid', label: 'Camera Layout' },
  // { id: 'cats', icon: 'filter', label: 'Categories' }
];
// The gate wallboard has a fixed theme and no camera grid; it needs the operator's name instead.
const GATE_SETTINGS_MENU = [
    { id: 'operator', icon: 'person', label: 'Operator' },
    { id: 'nvr', icon: 'camera', label: 'NVR Settings' },
];
const MENU = window.DASHBOARD_MODE === 'gate' ? GATE_SETTINGS_MENU : SETTINGS_MENU;

const SettingsTab = ({ currentCategories, onSaveCategories, cameras = [], maxActive = 0, gridCols, setGridCols, operator = '', onOperatorChange = () => {} }) => {
  const [activeMenu, setActiveMenu] = useState(() => {
     const saved = localStorage.getItem('sentinel_settings_tab');
     if (saved && !MENU.some(m => m.id === saved)) return MENU[0].id;
  return ['appearance', 'nvr', 'grid'].includes(saved)
    ? saved
    : 'appearance';
    // return localStorage.getItem('sentinel_settings_tab') || 'nvr';
  });
  const [themeMode, setThemeMode] = useState(() => {
  return localStorage.getItem('sentinel_theme') || 'light';
  });
  useEffect(() => {
  localStorage.setItem('sentinel_theme', themeMode);
  if (window.DASHBOARD_MODE === 'gate') return; // the gate wallboard has one fixed theme (app.jsx)

  document.documentElement.setAttribute(
    'data-theme',
    themeMode
  );
  }, [themeMode]);
  useEffect(() => {
    localStorage.setItem('sentinel_settings_tab', activeMenu);
  }, [activeMenu]);

  // NVR Form States
  const [nvrIp, setNvrIp] = useState('');
  const [nvrUser, setNvrUser] = useState('');
  const [nvrPass, setNvrPass] = useState('');
  const [showPassword, setShowPassword] = useState(false);

  // Validation & Info States
  const [isConnecting, setIsConnecting] = useState(false);
  const [errors, setErrors] = useState({ ip: '', auth: '', general: '' });
  const [successMsg, setSuccessMsg] = useState('');
  const [isTableOpen, setIsTableOpen] = useState(true);
  const [switchingId, setSwitchingId] = useState(null); // camera whose Monitor switch is being saved
  const isMounted = React.useRef(false);

  // Monitored = switched on: the edge reads and analyses it. At most maxActive (0 = no limit); the API
  // refuses more with 409 and says why.
  const activeCount = cameras.filter(c => c.status === 'active').length;
  const atLimit = maxActive > 0 && activeCount >= maxActive;
  const setMonitored = async (cam, on) => {
    setErrors(prev => ({ ...prev, general: '' }));
    setSwitchingId(cam.id);
    try {
      const res = await fetch(`${API_URL}/api/cameras/${cam.id}`, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ status: on ? 'active' : 'inactive' })
      });
      if (!res.ok) {
        const body = await res.json().catch(() => ({}));
        setErrors(prev => ({ ...prev, general: body.error || `Could not switch ${cam.name} ${on ? 'on' : 'off'}.` }));
      }
      if (window.loadDBCameras) window.loadDBCameras();
    } catch (err) {
      setErrors(prev => ({ ...prev, general: "API Connection Error. Verify Go API is online." }));
    } finally {
      setSwitchingId(null);
    }
  };
  const [nvrHardware, setNvrHardware] = useState(() => {
  const saved = localStorage.getItem('sentinel_nvr_hardware');
    return saved ? JSON.parse(saved) : null;
  });

  useEffect(() => {
    if (nvrHardware) {
      localStorage.setItem('sentinel_nvr_hardware', JSON.stringify(nvrHardware));
    } else {
      localStorage.removeItem('sentinel_nvr_hardware');
    }
  }, [nvrHardware]);

  useEffect(() => {
    if (isMounted.current) {
      if (cameras.length === 0) {
        setNvrHardware(null);
      }
    } else {
      isMounted.current = true;
    }
  }, [cameras]);

  // host or host:port. The port is whatever the device uses for ONVIF (80 on Hikvision/Dahua NVRs,
  // 8899 on generic OEM cameras); the server falls back to 80 when none is typed.
  const validateHost = (value) => {
    const [host, port, extra] = value.trim().split(':');
    if (!host || extra !== undefined) return false;
    const octet = '(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)';
    const ipv4 = new RegExp(`^${octet}(\\.${octet}){3}$`);
    const hostname = /^[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?(\.[A-Za-z0-9]([A-Za-z0-9-]*[A-Za-z0-9])?)*$/;
    // Digits and dots only is an IP, so a typo like 256.1.1.1 is caught here, not by a DNS lookup.
    if (/^[\d.]+$/.test(host) ? !ipv4.test(host) : !hostname.test(host)) return false;
    return port === undefined || (/^\d{1,5}$/.test(port) && Number(port) >= 1 && Number(port) <= 65535);
  };
  const HOST_HINT = 'Enter an IP address or hostname, with :port if ONVIF is not on 80 (e.g. 192.168.5.220:8899).';

  const handleAddNvr = async (e) => {
    e.preventDefault();
    setErrors({ ip: '', auth: '', general: '' });
    setSuccessMsg('');
    setNvrHardware(null);

    if (!nvrIp) {
      setErrors(prev => ({ ...prev, general: 'IP Address is required.' }));
      return;
    }
    if (!validateHost(nvrIp)) {
      setErrors(prev => ({ ...prev, ip: HOST_HINT }));
      return;
    }
    // The API refuses blank credentials (400); saying so here saves the round trip.
    if (!nvrUser.trim() || !nvrPass.trim()) {
      setErrors(prev => ({ ...prev, auth: 'ONVIF username and password are required.' }));
      return;
    }

    setIsConnecting(true);

    try {
      const response = await fetch(`${API_URL}/api/cameras/discover`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          ip_address: nvrIp.trim(),
          username: nvrUser.trim(),
          password: nvrPass.trim()
        })
      });

      const data = await response.json();

      // The server says what went wrong (nothing answered at host:port, credentials refused, not
      // ONVIF); it is shown under the field the operator has to fix.
      if (response.status === 401) {
         setErrors(prev => ({ ...prev, auth: data.error || 'Wrong NVR username or password.' }));
      } else if (response.status === 502) {
         setErrors(prev => ({ ...prev, ip: data.error || 'NVR unreachable. Verify network or IP.' }));
      } else if (response.ok) {
        // The card is this browser's note of the last discovery (with the device it came from); the
        // camera table below never depends on it.
        if (data.hardware) setNvrHardware({ ...data.hardware, host: nvrIp.trim() });

        // Display smart alert about success AND duplicates
        let msg = "";
        const dup = (data.duplicates || []).length;
        const upd = (data.updated || []).length;
        const skip = (data.skipped || []).length;
        if (data.cameras_found > 0) {
          // Discovered cameras start switched off: the operator picks the ones to monitor below.
          const limit = data.max_active > 0 ? ` (up to ${data.max_active})` : '';
          msg = `Found ${data.cameras_found} new camera(s), all switched off. Switch on the ones to monitor${limit} below.`;
          if (dup > 0) msg += ` (${dup} existing streams skipped.)`;
        } else if (upd > 0) {
          msg = `No new cameras; ${upd} registered camera(s) got the new credentials.`;
        } else if (dup > 0) {
          msg = `All ${dup} stream(s) of this device are already registered; nothing changed.`;
        } else {
          msg = `The device answered but offered no video streams.`;
        }
        if (upd > 0 && data.cameras_found > 0) msg += ` ${upd} existing camera(s) got the new credentials.`;
        if (skip > 0) msg += ` ${skip} stream(s) could not be read; see the API log.`;

        setSuccessMsg(msg);

        if (window.loadDBCameras) window.loadDBCameras();
         setNvrIp(''); setNvrUser(''); setNvrPass('');
      } else {
         setErrors(prev => ({ ...prev, general: data.error || 'NVR Connection failed.' }));
      }
    } catch (err) {
       setErrors(prev => ({ ...prev, general: "API Connection Error. Verify Go API is online." }));
    } finally {
      setIsConnecting(false);
    }
  };

  const toggleCategory = (id) => {
    let newCats = currentCategories.includes(id)
      ? currentCategories.filter(cat => cat !== id)
      : [...currentCategories, id];
    onSaveCategories(newCats);
  };
  const getChannelLabel = (url) => {
    if (!url) return "01";
    const match = url.match(/channel=(\d+)/);
    return match ? `0${match[1]}` : "01";
  };

  const tableHeaderStyle = {
    padding: '12px 16px', textAlign: 'left', fontSize: '13px', color: 'var(--tx-3)',
    textTransform: 'uppercase', letterSpacing: '1px', borderBottom: '1px solid var(--line)',
    background: 'var(--bg-1)', position: 'sticky', top: 0, zIndex: 10
  };

  const tableCellStyle = { padding: '14px 16px', fontSize: '14px', color: 'var(--tx)', borderBottom: '1px solid var(--line-soft)' };

  const EyeOpen = <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round"><path d="M1 12s4-8 11-8 11 8 11 8-4 8-11 8-11-8-11-8z"></path><circle cx="12" cy="12" r="3"></circle></svg>;
  const EyeClosed = <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round"><path d="M17.94 17.94A10.07 10.07 0 0 1 12 20c-7 0-11-8-11-8a18.45 18.45 0 0 1 5.06-5.94M9.9 4.24A9.12 9.12 0 0 1 12 4c7 0 11 8 11 8a18.5 18.5 0 0 1-2.16 3.19m-6.72-1.07a3 3 0 1 1-4.24-4.24"></path><line x1="1" y1="1" x2="23" y2="23"></line></svg>;

  const renderOperator = () => (
    <div style={{ width:'100%', display:'flex', justifyContent:'center', animation:'fade-in .3s ease' }}>
      <div style={{ width:'100%', maxWidth:1100 }}>
        <div style={{ marginBottom:24 }}><h1 style={{ margin:0, fontSize:24, fontWeight:700, color:'var(--tx)' }}>Operator</h1><p style={{ margin:'5px 0 0', fontSize:14, color:'var(--tx-3)' }}>Who is at this desk. The name is saved with every plate you identify and every visit you review.</p></div>
        <div style={{ background:'var(--panel)', border:'1px solid var(--line)', borderRadius:12, padding:24 }}>
          <label htmlFor="operator-name" style={{ display:'block', fontSize:13, fontWeight:600, color:'var(--tx)', marginBottom:4 }}>Operator name</label>
          <div style={{ fontSize:12, color:'var(--tx-3)', marginBottom:14 }}>Type it once; this browser remembers it. There is no login yet, so it is a label on the record, not a verified identity.</div>
          <input id="operator-name" value={operator} onChange={e => onOperatorChange(e.target.value)} placeholder="e.g. Ravi" maxLength={60}
            style={{ width:320, height:42, padding:'0 14px', fontSize:15, color:'var(--tx)', background:'var(--panel-2)', border:`1px solid ${operator ? 'var(--line)' : 'var(--warn)'}`, borderRadius:8, outline:'none' }} />
          <div style={{ marginTop:12, fontSize:12.5, color: operator ? 'var(--ok)' : 'var(--warn)', fontWeight:600 }}>
            {operator ? `Review actions will be recorded as "By operator (${operator})".` : 'No name yet: Identify, Not a vehicle, Already logged and Mark as reviewed stay locked until you type one.'}
          </div>
        </div>
      </div>
    </div>
  );

  const renderAppearance = () => (
    <div style={{ width:'100%', display:'flex', justifyContent:'center', animation:'fade-in .3s ease' }}>
      <div style={{ width:'100%', maxWidth:1100 }}>
        <div style={{ marginBottom:24 }}><h1 style={{ margin:0, fontSize:24, fontWeight:700, color:'var(--tx)' }}>Appearance</h1><p style={{ margin:'5px 0 0', fontSize:14, color:'var(--tx-3)' }}>Choose how Sentinel-AI looks on this device.</p></div>
        <div style={{ background:'var(--panel)', border:'1px solid var(--line)', borderRadius:12, padding:24 }}>
          <div style={{ fontSize:13, fontWeight:600, color:'var(--tx)', marginBottom:4 }}>Display Mode</div>
          <div style={{ fontSize:12, color:'var(--tx-3)', marginBottom:20 }}>Select the interface theme.</div>
          <div style={{ display:'grid', gridTemplateColumns:'repeat(2, minmax(0, 220px))', gap:14 }}>
            {/* LIGHT MODE */}
            <button onClick={() => setThemeMode('light')} style={{ padding:18, borderRadius:10, border: themeMode === 'light' ? '1.5px solid var(--ac)' : '1px solid var(--line)', background: themeMode === 'light' ? 'rgba(49,95,145,.06)' : 'var(--panel)', display:'flex', alignItems:'center', gap:13, textAlign:'left' }}>
              <div style={{ width:38, height:38, borderRadius:8, display:'flex', alignItems:'center', justifyContent:'center', background:'var(--panel-2)', border:'1px solid var(--line)' }}><Icon name="sun" size={18} style={{ color: themeMode === 'light' ? 'var(--ac)' : 'var(--tx-3)' }} /></div>
              <div><div style={{ fontSize:13, fontWeight:600, color:'var(--tx)' }}>Light</div><div style={{ marginTop:3, fontSize:11, color:'var(--tx-3)' }}>Bright interface</div></div>
              {themeMode === 'light' && <Icon name="check" size={16} style={{ marginLeft:'auto', color:'var(--ac)' }} />}
            </button>
            {/* DARK MODE */}
            <button onClick={() => setThemeMode('dark')} style={{ padding:18, borderRadius:10, border: themeMode === 'dark' ? '1.5px solid var(--ac)' : '1px solid var(--line)', background: themeMode === 'dark' ? 'rgba(49,95,145,.06)' : 'var(--panel)', display:'flex', alignItems:'center', gap:13, textAlign:'left' }}>
              <div style={{ width:38, height:38, borderRadius:8, display:'flex', alignItems:'center', justifyContent:'center', background:'var(--panel-2)', border:'1px solid var(--line)' }}><Icon name="moon" size={18} style={{ color: themeMode === 'dark' ? 'var(--ac)' : 'var(--tx-3)' }} /></div>
              <div><div style={{ fontSize:13, fontWeight:600, color:'var(--tx)' }}>Dark</div><div style={{ marginTop:3, fontSize:11, color:'var(--tx-3)' }}>Low-light interface</div></div>
              {themeMode === 'dark' && <Icon name="check" size={16} style={{ marginLeft:'auto', color:'var(--ac)' }} />}
            </button>
          </div>
        </div>
      </div>
    </div>
  );
  const renderNVR = () => (
    <div style={{ width: '100%', display: 'flex', justifyContent: 'center', animation: 'fade-in 0.3s ease' }}>
      <div style={{ width: '100%', maxWidth: '1100px' }}>
        <div style={{ marginBottom: '24px' }}><h1 style={{ fontSize: '24px', fontWeight: '700', color: 'var(--tx)', margin: 0 }}>NVR Settings</h1>
          {/* <p style={{ color: 'var(--tx-3)', fontSize: '14px', marginTop: '4px' }}>Configure NVR connections and manage camera hardware feeds.</p> */}
        </div>
        <div style={{ background: 'var(--panel)', borderRadius: '12px', border: '1px solid var(--line)', overflow: 'hidden' }}>
          <div style={{ padding: '24px', borderBottom: '1px solid var(--line)', background: 'var(--panel)' }}>
            {successMsg && <div style={{ padding: '12px 16px', background: 'rgba(0, 214, 143, 0.1)', border: '1px solid var(--ok)', color: 'var(--ok)', borderRadius: '8px', marginBottom: '16px', fontWeight: '600', display: 'flex', alignItems: 'center', gap: '8px' }}><Icon name="check" size={16} /> {successMsg}</div>}
            {errors.general && <div style={{ padding: '12px 16px', background: 'rgba(255, 59, 59, 0.1)', border: '1px solid var(--fire)', color: 'var(--fire)', borderRadius: '8px', marginBottom: '16px', fontWeight: '600', display: 'flex', alignItems: 'center', gap: '8px' }}><Icon name="alert" size={16} /> {errors.general}</div>}
            <form onSubmit={handleAddNvr} style={{ display: 'flex', gap: '12px', alignItems: 'flex-start' }}>
              <div style={{ flex: 1.2, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                <div style={{ position: 'relative' }}>
                  <input type="text" placeholder="192.168.5.220 or 192.168.5.220:8899" value={nvrIp} onChange={(e) => setNvrIp(e.target.value)} onBlur={() => { if (nvrIp && !validateHost(nvrIp)) setErrors(prev => ({ ...prev, ip: HOST_HINT })); else setErrors(prev => ({ ...prev, ip: '' })); }} style={{ width: '100%', padding: '12px 16px', background: '#fff', border: `1px solid ${errors.ip ? 'var(--fire)' : (nvrIp && !errors.ip ? 'var(--ok)' : 'var(--line)')}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none' }} />
                  {nvrIp && !errors.ip && <Icon name="check" size={16} style={{ position: 'absolute', right: '12px', top: '14px', color: 'var(--ok)' }} />}
                </div>
                {errors.ip ? <span style={{ fontSize: '11px', color: 'var(--fire)' }}>{errors.ip}</span> : <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>IP address or hostname · port optional, 80 by default</span>}
              </div>
              <div style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                <input type="text" placeholder="Username" value={nvrUser} onChange={(e) => setNvrUser(e.target.value)} required autoComplete="off" style={{ width: '100%', padding: '12px 16px', background: '#fff', border: `1px solid ${errors.auth ? 'var(--fire)' : 'var(--line)'}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none' }} />
                {errors.auth ? <span style={{ fontSize: '11px', color: 'var(--fire)' }}>{errors.auth}</span> : <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>ONVIF user (required)</span>}
              </div>
              <div style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                <div style={{ position: 'relative' }}>
                  <input type={showPassword ? "text" : "password"} placeholder="Password" value={nvrPass} onChange={(e) => setNvrPass(e.target.value)} required autoComplete="new-password" style={{ width: '100%', padding: '12px 40px 12px 16px', background: '#fff', border: `1px solid ${errors.auth ? 'var(--fire)' : 'var(--line)'}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none', boxSizing: 'border-box' }} />
                  <button type="button" onClick={() => setShowPassword(!showPassword)} style={{ position: 'absolute', right: '8px', top: '10px', background: 'none', border: 'none', color: 'var(--tx-3)', cursor: 'pointer', display: 'flex', alignItems: 'center' }}>{showPassword ? EyeOpen : EyeClosed}</button>
                </div>
                <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>ONVIF password (required)</span>
              </div>
              <button type="submit" disabled={isConnecting} style={{ padding: '12px 24px', background: isConnecting ? 'var(--panel-3)' : 'var(--ac)', color: isConnecting ? 'var(--tx-3)' : '#fff', border: 'none', borderRadius: '8px', fontWeight: '600', cursor: isConnecting ? 'not-allowed' : 'pointer', display: 'flex', alignItems: 'center', gap: '8px' }}>{isConnecting ? "Connecting..." : "Discover NVR"}</button>
            </form>
          </div>
          {/* The table is the database's camera list (every browser sees the same); the header is this
              browser's note of its last discovery, when it has one. */}
          {(cameras.length > 0 || nvrHardware) ? (
            <div style={{ margin: '16px', border: '1px solid var(--line)', borderRadius: '8px', overflow: 'hidden' }}>
              <div onClick={() => setIsTableOpen(!isTableOpen)} style={{ width: '100%', padding: '16px 24px', background: 'var(--panel-2)', borderBottom: isTableOpen ? '1px solid var(--line)' : 'none', display: 'flex', alignItems: 'center', cursor: 'pointer', transition: 'background 0.2s', userSelect: 'none' }}>
                {nvrHardware ? (
                <div style={{ display: 'grid', gridTemplateColumns: 'repeat(5, 1fr)', gap: '16px', flex: 1, textAlign: 'left' }}>
                  <div><div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Last discovered</div><div className="mono" style={{ fontSize: '12px', color: 'var(--tx-2)' }}>{nvrHardware.host || '—'}</div></div>
                  <div><div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Manufacturer</div><div style={{ fontSize: '14px', fontWeight: '600', color: 'var(--tx-2)' }}>{nvrHardware.manufacturer || 'Unknown'}</div></div>
                  <div><div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Model</div><div style={{ fontSize: '14px', fontWeight: '600', color: 'var(--tx-2)' }}>{nvrHardware.model || 'Unknown'}</div></div>
                  <div><div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Firmware</div><div className="mono" style={{ fontSize: '12px', color: 'var(--tx-2)' }}>{nvrHardware.firmware || 'N/A'}</div></div>
                  <div><div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Serial Number</div><div className="mono" style={{ fontSize: '12px', color: 'var(--tx-2)'}}>{nvrHardware.serial_number || 'N/A'}</div></div>
                </div>
                ) : (
                <div style={{ flex: 1, textAlign: 'left', fontSize: '14px', fontWeight: '600', color: 'var(--tx-2)' }}>Registered cameras</div>
                )}
                <div style={{ color: 'var(--tx-3)', transform: isTableOpen ? 'rotate(180deg)' : 'rotate(0deg)', transition: 'transform 0.3s ease', display: 'flex', alignItems: 'center' }}><Icon name="chevdown" size={20} /></div>
              </div>
              {isTableOpen && (
                <div style={{ maxHeight: '350px', overflowY: 'auto', background: 'var(--bg-1)' }}>
                  <div style={{ padding: '12px 16px', display: 'flex', alignItems: 'center', gap: '10px', borderBottom: '1px solid var(--line)', fontSize: '13px', color: 'var(--tx-2)' }}>
                    <Icon name="camera" size={15} style={{ color: atLimit ? 'var(--fire)' : 'var(--ok)' }} />
                    <span style={{ fontWeight: 600, color: 'var(--tx)' }}>{activeCount}{maxActive > 0 ? ` of ${maxActive}` : ''} monitored</span>
                    <span style={{ color: 'var(--tx-3)' }}>Only monitored cameras are analysed and recorded. {atLimit ? 'Limit reached: switch one off to monitor another.' : ''}</span>
                  </div>
                  <table style={{ width: '100%', borderCollapse: 'collapse', textAlign: 'left' }}>
                    <thead><tr><th style={tableHeaderStyle}>S.No</th><th style={tableHeaderStyle}>Location</th><th style={tableHeaderStyle}>Camera Name</th><th style={tableHeaderStyle}>Channel</th><th style={tableHeaderStyle}>Gate Role</th><th style={{ ...tableHeaderStyle, width: '280px' }}>Monitor</th></tr></thead>
                    <tbody>
                      {cameras.map((cam, idx) => (
                        <tr key={cam.id} style={{ background: idx % 2 === 0 ? 'transparent' : 'rgba(255,255,255,0.01)' }}>
                          <td style={tableCellStyle}>{idx + 1}</td><td style={tableCellStyle}>{cam.location}</td><td style={tableCellStyle}>{cam.name}</td><td style={{ ...tableCellStyle, color: 'var(--ac-2)', fontWeight: '600' }}>{getChannelLabel(cam.rtsp_url)}</td>
                          <td style={tableCellStyle}><select value={cam.gate_role || 'general'}
                                onChange={(e) => {
                                  const newRole = e.target.value;
                                  fetch(`${API_URL}/api/cameras/${cam.id}`, {
                                    method: 'PUT',
                                    headers: { 'Content-Type': 'application/json' },
                                    body: JSON.stringify({ gate_role: newRole })
                                  })
                                  .then((res) => {
                                    if (res.ok && window.loadDBCameras) {
                                      window.loadDBCameras();
                                    }
                                  })
                                  .catch((err) => console.error("Failed to update role:", err));
                                }}
                                style={{
                                  background: 'var(--bg-0)',
                                  color: cam.gate_role === 'entry' ? 'var(--ok)' : (cam.gate_role === 'exit' ? 'var(--fire)' : 'var(--tx-2)'),
                                  border: '1px solid var(--line)',
                                  padding: '4px 8px',
                                  borderRadius: '6px',
                                  fontSize: '12px',
                                  fontWeight: '600',
                                  cursor: 'pointer',
                                  outline: 'none'
                                }}
                              >
                                <option value="general" style={{ background: 'var(--panel)', color: '#fff' }}>General</option>
                                <option value="entry" style={{ background: 'var(--panel)', color: 'var(--ok)' }}>Entry Gate</option>
                                <option value="exit" style={{ background: 'var(--panel)', color: 'var(--fire)' }}>Exit Gate</option>
                              </select>
                            </td>
                          <td style={tableCellStyle}>
                            {(() => {
                              const on = cam.status === 'active';
                              const busy = switchingId === cam.id;
                              const blocked = !on && atLimit;
                              const gateOff = !on && (cam.gate_role === 'entry' || cam.gate_role === 'exit');
                              // The column keeps its width (280px on the header) so the warning below
                              // appears without moving the other columns when a switch is flipped.
                              return (
                                <div style={{ display: 'flex', alignItems: 'center', gap: '10px', whiteSpace: 'nowrap' }}>
                                  <button type="button" role="switch" aria-checked={on} disabled={busy || blocked}
                                    title={blocked ? `Limit of ${maxActive} monitored cameras reached` : (on ? 'Stop analysing this camera' : 'Analyse this camera')}
                                    onClick={() => setMonitored(cam, !on)}
                                    style={{ width: '38px', height: '22px', borderRadius: '11px', border: 'none', padding: '2px', background: on ? 'var(--ok)' : 'var(--tx-4)', opacity: (busy || blocked) ? 0.5 : 1, cursor: (busy || blocked) ? 'not-allowed' : 'pointer', display: 'flex', justifyContent: on ? 'flex-end' : 'flex-start', transition: 'background 0.2s' }}>
                                    <span style={{ width: '18px', height: '18px', borderRadius: '50%', background: '#fff' }} />
                                  </button>
                                  {gateOff && <span style={{ fontSize: '11px', color: 'var(--fire)' }}>Gate camera off: nothing recorded</span>}
                                </div>
                              );
                            })()}
                          </td>
                        </tr>
                      ))}
                    </tbody>
                  </table>
                </div>
              )}
            </div>
          ) : ( <div style={{ padding: '40px', textAlign: 'center', color: 'var(--tx-3)', borderTop: '1px solid var(--line)' }}>No cameras registered yet. Discover an NVR or camera above.</div> )}
        </div>
      </div>
    </div>
  );


  const renderGrid = () => {
    const options = [3, 4, 5, 6, 7, 8];
    return (
      <div style={{ width: '100%', display: 'flex', justifyContent: 'center', animation: 'fade-in 0.3s ease' }}>
        <div style={{ width: '100%', maxWidth: '1100px' }}>
          <div style={{ marginBottom: '24px' }}><h1 style={{ fontSize: '24px', fontWeight: '700', color: 'var(--tx)', margin: 0 }}>Camera Layout</h1><p style={{ color: 'var(--tx-3)', fontSize: '14px', marginTop: '4px' }}>Choose how many columns display cameras</p></div>
          <div style={{ background: 'var(--panel)', padding: '30px', borderRadius: '12px', border: '1px solid var(--line)' }}>
            <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(120px, 1fr))', gap: '16px' }}>
              {options.map(num => {
                const isSelected = gridCols === num;
                const boxes = Array.from({length: Math.min(num, 6)}).map((_, i) => (<div key={i} style={{ background: isSelected ? 'var(--ac)' : 'var(--tx-4)', borderRadius: '2px', height: '12px', width: '100%' }} />));
                return (
                  <button key={num} onClick={() => setGridCols(num)} style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '12px', padding: '24px 10px', borderRadius: '8px', background: isSelected ? 'rgba(49,95,145,.08)' : 'var(--panel)', border: `1px solid ${isSelected ? 'var(--ac)' : 'var(--line)'}`, color: isSelected ? 'var(--ac)' : 'var(--tx-2)', cursor: 'pointer', transition: 'all 0.2s' }}>
                    <div style={{ display: 'grid', gridTemplateColumns: `repeat(${Math.min(num, 3)}, 1fr)`, gap: '4px', width: '40px' }}>{boxes}</div>
                    <div style={{ fontSize: '14px', fontWeight: '600' }}>{num} {num === 1 ? 'Camera' : 'Cameras'}</div>
                  </button>
                )
              })}
            </div>
          </div>
        </div>
      </div>
    );
  };

  const renderCategories = () => (
    <div style={{ animation: 'fade-in 0.3s ease' }}>
      <h1 style={{ fontSize: '24px', fontWeight: '700', marginBottom: '8px', color: 'var(--tx)' }}>Category Selection</h1><p style={{ color: 'var(--tx-3)', fontSize: '14px', marginBottom: '24px' }}>Choose object categories for monitoring and alerts.</p>
      <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fill, minmax(280px, 1fr))', gap: '20px' }}>
        {CATEGORY_DEFS.map(cat => {
          const on = currentCategories.includes(cat.key);
          return (
            <div key={cat.key} onClick={() => toggleCategory(cat.key)} style={{ padding: '24px', background: on ? `${cat.hex}15` : 'var(--panel)', border: `2px solid ${on ? cat.hex : 'var(--line)'}`, borderRadius: '12px', cursor: 'pointer', transition: 'all 0.2s ease', boxShadow: on ? `0 0 0 1px ${cat.hex}22, 0 8px 24px ${cat.hex}18` : 'none' }}>
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}><span style={{ fontSize: '32px' }}>{cat.emoji}</span>{on && <div style={{ width: 10, height: 10, borderRadius: '50%', background: cat.hex, boxShadow: `0 0 10px ${cat.hex}` }} />}</div>
              <div style={{ color: 'var(--tx)', fontWeight: '700', marginTop: '16px', fontSize: '16px' }}>{cat.label}</div><div style={{ color: 'var(--tx-3)', fontSize: '13px', marginTop: '6px' }}>{cat.desc || 'Object Category'}</div>
            </div>
          )
        })}
      </div>
    </div>
  );

  return (
    <div style={{ display: 'flex', width: '100%', height: '100%', background: 'var(--bg-0)' }}>
      {/* SIDEBAR */}
      <div style={{ width: '260px', borderRight: '1px solid var(--line)', padding: '40px 20px', display: 'flex', flexDirection: 'column', gap: '8px', background: 'var(--bg-1)' }}>
        <div style={{ fontSize: '12px', fontWeight: '800', color:'var(--tx-3)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '16px', paddingLeft: '12px' }}>Settings Menu</div>
        {MENU.map(item => (
          <button key={item.id} onClick={() => setActiveMenu(item.id)} style={{ display: 'flex', alignItems: 'center', gap: '14px', width: '100%', padding: '14px 16px', borderRadius: '8px', textAlign: 'left', background: activeMenu === item.id ? 'rgba(49,95,145,.08)' : 'transparent', color: activeMenu === item.id ? 'var(--ac)' : 'var(--tx-2)', border: activeMenu === item.id ? '1px solid rgba(49,95,145,.16)': '1px solid transparent', cursor: 'pointer', fontWeight: '600', fontSize: '14px', transition: 'all 0.15s' }}>
            <Icon name={item.icon} size={18} style={{ opacity: activeMenu === item.id ? 1 : 0.6 }} />{item.label}
          </button>
        ))}
      </div>
      {/* CONTENT AREA */}
      <div style={{ flex: 1, padding: '40px 60px', overflowY: 'auto' }}>
        {/* {activeMenu === 'ai' && renderAI()} */}
        {activeMenu === 'operator' && renderOperator()}
        {activeMenu === 'appearance' && renderAppearance()}
        {activeMenu === 'nvr' && renderNVR()}
        {activeMenu === 'grid' && renderGrid()}
        {/* {activeMenu === 'cats' && renderCategories()} */}
      </div>
    </div>
  );
};
window.Settings = SettingsTab;
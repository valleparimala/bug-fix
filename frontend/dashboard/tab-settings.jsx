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

const SettingsTab = ({ currentCategories, onSaveCategories, cameras = [], gridCols, setGridCols  }) => {
  const [activeMenu, setActiveMenu] = useState(() => {
     const saved = localStorage.getItem('sentinel_settings_tab');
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
  const isMounted = React.useRef(false);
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

  // // const [sysSettings, setSysSettings] = useState({
  // //   CONF_BASE: 0.5, CONF_FIGHT: 0.5, CONF_PPE: 0.4, CONF_FIRESMOKE: 0.35,
  // //   NUM_PEOPLE_CROWD: 5
  // // });
  // const [savedSettings, setSavedSettings] = useState(null); 
  // const [isSavingSys, setIsSavingSys] = useState(false);

  // useEffect(() => {
  //   fetch('http://localhost:8000/api/settings')
  //     .then(res => res.json())
  //     .then(data => { if(data) {
  //       setSysSettings(data);
  //       setSavedSettings(data);
  //     }
  //   })
  //   .catch(err => console.error("Could not fetch settings, using defaults"));
  // }, []);

  // const handleSaveSys = async () => {
  //   setIsSavingSys(true);
  //   const res = await fetch('http://localhost:8000/api/settings', {
  //     method: 'PUT',
  //     headers: { 'Content-Type': 'application/json' },
  //     body: JSON.stringify(sysSettings)
  //   });
  //   if (res.ok) {
  //     setSavedSettings(sysSettings);
  //     alert("AI Settings Applied!");
  //   } else {
  //     alert("Failed to save settings.");
  //   }
  //   setIsSavingSys(false);
  // };

  // Client-Side IP Regex Check
  const validateIp = (ip) => {
    const ipv4Pattern = /^(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$/;
    return ipv4Pattern.test(ip.trim());
  };
 
  const handleAddNvr = async (e) => {
    e.preventDefault();
    setErrors({ ip: '', auth: '', general: '' });
    setSuccessMsg('');
    setNvrHardware(null);

    if (!nvrIp) {
      setErrors(prev => ({ ...prev, general: 'IP Address is required.' }));
      return;
    }
    if (!validateIp(nvrIp)) {
      setErrors(prev => ({ ...prev, ip: 'Enter a valid IPv4 address.' }));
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
      
      if (response.status === 401) {
         setErrors(prev => ({ ...prev, auth: 'Wrong NVR username or password.' }));
      } else if (response.status === 502) {
         setErrors(prev => ({ ...prev, ip: 'NVR unreachable. Verify network or IP.' }));
      } else if (response.ok) {
         // Display Hardware Card Info
         if (data.hardware) setNvrHardware(data.hardware);

         // Display smart alert about success AND duplicates
        let msg = "";
         if (data.cameras_found > 0) {
           msg = `Successfully added ${data.cameras_found} new camera(s).`;
           if (data.duplicates && data.duplicates.length > 0) {
             msg += ` (${data.duplicates.length} existing streams skipped.)`;
           }
         } else {
           msg = `NVR already running.`;
         }
         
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
 
  // const renderAI = () => (
  //     <div style={{ width: '100%', display: 'flex', justifyContent: 'center', animation: 'fade-in 0.3s ease' }}>
  //       <div style={{ width: '100%', maxWidth: '850px' }}>
  //           <div style={{ marginBottom: '24px' }}>
  //               <h1 style={{ fontSize: '28px', fontWeight: '700', color: '#fff', margin: 0 }}>AI Model Thresholds</h1>
  //               <p style={{ color: 'var(--tx-3)', fontSize: '14px', marginTop: '4px' }}>Tune model sensitivity and crowd logic in real-time.</p>
  //           </div>
            
  //           <div style={{ background: 'var(--panel)', padding: '30px', borderRadius: '12px', border: '1px solid var(--line)' }}>
  //               <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: '25px' }}>
  //                   <h3 style={{ color: 'var(--tx-3)', fontSize: '12px', textTransform: 'uppercase', letterSpacing: '1px', margin: 0 }}>Inference Parameters</h3>
  //                   <button
  //                     onClick={handleSaveSys}
  //                     disabled={isSavingSys || JSON.stringify(sysSettings) === JSON.stringify(savedSettings)}
  //                     style={{ 
  //                       padding: '8px 18px', 
  //                       background: (isSavingSys || JSON.stringify(sysSettings) === JSON.stringify(savedSettings)) ? 'var(--panel-2)' : 'var(--ac)', 
  //                       color: (isSavingSys || JSON.stringify(sysSettings) === JSON.stringify(savedSettings)) ? 'var(--tx-3)' : '#fff', 
  //                       border: 'none', 
  //                       borderRadius: '8px', 
  //                       fontWeight: '600', 
  //                       fontSize: '13px', 
  //                       cursor: (isSavingSys || JSON.stringify(sysSettings) === JSON.stringify(savedSettings)) ? 'default' : 'pointer', 
  //                       boxShadow: (isSavingSys || JSON.stringify(sysSettings) === JSON.stringify(savedSettings)) ? 'none' : '0 4px 12px var(--ac-glow)' 
  //                     }}
  //                   >
  //                     {isSavingSys ? "Applying..." : "Apply AI Changes"}
  //                   </button>
  //               </div>
                
  //               <div style={{ display: 'grid', gridTemplateColumns: '1.2fr 0.8fr', gap: '40px' }}>
  //                   <div style={{ display: 'flex', flexDirection: 'column', gap: '18px' }}>
  //                       <InputRow label="Base Confidence (Vehicle/Person)" value={sysSettings.CONF_BASE} onChange={(v) => setSysSettings({...sysSettings, CONF_BASE: v})} />
  //                       <InputRow label="Violence/Fight Confidence" value={sysSettings.CONF_FIGHT} onChange={(v) => setSysSettings({...sysSettings, CONF_FIGHT: v})} />
  //                       <InputRow label="PPE Violation Confidence" value={sysSettings.CONF_PPE} onChange={(v) => setSysSettings({...sysSettings, CONF_PPE: v})} />
  //                       <InputRow label="Fire & Smoke Confidence" value={sysSettings.CONF_FIRESMOKE} onChange={(v) => setSysSettings({...sysSettings, CONF_FIRESMOKE: v})} />
  //                       <div style={{ height: '1px', background: 'var(--line-soft)', margin: '4px 0' }}/>
  //                       <InputRow label="Crowd Threshold (Min People)" value={sysSettings.NUM_PEOPLE_CROWD} isInt={true} onChange={(v) => setSysSettings({...sysSettings, NUM_PEOPLE_CROWD: v})} />
  //                   </div>
  //               </div>
  //           </div>
  //       </div>
  //     </div>
  // );
  const renderAppearance = () => (
  <div
    style={{
      width:'100%',
      display:'flex',
      justifyContent:'center',
      animation:'fade-in .3s ease'
    }}
  >
    <div
      style={{
        width:'100%',
        maxWidth:1100
      }}
    >

      <div style={{ marginBottom:24 }}>
        <h1
          style={{
            margin:0,
            fontSize:24,
            fontWeight:700,
            color:'var(--tx)'
          }}
        >
          Appearance
        </h1>

        <p
          style={{
            margin:'5px 0 0',
            fontSize:14,
            color:'var(--tx-3)'
          }}
        >
          Choose how Sentinel-AI looks on this device.
        </p>
      </div>


      <div
        style={{
          background:'var(--panel)',
          border:'1px solid var(--line)',
          borderRadius:12,
          padding:24
        }}
      >

        <div
          style={{
            fontSize:13,
            fontWeight:600,
            color:'var(--tx)',
            marginBottom:4
          }}
        >
          Display Mode
        </div>

        <div
          style={{
            fontSize:12,
            color:'var(--tx-3)',
            marginBottom:20
          }}
        >
          Select the interface theme.
        </div>


        <div
          style={{
            display:'grid',
            gridTemplateColumns:'repeat(2, minmax(0, 220px))',
            gap:14
          }}
        >

          {/* LIGHT MODE */}
          <button
            onClick={() => setThemeMode('light')}
            style={{
              padding:18,
              borderRadius:10,

              border:
                themeMode === 'light'
                  ? '1.5px solid var(--ac)'
                  : '1px solid var(--line)',

              background:
                themeMode === 'light'
                  ? 'rgba(49,95,145,.06)'
                  : 'var(--panel)',

              display:'flex',
              alignItems:'center',
              gap:13,

              textAlign:'left'
            }}
          >
            <div
              style={{
                width:38,
                height:38,
                borderRadius:8,

                display:'flex',
                alignItems:'center',
                justifyContent:'center',

                background:'var(--panel-2)',
                border:'1px solid var(--line)'
              }}
            >
              <Icon
                name="sun"
                size={18}
                style={{
                  color:
                    themeMode === 'light'
                      ? 'var(--ac)'
                      : 'var(--tx-3)'
                }}
              />
            </div>

            <div>
              <div
                style={{
                  fontSize:13,
                  fontWeight:600,
                  color:'var(--tx)'
                }}
              >
                Light
              </div>

              <div
                style={{
                  marginTop:3,
                  fontSize:11,
                  color:'var(--tx-3)'
                }}
              >
                Bright interface
              </div>
            </div>

            {themeMode === 'light' && (
              <Icon
                name="check"
                size={16}
                style={{
                  marginLeft:'auto',
                  color:'var(--ac)'
                }}
              />
            )}
          </button>


          {/* DARK MODE */}
          <button
            onClick={() => setThemeMode('dark')}
            style={{
              padding:18,
              borderRadius:10,

              border:
                themeMode === 'dark'
                  ? '1.5px solid var(--ac)'
                  : '1px solid var(--line)',

              background:
                themeMode === 'dark'
                  ? 'rgba(49,95,145,.06)'
                  : 'var(--panel)',

              display:'flex',
              alignItems:'center',
              gap:13,

              textAlign:'left'
            }}
          >
            <div
              style={{
                width:38,
                height:38,
                borderRadius:8,

                display:'flex',
                alignItems:'center',
                justifyContent:'center',

                background:'var(--panel-2)',
                border:'1px solid var(--line)'
              }}
            >
              <Icon
                name="moon"
                size={18}
                style={{
                  color:
                    themeMode === 'dark'
                      ? 'var(--ac)'
                      : 'var(--tx-3)'
                }}
              />
            </div>

            <div>
              <div
                style={{
                  fontSize:13,
                  fontWeight:600,
                  color:'var(--tx)'
                }}
              >
                Dark
              </div>

              <div
                style={{
                  marginTop:3,
                  fontSize:11,
                  color:'var(--tx-3)'
                }}
              >
                Low-light interface
              </div>
            </div>

            {themeMode === 'dark' && (
              <Icon
                name="check"
                size={16}
                style={{
                  marginLeft:'auto',
                  color:'var(--ac)'
                }}
              />
            )}
          </button>

        </div>

      </div>

    </div>
  </div>
);
  const renderNVR = () => (
      <div style={{ width: '100%', display: 'flex', justifyContent: 'center', animation: 'fade-in 0.3s ease' }}>
        <div style={{ width: '100%', maxWidth: '1100px' }}>
            <div style={{ marginBottom: '24px' }}>
                <h1 style={{ fontSize: '24px', fontWeight: '700', color: 'var(--tx)', margin: 0 }}>NVR Settings</h1>
                <p style={{ color: 'var(--tx-3)', fontSize: '14px', marginTop: '4px' }}>Configure NVR connections and manage camera hardware feeds.</p>
            </div>

            <div style={{ background: 'var(--panel)', borderRadius: '12px', border: '1px solid var(--line)', overflow: 'hidden' }}>
              
              <div style={{ padding: '24px', borderBottom: '1px solid var(--line)', background: 'var(--panel)' }}>
                
                {successMsg && (
                  <div style={{ padding: '12px 16px', background: 'rgba(0, 214, 143, 0.1)', border: '1px solid var(--ok)', color: 'var(--ok)', borderRadius: '8px', marginBottom: '16px', fontWeight: '600', display: 'flex', alignItems: 'center', gap: '8px' }}>
                     <Icon name="check" size={16} /> {successMsg}
                  </div>
                )}
                
                {errors.general && (
                  <div style={{ padding: '12px 16px', background: 'rgba(255, 59, 59, 0.1)', border: '1px solid var(--fire)', color: 'var(--fire)', borderRadius: '8px', marginBottom: '16px', fontWeight: '600', display: 'flex', alignItems: 'center', gap: '8px' }}>
                     <Icon name="alert" size={16} /> {errors.general}
                  </div>
                )}

                <form onSubmit={handleAddNvr} style={{ display: 'flex', gap: '12px', alignItems: 'flex-start' }}>
                  
                  <div style={{ flex: 1.2, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                    <div style={{ position: 'relative' }}>
                      <input 
                        type="text" placeholder="192.168.1.100" value={nvrIp} 
                        onChange={(e) => setNvrIp(e.target.value)} 
                        onBlur={() => {
                          if (nvrIp && !validateIp(nvrIp)) {
                            setErrors(prev => ({ ...prev, ip: 'Enter a valid IPv4 address' }));
                          } else {
                            setErrors(prev => ({ ...prev, ip: '' }));
                          }
                        }}
                        style={{ width: '100%', padding: '12px 16px', background: '#fff', border: `1px solid ${errors.ip ? 'var(--fire)' : (nvrIp && !errors.ip ? 'var(--ok)' : 'var(--line)')}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none' }} 
                      />
                      {nvrIp && !errors.ip && <Icon name="check" size={16} style={{ position: 'absolute', right: '12px', top: '14px', color: 'var(--ok)' }} />}
                    </div>
                    {errors.ip ? <span style={{ fontSize: '11px', color: 'var(--fire)' }}>{errors.ip}</span> : <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>valid IPv4</span>}
                  </div>

                  <div style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                    <input 
                      type="text" placeholder="Username" value={nvrUser} 
                      onChange={(e) => setNvrUser(e.target.value)} 
                      style={{ width: '100%', padding: '12px 16px', background: '#fff', border: `1px solid ${errors.auth ? 'var(--fire)' : 'var(--line)'}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none' }} 
                    />
                    {errors.auth ? <span style={{ fontSize: '11px', color: 'var(--fire)' }}>{errors.auth}</span> : <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>NVR ONVIF user</span>}
                  </div>
                  
                  <div style={{ flex: 1, display: 'flex', flexDirection: 'column', gap: '6px' }}>
                    <div style={{ position: 'relative' }}>
                        <input 
                          type={showPassword ? "text" : "password"} 
                          placeholder="Password" value={nvrPass} onChange={(e) => setNvrPass(e.target.value)} 
                          style={{ width: '100%', padding: '12px 40px 12px 16px', background: '#fff', border: `1px solid ${errors.auth ? 'var(--fire)' : 'var(--line)'}`, color: 'var(--tx)', borderRadius: '8px', outline: 'none', boxSizing: 'border-box' }} 
                        />
                        <button type="button" onClick={() => setShowPassword(!showPassword)} style={{ position: 'absolute', right: '8px', top: '10px', background: 'none', border: 'none', color: 'var(--tx-3)', cursor: 'pointer', display: 'flex', alignItems: 'center' }}>
                            {showPassword ? EyeOpen : EyeClosed}
                        </button>
                    </div>
                    <span style={{ fontSize: '11px', color: 'var(--tx-2)' }}>Password</span>
                  </div>

                  <button 
                    type="submit" 
                    disabled={isConnecting}
                    style={{ padding: '12px 24px', background: isConnecting ? 'var(--panel-3)' : 'var(--ac)', color: isConnecting ? 'var(--tx-3)' : '#fff', border: 'none', borderRadius: '8px', fontWeight: '600', cursor: isConnecting ? 'not-allowed' : 'pointer', display: 'flex', alignItems: 'center', gap: '8px' }}
                  >
                    {isConnecting ? "Connecting..." : "Discover NVR"}
                  </button>
                </form>
              </div>

              {nvrHardware ? (
                <div style={{ margin: '16px', border: '1px solid var(--line)', borderRadius: '8px', overflow: 'hidden' }}>
                  <div 
                    onClick={() => setIsTableOpen(!isTableOpen)}
                    style={{ width: '100%', padding: '16px 24px', background: 'var(--panel-2)', borderBottom: isTableOpen ? '1px solid var(--line)' : 'none', display: 'flex', alignItems: 'center', cursor: 'pointer', transition: 'background 0.2s', userSelect: 'none' }}
                  >
                    <div style={{ display: 'grid', gridTemplateColumns: 'repeat(4, 1fr)', gap: '16px', flex: 1, textAlign: 'left' }}>
                      <div>
                        <div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Manufacturer</div>
                        <div style={{ fontSize: '14px', fontWeight: '600', color: 'var(--tx-2)' }}>{nvrHardware.manufacturer || 'Unknown'}</div>
                      </div>
                      <div>
                        <div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Model</div>
                        <div style={{ fontSize: '14px', fontWeight: '600', color: 'var(--tx-2)' }}>{nvrHardware.model || 'Unknown'}</div>
                      </div>
                      <div>
                        <div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Firmware</div>
                        <div className="mono" style={{ fontSize: '12px', color: 'var(--tx-2)' }}>{nvrHardware.firmware || 'N/A'}</div>
                      </div>
                      <div>
                        <div style={{ fontSize: '10px', color: 'var(--tx-4)', textTransform: 'uppercase', letterSpacing: '1px', marginBottom: '4px' }}>Serial Number</div>
                        <div className="mono" style={{ fontSize: '12px', color: 'var(--tx-2)'}}>{nvrHardware.serial_number || 'N/A'}</div>
                      </div>
                    </div>
                    <div style={{ color: 'var(--tx-3)', transform: isTableOpen ? 'rotate(180deg)' : 'rotate(0deg)', transition: 'transform 0.3s ease', display: 'flex', alignItems: 'center' }}>
                      <Icon name="chevdown" size={20} />
                    </div>
                  </div>
                  {isTableOpen && (
                    <div style={{ maxHeight: '350px', overflowY: 'auto', background: 'var(--bg-1)' }}>
                        <table style={{ width: '100%', borderCollapse: 'collapse', textAlign: 'left' }}>
                          <thead>
                            <tr>
                              <th style={tableHeaderStyle}>S.No</th><th style={tableHeaderStyle}>Location</th><th style={tableHeaderStyle}>Camera Name</th><th style={tableHeaderStyle}>Channel</th>
                            </tr>
                          </thead>
                          <tbody>
                            {cameras.map((cam, idx) => (
                              <tr key={cam.id} style={{ background: idx % 2 === 0 ? 'transparent' : 'rgba(255,255,255,0.01)' }}>
                                <td style={tableCellStyle}>{idx + 1}</td>
                                <td style={tableCellStyle}>{cam.location}</td>
                                <td style={tableCellStyle}>{cam.name}</td>
                                <td style={{ ...tableCellStyle, color: 'var(--ac-2)', fontWeight: '600' }}>{getChannelLabel(cam.rtsp_url)}</td>
                              </tr>
                            ))}
                          </tbody>
                        </table>
                    </div>
                  )}

                </div>
              ) : (
                <div style={{ padding: '40px', textAlign: 'center', color: 'var(--tx-3)', borderTop: '1px solid var(--line)' }}>
                  No active NVR camera feeds found. Type an NVR IP above to discover streams.
                </div>
              )}
            </div>
        </div>
      </div>
  );

  const renderGrid = () => {
      const options = [3, 4, 5, 6, 7, 8];
      
      return (
          <div style={{ width: '100%', display: 'flex', justifyContent: 'center', animation: 'fade-in 0.3s ease' }}>
            <div style={{ width: '100%', maxWidth: '1100px' }}>
                <div style={{ marginBottom: '24px' }}>
                    <h1 style={{ fontSize: '24px', fontWeight: '700', color: 'var(--tx)', margin: 0 }}>Camera Layout</h1>
                    <p style={{ color: 'var(--tx-3)', fontSize: '14px', marginTop: '4px' }}>Choose how many columns display cameras</p>
                </div>
                
                <div style={{ background: 'var(--panel)', padding: '30px', borderRadius: '12px', border: '1px solid var(--line)' }}>
                  <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(120px, 1fr))', gap: '16px' }}>
                      {options.map(num => {
                          const isSelected = gridCols === num;
                          const boxes = Array.from({length: Math.min(num, 6)}).map((_, i) => (
                              <div key={i} style={{ 
                                  background: isSelected ? 'var(--ac)' : 'var(--tx-4)', 
                                  borderRadius: '2px', height: '12px', width: '100%' 
                              }} />
                          ));

                          return (
                              <button key={num} onClick={() => setGridCols(num)}
                                style={{ 
                                    display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '12px',
                                    padding: '24px 10px', borderRadius: '8px', 
                                    background: isSelected  ? 'rgba(49,95,145,.08)' : 'var(--panel)', 
                                    border: `1px solid ${isSelected ? 'var(--ac)' : 'var(--line)'}`, 
                                    color: isSelected ? 'var(--ac)' : 'var(--tx-2)', 
                                    cursor: 'pointer', transition: 'all 0.2s' 
                                }}>
                                  <div style={{ display: 'grid', gridTemplateColumns: `repeat(${Math.min(num, 3)}, 1fr)`, gap: '4px', width: '40px' }}>
                                      {boxes}
                                  </div>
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
        <h1 style={{ fontSize: '24px', fontWeight: '700', marginBottom: '8px', color: 'var(--tx)' }}>Category Selection</h1>
        <p style={{ color: 'var(--tx-3)', fontSize: '14px', marginBottom: '24px' }}>Choose object categories for monitoring and alerts.</p>
        <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fill, minmax(280px, 1fr))', gap: '20px' }}>
          {CATEGORY_DEFS.map(cat => {
              const on = currentCategories.includes(cat.key);
              return (
                <div key={cat.key} onClick={() => toggleCategory(cat.key)} style={{ padding: '24px', background: on ? `${cat.hex}15` : 'var(--panel)', border: `2px solid ${on ?  cat.hex : 'var(--line)'}`, borderRadius: '12px', cursor: 'pointer', transition: 'all 0.2s ease ' , boxShadow: on
                    ? `0 0 0 1px ${cat.hex}22, 0 8px 24px ${cat.hex}18`
                    : 'none' }}>
                    <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                        <span style={{ fontSize: '32px' }}>{cat.emoji}</span>
                        {on && <div style={{ width: 10, height: 10, borderRadius: '50%', background: cat.hex, boxShadow: `0 0 10px ${cat.hex}` }} />}
                    </div>
                    <div style={{ color: 'var(--tx)', fontWeight: '700', marginTop: '16px', fontSize: '16px' }}>{cat.label}</div>
                    <div style={{ color: 'var(--tx-3)', fontSize: '13px', marginTop: '6px' }}>{cat.desc || 'Object Category'}</div>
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
          {SETTINGS_MENU.map(item => (
              <button 
                key={item.id} onClick={() => setActiveMenu(item.id)}
                style={{
                    display: 'flex', alignItems: 'center', gap: '14px', width: '100%',
                    padding: '14px 16px', borderRadius: '8px', textAlign: 'left',
                    background: activeMenu === item.id ? 'rgba(49,95,145,.08)' : 'transparent',
                    color: activeMenu === item.id ? 'var(--ac)' : 'var(--tx-2)',
                    border: activeMenu === item.id ? '1px solid rgba(49,95,145,.16)': '1px solid transparent', cursor: 'pointer', fontWeight: '600', fontSize: '14px', transition: 'all 0.15s'
                }}>
                  <Icon name={item.icon} size={18} style={{ opacity: activeMenu === item.id ? 1 : 0.6 }} />
                  {item.label}
              </button>
          ))}
      </div>

      {/* CONTENT AREA */}
      <div style={{ flex: 1, padding: '40px 60px', overflowY: 'auto' }}>
          {/* {activeMenu === 'ai' && renderAI()} */}
          {activeMenu === 'appearance' && renderAppearance()}
          {activeMenu === 'nvr' && renderNVR()}
          {activeMenu === 'grid' && renderGrid()}
          {/* {activeMenu === 'cats' && renderCategories()} */}
      </div>
    </div>
  );
};

// function InputRow({ label, value, onChange, isInt = false }) {
//     return (
//         <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
//             <span style={{ color: '#ccc', fontSize: '14px', fontWeight: '500' }}>{label}</span>
//             <input 
//                 type="number" step={isInt ? "1" : "0.01"} min={isInt ? "1" : "0.1"} max={isInt ? "999" : "1.0"} 
//                 value={value || 0} 
//                 onChange={(e) => {
//                     let rawVal = e.target.value;
//                     if (rawVal === "") return onChange(0);
//                     let val = isInt ? parseInt(rawVal) : parseFloat(rawVal);
//                     if (!isInt && val > 1) val = 1; 
//                     onChange(val);
//                 }} 
//                 style={{ 
//                     width: '80px', padding: '8px', background: 'var(--bg-0)', border: '1px solid var(--line)', 
//                     color: isInt ? 'var(--ac-2)' : '#fff', borderRadius: '6px', textAlign: 'center',
//                     fontWeight: 'bold', outline: 'none'
//                 }} 
//             />
//         </div>
//     );
// }

window.Settings = SettingsTab;
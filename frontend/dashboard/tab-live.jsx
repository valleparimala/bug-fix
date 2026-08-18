/* ============================================================
   Tab 1 — Live Footage (Fixed & Robust Version)
   ============================================================ */
const API_URL = window.BACKEND_URL || "http://localhost:8000";
if (!window.VIDEO_REGISTRY) window.VIDEO_REGISTRY = {};

// const GRID_OPTS = [
//   { value:2, label:'2' }, { value:4, label:'4' }, { value:6, label:'6' }, { value:9, label:'9' },
//   { value:12, label:'12' }, { value:16, label:'16' },
// ];

// function colsFor(n, camCount){
//    if (camCount <= 1) return 1;
//    if (camCount === 2) return 2;
//    return n === 2 ? 2 : ({4:2,6:3,9:3,12:4,16:4})[n] || 2; }

function CameraRail({ cams, activeId, onPick }){
  return (
    <div style={{ display:'flex', flexDirection:'column', gap:9, overflowY:'auto', paddingRight:4, minHeight:0 }}>
      {cams.map(c=>(
        <div key={c.id} style={{ aspectRatio:'16/9', flex:'0 0 auto' }}>
          <CameraTile cam={c} compact onSelect={onPick} active={c.id===activeId} />
        </div>))}
    </div>);
}

function SpotlightView({ cams, selected, onSelect, onClose, detect, footer }){
  // Calculate others safely
  const others = (cams || []).filter(c => c && c.id !== selected.id);
  
  return (
    <div style={{ display:'flex', flexDirection:'column', gap:14, height:'100%', minHeight:0 }}>
      <div style={{ display:'grid', gridTemplateColumns:'1fr 300px', gap:14, flex:1, minHeight:0 }}>
        <div style={{ position:'relative', borderRadius:10, overflow:'hidden', background:'#000' }}>
          <CameraTile cam={selected} large detect={detect}/>
          <button onClick={(e) => { e.stopPropagation(); onClose(); }} 
            style={{ position:'absolute', top:12, right:12, zIndex:100, display:'inline-flex', alignItems:'center', gap:7, height:34, padding:'0 13px', borderRadius:8, background:'rgba(10,16,28,0.9)', border:'1px solid var(--line-strong)', color:'#fff', fontSize:12, fontWeight:600, cursor:'pointer', backdropFilter:'blur(4px)' }}>
             Grid view
          </button>
        </div>
        <div style={{ display:'flex', flexDirection:'column', gap:10, minHeight:0 }}>
          <div className="disp" style={{ fontSize:11, fontWeight:600, textTransform:'uppercase', color:'var(--tx-3)' }}>Other Feeds ({others.length})</div>
          <CameraRail cams={others} activeId={selected.id} onPick={onSelect}/>
        </div>
      </div>
      {footer}
    </div>);
}

function LiveFootage({ /*cameras = [] */cameras, gridCols }){
  // const [grid, setGrid] = React.useState(4);
  const [sel, setSel] = React.useState(null);

  const [showModal, setShowAddModal] = React.useState(false);
  const [name, setName] = React.useState('');
  const [rtspUrl, setRtspUrl] = React.useState('');
  const [location, setLocation] = React.useState('');
  
  // Ensure we have a valid array of cameras
  const allCams = cameras;
  // const camCount = allCams.length;
  const [camOrder, setCamOrder] = React.useState(allCams.map(c => c.id));
  const [draggedId, setDraggedId] = React.useState(null);
  const fileInputRef = React.useRef(null);
  
  // const visibleOpts = GRID_OPTS.filter(opt => {
  //   if (camCount < 4) return false; // Hide selector if less than 4 cams
  //   return opt.value <= camCount + 2; // Grow options as cam count grows
  // });

  // Sync camera layout order immediately when database loads/updates
  React.useEffect(() => {
    if (cameras.length > 0)
      setCamOrder(cameras.map(c => c.id));
  }, [cameras]);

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

  const handleFolderSelect = (e) => {
    const files = Array.from(e.target.files);
    
    // Check for file extensions
    const videoFiles = files.filter(f => {
      const name = f.name.toLowerCase();
      return name.endsWith('.mp4') || name.endsWith('.mkv') || name.endsWith('.avi') || name.endsWith('.mov');
    });

    console.log(`Found ${videoFiles.length} valid videos for upload.`)

    if (videoFiles.length === 0) {
      alert("No valid video files (.mp4, .mkv, .avi) found in this folder!");
      return;
    }

    const formData = new FormData();
  
    videoFiles.forEach(file =>
        formData.append('videos', file));
      

    fetch(`${API_URL}/api/cameras/upload`, {
      method: 'POST',
      body: formData
    })
    .then(res => res.json())
    .then(data => {
      console.log("Successfully uploaded and registered cameras in DB:", data);
      
      // Request immediate UI update
      if (window.loadDBCameras) {
        window.loadDBCameras();
      }
    })
    .catch  (err => {
      console.error("Failed uploading cameras to backend", err);
      alert("Error sending video files to server.");
    });

    // Clear old videos from the registry
    // window.VIDEO_REGISTRY = {};

    // Map files to the cameras
    // videoFiles.forEach((file, index) => {
    //   if (index < allCams.length) {
    //     const camId = allCams[index].id;
    //     window.VIDEO_REGISTRY[camId] = URL.createObjectURL(file);
    //     console.log(`Assigned ${file.name} to ${camId}`);
    //   }
    // });
    
    // Tell all tiles to refresh
    // window.dispatchEvent(new Event('videosLoaded'));
  };

  // Re-map the ordered cameras for the grid
  const orderedCams = camOrder.map(id => allCams.find(c => c.id === id)).filter(Boolean);
  // const columns = colsFor(grid, orderedCams.length);

  return (
    <div style={{ display:'flex', flexDirection:'column', height:'100%', gap:14, padding:'16px 20px 18px', boxSizing:'border-box' }}>
      <header style={{ display:'flex', alignItems:'center', justifyContent:'space-between', flexShrink:0 }}>
        
        <div style={{ display: 'flex', alignItems: 'center', gap: 15 }}>
          <h2 className="disp" style={{ margin:0, fontSize:17, fontWeight:600 }}>Live Footage</h2>
          <button onClick={() => setShowAddModal(true)} 
            style={{ padding: '6px 14px', background: 'var(--ac)', color: '#fff', border: 'none', borderRadius: 6, fontWeight: 600, fontSize: 11, cursor: 'pointer', display: 'flex', alignItems: 'center', gap: 6 }}>
             📹 Add Cameras
          </button>
          <input type="file" ref={fileInputRef} multiple style={{ display: 'none' }} onChange={handleFolderSelect} />
        </div>

        {/* ADAPTIVE SELECTOR: Only appears if visibleOpts has items */}
        {/* {!sel && visibleOpts.length > 0 && (
          <Segmented size="sm" options={visibleOpts} value={grid} onChange={setGrid}/>
        )} */}
      </header>

      <div style={{ flex:1, minHeight:0 }}>
        {sel ? (
          <SpotlightView cams={allCams} selected={sel} onSelect={setSel} onClose={()=>setSel(null)} detect={false} />
        ) : (
          <div style={{ height:'100%', overflowY:'auto', paddingRight:4 }}>
            {/* <div style={{ display:'grid', gridTemplateColumns:`repeat(5,1fr)`, gap:12 }}> */}
            <div style={{ display:'grid', gridTemplateColumns:`repeat(${gridCols}, 1fr)`, gap:12 }}>
              {orderedCams.map(c=>(
                <div key={c.id} draggable="true" onDragStart={()=>handleDragStart(c.id)} onDragOver={handleDragOver} onDrop={(e)=>handleDrop(e, c.id)}
                  style={{ position:'relative', aspectRatio:'16/9' }}>
                  <CameraTile cam={c} onSelect={setSel} allowDelete={true} />
                </div>
              ))}
            </div>
          </div>
        )}
      </div>

    {showModal && (
        <div style={{ position: 'fixed', inset: 0, zIndex: 9999, display: 'flex', alignItems: 'center', justifyContent: 'center', background: 'rgba(5, 5, 10, 0.25)', backdropFilter: 'blur(6px)' }}>
          <div style={{ background: 'var(--panel)', border: '1px solid var(--line-strong)', width: 440, padding: 24, borderRadius: 12, display: 'flex', flexDirection: 'column', gap: 18 }}>
            
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <h3 className="disp" style={{ margin: 0, fontSize: 15, fontWeight: 600, color: '#fff' }}>Add Camera</h3>
              <button onClick={() => setShowAddModal(false)} style={{ background: 'none', border: 'none', color: 'var(--tx-3)', cursor: 'pointer', transition: 'color 0.15s' }} onMouseEnter={e => e.currentTarget.style.color = 'var(--fire)'} onMouseLeave={e => e.currentTarget.style.color = 'var(--tx-3)'}>
                <Icon name="x" size={18} />
              </button>
            </div>

            {/* Option 1: File Upload */}
            <div style={{ padding: 14, borderRadius: 8, background: 'var(--panel-2)', border: '1px solid var(--line)', display: 'flex', flexDirection: 'column', gap: 8 }}>
              <div style={{ fontWeight: 600, color: '#fff', fontSize: 12.5 }}>Option 1: Upload Local Video</div>
              <p style={{ margin: 0, fontSize: 11.5, color: '#fff' }}>Process and loop local .mp4 files on the backend.</p>
              <button onClick={() => { setShowAddModal(false); fileInputRef.current.click(); }} style={{ alignSelf: 'flex-start', background: '#00ba95', border: '1px solid var(--line)', color: '#fff', padding: '6px 12px', borderRadius: 6, cursor: 'pointer', fontSize: 11.5, fontWeight: 600 }}>Browse Files</button>
            </div>

            <div style={{ display: 'flex', alignItems: 'center', gap: 10 }}><span style={{ flex: 1, height: 1, background: 'var(--line)' }} /><span style={{ fontSize: 10, color: '#ffdc42', textTransform: 'uppercase' }}>or</span><span style={{ flex: 1, height: 1, background: 'var(--line)' }} /></div>

            {/* Option 2: Manual RTSP stream */}
            <form onSubmit={(e) => {
              e.preventDefault();
              if (!name || !rtspUrl) return;

              fetch(`${API_URL}/api/cameras`, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ name, rtsp_url: rtspUrl, location: location || 'Network Stream', status: 'active', fps_target: 5 })
              })
              .then(res => res.json())
              .then(() => {
                setShowAddModal(false);
                setName(''); setRtspUrl(''); setLocation('');
                if (window.loadDBCameras) window.loadDBCameras();
              })
              .catch(err => console.error("failed adding RTSP camera", err));
            }} style={{ display: 'flex', flexDirection: 'column', gap: 12 }}>
              
              <div style={{ fontWeight: 600, color: '#fff', fontSize: 12.5, marginBottom: 2 }}>Option 2: Register RTSP / LAN Stream</div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: '#fff', textTransform: 'uppercase' }}>Camera Name *</span>
                <input type="text" required placeholder="e.g. Lobby Entrance" value={name} onChange={e => setName(e.target.value)} style={{ background: 'var(--bg-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: '#fff', fontSize: 12.5 }} />
              </div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: '#fff', textTransform: 'uppercase' }}>RTSP Stream URL *</span>
                <input type="text" required placeholder="rtsp://admin:pass@192.168.1.64:554/path" value={rtspUrl} onChange={e => setRtspUrl(e.target.value)} style={{ background: 'var(--bg-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: '#fff', fontSize: 12.5 }} />
              </div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: '#fff', textTransform: 'uppercase' }}>Location (Optional)</span>
                <input type="text" placeholder="e.g. Zone A" value={location} onChange={e => setLocation(e.target.value)} style={{ background: 'var(--bg-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: '#fff', fontSize: 12.5 }} />
              </div>

              <button type="submit" style={{ marginTop: 6, background: 'var(--ac)', color: '#fff', border: 'none', padding: '8px 14px', borderRadius: 6, cursor: 'pointer', fontSize: 12.5, fontWeight: 600 }}>Register Camera</button>
            </form>

          </div>
        </div>
      )}
    </div>
  );
}

Object.assign(window, { LiveFootage, CameraRail, SpotlightView });
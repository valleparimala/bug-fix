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
function CameraDetailRow({ label, value, mono = false }){
  return (
    <div
      style={{
        padding:'11px 0',
        borderBottom:'1px solid var(--line-soft)'
      }}
    >
      <div
        style={{
          fontSize:10.5,
          color:'var(--tx-3)',
          marginBottom:4
        }}
      >
        {label}
      </div>

      <div
        className={mono ? 'mono' : ''}
        style={{
          fontSize:12.5,
          fontWeight:500,
          color:'var(--tx)',
          wordBreak:'break-word'
        }}
      >
        {value || '—'}
      </div>
    </div>
  );
}
function LiveFootage({ /*cameras = [] */cameras, gridCols }){
  // const [grid, setGrid] = React.useState(4);
  const [sel, setSel] = React.useState(null);
  const [searchTerm, setSearchTerm] = React.useState('');

  const [showModal, setShowAddModal] = React.useState(false);
  const [name, setName] = React.useState('');
  const [rtspUrl, setRtspUrl] = React.useState('');
  const [location, setLocation] = React.useState('');
  
  // Ensure we have a valid array of cameras
  const allCams = Array.isArray(cameras) ? cameras : [];
  // const allCams = cameras;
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
    const files = Array.from(e.target.files || [] );
    if (files.length === 0) {
      return;
    }
    
    // Check for file extensions
    const videoFiles = files.filter(f => {
      const name = f.name.toLowerCase();
      return name.endsWith('.mp4') || name.endsWith('.mkv') || name.endsWith('.avi') || name.endsWith('.mov') ||name.endsWith('.webm') ||name.endsWith('.m4v')  || name.endsWith('.mpeg') || name.endsWith('.mpg');;
    });

    console.log(`Found ${videoFiles.length} valid videos for upload.`)

    if (videoFiles.length === 0) {
      console.log(
        'Selected files:',
        files.map(f => ({
          name: f.name,
          type: f.type
        }))
      );
      alert("No valid video files (.mp4, .mkv, .avi) found in this folder!");
      e.target.value = '';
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
      if (fileInputRef.current) {
        fileInputRef.current.value = '';
      }
            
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
  const orderedCams = camOrder
  .map(id => allCams.find(c => c.id === id))
  .filter(Boolean)
  .filter(cam => {
    const q = searchTerm.trim().toLowerCase();

    if (!q) return true;

    return (
      (cam.name || '').toLowerCase().includes(q) ||
      String(cam.id || '').toLowerCase().includes(q)
    );
  });

  const displayCols = gridCols || 3;
  // Math.max(
  // 1,
  // Math.min(gridCols || 3, orderedCams.length || 1)
// );
  // const orderedCams = camOrder.map(id => allCams.find(c => c.id === id)).filter(Boolean);
  // const orderedCams = camOrder
  // .map(id => allCams.find(c => c.id === id))
  // .filter(Boolean)
  // .filter(c => selectedCameraIds.includes(c.id));
  // const columns = colsFor(grid, orderedCams.length);

  return (
    <div style={{ display:'flex', flexDirection:'column', height:'100%', gap:14, padding:'16px 20px 18px', boxSizing:'border-box' }}>
      <header
            style={{
              display:'flex',
              flexDirection:'column',
              gap:18,
              flexShrink:0
            }}
          >
            <div>
              <h1
                style={{
                  margin:0,
                  fontSize:26,
                  fontWeight:700,
                  color:'var(--tx)'
                }}
              >
                Live Cameras
              </h1>

              <p
                style={{
                  margin:'5px 0 0',
                  fontSize:13,
                  color:'var(--tx-3)'
                }}
              >
                Monitor all connected camera feeds in one place.
              </p>
            </div>

            <div
              style={{
                display:'flex',
                alignItems:'center',
                gap:12
              }}
            >

              {/* Search */}
              <div
                style={{
                  width:280,
                  height:38,
                  display:'flex',
                  alignItems:'center',
                  gap:9,
                  padding:'0 12px',
                  background:'var(--panel)',
                  border:'1px solid var(--line)',
                  borderRadius:7
                }}
              >
                <Icon
                  name="search"
                  size={15}
                  style={{ color:'var(--tx-3)' }}
                />

                <input
                  type="text"
                  value={searchTerm}
                  onChange={e => setSearchTerm(e.target.value)}
                  placeholder="Search cameras..."
                  style={{
                    flex:1,
                    border:'none',
                    outline:'none',
                    background:'transparent',
                    color:'var(--tx)',
                    fontSize:12.5
                  }}
                />
              </div>


              {/* Camera count */}
              <span
                style={{
                  fontSize:12.5,
                  color:'var(--tx-3)'
                }}
              >
                {allCams.length} {allCams.length === 1 ? 'Camera' : 'Cameras'}
              </span>


              <div style={{ flex:1 }}/>


              {/* Add Camera */}
              <button
                onClick={() => setShowAddModal(true)}
                style={{
                  height:38,
                  padding:'0 16px',
                  display:'flex',
                  alignItems:'center',
                  gap:8,

                  background:'var(--ac)',
                  color:'#fff',

                  border:'none',
                  borderRadius:7,

                  fontSize:12.5,
                  fontWeight:600,
                  cursor:'pointer'
                }}
              >
                <span style={{ fontSize:18, lineHeight:1 }}>+</span>
                Add Camera
              </button>

              <input
                type="file"
                ref={fileInputRef}
                multiple
                accept="video/*,.mp4,.mkv,.avi,.mov,.webm,.m4v,.mpeg,.mpg"
                style={{ display:'none' }}
                onChange={handleFolderSelect}
              />

            </div>
          </header>

      <div style={{ flex:1, minHeight:0 }}>
       <div
  style={{
    flex: 1,
    minHeight: 0,
    display: 'flex',
    gap: 14
  }}
>

  {/* ================= CAMERA GRID ================= */}
  <div
    style={{
      flex: 1,
      minWidth: 0,
      height: '100%',
      overflowY: 'auto',
      paddingRight: 4
    }}
  >

    {orderedCams.length > 0 ? (

      <div
        style={{
          display: 'grid',
          gridTemplateColumns:
            // `repeat(${gridCols}, minmax(0, 1fr))`,
            `repeat(${displayCols}, minmax(0, 1fr))`,
          gap: 12
        }}
      >

        {orderedCams.map(c => (

          <div
            key={c.id}
            draggable="true"

            onDragStart={() =>
              handleDragStart(c.id)
            }

            onDragOver={handleDragOver}

            onDrop={(e) =>
              handleDrop(e, c.id)
            }

            style={{
              position: 'relative',
              aspectRatio: '16/9'
            }}
          >

            <CameraTile
              cam={c}
              onSelect={setSel}
              allowDelete={true}
              active={sel?.id === c.id}
              detect={false}
              fit="contain"
            />

          </div>

        ))}

      </div>

    ) : (

      <div
        style={{
          height: '100%',
          display: 'flex',
          flexDirection: 'column',
          justifyContent: 'center',
          alignItems: 'center',
          gap: 8,
          color: 'var(--tx-3)'
        }}
      >
        <Icon
          name="camera"
          size={26}
        />

        <div
          style={{
            fontSize: 13,
            fontWeight: 500
          }}
        >
          No cameras selected
        </div>

        <div
          style={{
            height:'100%',
            display:'flex',
            flexDirection:'column',
            justifyContent:'center',
            alignItems:'center',
            gap:7,
            color:'var(--tx-3)'
          }}
        >
          <Icon name="camera" size={26}/>

          <div
            style={{
              fontSize:13,
              fontWeight:600,
              color:'var(--tx-2)'
            }}
          >
            {searchTerm ? 'No cameras found' : 'No cameras available'}
          </div>

          <div style={{ fontSize:11.5 }}>
            {searchTerm
              ? 'Try a different camera name.'
              : 'Add a video or register a camera to begin.'}
          </div>
        </div>

      </div>

    )}

  </div>


  {/* ================= CAMERA DETAILS ================= */}
  {/* This appears only when user clicks a video */}
  {sel && (

    <div
      style={{
        width: 300,
        flex: '0 0 300px',
        background: 'var(--panel)',
        border: '1px solid var(--line)',
        borderRadius: 8,
        overflow: 'hidden',
        display: 'flex',
        flexDirection: 'column',
        minHeight: 0
      }}
    >

      {/* Header */}
      <div
        style={{
          minHeight: 54,
          padding: '10px 14px',
          display: 'flex',
          alignItems: 'center',
          justifyContent: 'space-between',
          borderBottom: '1px solid var(--line)'
        }}
      >

        <div style={{ minWidth: 0 }}>

          <div
            style={{
              fontSize: 13,
              fontWeight: 600,
              color: 'var(--tx)'
            }}
          >
            Camera Details
          </div>

          <div
            style={{
              fontSize: 10.5,
              color: 'var(--tx-3)',
              marginTop: 2,
              whiteSpace: 'nowrap',
              overflow: 'hidden',
              textOverflow: 'ellipsis'
            }}
          >
            {sel.name}
          </div>

        </div>


        <button
          onClick={() => setSel(null)}
          title="Close"
          style={{
            width: 30,
            height: 30,
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center',
            border: '1px solid var(--line)',
            borderRadius: 6,
            background: 'var(--panel-2)',
            color: 'var(--tx-2)'
          }}
        >
          <Icon
            name="x"
            size={14}
          />
        </button>

      </div>


      {/* Details */}
      <div
        style={{
          padding: 14,
          flex: 1,
          overflowY: 'auto'
        }}
      >

        {/* Selected camera preview */}
        {/* <div
          style={{
            aspectRatio: '16/9',
            borderRadius: 7,
            overflow: 'hidden',
            background: '#111',
            marginBottom: 16
          }}
        >
          <CameraTile
            cam={sel}
            compact
          />
        </div> */}


        <CameraDetailRow
          label="Camera Name"
          value={sel.name}
        />

        <CameraDetailRow
          label="Camera ID"
          value={sel.id}
          mono
        />

        <CameraDetailRow
          label="Status"
          // value={sel.status || 'Active'}
          value={
            sel.status === 'offline'
              ? 'Offline'
              : 'Online'
          }
        />

            <CameraDetailRow
          label="Stream Type"
          value={
            sel.rtsp_url
              ? 'RTSP / IP Camera'
              : 'Uploaded Video'
          }
        />


        {sel.location  &&
          !['uploaded assets', 'network stream'].includes(
            sel.location.trim().toLowerCase()
          ) && (
          <CameraDetailRow
            label="Location / Area"
            value={sel.location}
          />
        )}


        {/* {sel.rtsp_url && (
          <CameraDetailRow
            label="Stream URL"
            value={sel.rtsp_url}
            mono
          />
        )} */}

      </div>

    </div>

  )}

</div> 
      </div>

    {showModal && (
        <div style={{ position: 'fixed', inset: 0, zIndex: 9999, display: 'flex', alignItems: 'center', justifyContent: 'center', background: 'rgba(5, 5, 10, 0.25)', backdropFilter: 'blur(6px)' }}>
          <div style={{ background: 'var(--panel)', border: '1px solid var(--line-strong)', width: 440, padding: 24, borderRadius: 12, display: 'flex', flexDirection: 'column', gap: 18 }}>
            
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <h3 className="disp" style={{ margin: 0, fontSize: 15, fontWeight: 600, color: 'var(--tx)' }}>Add Camera</h3>
              <button onClick={() => setShowAddModal(false)} style={{ background: 'none', border: 'none', color: 'var(--tx-3)', cursor: 'pointer', transition: 'color 0.15s' }} onMouseEnter={e => e.currentTarget.style.color = 'var(--fire)'} onMouseLeave={e => e.currentTarget.style.color = 'var(--tx-3)'}>
                <Icon name="x" size={18} />
              </button>
            </div>

            {/* Option 1: File Upload */}
            <div style={{ padding: 14, borderRadius: 8, background: '#f7f8f9', border: '1px solid var(--line)', display: 'flex', flexDirection: 'column', gap: 8 }}>
              <div style={{ fontWeight: 600, color: 'var(--tx)', fontSize: 12.5 }}>Option 1: Upload Local Video</div>
              <p style={{ margin: 0, fontSize: 11.5, color: 'var(--tx-3)' }}>Process and loop local .mp4 files on the backend.</p>
              <button onClick={() => { setShowAddModal(false); fileInputRef.current.click(); }} style={{ alignSelf: 'flex-start', background: 'var(--ac)', border: '1px solid var(--line)', color: '#fff', padding: '6px 12px', borderRadius: 6, cursor: 'pointer', fontSize: 11.5, fontWeight: 600 }}>Browse Files</button>
            </div>

            <div style={{ display: 'flex', alignItems: 'center', gap: 10 }}><span style={{ flex: 1, height: 1, background: 'var(--line)' }} /><span style={{ fontSize: 10, color: 'var(--tx-4)', textTransform: 'uppercase' }}>or</span><span style={{ flex: 1, height: 1, background: 'var(--line)' }} /></div>

            {/* Option 2: Manual RTSP stream */}
            <form onSubmit={(e) => {
              e.preventDefault();
              if (!name || !rtspUrl) return;

              fetch(`${API_URL}/api/cameras`, {
                method: 'POST',
                headers: { 'Content-Type': 'application/json' },
                body: JSON.stringify({ name, rtsp_url: rtspUrl.trim(), location: location.trim(), status: 'active', fps_target: 5 })
              })
              .then(res => res.json())
              .then(() => {
                setShowAddModal(false);
                setName(''); setRtspUrl(''); setLocation('');
                if (window.loadDBCameras) window.loadDBCameras();
              })
              .catch(err => console.error("failed adding RTSP camera", err));
            }} style={{ display: 'flex', flexDirection: 'column', gap: 12 }}>
              
              <div style={{ fontWeight: 600, color: 'var(--tx)', fontSize: 12.5, marginBottom: 2 }}>Option 2: Register Camera</div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: 'var(--tx-2)', textTransform: 'uppercase' }}>Camera Name *</span>
                <input type="text" required placeholder="e.g. Lobby Entrance" value={name} onChange={e => setName(e.target.value)} style={{ background: 'var(--panel-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: 'var(--tx)', fontSize: 12.5 }} />
              </div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: 'var(--tx-2)', textTransform: 'uppercase' }}>RTSP Stream URL *</span>
                <input type="text" required placeholder="rtsp://admin:pass@192.168.1.64:554/path" value={rtspUrl} onChange={e => setRtspUrl(e.target.value)} style={{ background: 'var(--panel-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: 'var(--tx)', fontSize: 12.5 }} />
              </div>

              <div style={{ display: 'flex', flexDirection: 'column', gap: 4 }}>
                <span className="mono" style={{ fontSize: 9.5, color: 'var(--tx-2)', textTransform: 'uppercase' }}>Location (Optional)</span>
                <input type="text" placeholder="e.g. Zone A" value={location} onChange={e => setLocation(e.target.value)} style={{ background: 'var(--panel-2)', border: '1px solid var(--line)', padding: '8px 12px', borderRadius: 6, color: 'var(--tx)', fontSize: 12.5 }} />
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